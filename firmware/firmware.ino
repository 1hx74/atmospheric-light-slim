#include <Arduino.h>
#define FL_ESP32_LEGACY_CLOCKLESS_USE_RMT 1   // C6: по умолчанию PARLIO (глючит), берём RMT; на C3 также использует RMT
#include <FastLED.h>
#include "Input.h"
#include "EffectSequence.h"
#include "FSM.h"
#include "UI.h"
#include "MatterInput.h"
#include "OtaManager.h"
#include "Brightness.h"
#include <Preferences.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

// ESP32-C3 SuperMini
#define P_BUTTON   BOOT_PIN     // встроенная кнопка BOOT (GPIO9, INPUT_PULLUP, active LOW)

#define OFF_POLL_MS 20          // период опроса кнопки при выключенной ленте

#define LIMIT_MA      2000      // лимит тока БП 5 В
#define LED_CH_MA     20        // WS2812: 20 мА на канал
#define LED_DARK_MA   1
#define BOARD_MA      300       // ESP32-C3 с Wi-Fi/Matter, пики
#define BRIGHT_TAU_MS 250       // сглаживание level
#define BRIGHT_FLOOR  0.15f     // 1% Алисы = 15% яркости, 100% = 100%
#define FADE_OUT_MS   200       // быстрое плавное гашение при выключении
#define SAVE_DELAY_MS 3000      // запись состояния в NVS через 3 с после последнего изменения

constexpr uint16_t DEFAULT_LEDS = 50;
constexpr uint16_t MIN_LEDS     = 10;
constexpr uint16_t MAX_LEDS     = 300;
#define DATA_PIN 5              // GPIO5

CRGB leds[MAX_LEDS];
uint16_t numLeds = DEFAULT_LEDS;

InputState nowState;
Input input(&nowState, P_BUTTON);

// индексы: 0 Firefly, 1 Bulbs, 2 Wave, 3 Vintage, 4 Neo, 5 Aurora
// подборка: {эффект, value крутилки} — своё значение, не из избранного
const PackEntry newYearPack[] = {
    {3, 512},   // Vintage — ретро-гирлянда (value не влияет)
    {1, 323},   // Bulbs — красный/оранжевый, ~700 мс
    {5, 870},   // Aurora — золото
    {5, 512},   // Aurora — медь
    {2, 128},   // Wave — тёплый оранжевый
};
const PackEntry halloweenPack[] = {
    {5, 1023},  // Aurora — лава
    {2, 771},   // Wave — фиолетовый
    {5,  395},  // Aurora — слива
    {1, 753},   // Bulbs — красный/оранжевый, ~1500 мс
    {2, 128},   // Wave — оранжевый
};

EffectSequence effectSequence;
Effect* nowEffect = nullptr;

Favorites favorites;
uint8_t toShowUI[5];

FSM fsm(&nowState, effectSequence, nowEffect, leds, DEFAULT_LEDS, toShowUI, favorites);

UI ui(leds, DEFAULT_LEDS, toShowUI);

MatterInput matter;
OtaManager ota;
uint8_t gBrightness = 255;      // итоговая яркость для фейдов анимаций
uint8_t targetLevel = MT_LEVEL_MAX;   // level хаба; после перезагрузки — из NVS

// потолок и задержка кадра считаются в setup() по numLeds из NVS
uint8_t ceilingBrightness = 255;
uint32_t showDelayMs = 3;

// состояние, переживающее пропадание питания (NVS "garland", отдельно от Matter и избранного)
struct Saved { uint8_t ver, on, level, mode, idx; };
constexpr uint8_t SAVED_VER = 1;
Saved saved;
Preferences statePrefs;

bool fadingOut = false;
uint32_t fadeOutStart = 0;
uint8_t fadeOutFrom = 0;

static void computeLedLimits(uint16_t count) {
  uint32_t overheadMa = BOARD_MA + (uint32_t)count * LED_DARK_MA;
  uint32_t ledMa = (LIMIT_MA > overheadMa) ? (LIMIT_MA - overheadMa) : 0;
  uint32_t maxDrawMa = (uint32_t)count * 3UL * LED_CH_MA;
  uint32_t ceilVal = (maxDrawMa > 0) ? (255UL * ledMa / maxDrawMa) : 255UL;
  ceilingBrightness = (uint8_t)min<uint32_t>(255UL, max<uint32_t>(1UL, ceilVal));
  uint32_t txMs = ((uint32_t)count * 30UL + 300UL) / 1000UL + 2UL;
  showDelayMs = max<uint32_t>(txMs, 8UL);  // ~120 FPS макс.: не забиваем RMT/Wi-Fi на одном ядре C3
}

