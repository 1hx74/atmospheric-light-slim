#include "MatterInput.h"
#include "OtaManager.h"

#include <esp_arduino_version.h>
#include <Matter.h>
#include <app/server/Server.h>
#include <app/InteractionModelEngine.h>
#include <platform/ConnectivityManager.h>
#include <platform/PlatformManager.h>
#include <WiFi.h>
#include <Preferences.h>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <esp_mac.h>
#include <esp_random.h>
#include <platform/CHIPDeviceConfig.h>
#include <platform/ESP32/ESP32Config.h>
#include <crypto/CHIPCryptoPAL.h>
#include <lib/support/Base64.h>
#include <setup_payload/SetupPayload.h>
#include <setup_payload/ManualSetupPayloadGenerator.h>
#include <setup_payload/QRCodeSetupPayloadGenerator.h>
#include <math.h>
#include <string.h>

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(4, 0, 0)
#define HAS_MATTER_IDENTITY_API 1
#else
#define HAS_MATTER_IDENTITY_API 0
#endif

// #define MT_DEBUG   // раскомментируй для подробных логов атрибутов и событий Matter в Serial 115200
#ifdef MT_DEBUG
#define MT_LOG(...) Serial.printf(__VA_ARGS__)
#else
#define MT_LOG(...)
#endif

#define MT_HS_WAIT_MS         30       // ждать второй атрибут пары H/S (или X/Y), если пришёл только один
#define MT_PAIR_HINT_MS       30000UL  // период повтора кода сопряжения в Serial, пока идёт поиск
#define MT_FABRIC_RM_DELAY_MS 500UL    // пауза после RemoveFabric, чтобы хаб получил ACK до перезагрузки
#define MT_HUB_POLL_MS        250UL    // период проверки активной CASE-сессии / подписки хаба
#define MT_HUB_BLINK_MS       500UL    // период полуволны мигания синего диода в ожидании хаба

static portMUX_TYPE mtMux = portMUX_INITIALIZER_UNLOCKED;
static MatterState shared = {true, MT_LEVEL_MAX, 255, 255, 255, false, false, MT_MODE_NONE, false};

static volatile bool localOp = false;
static bool levelFixPending = false;
static bool started = false;
static bool standalone = false;
static bool wasCommissioned = false;
static uint32_t pairStartMs = 0;
static uint32_t lastHintMs = 0;
static bool hubConnected = false;
static volatile uint32_t lastHubPollMs = 0;
static uint32_t ledBlinkStartMs = 0;
static bool statusLedOn = false;

static volatile bool fabricRemovedPending = false;
static uint32_t fabricRemovedAt = 0;

static uint32_t modeAt = 0;
static uint32_t modeWait = 0;
static uint8_t pendingHue = 0;
static uint8_t pendingSat = 0;
static bool pendingHasHS = false;

constexpr uint8_t MT_COLOR_SLOTS      = 18;
constexpr uint8_t MT_COLOR_TOL        = 2;   // допуск по H и S (0..254) при обучении слота
constexpr uint8_t MT_COLOR_LEARN_HITS = 3;   // 3 совпадения -> запомнить цвет для слота
constexpr uint8_t MT_CMAP_VER         = 2;
constexpr uint8_t MT_CT_TOL           = 3;   // допуск по mireds при обучении CT-режима

static const uint8_t kHueZoneVal[6] = {0, 42, 85, 127, 170, 212}; // R, Y, G, C, B, M (0..254)
static const uint8_t kRowSat[3]     = {254, 128, 50};             // ряды насыщенности: макс, сред, мин
static const uint16_t kCtMid[4]     = {390, 271, 208, 168};       // середины зон CT: ~2564K, 3690K, 4808K, 5952K

struct ColorMapBlob {
    uint8_t ver;
    uint32_t mask;                  // бит s = 1, если слот s (0..17) обучен
    uint8_t hue[MT_COLOR_SLOTS];
    uint8_t sat[MT_COLOR_SLOTS];
    uint8_t ctMask;                 // бит m = 1, если CT-режим m (0..3) обучен
    uint16_t ctMireds[4];
};

struct ColorCandidate {
    uint8_t hue;
    uint8_t sat;
    uint8_t count;
};

static ColorMapBlob colorMap = {MT_CMAP_VER, 0, {}, {}, 0, {}};
static ColorCandidate colorCand[MT_COLOR_SLOTS] = {};
struct CtCandidate { uint16_t mireds; uint8_t count; };
static CtCandidate ctCand[4] = {};
static uint16_t pendingCt = 0;   // mireds последней CT-команды (0 — нет)

static uint16_t ctMireds(uint8_t m) {
    return (colorMap.ctMask & (1 << m)) ? colorMap.ctMireds[m] : kCtMid[m];
}

static uint8_t hueDist(uint8_t a, uint8_t b) {
    uint8_t d = a > b ? a - b : b - a;
    uint8_t wrap = d <= 254 ? (uint8_t)(254 - d) : 0;
    return d < wrap ? d : wrap;
}

static uint8_t absDiff(uint8_t a, uint8_t b) {
    return a > b ? a - b : b - a;
}

