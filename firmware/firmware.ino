#include <Arduino.h>
#include <FastLED.h>
#include "SpiWs2812.h"  // свой контроллер WS2812B: SPI2 + GDMA
#include "Input.h"
#include "EffectSequence.h"
#include "Presets.h"
#include "Neo.h"
#include "FSM.h"
#include "UI.h"
#include "MatterInput.h"
#include "OtaManager.h"
#include "Brightness.h"
#include <Preferences.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

// ESP32-C3 SuperMini
#define P_BUTTON   BOOT_PIN     // встроенная кнопка BOOT (GPIO9, INPUT_PULLUP, active LOW)

#define OFF_POLL_MS 20          // период опроса кнопки при выключенной ленте

#define LIMIT_MA      2000      // лимит тока БП 5 В
#define LED_CH_MA     20        // WS2812: 20 мА на канал
#define LED_DARK_MA   1
#define BOARD_MA      300       // ESP32-C3 с Wi-Fi/Matter, пики
#define BRIGHT_TAU_MS 250       // сглаживание level
#define BRIGHT_FLOOR_ABS 4.8f   // мин. абсолютная яркость (из 255): порог чистого цвета при 3-кадровом дизеринге
#define BRIGHT_GAMMA  2.4f      // перцептивная гамма: level в Алисе ощущается линейно
#define FADE_OUT_MS   200       // быстрое плавное гашение при выключении
#define SAVE_DELAY_MS 3000      // запись состояния в NVS через 3 с после последнего изменения

constexpr uint16_t DEFAULT_LEDS = 50;
constexpr uint16_t MIN_LEDS     = 10;
constexpr uint16_t MAX_LEDS     = 300;
#define DATA_PIN 5              // GPIO5

CRGB leds[MAX_LEDS];
SpiWs2812Controller ledDriver(DATA_PIN);
uint16_t numLeds = DEFAULT_LEDS;

InputState nowState;
Input input(&nowState, P_BUTTON);

PresetStore presets;

EffectSequence effectSequence;
Effect* nowEffect = nullptr;

uint8_t toShowUI[5];

FSM fsm(&nowState, effectSequence, nowEffect, leds, DEFAULT_LEDS, toShowUI, presets);

UI ui(leds, DEFAULT_LEDS, toShowUI);

MatterInput matter;
OtaManager ota;
uint8_t gBrightness = 255;      // итоговая яркость для фейдов анимаций
bool ditherEnabled = true;     // временной дизеринг; выключается в веб-настройщике (DITHER=0)
uint8_t targetLevel = MT_LEVEL_MAX;   // level хаба; после перезагрузки — из NVS

// потолок и задержка кадра считаются в setup() по numLeds из NVS
uint8_t ceilingBrightness = 255;
uint32_t showDelayMs = 3;

// состояние, переживающее пропадание питания (NVS "garland", отдельно от Matter и избранного)
// ver 1: idx — индекс эффекта; ver 2: idx — позиция в текущем плейлисте
struct Saved { uint8_t ver, on, level, mode, idx; };
constexpr uint8_t SAVED_VER = 2;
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
  showDelayMs = 1UL;  // 1 мс уступки после DMA-передачи: ~350–380 FPS на 50 LED, ~140 FPS на 200 LED
}

void applyPower(bool on, bool fade);

// ---- предпросмотр эффекта с компьютера (CFG PREVIEW), без записи в NVS ----
static bool previewWasOff = false;   // лента была выключена до предпросмотра

static void beginPreview(uint8_t effect, uint16_t value, uint16_t mask, const uint32_t* colors = nullptr) {
  if (!fsm.isPreviewing()) {
    previewWasOff = !fsm.isOn();
    if (previewWasOff) applyPower(true, true);
  }
  fsm.startPreview(effect, value, mask, colors);
}

// byButton: выход кнопкой — если лента была выключена, оставить её включённой в прежнем режиме
static void endPreview() {
  if (!fsm.isPreviewing()) return;
  fsm.stopPreview();
  if (previewWasOff) {
    previewWasOff = false;
    applyPower(false, true);   // лента была выключена — снова гасим
  }
}

