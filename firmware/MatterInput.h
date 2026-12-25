#pragma once
#include <Arduino.h>

// Ограничение мощности Wi-Fi (в четвертях дБм: 60 = 15 дБм).
// Помогает платам ESP32-C3 SuperMini со слабой антенной; закомментируй для максимума.
#define MT_WIFI_MAX_TX_QDBM 60

// Окно поиска хаба при старте без привязки, мс (по истечении — standalone, радио выкл)
#define MT_PAIR_TIMEOUT_MS  180000UL

// Встроенный синий светодиод ESP32-C3 SuperMini (GPIO8, active LOW: LOW = вкл, HIGH = выкл)
// Страп-пин: настраивается как OUTPUT только в setup(), внешне к земле не подтягивать.
#define MT_STATUS_LED_PIN   8

#define MT_LEVEL_MAX 254   // 100% в Matter LevelControl
#define MT_LEVEL_MIN 2     // level 0..1 приходит при Off, это не яркость: игнорируем (1% Алисы = 3)

// Режим от хаба: 0 избранное, 1 демо, 2 новый год, 3 хеллоуин, 4..21 слот цвета = ряд*6 + оттенок (ряд 0 макс, 1 сред, 2 мин)
#define MT_MODE_FAV    0
#define MT_MODE_DEMO   1
#define MT_MODE_NY     2
#define MT_MODE_HW     3
#define MT_MODE_COLOR0 4
#define MT_MODE_MANUAL 0xFE  // локальный ручной: слот цвета посчитает firmware
#define MT_MODE_NONE   0xFF

// Состояние, которое пишут колбэки Matter (читать только через take())
struct MatterState {
    bool on;
    uint8_t level;          // 0..254, уровень яркости
    uint8_t r, g, b;        // справочный RGB (пока не используется в эффектах)
    bool onPending;         // on изменился командой хаба
    bool lightPending;      // level изменился командой хаба
    uint8_t mode;           // последний режим, выбранный цветом/температурой
    bool modePending;       // mode изменился командой хаба
};

class MatterInput {
public:
    // Запускает Matter-over-Wi-Fi (CHIPoBLE на ESP32-C3) в собственной задаче стека
    void begin(bool on = true, uint8_t level = MT_LEVEL_MAX);   // стартовое состояние эндпоинта (из NVS)

    // Забирает команды хаба; true, если что-то пришло. Только из loop()
    bool take(MatterState& out);

    // Локальное включение/выключение (кнопка): запоминаем и сообщаем хабу
    void setLocalOn(bool on);

    // Сообщить хабу локально выбранный режим (MT_MODE_*), без смены on/level
    void reportLocalMode(uint8_t mode);

    // Сбросить сопряжение Matter (удалить фабрики и Wi-Fi) и перезагрузить плату в новый поиск
    void decommission();

    // Подключено ли устройство хотя бы к одной фабрике Matter
    bool isCommissioned() const;
    void setWifiLowLatency(bool on);

    // Код ручного сопряжения (XXXX-XXX-XXXX) и строка QR/штрихкода (MT:...)
    const char* manualPairingCode() const;
    const char* qrCodePayload() const;

    // Сгенерировать новый случайный код сопряжения (сохранить в NVS chip-factory)
    bool regeneratePairingCode();

    // Применить новый код перезагрузкой (при наличии фабрик — со сбросом сопряжения)
    void rebootForNewPairingCode();
};