static bool parseUintStrict(const char* s, uint32_t& out) {
  if (!s || !*s) return false;
  char* end = nullptr;
  unsigned long v = strtoul(s, &end, 10);
  if (end == s || *end != '\0') return false;
  out = (uint32_t)v;
  return true;
}

static void handleSerialConfigLine(char* line) {
  // trim leading/trailing whitespace
  while (*line && isspace((unsigned char)*line)) line++;
  size_t len = strlen(line);
  while (len > 0 && isspace((unsigned char)line[len - 1])) line[--len] = '\0';
  if (len == 0) return;

  for (size_t i = 0; i < len; i++) line[i] = (char)toupper((unsigned char)line[i]);

  if (strcmp(line, "CFG GET") == 0) {
    Serial.printf("CFG LEDS=%u AUTO_OTA=%u VER=%s MAT=%s QR=%s\n",
                  (unsigned)numLeds, ota.isAutoEnabled() ? 1u : 0u, FW_VERSION,
                  matter.manualPairingCode(), matter.qrCodePayload());
    return;
  }

  if (strcmp(line, "CFG MAT_GET") == 0) {
    Serial.printf("CFG MAT=%s QR=%s\n",
                  matter.manualPairingCode(), matter.qrCodePayload());
    return;
  }

  if (strcmp(line, "CFG MAT_NEW") == 0) {
    if (!matter.regeneratePairingCode()) {
      Serial.println("CFG ERR");
      return;
    }
    Serial.printf("CFG MAT=%s QR=%s REBOOT=1\n",
                  matter.manualPairingCode(), matter.qrCodePayload());
    Serial.flush();
    delay(150);
    FastLED.clear(true);
    matter.rebootForNewPairingCode();
    return;
  }

  if (strncmp(line, "CFG SET ", 8) != 0) return;

  bool hasLeds = false;
  bool hasAuto = false;
  uint16_t newLeds = numLeds;
  bool newAuto = ota.isAutoEnabled();

  char* p = line + 8;
  while (*p) {
    while (*p && isspace((unsigned char)*p)) p++;
    if (!*p) break;
    char* tok = p;
    while (*p && !isspace((unsigned char)*p)) p++;
    if (*p) *p++ = '\0';

    if (strncmp(tok, "LEDS=", 5) == 0) {
      uint32_t v = 0;
      if (!parseUintStrict(tok + 5, v) || v < MIN_LEDS || v > MAX_LEDS) {
        Serial.println("CFG ERR");
        return;
      }
      hasLeds = true;
      newLeds = (uint16_t)v;
    } else if (strncmp(tok, "AUTO_OTA=", 9) == 0) {
      uint32_t v = 0;
      if (!parseUintStrict(tok + 9, v) || v > 1) {
        Serial.println("CFG ERR");
        return;
      }
      hasAuto = true;
      newAuto = (v != 0);
    } else {
      Serial.println("CFG ERR");
      return;
    }
  }

  if (!hasLeds && !hasAuto) {
    Serial.println("CFG ERR");
    return;
  }

  if (hasAuto) {
    ota.setAutoEnabled(newAuto);
  }

  bool needReboot = false;
  if (hasLeds && newLeds != numLeds) {
    statePrefs.putUShort("nleds", newLeds);
    needReboot = true;
  }

  Serial.printf("CFG OK LEDS=%u AUTO_OTA=%u REBOOT=%u MAT=%s QR=%s\n",
                (unsigned)(hasLeds ? newLeds : numLeds),
                ota.isAutoEnabled() ? 1u : 0u,
                needReboot ? 1u : 0u,
                matter.manualPairingCode(), matter.qrCodePayload());

  if (needReboot) {
    delay(150);
    FastLED.clear(true);
    ESP.restart();
  }
}