static void printPresetList(const char* name, PresetListId id) {
  const PresetList& l = presets.list(id);
  Serial.printf("CFG PRESETS %s=", name);
  for (uint8_t i = 0; i < l.count; i++) {
    Serial.printf("%s%u:%u", i ? "," : "", (unsigned)l.items[i].effect, (unsigned)l.items[i].value);
    if (l.items[i].mask) Serial.printf(":%X", (unsigned)l.items[i].mask);   // маска палитры — только если задана
    if (presetAuroraCustom(l.items[i]))   // свои цвета Aurora: 5:512:1:RRGGBB-RRGGBB-RRGGBB
      Serial.printf(":%06lX-%06lX-%06lX", (unsigned long)l.items[i].colors[0], (unsigned long)l.items[i].colors[1], (unsigned long)l.items[i].colors[2]);
    if (presetGarlandCustom(l.items[i]))   // свой цвет Garland: 6:1023:1:RRGGBB
      Serial.printf(":%06lX", (unsigned long)l.items[i].colors[0]);
  }
  Serial.println();
}

static void printPresetLists() {
  printPresetList("MAIN", PL_MAIN);
  printPresetList("NY", PL_NY);
  printPresetList("HW", PL_HW);
  printPresetList("FAV", PL_FAV);   // может быть пустым
  printNeoPairs();
  Serial.println("CFG PRESETS OK");
}

// CFG PRESETS NEOPAIRS=RRGGBB-RRGGBB,... (пусто после =, если своих пар нет)
static void printNeoPairs() {
  Serial.print("CFG PRESETS NEOPAIRS=");
  for (uint8_t i = 0; i < presets.neoPairCount(); i++) {
    const NeoPair& p = presets.neoPairs()[i];
    Serial.printf("%s%06lX-%06lX", i ? "," : "", (unsigned long)(p.c1 & 0xFFFFFF), (unsigned long)(p.c2 & 0xFFFFFF));
  }
  Serial.println();
}

static void applySavedNeoPairs() {
  Neo::setCustomPairs(presets.neoPairs(), presets.neoPairCount());
}

// ровно 6 hex-цифр RRGGBB
static bool parseRgb6(const char* s, uint32_t& out) {
  if (!s || strlen(s) != 6) return false;
  for (uint8_t i = 0; i < 6; i++) if (!isxdigit((unsigned char)s[i])) return false;
  return parseHexStrict(s, out);
}

// "RRGGBB-RRGGBB,..." -> 0..MAX_CUSTOM_NEO_PAIRS пар; пусто/NULL — 0 пар
static bool parseNeoPairs(char* s, NeoPair* out, uint8_t& count) {
  count = 0;
  if (!s || !*s) return true;
  while (true) {
    char* comma = strchr(s, ',');
    if (comma) *comma = '\0';
    char* dash = strchr(s, '-');
    if (!dash) return false;
    *dash = '\0';
    uint32_t c1 = 0, c2 = 0;
    if (!parseRgb6(s, c1) || !parseRgb6(dash + 1, c2)) return false;
    if (count >= MAX_CUSTOM_NEO_PAIRS) return false;
    out[count++] = {c1, c2};
    if (!comma) break;
    s = comma + 1;
    if (!*s) return false;   // висячая запятая
  }
  return true;
}

static bool parseHexStrict(const char* s, uint32_t& out) {
  if (!s || !*s) return false;
  char* end = nullptr;
  unsigned long v = strtoul(s, &end, 16);
  if (end == s || *end != '\0') return false;
  out = (uint32_t)v;
  return true;
}

// "RRGGBB-RRGGBB-RRGGBB" -> 3 цвета
static bool parseAuroraColors(char* s, uint32_t* out) {
  if (!s) return false;
  for (int k = 0; k < 3; k++) {
    char* dash = strchr(s, '-');
    if ((k < 2) != (dash != nullptr)) return false;
    if (dash) *dash = '\0';
    if (!parseRgb6(s, out[k])) return false;
    if (dash) s = dash + 1;
  }
  return true;
}