static void getSlotColor(uint8_t slot, uint8_t& hue, uint8_t& sat) {
    if (slot < MT_COLOR_SLOTS && (colorMap.mask & (1UL << slot))) {
        hue = colorMap.hue[slot];
        sat = colorMap.sat[slot];
        return;
    }
    uint8_t row = slot / 6;
    uint8_t hueIdx = slot % 6;
    hue = kHueZoneVal[hueIdx];
    sat = kRowSat[row < 3 ? row : 0];
}

static void loadColorMap() {
    colorMap = {MT_CMAP_VER, 0, {}, {}, 0, {}};
    memset(colorCand, 0, sizeof(colorCand));
    memset(ctCand, 0, sizeof(ctCand));
    Preferences prefs;
    if (!prefs.begin("garland", true)) return;
    ColorMapBlob b;
    bool ok = prefs.getBytes("cmap", &b, sizeof(b)) == sizeof(b)
           && b.ver == MT_CMAP_VER
           && (b.mask & ~((1UL << MT_COLOR_SLOTS) - 1)) == 0
           && (b.ctMask & ~0x0F) == 0;
    prefs.end();
    if (!ok) return;
    for (uint8_t s = 0; s < MT_COLOR_SLOTS; s++) {
        if ((b.mask & (1UL << s)) && (b.hue[s] > 254 || b.sat[s] > 254)) {
            b.mask &= ~(1UL << s);
        }
    }
    colorMap = b;
}

static void saveColorMap() {
    Preferences prefs;
    if (!prefs.begin("garland", false)) return;
    prefs.putBytes("cmap", &colorMap, sizeof(colorMap));
    prefs.end();
}

static void observeSlotColor(uint8_t slot, uint8_t h, uint8_t s) {
    if (slot >= MT_COLOR_SLOTS) return;
    if (h > 254) h = 254;
    if (s > 254) s = 254;

    uint8_t curH, curS;
    getSlotColor(slot, curH, curS);
    if (hueDist(h, curH) <= MT_COLOR_TOL && absDiff(s, curS) <= MT_COLOR_TOL) {
        colorCand[slot].count = 0;
        return;
    }

    ColorCandidate& c = colorCand[slot];
    if (c.count > 0 && hueDist(h, c.hue) <= MT_COLOR_TOL && absDiff(s, c.sat) <= MT_COLOR_TOL) {
        c.count++;
    } else {
        c.hue = h;
        c.sat = s;
        c.count = 1;
    }

    if (c.count >= MT_COLOR_LEARN_HITS) {
        colorMap.hue[slot] = h;
        colorMap.sat[slot] = s;
        colorMap.mask |= (1UL << slot);
        c.count = 0;
        saveColorMap();
        MT_LOG("[MATTER] Learned slot %u -> H=%u S=%u\r\n", slot, h, s);
    }
}

static uint8_t curColorMode = 2;    // 0 = HS, 1 = XY, 2 = ColorTemperature
static uint8_t curHue = 0;
static uint8_t curSat = 0;
static uint8_t hsFresh = 0;         // бит 0 — новый Hue, бит 1 — новый Saturation

static uint16_t seenX = 0xFFFF;
static uint16_t seenY = 0xFFFF;
static uint8_t xyFresh = 0;         // бит 0 — новый X, бит 1 — новый Y

static char gSerial[32];
static char gUnique[32];

static inline void setStatusLed(bool on) {
    statusLedOn = on;
    digitalWrite(MT_STATUS_LED_PIN, on ? LOW : HIGH);   // active LOW на ESP32-C3 SuperMini
}

// Истинная связь с хабом: Wi-Fi/Thread поднят И есть активная CASE-сессия или Matter-подписка хаба.
// Используем PlatformMgr().TryLockChipStack() напрямую: в esp_matter 3.3.10 chip_stack_lock(0) имеет цикл
// while (ticks_to_wait > 0), поэтому при 0 тиках вообще не пытается взять мьютекс и всегда возвращает FAILED.
static bool checkHubConnected() {
    if (!Matter.isDeviceConnected()) return false;

    auto &pm = chip::DeviceLayer::PlatformMgr();
    bool locked = false;
    if (!pm.IsChipStackLockedByCurrentThread()) {
        if (!pm.TryLockChipStack()) return hubConnected;
        locked = true;
    }

    bool hasCase = false;
    chip::Server::GetInstance().GetSecureSessionManager().GetSecureSessions().ForEachSession(
        [&hasCase](chip::Transport::SecureSession *session) {
            if (session && session->IsCASESession() && session->IsActiveSession()) {
                hasCase = true;
                return chip::Loop::Break;
            }
            return chip::Loop::Continue;
        });

    uint32_t subs = 0;
    auto *ime = chip::app::InteractionModelEngine::GetInstance();
    if (ime) {
        subs = ime->GetNumActiveReadHandlers(chip::app::ReadHandler::InteractionType::Subscribe);
    }

    if (locked) {
        pm.UnlockChipStack();
    }

    bool connected = hasCase || subs > 0;
    if (connected != hubConnected) {
        MT_LOG("[MATTER] hub check: case=%u subs=%lu -> %u\r\n", (unsigned)hasCase, (unsigned long)subs, (unsigned)connected);
    }
    return connected;
}