static void pollSerialConfig() {
  static char buf[64];
  static size_t len = 0;
  static bool overflow = false;

  while (Serial.available() > 0) {
    int ch = Serial.read();
    if (ch < 0) break;
    if (ch == '\r' || ch == '\n') {
      if (len > 0 && !overflow) {
        buf[len] = '\0';
        handleSerialConfigLine(buf);
      }
      len = 0;
      overflow = false;
    } else if (len < sizeof(buf) - 1) {
      buf[len++] = (char)ch;
    } else {
      overflow = true;
    }
  }
}

// вкл/выкл ленты; при штатном выключении — быстрое плавное гашение (без фейда на холодном старте)
void applyPower(bool on, bool fade = true) {
  if (on == fsm.isOn()) return;
  fsm.setPower(on);
  if (on) {
    fadingOut = false;
    toShowUI[static_cast<int>(UIAnimation::LOAD_EFFECT)] += 1;   // плавное появление
    ui.update();   // старт LoadAnim до первого кадра эффекта
  } else {
    ui.reset();
    FastLED.setDither(0);
    if (fade) {
      fadeOutFrom = FastLED.getBrightness();
      if (fadeOutFrom > 0) {
        fadingOut = true;
        fadeOutStart = millis();
        return;
      }
    }
    fadingOut = false;
    FastLED.setBrightness(gBrightness);   // фейды UI могли оставить другую
    FastLED.clear(true);
  }
}

// слот цвета ряда 0 (макс. насыщенность) для эффекта из избранного; иначе нечего сообщать
static uint8_t colorSlot(int idx) {
  int k = 0;
  for (int i = 0; i < EFFECT_COUNT; i++) {
    if (!favorites.has(i)) continue;
    if (i == idx) return MT_MODE_COLOR0 + k;
    k++;
  }
  return MT_MODE_NONE;
}

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);   // не блокировать loop() при USB без Serial Monitor
  ota.begin();
  input.begin();
  favorites.begin();

  statePrefs.begin("garland", false);
  uint16_t storedLeds = statePrefs.getUShort("nleds", DEFAULT_LEDS);
  if (storedLeds < MIN_LEDS || storedLeds > MAX_LEDS) storedLeds = DEFAULT_LEDS;
  numLeds = storedLeds;
  computeLedLimits(numLeds);
  fsm.setNumLeds(numLeds);
  ui.setNumLeds(numLeds);

  FastLED.addLeds<WS2812, DATA_PIN, GRB>(leds, numLeds);
  FastLED.setDither(0);

  gBrightness = ceilingBrightness;
  FastLED.setBrightness(gBrightness);

  // последнее состояние: выключенная остаётся выключенной, без анимаций
  bool ok = statePrefs.getBytes("s", &saved, sizeof(saved)) == sizeof(saved) && saved.ver == SAVED_VER
         && saved.idx < EFFECT_COUNT && saved.level >= MT_LEVEL_MIN && saved.level <= MT_LEVEL_MAX;
  if (!ok) saved = {SAVED_VER, 1, MT_LEVEL_MAX, MT_MODE_NONE, 0};
  targetLevel = saved.level;
  if (!saved.on) applyPower(false, false);
  if (saved.mode != MT_MODE_NONE) {
    bool ny = saved.mode == MT_MODE_NY;
    fsm.restore(saved.mode, saved.idx, ny ? newYearPack : halloweenPack,
                ny ? sizeof(newYearPack)/sizeof(newYearPack[0]) : sizeof(halloweenPack)/sizeof(halloweenPack[0]));
  }

  matter.begin(saved.on, saved.level);   // не блокирует: стек в своей задаче
  uint8_t m = saved.mode == MT_MODE_MANUAL ? colorSlot(saved.idx) : saved.mode;
  if (m != MT_MODE_NONE) matter.reportLocalMode(m);   // Алиса видит восстановленный режим
}

// пишем в NVS только изменившееся состояние, после SAVE_DELAY_MS покоя
void saveState() {
  static Saved last;
  static uint32_t changedAt = 0;
  Saved s = {SAVED_VER, fsm.isOn(), targetLevel, fsm.mode(), (uint8_t)effectSequence.index()};
  if (s.mode == MT_MODE_NONE || !memcmp(&s, &saved, sizeof(s))) return;   // ещё LOAD / без изменений
  if (memcmp(&s, &last, sizeof(s))) { last = s; changedAt = millis(); return; }
  if (millis() - changedAt < SAVE_DELAY_MS) return;
  statePrefs.putBytes("s", &s, sizeof(s));
  saved = s;
}