// "e:v[:hexmask[:RRGGBB-RRGGBB-RRGGBB | RRGGBB]],e:v,..." -> список; false при любой ошибке
static bool parsePresetList(char* s, PresetList& out) {
  out.count = 0;
  if (!s || !*s) return false;
  while (true) {
    char* comma = strchr(s, ',');
    if (comma) *comma = '\0';
    char* colon = strchr(s, ':');
    if (!colon) return false;
    *colon = '\0';
    char* vs = colon + 1;
    char* maskStr = strchr(vs, ':');
    if (maskStr) *maskStr++ = '\0';
    uint32_t e = 0, v = 0, m = 0;
    if (!parseUintStrict(s, e) || !parseUintStrict(vs, v) || e >= EFF_COUNT || v > 1023) return false;
    char* colStr = nullptr;
    if (maskStr) {
      colStr = strchr(maskStr, ':');
      if (colStr) *colStr++ = '\0';
    }
    if (maskStr && (!parseHexStrict(maskStr, m) || m > 0xFFFF)) return false;
    if (out.count >= MAX_PRESETS) return false;
    Preset pr{(uint8_t)e, (uint16_t)v, (uint16_t)m};
    if (colStr) {   // свои цвета бывают только у Aurora (3) и Garland (1) с mask == 1
      if (presetAuroraCustom(pr)) { if (!parseAuroraColors(colStr, pr.colors)) return false; }
      else if (presetGarlandCustom(pr)) { if (!parseRgb6(colStr, pr.colors[0])) return false; }
      else return false;
    } else if (presetAuroraCustom(pr) || presetGarlandCustom(pr)) return false;
    out.items[out.count++] = pr;
    if (!comma) break;
    s = comma + 1;
  }
  return true;
}

static char* nextToken(char*& p) {
  while (*p && isspace((unsigned char)*p)) p++;
  if (!*p) return nullptr;
  char* tok = p;
  while (*p && !isspace((unsigned char)*p)) p++;
  if (*p) *p++ = '\0';
  return tok;
}

// args: " GET" | " RESET" | " SET <MAIN|NY|HW|FAV> <e:v[:hexmask],...>"  (FAV без списка — очистить)
//     | " NEOPAIRS [RRGGBB-RRGGBB,...]"  (без списка — удалить свои пары)
static void handlePresetsCommand(char* args) {
  char* p = args;
  char* sub = nextToken(p);
  if (sub && strcmp(sub, "GET") == 0 && !nextToken(p)) {
    printPresetLists();
    return;
  }
  if (sub && strcmp(sub, "RESET") == 0 && !nextToken(p)) {
    presets.resetDefaults();
    fsm.listsChanged();
    printPresetLists();
    return;
  }
  if (sub && strcmp(sub, "NEOPAIRS") == 0) {
    char* data = nextToken(p);
    NeoPair tmp[MAX_CUSTOM_NEO_PAIRS];
    uint8_t n = 0;
    if (nextToken(p) || !parseNeoPairs(data, tmp, n)) { Serial.println("CFG ERR PRESETS"); return; }
    if (!presets.setNeoPairs(tmp, n)) { Serial.println("CFG ERR PRESETS"); return; }
    applySavedNeoPairs();
    printNeoPairs();
    Serial.println("CFG PRESETS OK");
    return;
  }
  if (sub && strcmp(sub, "SET") == 0) {
    char* name = nextToken(p);
    char* data = nextToken(p);
    PresetListId id;
    if (!name || nextToken(p)) { Serial.println("CFG ERR PRESETS"); return; }
    if (strcmp(name, "MAIN") == 0) id = PL_MAIN;
    else if (strcmp(name, "NY") == 0) id = PL_NY;
    else if (strcmp(name, "HW") == 0) id = PL_HW;
    else if (strcmp(name, "FAV") == 0) id = PL_FAV;
    else { Serial.println("CFG ERR PRESETS"); return; }
    PresetList tmp;
    tmp.count = 0;
    if (data) {
      if (!parsePresetList(data, tmp)) { Serial.println("CFG ERR PRESETS"); return; }
    }
    if (!tmp.count && id != PL_FAV) { Serial.println("CFG ERR PRESETS"); return; }   // пустым может быть только избранное
    presets.list(id) = tmp;
    presets.save(id);
    fsm.listsChanged();
    Serial.println("CFG PRESETS OK");
    return;
  }
  Serial.println("CFG ERR PRESETS");
}