static void updateStatusLed(uint32_t now) {
    bool wantOn = false;
    if (started && !standalone) {
        if (!wasCommissioned) {
            wantOn = true;   // поиск нового хаба (окно 3 мин): постоянное свечение
        } else if (!hubConnected) {
            wantOn = (((now - ledBlinkStartMs) / MT_HUB_BLINK_MS) & 1U) == 0;   // ждём связь с хабом: мигаем
        }
    }
    if (wantOn != statusLedOn) {
        setStatusLed(wantOn);
    }
}

// 4 равные зоны по кельвинам 2000..6500: избранное, демо, новый год, хеллоуин
static int ctMode(uint16_t mireds) {
    long kelvin = 1000000L / max<uint16_t>(mireds, 1);
    return constrain((int)((kelvin - 2000L) / 1125L), 0, 3);
}

// Hue (0..254) + Saturation (0..254) -> слот цвета 4..21 (ряд 0 макс, 1 сред, 2 мин) * 6 + оттенок
// Почти белое (s < 6%) не считается выбором цвета (-1)
static int hsMode(uint8_t hue, uint8_t sat) {
    int s = ((int)sat * 255 + 127) / 254;
    if (s < 15) return -1;
    int hDeg = ((int)hue * 360 + 127) / 254;
    int hueZone = ((hDeg + 30) % 360) / 60;   // 6 зон по 60°: красный, жёлтый, зелёный, голубой, синий, фиолет
    int row = s < 87 ? 2 : s < 171 ? 1 : 0;
    return MT_MODE_COLOR0 + row * 6 + hueZone;
}

// то же для CT-режимов 0..3: 3 одинаковые (±MT_CT_TOL) температуры -> запомнить
static void observeCt(uint8_t m, uint16_t mir) {
    CtCandidate& c = ctCand[m];
    if (abs((int)mir - (int)ctMireds(m)) <= MT_CT_TOL) { c.count = 0; return; }
    if (c.count && abs((int)mir - (int)c.mireds) <= MT_CT_TOL) c.count++;
    else c = {mir, 1};
    if (c.count < MT_COLOR_LEARN_HITS) return;
    colorMap.ctMireds[m] = mir;
    colorMap.ctMask |= 1 << m;
    c.count = 0;
    saveColorMap();
    MT_LOG("[MATTER] Learned CT mode %u -> %u mired\r\n", m, mir);
}

// XY -> слот цвета 4..21 + эквивалентные H/S (0..254) (на случай, если контроллер пришлёт XY вместо H/S)
static int xyMode(uint16_t xi, uint16_t yi, uint8_t* v, uint8_t& outH, uint8_t& outS) {
    float x = xi / 65535.0f, y = yi / 65535.0f;
    if (y <= 0.0f) return -1;
    float X = x / y, Z = (1.0f - x - y) / y;
    float c[3] = {
        3.2406f * X - 1.5372f - 0.4986f * Z,
       -0.9689f * X + 1.8758f + 0.0415f * Z,
        0.0557f * X - 0.2040f + 1.0570f * Z
    };
    float m = max(c[0], max(c[1], c[2]));
    if (m <= 0.0f) return -1;
    for (int i = 0; i < 3; i++) {
        float l = max(c[i], 0.0f) / m;
        v[i] = (uint8_t)((l <= 0.0031308f ? 12.92f * l : 1.055f * powf(l, 1.0f / 2.4f) - 0.055f) * 255.0f + 0.5f);
    }
    uint8_t mn = min(v[0], min(v[1], v[2])), mx = max(v[0], max(v[1], v[2]));
    if (mx == 0 || 255 * (mx - mn) / mx < 15) return -1;
    int h = v[0] == mx ? 60 * (v[1] - v[2]) / (mx - mn)
          : v[1] == mx ? 120 + 60 * (v[2] - v[0]) / (mx - mn)
                       : 240 + 60 * (v[0] - v[1]) / (mx - mn);
    if (h < 0) h += 360;
    int hueZone = ((h + 30) % 360) / 60;
    int s = 255 - mn;
    outH = (uint8_t)((h * 254 + 180) / 360);
    outS = (uint8_t)((254 * (mx - mn) + mx / 2) / mx);
    return MT_MODE_COLOR0 + (s < 87 ? 2 : s < 171 ? 1 : 0) * 6 + hueZone;
}

// Вызывать под mtMux
// В Matter ColorControl-атрибуты приходят только при реальной смене цвета/температуры
// (OnOff и LevelControl их не дёргают), а повторный выбор того же режима отфильтрует FSM::selectMode.
static void pushMode(int mode, uint32_t wait, bool hasHS = false, uint8_t h = 0, uint8_t s = 0) {
    if (mode < 0) return;
    shared.mode = (uint8_t)mode;
    shared.modePending = true;
    modeAt = millis();
    modeWait = wait;
    pendingHasHS = hasHS;
    pendingHue = h;
    pendingSat = s;
    pendingCt = 0;
}

