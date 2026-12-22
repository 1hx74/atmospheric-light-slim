#include "OtaManager.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_ota_ops.h>

static constexpr uint32_t HW_CONFIRM_MS = 5000UL;      // bootloader rollback window (catches setup()/early crashes)
static constexpr uint32_t HEALTH_CONFIRM_MS = 20000UL;  // NVS 3-strike window (catches runtime crash loops)
static constexpr uint32_t FIRST_CHECK_DELAY_MS = 5UL * 60UL * 1000UL;
static constexpr uint32_t CHECK_INTERVAL_MS = 24UL * 60UL * 60UL * 1000UL;
static constexpr uint32_t LOW_HEAP_RETRY_MS = 5UL * 60UL * 1000UL;
static constexpr uint32_t OFF_SETTLE_MS = 3000UL;
static constexpr uint32_t MIN_FREE_HEAP = 55000UL;
static constexpr uint32_t MIN_MAX_ALLOC_HEAP = 35000UL;
static constexpr size_t MAX_MANIFEST_BYTES = 2048;

static const char* MANIFEST_URL =
    "https://github.com/1hx74/atmospheric-light-slim/releases/latest/download/version.json";

static bool parseSemver(const String& s, int& maj, int& min, int& pat) {
  const char* p = s.c_str();
  if (*p == 'v' || *p == 'V') p++;
  char* end = nullptr;
  int a = strtol(p, &end, 10);
  if (end == p || *end != '.') return false;
  p = end + 1;
  int b = strtol(p, &end, 10);
  if (end == p || *end != '.') return false;
  p = end + 1;
  int c = strtol(p, &end, 10);
  if (end == p) return false;
  maj = a;
  min = b;
  pat = c;
  return true;
}

static bool isNewerVersion(const String& remoteVer, const String& localVer) {
  int rMaj, rMin, rPat, lMaj, lMin, lPat;
  if (!parseSemver(remoteVer, rMaj, rMin, rPat)) return false;
  if (!parseSemver(localVer, lMaj, lMin, lPat)) return true;
  if (rMaj != lMaj) return rMaj > lMaj;
  if (rMin != lMin) return rMin > lMin;
  return rPat > lPat;
}

static bool extractJsonString(const String& json, const char* key, String& out) {
  String needle = String('"') + key + '"';
  int pos = json.indexOf(needle);
  if (pos < 0) return false;
  pos += needle.length();
  while (pos < (int)json.length() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) pos++;
  if (pos >= (int)json.length() || json[pos] != ':') return false;
  pos++;
  while (pos < (int)json.length() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) pos++;
  if (pos >= (int)json.length() || json[pos] != '"') return false;
  pos++;
  out = "";
  while (pos < (int)json.length()) {
    char c = json[pos++];
    if (c == '\\') {
      if (pos >= (int)json.length()) return false;
      out += json[pos++];
    } else if (c == '"') {
      return true;
    } else {
      out += c;
    }
  }
  return false;
}

void OtaManager::begin() {
  bootMs = millis();
  nextCheckMs = bootMs + FIRST_CHECK_DELAY_MS;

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

  // HTTPS-проверку делаем только при выключенной ленте, чтобы TLS не фризил анимацию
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

  if (ESP.getFreeHeap() < MIN_FREE_HEAP || ESP.getMaxAllocHeap() < MIN_MAX_ALLOC_HEAP) {
    nextCheckMs = now + LOW_HEAP_RETRY_MS;
    return;
  }

  nextCheckMs = now + CHECK_INTERVAL_MS;
  if (checkForUpdate()) {
    startUpdater(false);
  }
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

bool OtaManager::checkForUpdate() {
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(5000);
  if (!http.begin(client, MANIFEST_URL)) return false;

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    return false;
  }
  int len = http.getSize();
  if (len > (int)MAX_MANIFEST_BYTES) {
    http.end();
    return false;
  }
  String body = http.getString();
  http.end();
  if (body.length() == 0 || body.length() > MAX_MANIFEST_BYTES) return false;

  String remoteVer;
  if (!extractJsonString(body, "version", remoteVer)) return false;
  if (!isNewerVersion(remoteVer, FW_VERSION)) return false;

  String badVer = prefs.getString("bad_ver", "");
  if (badVer.length() > 0 && remoteVer == badVer) return false;

  Serial.printf("[OTA] new version available: %s (current %s)\n", remoteVer.c_str(), FW_VERSION);
  return true;
}