// args: " OFF" | " <effect> <value> [hexmask [RRGGBB-RRGGBB-RRGGBB | RRGGBB]]" | " NEOPAIRS [RRGGBB-RRGGBB,...]"
static void handlePreviewCommand(char* args) {
  char* p = args;
  char* a = nextToken(p);
  if (a && strcmp(a, "OFF") == 0 && !nextToken(p)) {
    endPreview();
    applySavedNeoPairs();   // несохранённые свои пары предпросмотра забываем
    Serial.println("CFG PREVIEW OFF");
    return;
  }
  if (a && strcmp(a, "NEOPAIRS") == 0) {
    char* data = nextToken(p);
    NeoPair tmp[MAX_CUSTOM_NEO_PAIRS];
    uint8_t n = 0;
    if (nextToken(p) || !parseNeoPairs(data, tmp, n)) { Serial.println("CFG ERR PREVIEW"); return; }
    Neo::setCustomPairs(tmp, n);   // только в RAM, без записи в NVS
    Serial.println("CFG PREVIEW OK");
    return;
  }
  char* b = nextToken(p);
  char* c = nextToken(p);
  char* d = nextToken(p);
  uint32_t e = 0, v = 0, m = 0, cols[3] = {0, 0, 0};
  if (!a || !b || nextToken(p) || !parseUintStrict(a, e) || !parseUintStrict(b, v) || e >= EFF_COUNT || v > 1023
      || (c && (!parseHexStrict(c, m) || m > 0xFFFF))) {
    Serial.println("CFG ERR PREVIEW");
    return;
  }
  if (d) {
    Preset pr{(uint8_t)e, (uint16_t)v, (uint16_t)m};
    bool ok = presetAuroraCustom(pr) ? parseAuroraColors(d, cols) : presetGarlandCustom(pr) ? parseRgb6(d, cols[0]) : false;
    if (!ok) { Serial.println("CFG ERR PREVIEW"); return; }
  } else if ((e == EFF_AURORA || e == EFF_GARLAND) && m == 1) {
    Serial.println("CFG ERR PREVIEW");
    return;
  }
  beginPreview((uint8_t)e, (uint16_t)v, (uint16_t)m, d ? cols : nullptr);
  Serial.println("CFG PREVIEW OK");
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
    Serial.printf("CFG LEDS=%u AUTO_OTA=%u DITHER=%u VER=%s MAT=%s QR=%s\n",
                  (unsigned)numLeds, ota.isAutoEnabled() ? 1u : 0u, ditherEnabled ? 1u : 0u, FW_VERSION,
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

  if (strncmp(line, "CFG PRESETS", 11) == 0 && (line[11] == '\0' || line[11] == ' ')) {
    handlePresetsCommand(line + 11);
    return;
  }

  if (strncmp(line, "CFG PREVIEW", 11) == 0 && (line[11] == '\0' || line[11] == ' ')) {
    handlePreviewCommand(line + 11);
    return;
  }

  if (strncmp(line, "CFG SET ", 8) != 0) return;

  bool hasLeds = false;
  bool hasAuto = false;
  bool hasDither = false;
  uint16_t newLeds = numLeds;
  bool newAuto = ota.isAutoEnabled();
  bool newDither = ditherEnabled;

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
    } else if (strncmp(tok, "DITHER=", 7) == 0) {
      uint32_t v = 0;
      if (!parseUintStrict(tok + 7, v) || v > 1) {
        Serial.println("CFG ERR");
        return;
      }
      hasDither = true;
      newDither = (v != 0);
    } else {
      Serial.println("CFG ERR");
      return;
    }
  }

  if (!hasLeds && !hasAuto && !hasDither) {
    Serial.println("CFG ERR");
    return;
  }

  if (hasAuto) {
    ota.setAutoEnabled(newAuto);
  }

  if (hasDither) {
    ditherEnabled = newDither;
    statePrefs.putBool("dither", ditherEnabled);
    ledDriver.setDitherEnabled(ditherEnabled);   // сразу, без перезагрузки
  }

  bool needReboot = false;
  if (hasLeds && newLeds != numLeds) {
    statePrefs.putUShort("nleds", newLeds);
    needReboot = true;
  }

  Serial.printf("CFG OK LEDS=%u AUTO_OTA=%u DITHER=%u REBOOT=%u MAT=%s QR=%s\n",
                (unsigned)(hasLeds ? newLeds : numLeds),
                ota.isAutoEnabled() ? 1u : 0u,
                ditherEnabled ? 1u : 0u,
                needReboot ? 1u : 0u,
                matter.manualPairingCode(), matter.qrCodePayload());

  if (needReboot) {
    delay(150);
    FastLED.clear(true);
    ESP.restart();
  }
}

