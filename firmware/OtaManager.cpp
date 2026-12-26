#include "OtaManager.h"
#include <WiFi.h>
#include <esp_ota_ops.h>

static constexpr uint32_t HW_CONFIRM_MS = 5000UL;      // bootloader rollback window (catches setup()/early crashes)
static constexpr uint32_t HEALTH_CONFIRM_MS = 20000UL;  // NVS 3-strike window (catches runtime crash loops)
static constexpr uint32_t CHECK_INTERVAL_MS = 24UL * 60UL * 60UL * 1000UL;
static constexpr uint32_t OFF_SETTLE_MS = 3000UL;

void OtaManager::begin() {
  bootMs = millis();
  nextCheckMs = bootMs + CHECK_INTERVAL_MS;

  prefs.begin("ota", false);
  autoEnabled = prefs.getUChar("auto", 1) != 0;

  const esp_partition_t* running = esp_ota_get_running_partition();
  ota0 = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
  const esp_partition_t* ota1 = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);
  supported = (ota0 != nullptr && ota1 != nullptr && running == ota1);

  if (!supported) return;

  uint8_t verify = prefs.getUChar("verify", 0);
  if (verify == 1) {
    uint8_t tries = prefs.getUChar("tries", 0) + 1;
    prefs.putUChar("tries", tries);
    if (tries >= 3) {
      Serial.printf("[OTA] %u failed boots, rolling back to updater\n", (unsigned)tries);
      prefs.putString("bad_ver", FW_VERSION);
      prefs.putUChar("verify", 0);
      prefs.putUChar("tries", 0);
      startUpdater(false);
      return;
    }
    needHealthConfirm = true;
    needHwConfirm = true;
  } else {
    esp_ota_mark_app_valid_cancel_rollback();
    if (prefs.getString("cur_ver", "") != FW_VERSION) prefs.putString("cur_ver", FW_VERSION);
    if (strcmp(FW_VERSION, "0.0.0-dev") != 0 && prefs.getString("good_ver", "") != FW_VERSION)
      prefs.putString("good_ver", FW_VERSION);
  }
}

void OtaManager::setAutoEnabled(bool en) {
  autoEnabled = en;
  prefs.putUChar("auto", en ? 1 : 0);
}

void OtaManager::update(bool stripOn, bool fadingOut) {
  if (!supported) return;

  uint32_t now = millis();

  if (needHwConfirm && (now - bootMs >= HW_CONFIRM_MS)) {
    esp_ota_mark_app_valid_cancel_rollback();
    needHwConfirm = false;
  }

  if (needHealthConfirm && (now - bootMs >= HEALTH_CONFIRM_MS)) {
    prefs.putUChar("verify", 0);
    prefs.putUChar("tries", 0);
    prefs.putUChar("rec_tries", 0);
    prefs.putString("cur_ver", FW_VERSION);
    if (strcmp(FW_VERSION, "0.0.0-dev") != 0) prefs.putString("good_ver", FW_VERSION);
    needHealthConfirm = false;
    Serial.printf("[OTA] confirmed healthy boot (%s)\n", FW_VERSION);
  }

  if (!autoEnabled || strcmp(FW_VERSION, "0.0.0-dev") == 0) return;

  // Автопроверку отдаём мини-апдейтеру только при выключенной ленте
  if (stripOn || fadingOut) {
    offSinceMs = 0;
    return;
  }
  if (offSinceMs == 0) {
    offSinceMs = now;
    return;
  }
  if (now - offSinceMs < OFF_SETTLE_MS) return;

  if (!WiFi.isConnected()) return;
  if ((int32_t)(now - nextCheckMs) < 0) return;

  // The mini-updater has the RAM for HTTPS even while Matter is connected.
  // After it returns, firmware boots again and waits another 24 h.
  nextCheckMs = now + CHECK_INTERVAL_MS;
  startUpdater(false);
}

void OtaManager::triggerManual() {
  if (!supported) {
    Serial.println("[OTA] unavailable on current partition layout");
    return;
  }
  startUpdater(true);
}

void OtaManager::startUpdater(bool manual) {
  if (!ota0) return;
  prefs.putUChar("req", 1);
  prefs.putUChar("mode", manual ? 1 : 0);
  prefs.putString("cur_ver", FW_VERSION);
  if (esp_ota_set_boot_partition(ota0) == ESP_OK) {
    Serial.printf("[OTA] switching to updater (mode=%u)\n", manual ? 1u : 0u);
    delay(50);
    ESP.restart();
  }
}