class GarlandMatterLight : public MatterEnhancedColorLight {
public:
    bool attributeChangeCB(uint16_t endpoint_id, uint32_t cluster_id, uint32_t attribute_id, esp_matter_attr_val_t *val) override {
        if (!localOp && endpoint_id == getEndPointId() && val != nullptr) {
            lastHubPollMs = 0;   // пришла команда от хаба — сразу обновить статус связи
            switch (cluster_id) {
                case 0x0006: // OnOff
                    if (attribute_id == 0x0000) {
                        bool on = val->val.b;
                        MT_LOG("[MATTER] OnOff=%u\r\n", on);
                        portENTER_CRITICAL(&mtMux);
                        if (on != shared.on) {
                            shared.on = on;
                            shared.onPending = true;
                        }
                        portEXIT_CRITICAL(&mtMux);
                    }
                    break;

                case 0x0008: // LevelControl
                    if (attribute_id == 0x0000) {
                        uint8_t lvl = val->val.u8;
                        MT_LOG("[MATTER] Level=%u\r\n", lvl);
                        portENTER_CRITICAL(&mtMux);
                        if (lvl >= MT_LEVEL_MIN && lvl <= MT_LEVEL_MAX) {
                            if (lvl != shared.level) {
                                shared.level = lvl;
                                shared.lightPending = true;
                            }
                        } else {
                            levelFixPending = true;   // вернуть хабу фактический level (0/1 — след Off, 255 невалиден)
                        }
                        portEXIT_CRITICAL(&mtMux);
                    }
                    break;

                case 0x0300: // ColorControl
                    if (attribute_id == 0x0008 || attribute_id == 0x4001) { // ColorMode / EnhancedColorMode
                        uint8_t cm = val->val.u8 == 3 ? 0 : val->val.u8;
                        curColorMode = cm;
                        MT_LOG("[MATTER] ColorMode=%u\r\n", cm);
                    } else if (attribute_id == 0x0007) { // ColorTemperatureMireds
                        curColorMode = 2;
                        uint16_t mireds = val->val.u16;
                        int mode = ctMode(mireds);
                        MT_LOG("[MATTER] CT=%u mired -> mode=%d on=%u lvl=%u\r\n", mireds, mode, shared.on, shared.level);
                        portENTER_CRITICAL(&mtMux);
                        pushMode(mode, 0);
                        pendingCt = mireds;
                        portEXIT_CRITICAL(&mtMux);
                    } else if (attribute_id == 0x0000 || attribute_id == 0x0001) { // CurrentHue / CurrentSaturation
                        if (attribute_id == 0x0000) {
                            curHue = val->val.u8;
                            hsFresh |= 1;
                        } else {
                            curSat = val->val.u8;
                            hsFresh |= 2;
                        }
                        if (curColorMode != 2) {
                            int mode = hsMode(curHue, curSat);
                            uint32_t wait = (hsFresh == 3) ? 0 : MT_HS_WAIT_MS;
                            if (hsFresh == 3) hsFresh = 0;
                            espHsvColor_t hsv = {curHue, curSat, shared.level};
                            espRgbColor_t rgb = espHsvColorToRgbColor(hsv);
                            MT_LOG("[MATTER] HS=%u,%u -> mode=%d wait=%lu on=%u lvl=%u\r\n", curHue, curSat, mode, (unsigned long)wait, shared.on, shared.level);
                            portENTER_CRITICAL(&mtMux);
                            shared.r = rgb.r; shared.g = rgb.g; shared.b = rgb.b;
                            pushMode(mode, wait, true, curHue, curSat);
                            portEXIT_CRITICAL(&mtMux);
                        }
                    } else if (attribute_id == 0x0003 || attribute_id == 0x0004) { // CurrentX / CurrentY
                        if (attribute_id == 0x0003) {
                            seenX = val->val.u16;
                            xyFresh |= 1;
                        } else {
                            seenY = val->val.u16;
                            xyFresh |= 2;
                        }
                        if (curColorMode != 2) {
                            uint8_t v[3] = {255, 255, 255};
                            uint8_t xyH = 0, xyS = 0;
                            int mode = (seenX != 0xFFFF && seenY != 0xFFFF) ? xyMode(seenX, seenY, v, xyH, xyS) : -1;
                            uint32_t wait = (xyFresh == 3) ? 0 : MT_HS_WAIT_MS;
                            if (xyFresh == 3) xyFresh = 0;
                            MT_LOG("[MATTER] XY=%u,%u -> mode=%d wait=%lu on=%u lvl=%u\r\n", seenX, seenY, mode, (unsigned long)wait, shared.on, shared.level);
                            portENTER_CRITICAL(&mtMux);
                            shared.r = v[0]; shared.g = v[1]; shared.b = v[2];
                            pushMode(mode, wait, true, xyH, xyS);
                            portEXIT_CRITICAL(&mtMux);
                        }
                    }
                    break;
            }
        }
        return MatterEnhancedColorLight::attributeChangeCB(endpoint_id, cluster_id, attribute_id, val);
    }
};

static GarlandMatterLight mtLight;

static bool wifiLowLatency = true;
static int8_t wifiPsApplied = -1;