void loop() {
  pollSerialConfig();
  input.update();

  // пятерное нажатие: сброс подключения к хабу (в любом состоянии: вкл/выкл/standalone)
  if (nowState.buttonFiveClick) {
    fadingOut = false;
    nowState = {};
    fill_solid(leds, numLeds, CRGB::Red);
    FastLED.setBrightness(min<uint8_t>(gBrightness, 96));
    FastLED.show();
    delay(250);
    FastLED.clear(true);
    matter.decommission();
  }

  // шестерное нажатие: ручной запуск обновления прошивки по Wi-Fi
  if (nowState.buttonSixClick) {
    fadingOut = false;
    nowState = {};
    fill_solid(leds, numLeds, CRGB::Blue);
    FastLED.setBrightness(min<uint8_t>(gBrightness, 96));
    FastLED.show();
    delay(250);
    FastLED.clear(true);
    ota.triggerManual();
  }

  MatterState ms;
  if (matter.take(ms)) {
    if (ms.onPending) applyPower(ms.on);
    if (ms.lightPending) targetLevel = ms.level;
    if (ms.modePending) {
      const PackEntry* p = ms.mode == MT_MODE_NY ? newYearPack : ms.mode == MT_MODE_HW ? halloweenPack : nullptr;
      uint8_t n = ms.mode == MT_MODE_NY ? sizeof(newYearPack)/sizeof(newYearPack[0])
                : ms.mode == MT_MODE_HW ? sizeof(halloweenPack)/sizeof(halloweenPack[0]) : 0;
      fsm.selectMode(ms.mode, p, n);
    }
  }

  // level сглаживаем по времени; яркость: 15%..100% потолка, квадратичная кривая
  static float level = targetLevel;
  static uint32_t lastMs = 0;
  uint32_t now = millis();
  float dt = min<uint32_t>(now - lastMs, 100);
  lastMs = now;
  if (!fsm.isOn() || fabsf(targetLevel - level) < 0.5f) level = targetLevel;
  else level += (targetLevel - level) * dt / (BRIGHT_TAU_MS + dt);
  float x = max(0.0f, level - 1) / (MT_LEVEL_MAX - 1);
  float bright = ceilingBrightness * (BRIGHT_FLOOR + (1 - BRIGHT_FLOOR) * x * x);
  gBrightness = bright + 0.5f;

  // одиночное нажатие: тоггл вкл/выкл в любом режиме (с отчётом в Matter)
  if (nowState.buttonClick) {
    bool nextOn = !fsm.isOn();
    nowState = {};          // клик только переключает питание
    applyPower(nextOn);
    matter.setLocalOn(nextOn);
  }

  saveState();
  matter.setWifiLowLatency(fsm.isOn() || fadingOut);
  ota.update(fsm.isOn(), fadingOut);

  if (!fsm.isOn()) {
    if (fadingOut) {
      uint32_t elapsed = millis() - fadeOutStart;
      if (elapsed >= FADE_OUT_MS) {
        fadingOut = false;
        FastLED.setDither(0);
        FastLED.setBrightness(gBrightness);
        FastLED.clear(true);
      } else {
        float k = 1.0f - (float)elapsed / FADE_OUT_MS;
        FastLED.setBrightness((uint8_t)(fadeOutFrom * k * k + 0.5f));
        FastLED.show();
        delay(showDelayMs);
        return;
      }
    }
    delay(OFF_POLL_MS);     // лента чёрная, ничего не рисуем и не шлём
    return;
  }

  fsm.update();
  uint8_t lm = fsm.takeLocalReport();
  if (lm == MT_MODE_MANUAL) lm = colorSlot(effectSequence.index());
  if (lm != MT_MODE_NONE) matter.reportLocalMode(lm);

  static uint8_t phase = 0;
  phase += 167;
  uint8_t whole = bright;
  FastLED.setBrightness(whole + ((bright - whole) * 256 > phase));
  ui.update();

  FastLED.show();
  delay(showDelayMs);
}