// CFG PRESETS SET — до 24 пресетов на список.
// Самый длинный пресет: 5:1023:1:RRGGBB-RRGGBB-RRGGBB (29 символов).
// "CFG PRESETS SET MAIN " (21) + 24 * 29 + 23 запятые = 740 символов + '\0'.
constexpr size_t SERIAL_CONFIG_BUF_SIZE = 1024;

static void pollSerialConfig() {
  static char buf[SERIAL_CONFIG_BUF_SIZE];
  static size_t len = 0;
  static bool overflow = false;

  while (Serial.available() > 0) {
    int ch = Serial.read();
    if (ch < 0) break;
    if (ch == '\r' || ch == '\n') {
      if (overflow) {
        Serial.println("CFG ERR line_too_long");
      } else if (len > 0) {
        buf[len] = '\0';
        handleSerialConfigLine(buf);
      }
      len = 0;
      overflow = false;
    } else if (len < sizeof(buf) - 1) {
      buf[len++] = (char)ch;
    } else {
      overflow = true;   // отбрасываем остаток строки до '\r' или '\n'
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

// слот цвета ряда 0 (макс. насыщенность) для текущего пресета
static uint8_t colorSlot() {
  return fsm.colorSlot();
}

void setup() {
  // USB CDC по умолчанию хранит только 256 принятых байт и теряет остальные
  Serial.setRxBufferSize(SERIAL_CONFIG_BUF_SIZE);
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);   // не блокировать loop() при USB без Serial Monitor
  ota.begin();
  input.begin();
  presets.load();
  applySavedNeoPairs();

  statePrefs.begin("garland", false);
  uint16_t storedLeds = statePrefs.getUShort("nleds", DEFAULT_LEDS);
  if (storedLeds < MIN_LEDS || storedLeds > MAX_LEDS) storedLeds = DEFAULT_LEDS;
  numLeds = storedLeds;
  computeLedLimits(numLeds);
  fsm.setNumLeds(numLeds);
  ui.setNumLeds(numLeds);

  ditherEnabled = statePrefs.getBool("dither", true);
  ledDriver.setDitherEnabled(ditherEnabled);

  FastLED.addLeds(&ledDriver, leds, numLeds);
  FastLED.setDither(0);

  gBrightness = ceilingBrightness;
  FastLED.setBrightness(gBrightness);

  // последнее состояние: выключенная остаётся выключенной, без анимаций
  bool ok = statePrefs.getBytes("s", &saved, sizeof(saved)) == sizeof(saved)
         && (saved.ver == SAVED_VER || saved.ver == 1)
         && saved.idx < (saved.ver == 1 ? EFF_COUNT : MAX_PRESETS)
         && saved.level >= MT_LEVEL_MIN && saved.level <= MT_LEVEL_MAX;
  if (!ok) saved = {SAVED_VER, 1, MT_LEVEL_MAX, MT_MODE_NONE, 0};
  targetLevel = saved.level;
  if (!saved.on) applyPower(false, false);
  if (saved.mode != MT_MODE_NONE) {
    fsm.restore(saved.mode, saved.idx, saved.ver == 1);
  }

  matter.begin(saved.on, saved.level);   // не блокирует: стек в своей задаче
  uint8_t m = saved.mode == MT_MODE_MANUAL ? colorSlot() : saved.mode;
  if (m != MT_MODE_NONE) matter.reportLocalMode(m);   // Алиса видит восстановленный режим
}

// пишем в NVS только изменившееся состояние, после SAVE_DELAY_MS покоя
void saveState() {
  static Saved last;
  static uint32_t changedAt = 0;
  Saved s = {SAVED_VER, fsm.isOn(), targetLevel, fsm.mode(), (uint8_t)fsm.index()};
  if (fsm.isPreviewing()) return;   // предпросмотр не меняет сохранённое состояние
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
    if (ms.onPending) {
      endPreview();
      applyPower(ms.on);
    }
    if (ms.lightPending) targetLevel = ms.level;
    if (ms.modePending) {
      endPreview();
      fsm.selectMode(ms.mode);
    }
  }

  // level сглаживаем по времени; яркость: от абсолютного пола BRIGHT_FLOOR_ABS до потолка, гамма 2.4
  static float level = targetLevel;
  static uint32_t lastMs = 0;
  uint32_t now = millis();
  float dt = min<uint32_t>(now - lastMs, 100);
  lastMs = now;
  if (!fsm.isOn() || fabsf(targetLevel - level) < 0.5f) level = targetLevel;
  else level += (targetLevel - level) * dt / (BRIGHT_TAU_MS + dt);
  float x = max(0.0f, level - 1) / (MT_LEVEL_MAX - 1);
  // перцептивная кривая: от абсолютного пола (не выше потолка) до потолка, гамма 2.4
  float floorB = min((float)ceilingBrightness, BRIGHT_FLOOR_ABS);
  float bright = floorB + ((float)ceilingBrightness - floorB) * powf(x, BRIGHT_GAMMA);
  gBrightness = (uint8_t)(bright + 0.5f);
  // 16-битный масштаб прямо из float, без промежуточного округления до 8 бит
  const uint16_t scale16 = (uint16_t)lroundf(bright * 65535.0f / 255.0f);
  // gBrightness — опорная 8-битная яркость для фейдов; не даём ей стать 0, пока лента должна светить
  if (gBrightness == 0 && scale16 > 0) gBrightness = 1;
  ledDriver.setScale16(scale16, gBrightness);

  // одиночное нажатие: тоггл вкл/выкл в любом режиме (с отчётом в Matter)
  // любая кнопка во время предпросмотра завершает его и возвращает прежний режим
  if (fsm.isPreviewing() && (nowState.buttonClick || nowState.buttonDoubleClick || nowState.buttonTripleClick
                             || nowState.buttonFourClick || nowState.buttonLongPress || nowState.buttonFiveClick || nowState.buttonSixClick)) {
    bool service = nowState.buttonFiveClick || nowState.buttonSixClick;
    endPreview();
    if (!service) nowState = {};
  }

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
  if (lm == MT_MODE_MANUAL) lm = colorSlot();
  if (lm != MT_MODE_NONE) matter.reportLocalMode(lm);

  // дробная яркость теперь в 16-битном дизеринге драйвера, глобальный 1-битный phase не нужен
  FastLED.setBrightness(gBrightness);
  ui.update();

  FastLED.show();
  delay(showDelayMs);
}