// WIFI_PS_NONE только после подключения к хабу: пока идёт BLE-сопряжение или CASE-рукопожатие,
// Wi-Fi + BLE coexistence на ESP32-C3 требует WIFI_PS_MIN_MODEM (иначе паника в задаче wifi)
static void applyWifiPowerSave(bool force = false) {
    if (standalone) return;
    bool noPs = hubConnected && wifiLowLatency;
    int8_t want = noPs ? 0 : 1;
    if (!force && wifiPsApplied == want) return;
    if (esp_wifi_set_ps(noPs ? WIFI_PS_NONE : WIFI_PS_MIN_MODEM) == ESP_OK) {
        wifiPsApplied = want;
    }
}

#ifdef MT_DEBUG
static void logHeap(const char* tag) {
    Serial.printf("[MEM] %s: free=%u min=%u maxblk=%u stack=%u\n",
                  tag, (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                  (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

// Метка сборки: по ней в Serial сразу видно, какое ядро/IDF и драйвер ленты прошиты
static void logFw() {
    Serial.printf("[FW] core=%s idf=%s led=spi-gdma built=%s %s\n",
                  ESP_ARDUINO_VERSION_STR, esp_get_idf_version(), __DATE__, __TIME__);
}
#else
#define logHeap(tag) ((void)0)
#define logFw() ((void)0)
#endif

static void tuneWifi() {
    if (standalone) return;
    applyWifiPowerSave(true);
#ifdef MT_WIFI_MAX_TX_QDBM
    esp_wifi_set_max_tx_power(MT_WIFI_MAX_TX_QDBM);
#endif
}

static void fillIdsFromMac() {
    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) {
        WiFi.macAddress(mac);
    }
    snprintf(gSerial, sizeof(gSerial), "AL%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    snprintf(gUnique, sizeof(gUnique), "%02X%02X%02X%02X%02X%02X-ATMLIGHT", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

// Яндекс Станция читает SerialNumber после сопряжения; добавляем, если стек ещё не создал
static void ensureBasicInfoAttributes() {
    esp_matter::cluster_t *basic = esp_matter::cluster::get((uint16_t)0, 0x0028);
    if (basic == nullptr) return;
    if (esp_matter::attribute::get(basic, 0x000F) == nullptr) {
        esp_matter::cluster::basic_information::attribute::create_serial_number(basic, gSerial, (uint16_t)strlen(gSerial));
    }
    if (esp_matter::attribute::get(basic, 0x0012) == nullptr) {
        esp_matter::cluster::basic_information::attribute::create_unique_id(basic, gUnique, (uint16_t)strlen(gUnique));
    }
}

static void setColorModeAttr(uint8_t mode) {
    uint16_t ep = mtLight.getEndPointId();
    if (ep == 0) return;
    esp_matter_attr_val_t v = esp_matter_enum8(mode);
    esp_matter::attribute::update(ep, 0x0300, 0x0008, &v); // ColorMode
    esp_matter::attribute::update(ep, 0x0300, 0x4001, &v); // EnhancedColorMode
}

static uint32_t gSetupPin = 0;
static uint16_t gSetupDisc = 0;
static char gManualCode[16] = "";
static char gQrPayload[40] = "";

static bool isValidMatterPasscode(uint32_t pin) {
    if (pin < 1u || pin > 99999998u) return false;
    if (pin == 12345678u || pin == 87654321u) return false;
    if (pin % 11111111u == 0u) return false;
    return chip::PayloadContents::IsValidSetupPIN(pin);
}

static bool formatPairingPayloads(uint32_t pin, uint16_t disc) {
    chip::SetupPayload payload;
    payload.version = 0;
    payload.vendorID = CHIP_DEVICE_CONFIG_DEVICE_VENDOR_ID;
    payload.productID = CHIP_DEVICE_CONFIG_DEVICE_PRODUCT_ID;
    payload.commissioningFlow = chip::CommissioningFlow::kStandard;
    payload.rendezvousInformation.SetValue(
        chip::RendezvousInformationFlags(chip::RendezvousInformationFlag::kBLE)
    );
    payload.discriminator.SetLongValue(disc);
    payload.setUpPINCode = pin;

    char rawManual[chip::kManualSetupShortCodeCharLength + 2] = {0};
    chip::MutableCharSpan manualSpan(rawManual);
    chip::ManualSetupPayloadGenerator manualGen(payload);
    if (manualGen.payloadDecimalStringRepresentation(manualSpan) != CHIP_NO_ERROR || manualSpan.size() != 11) {
        return false;
    }

    std::string qrStr;
    chip::QRCodeSetupPayloadGenerator qrGen(payload);
    if (qrGen.payloadBase38Representation(qrStr) != CHIP_NO_ERROR || qrStr.empty() || qrStr.size() >= sizeof(gQrPayload)) {
        return false;
    }

    snprintf(gManualCode, sizeof(gManualCode), "%.4s-%.3s-%.4s", rawManual, rawManual + 4, rawManual + 7);
    memcpy(gQrPayload, qrStr.c_str(), qrStr.size() + 1);
    return true;
}

static bool generateAndSaveCredentials(uint32_t& outPin, uint16_t& outDisc) {
    using chip::DeviceLayer::Internal::ESP32Config;

    uint32_t pin = 0;
    do {
        pin = (esp_random() % 99999998u) + 1u;
    } while (!isValidMatterPasscode(pin));

    uint16_t disc = (uint16_t)(esp_random() & 0x0FFFu);

    constexpr uint32_t kIterations = chip::Crypto::kSpake2p_Min_PBKDF_Iterations;
    uint8_t salt[chip::Crypto::kSpake2p_Min_PBKDF_Salt_Length];
    esp_fill_random(salt, sizeof(salt));

    chip::Crypto::Spake2pVerifier verifier;
    if (verifier.Generate(kIterations, chip::ByteSpan(salt, sizeof(salt)), pin) != CHIP_NO_ERROR) {
        return false;
    }

    chip::Crypto::Spake2pVerifierSerialized ser;
    chip::MutableByteSpan serSpan(ser, sizeof(ser));
    if (verifier.Serialize(serSpan) != CHIP_NO_ERROR) {
        return false;
    }

    char saltB64[BASE64_ENCODED_LEN(sizeof(salt)) + 1] = {0};
    uint32_t saltB64Len = chip::Base64Encode32(salt, sizeof(salt), saltB64);
    saltB64[saltB64Len] = '\0';

    char verB64[BASE64_ENCODED_LEN(sizeof(ser)) + 1] = {0};
    uint32_t verB64Len = chip::Base64Encode32(ser, serSpan.size(), verB64);
    verB64[verB64Len] = '\0';

    if (ESP32Config::EnsureNamespace(ESP32Config::kConfigNamespace_ChipFactory) != CHIP_NO_ERROR) {
        return false;
    }
    if (ESP32Config::WriteConfigValue(ESP32Config::kConfigKey_SetupDiscriminator, (uint32_t)disc) != CHIP_NO_ERROR ||
        ESP32Config::WriteConfigValue(ESP32Config::kConfigKey_SetupPinCode, pin) != CHIP_NO_ERROR ||
        ESP32Config::WriteConfigValue(ESP32Config::kConfigKey_Spake2pIterationCount, kIterations) != CHIP_NO_ERROR ||
        ESP32Config::WriteConfigValueStr(ESP32Config::kConfigKey_Spake2pSalt, saltB64) != CHIP_NO_ERROR ||
        ESP32Config::WriteConfigValueStr(ESP32Config::kConfigKey_Spake2pVerifier, verB64) != CHIP_NO_ERROR) {
        return false;
    }

    outPin = pin;
    outDisc = disc;
    return true;
}

static void ensureMatterCredentials() {
    using chip::DeviceLayer::Internal::ESP32Config;

    uint32_t pin = 0;
    uint32_t disc32 = 0;
    uint32_t iter = 0;
    bool ok = ESP32Config::ReadConfigValue(ESP32Config::kConfigKey_SetupPinCode, pin) == CHIP_NO_ERROR &&
              ESP32Config::ReadConfigValue(ESP32Config::kConfigKey_SetupDiscriminator, disc32) == CHIP_NO_ERROR &&
              ESP32Config::ReadConfigValue(ESP32Config::kConfigKey_Spake2pIterationCount, iter) == CHIP_NO_ERROR &&
              ESP32Config::ConfigValueExists(ESP32Config::kConfigKey_Spake2pSalt) &&
              ESP32Config::ConfigValueExists(ESP32Config::kConfigKey_Spake2pVerifier) &&
              isValidMatterPasscode(pin) && disc32 <= 0x0FFFu &&
              iter >= chip::Crypto::kSpake2p_Min_PBKDF_Iterations &&
              iter <= chip::Crypto::kSpake2p_Max_PBKDF_Iterations;

    if (ok) {
        gSetupPin = pin;
        gSetupDisc = (uint16_t)disc32;
    } else {
        if (!generateAndSaveCredentials(gSetupPin, gSetupDisc)) {
            Serial.println("[MATTER] Failed to generate custom credentials, using defaults");
            gSetupPin = CHIP_DEVICE_CONFIG_USE_TEST_SETUP_PIN_CODE;
            gSetupDisc = CHIP_DEVICE_CONFIG_USE_TEST_SETUP_DISCRIMINATOR;
        }
    }
    formatPairingPayloads(gSetupPin, gSetupDisc);
}

static void printPairingInfo() {
    Serial.println("\r\n=== Matter: поиск хаба (3 мин) ===");
    Serial.printf("Manual pairing code: %s\r\n", gManualCode);
    Serial.printf("QR payload: %s\r\n", gQrPayload);
    Serial.println("Дом с Алисой -> + -> Устройство умного дома -> Поиск Matter");
    logFw();
}

// Безопасный переход в standalone без перезагрузки: закрываем окно сопряжения,
// гасим BLE-рекламу и Wi-Fi через CHIP ConnectivityManager + esp_wifi_stop()
static void enterStandalone() {
    standalone = true;
    setStatusLed(false);

    // esp32 core 4.0.0: chip_stack_lock()/chip_stack_unlock() стали приватными, публичный API — ScopedChipStackLock
    {
        esp_matter::lock::ScopedChipStackLock stackLock(portMAX_DELAY);
        chip::CommissioningWindowManager &cw = chip::Server::GetInstance().GetCommissioningWindowManager();
        if (cw.IsCommissioningWindowOpen()) {
            cw.CloseCommissioningWindow();
        }
    #if CONFIG_ENABLE_CHIPOBLE
        chip::DeviceLayer::ConnectivityMgr().SetBLEAdvertisingEnabled(false);
    #endif
        chip::DeviceLayer::ConnectivityMgr().SetWiFiStationMode(
            chip::DeviceLayer::ConnectivityManager::kWiFiStationMode_Disabled
        );
    }

    esp_wifi_stop();
    Serial.println("[MATTER] Pairing timeout (3 min) -> standalone mode (BLE/Wi-Fi off). 5x click to pair again.");
}

static void onMatterEvent(matterEvent_t ev, const chip::DeviceLayer::ChipDeviceEvent *) {
    if (ev == MATTER_WIFI_CONNECTIVITY_CHANGE ||
        ev == MATTER_INTERFACE_IP_ADDRESS_CHANGED ||
        ev == MATTER_OPERATIONAL_NETWORK_STARTED ||
        ev == MATTER_OPERATIONAL_NETWORK_ENABLED) {
        tuneWifi();
        lastHubPollMs = 0;
    } else if (ev == MATTER_COMMISSIONING_COMPLETE ||
               ev == (matterEvent_t)chip::DeviceLayer::DeviceEventType::kSecureSessionEstablished) {
        lastHubPollMs = 0;   // перепроверить связь с хабом на ближайшем цикле
    } else if (ev == MATTER_FABRIC_REMOVED) {
        // Хаб (Алиса) удалил устройство: если фабрик не осталось — чистим и Wi-Fi/NVS через decommission()
        if (!Matter.isDeviceCommissioned()) {
            fabricRemovedAt = millis() + MT_FABRIC_RM_DELAY_MS;
            fabricRemovedPending = true;
        }
    }
    MT_LOG("[MATTER] event=%d\r\n", (int)ev);
}

void MatterInput::begin(bool on, uint8_t level) {
    pinMode(MT_STATUS_LED_PIN, OUTPUT);
    setStatusLed(false);

    fillIdsFromMac();
    loadColorMap();
    ensureMatterCredentials();

#if HAS_MATTER_IDENTITY_API
    Matter.setVendorName("Atmospheric");
    Matter.setProductName("Atmospheric Light");
    Matter.setDeviceName("Atmospheric Light");
    Matter.setSerialNumber(gSerial);
    Matter.setHardwareVersionString("1.0");
    // FW_VERSION задаётся при сборке релиза; локальная сборка — "0.0.0-dev"
    const char* swVersion = FW_VERSION;
    if (swVersion[0] == 'v' || swVersion[0] == 'V') ++swVersion;
    Matter.setSoftwareVersionString(swVersion);
    unsigned swMajor = 0, swMinor = 0, swPatch = 0;
    if (sscanf(swVersion, "%u.%u.%u", &swMajor, &swMinor, &swPatch) == 3 &&
        swMajor <= 2147 && swMinor < 1000 && swPatch < 1000) {
        Matter.setSoftwareVersion(swMajor * 1000000u + swMinor * 1000u + swPatch);
    }
    Matter.setBLEMemoryReleaseEnabled(true);
#endif

    // Старт с сохранённым on/level, тёплый белый (~2564K); режим уточнит reportLocalMode()
    shared.on = on;
    shared.level = level;
    espHsvColor_t initHsv = {0, 0, level};
    mtLight.begin(on, initHsv, level, 390);
    ensureBasicInfoAttributes();

    Matter.onEvent(onMatterEvent);
    Matter.begin();
    tuneWifi();
    logFw();
    logHeap("boot");

    started = true;
    standalone = false;
    wasCommissioned = Matter.isDeviceCommissioned();
    hubConnected = false;
    pairStartMs = millis();
    lastHintMs = pairStartMs;
    lastHubPollMs = 0;
    ledBlinkStartMs = pairStartMs;

    if (wasCommissioned) {
        setStatusLed(true);   // начнём мигать, пока хаб не установит активную CASE-сессию
        Serial.println("[MATTER] Already commissioned, waiting for hub...");
    } else {
        setStatusLed(true);
        printPairingInfo();
    }
}

bool MatterInput::take(MatterState& out) {
    if (fabricRemovedPending && (int32_t)(millis() - fabricRemovedAt) >= 0) {
        fabricRemovedPending = false;
        Serial.println("[MATTER] Removed by hub -> wiping credentials & restarting pairing...");
        decommission();
    }

    if (started && !standalone) {
        uint32_t now = millis();
        bool comm = Matter.isDeviceCommissioned();
        if (comm != wasCommissioned) {
            wasCommissioned = comm;
            if (comm) {
                hubConnected = checkHubConnected();
                lastHubPollMs = now;
                ledBlinkStartMs = now;
                Serial.println(hubConnected ? "[MATTER] Commissioned & hub connected!" : "[MATTER] Commissioned, waiting for hub...");
                applyWifiPowerSave();
                logHeap("commissioned");
                if (hubConnected) logHeap("hub connected");
            } else if (!fabricRemovedPending) {
                hubConnected = false;
                applyWifiPowerSave();
                pairStartMs = now;
                lastHintMs = now;
                printPairingInfo();
            }
        } else if (comm) {
            if (lastHubPollMs == 0 || (uint32_t)(now - lastHubPollMs) >= MT_HUB_POLL_MS) {
                lastHubPollMs = now;
                bool conn = checkHubConnected();
                if (conn != hubConnected) {
                    hubConnected = conn;
                    if (!conn) {
                        ledBlinkStartMs = now;
                        Serial.println("[MATTER] Hub disconnected -> waiting for hub...");
                    } else {
                        Serial.println("[MATTER] Hub connected.");
                        logHeap("hub connected");
                    }
                    applyWifiPowerSave();
                }
            }
        } else {
            if (now - pairStartMs >= MT_PAIR_TIMEOUT_MS) {
                enterStandalone();
            } else if (now - lastHintMs >= MT_PAIR_HINT_MS) {
                lastHintMs = now;
                printPairingInfo();
            }
        }
        updateStatusLed(now);
    }

    bool learnColor = false;
    uint8_t learnSlot = 0, learnH = 0, learnS = 0;

    portENTER_CRITICAL(&mtMux);
    bool mode = shared.modePending && (int32_t)(millis() - modeAt) >= (int32_t)modeWait;
    shared.modePending &= !mode;
    if (mode && pendingHasHS && shared.mode >= MT_MODE_COLOR0 && shared.mode < MT_MODE_COLOR0 + MT_COLOR_SLOTS) {
        learnColor = true;
        learnSlot = shared.mode - MT_MODE_COLOR0;
        learnH = pendingHue;
        learnS = pendingSat;
    }
    uint16_t learnCt = mode && shared.mode <= MT_MODE_HW ? pendingCt : 0;
    if (mode) { pendingHasHS = false; pendingCt = 0; }
    bool fixLvl = levelFixPending;
    levelFixPending = false;
    out = shared;
    out.modePending = mode;
    bool any = shared.onPending || shared.lightPending || mode;
    shared.onPending = false;
    shared.lightPending = false;
    portEXIT_CRITICAL(&mtMux);

    if (learnColor) {
        observeSlotColor(learnSlot, learnH, learnS);
    }
    if (learnCt) observeCt(out.mode, learnCt);

    if (fixLvl && started && !standalone) {
        uint16_t ep = mtLight.getEndPointId();
        if (ep != 0) {
            localOp = true;
            esp_matter_attr_val_t v = esp_matter_nullable_uint8(out.level);
            esp_matter::attribute::update(ep, 0x0008, 0x0000, &v);
            localOp = false;
        }
    }
    return any;
}

void MatterInput::setLocalOn(bool on) {
    portENTER_CRITICAL(&mtMux);
    shared.on = on;
    shared.onPending = false;
    portEXIT_CRITICAL(&mtMux);
    if (!started || standalone) return;
    localOp = true;
    mtLight.setOnOff(on);
    localOp = false;
}

void MatterInput::reportLocalMode(uint8_t mode) {
    if (mode > MT_MODE_HW && (mode < MT_MODE_COLOR0 || mode >= MT_MODE_COLOR0 + MT_COLOR_SLOTS)) return;

    portENTER_CRITICAL(&mtMux);
    shared.mode = mode;
    shared.modePending = false;   // наш отчёт не должен снова сменить режим
    uint8_t lvl = shared.level;
    portEXIT_CRITICAL(&mtMux);

    if (!started || standalone) return;
    localOp = true;
    if (mode <= MT_MODE_HW) {
        curColorMode = 2;
        setColorModeAttr(2);      // ColorTemperature
        mtLight.setColorTemperature(ctMireds(mode));
    } else {
        uint8_t slot = mode - MT_MODE_COLOR0;
        getSlotColor(slot, curHue, curSat);
        hsFresh = 0;
        curColorMode = 0;
        setColorModeAttr(0);      // Hue/Saturation
        espHsvColor_t hsv = {curHue, curSat, lvl};
        mtLight.setColorHSV(hsv);
    }
    localOp = false;
}

void MatterInput::decommission() {
    setStatusLed(false);
    Serial.println("[MATTER] Decommissioning (clearing Matter fabrics & Wi-Fi)...");
    Matter.decommission();
}

bool MatterInput::isCommissioned() const {
    return started && !standalone && Matter.isDeviceCommissioned();
}

void MatterInput::setWifiLowLatency(bool on) {
    wifiLowLatency = on;
    if (!started || standalone) return;
    applyWifiPowerSave(false);
}

const char* MatterInput::manualPairingCode() const {
    return gManualCode;
}

const char* MatterInput::qrCodePayload() const {
    return gQrPayload;
}

bool MatterInput::regeneratePairingCode() {
    uint32_t newPin = 0;
    uint16_t newDisc = 0;
    if (!generateAndSaveCredentials(newPin, newDisc)) return false;
    if (!formatPairingPayloads(newPin, newDisc)) return false;
    gSetupPin = newPin;
    gSetupDisc = newDisc;
    return true;
}

void MatterInput::rebootForNewPairingCode() {
    if (started && Matter.isDeviceCommissioned()) {
        decommission();
    } else {
        ESP.restart();
    }
}
