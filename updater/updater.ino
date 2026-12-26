#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <psa/crypto.h>  // ESP-IDF 6.1 (esp32 core 4.0.0): публичный SHA-256 через PSA

struct Manifest {
  String version;
  String url;
  String sha256;
  uint32_t size = 0;
};

static constexpr int STATUS_LED_PIN = 8; // ESP32-C3 SuperMini blue LED (active LOW)
static constexpr int BOOT_BTN_PIN = 9;   // BOOT button (active LOW)
static constexpr uint32_t LED_BLINK_MS = 120;
static constexpr uint32_t WIFI_TIMEOUT_MS = 25000;
static constexpr uint32_t RETRY_DELAY_MS = 15000;
static constexpr uint32_t BAD_VER_WAIT_MS = 60000;
static constexpr uint32_t STREAM_STALL_MS = 15000;
static constexpr size_t MAX_MANIFEST_BYTES = 2048;

static const char* MANIFEST_URL =
    "https://github.com/1hx74/atmospheric-light-slim/releases/latest/download/version.json";

static Preferences prefs;
static const esp_partition_t* ota1 = nullptr;
static bool ledState = false;
static uint32_t lastLedMs = 0;
static TaskHandle_t ledTaskHandle = nullptr;

static void setLed(bool on) {
  ledState = on;
  digitalWrite(STATUS_LED_PIN, on ? LOW : HIGH);
}

static void tickLed(uint32_t periodMs = LED_BLINK_MS) {
  uint32_t now = millis();
  if (now - lastLedMs >= periodMs) {
    lastLedMs = now;
    setLed(!ledState);
  }
}

// Keep GPIO8 blinking even while HTTPS/TLS blocks the main task
static void ledBlinkTask(void*) {
  for (;;) {
    tickLed();
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

static void startLedBlink() {
  if (ledTaskHandle) return;
  xTaskCreate(ledBlinkTask, "led", 2048, nullptr, 1, &ledTaskHandle);
}

static void stopLedBlink() {
  if (ledTaskHandle) {
    vTaskDelete(ledTaskHandle);
    ledTaskHandle = nullptr;
  }
  setLed(false);
}

// returns true if BOOT (GPIO9) was pressed during the wait
static bool waitWithBlink(uint32_t ms, uint32_t periodMs) {
  uint32_t start = millis();
  while (millis() - start < ms) {
    if (digitalRead(BOOT_BTN_PIN) == LOW) return true;
    tickLed(periodMs);
    delay(10);
  }
  return false;
}

static bool isOta1Intact() {
  if (!ota1) return false;
  if (prefs.getUChar("dirty", 0) != 0) return false;
  esp_app_desc_t desc;
  if (esp_ota_get_partition_description(ota1, &desc) != ESP_OK) return false;
  esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
  if (esp_ota_get_state_partition(ota1, &st) == ESP_OK) {
    if (st == ESP_OTA_IMG_INVALID || st == ESP_OTA_IMG_ABORTED) return false;
  }
  return true;
}

static void bootOta1() {
  if (!ota1) return;
  prefs.putUChar("req", 0);
  prefs.putUChar("mode", 0);
  stopLedBlink();
  if (esp_ota_set_boot_partition(ota1) == ESP_OK) {
    delay(50);
    ESP.restart();
  }
}

static bool parseSemver(const String& s, int& maj, int& min, int& pat) {
  const char* p = s.c_str();
  if (*p == 'v' || *p == 'V') p++;
  int a = 0, b = 0, c = 0;
  char* end = nullptr;
  a = strtol(p, &end, 10);
  if (end == p || *end != '.') return false;
  p = end + 1;
  b = strtol(p, &end, 10);
  if (end == p || *end != '.') return false;
  p = end + 1;
  c = strtol(p, &end, 10);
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
      char esc = json[pos++];
      out += esc;
    } else if (c == '"') {
      return true;
    } else {
      out += c;
    }
  }
  return false;
}

static bool extractJsonUint(const String& json, const char* key, uint32_t& out) {
  String needle = String('"') + key + '"';
  int pos = json.indexOf(needle);
  if (pos < 0) return false;
  pos += needle.length();
  while (pos < (int)json.length() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) pos++;
  if (pos >= (int)json.length() || json[pos] != ':') return false;
  pos++;
  while (pos < (int)json.length() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) pos++;
  if (pos >= (int)json.length() || !isDigit(json[pos])) return false;
  uint32_t val = 0;
  while (pos < (int)json.length() && isDigit(json[pos])) {
    val = val * 10u + (uint32_t)(json[pos++] - '0');
  }
  out = val;
  return true;
}

static bool connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return true;
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin();
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < WIFI_TIMEOUT_MS) {
    tickLed();
    delay(20);
  }
  return WiFi.status() == WL_CONNECTED;
}

static bool fetchManifest(const String& url, Manifest& m) {
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(15000);
  if (!http.begin(client, url)) return false;
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("[OTA] manifest HTTP %d\n", code);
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

  if (!extractJsonString(body, "version", m.version)) return false;
  if (!extractJsonString(body, "url", m.url)) return false;
  if (!extractJsonString(body, "sha256", m.sha256)) return false;
  if (!extractJsonUint(body, "size", m.size)) return false;

  m.sha256.toLowerCase();
  if (!m.url.startsWith("https://")) return false;
  if (m.sha256.length() != 64) return false;
  if (m.size == 0 || !ota1 || m.size > ota1->size) return false;
  return true;
}

static bool isReleaseVer(const String& v) {
  int a, b, c;
  return v != "0.0.0-dev" && parseSemver(v, a, b, c);
}

static bool flashFirmware(const Manifest& m, bool rollback) {
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(20000);
  if (!http.begin(client, m.url)) return false;
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("[OTA] firmware HTTP %d\n", code);
    http.end();
    return false;
  }
  int contentLen = http.getSize();
  if (contentLen > 0 && (uint32_t)contentLen != m.size) {
    Serial.printf("[OTA] size mismatch: %d != %u\n", contentLen, (unsigned)m.size);
    http.end();
    return false;
  }

  if (!rollback) {
    String prev = prefs.getString("good_ver", "");
    if (!isReleaseVer(prev)) prev = prefs.getString("cur_ver", "");
    prefs.putString("prev_ver", isReleaseVer(prev) && prev != m.version ? prev : "");
  }
  prefs.putString("target_ver", m.version);
  prefs.putUChar("rolling_back", rollback ? 1 : 0);

  // Mark ota_1 dirty before erasing so power loss mid-flash stays in updater
  prefs.putUChar("dirty", 1);

  esp_ota_handle_t handle = 0;
  esp_err_t err = esp_ota_begin(ota1, m.size, &handle);
  if (err != ESP_OK) {
    Serial.printf("[OTA] esp_ota_begin err=%d\n", (int)err);
    http.end();
    return false;
  }

  psa_crypto_init();
  psa_hash_operation_t sha = PSA_HASH_OPERATION_INIT;
  psa_hash_setup(&sha, PSA_ALG_SHA_256);

  WiFiClient* stream = http.getStreamPtr();
  static uint8_t buf[4096];
  uint32_t written = 0;
  uint32_t lastDataMs = millis();
  bool ok = true;

  while (written < m.size) {
    tickLed();
    size_t avail = stream->available();
    if (avail == 0) {
      if (!http.connected() && stream->available() == 0) {
        ok = false;
        break;
      }
      if (millis() - lastDataMs > STREAM_STALL_MS) {
        ok = false;
        break;
      }
      delay(5);
      continue;
    }
    size_t toRead = min<size_t>(avail, min<size_t>(sizeof(buf), m.size - written));
    int n = stream->readBytes(buf, toRead);
    if (n <= 0) {
      if (millis() - lastDataMs > STREAM_STALL_MS) {
        ok = false;
        break;
      }
      delay(5);
      continue;
    }
    lastDataMs = millis();
    psa_hash_update(&sha, buf, (size_t)n);
    err = esp_ota_write(handle, buf, (size_t)n);
    if (err != ESP_OK) {
      Serial.printf("[OTA] esp_ota_write err=%d\n", (int)err);
      ok = false;
      break;
    }
    written += (uint32_t)n;
  }

  uint8_t digest[32];
  size_t digestLen = 0;
  psa_hash_finish(&sha, digest, sizeof(digest), &digestLen);
  http.end();

  if (!ok || written != m.size) {
    Serial.printf("[OTA] download incomplete: %u/%u\n", (unsigned)written, (unsigned)m.size);
    esp_ota_abort(handle);
    return false;
  }

  char hex[65];
  static const char kHex[] = "0123456789abcdef";
  for (int i = 0; i < 32; i++) {
    hex[i * 2] = kHex[digest[i] >> 4];
    hex[i * 2 + 1] = kHex[digest[i] & 0x0F];
  }
  hex[64] = '\0';

  if (m.sha256 != hex) {
    Serial.printf("[OTA] sha256 mismatch: got %s\n", hex);
    esp_ota_abort(handle);
    return false;
  }

  err = esp_ota_end(handle);
  if (err != ESP_OK) {
    Serial.printf("[OTA] esp_ota_end err=%d\n", (int)err);
    return false;
  }

  prefs.putUChar("dirty", 0);
  prefs.putUChar("req", 0);
  prefs.putUChar("mode", 0);
  prefs.putUChar("verify", 1);
  prefs.putUChar("tries", 0);
  if (rollback) {
    prefs.putString("prev_ver", "");   // one-shot: never loop between releases
    prefs.putString("cur_ver", m.version);
  } else {
    prefs.putString("bad_ver", "");
  }
  prefs.putUChar("rb_tries", 0);

  err = esp_ota_set_boot_partition(ota1);
  if (err != ESP_OK) {
    Serial.printf("[OTA] set_boot_partition err=%d\n", (int)err);
    return false;
  }

  Serial.printf("[OTA] flashed %s (%u bytes), rebooting\n", m.version.c_str(), (unsigned)m.size);
  stopLedBlink();
  delay(50);
  ESP.restart();
  return true;
}

void setup() {
  esp_ota_mark_app_valid_cancel_rollback();
  pinMode(STATUS_LED_PIN, OUTPUT);
  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  setLed(false);

  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  prefs.begin("ota", false);
  ota1 = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);

  // bootloader rolled back (new image never confirmed) -> remember the broken release
  esp_ota_img_states_t st;
  String target = prefs.getString("target_ver", "");
  if (ota1 && esp_ota_get_state_partition(ota1, &st) == ESP_OK &&
      (st == ESP_OTA_IMG_INVALID || st == ESP_OTA_IMG_ABORTED) && target.length()) {
    prefs.putString("bad_ver", target);
    prefs.putUChar("verify", 0);
    prefs.putUChar("tries", 0);
  }

  bool req = prefs.getUChar("req", 0) != 0;
  if (!req && isOta1Intact()) {
    bootOta1();
  }
}

void loop() {
  startLedBlink();
  bool intact = isOta1Intact();
  uint8_t mode = prefs.getUChar("mode", 0); // 0 = auto/recovery, 1 = manual 6x click
  String curVer = prefs.getString("cur_ver", "");
  String badVer = prefs.getString("bad_ver", "");

  if (!connectWiFi()) {
    Serial.println("[OTA] Wi-Fi failed");
    if (intact) bootOta1();
    waitWithBlink(RETRY_DELAY_MS, 500);
    return;
  }

  // broken release -> reinstall the last known good one
  String target = prefs.getString("target_ver", "");
  String prev = prefs.getString("prev_ver", "");
  if (badVer.length() && badVer == target && isReleaseVer(prev) && prev != badVer) {
    Manifest pm;
    String url = String("https://github.com/1hx74/atmospheric-light-slim/releases/download/v") + prev + "/version.json";
    Serial.printf("[OTA] rolling back %s -> %s\n", badVer.c_str(), prev.c_str());
    if (fetchManifest(url, pm) && pm.version == prev && flashFirmware(pm, true)) return;
    uint8_t t = prefs.getUChar("rb_tries", 0) + 1;
    prefs.putUChar("rb_tries", t);
    if (t >= 3) prefs.putString("prev_ver", "");   // give up, wait for a fixed latest
    waitWithBlink(RETRY_DELAY_MS, 500);
    return;
  }

  Manifest m;
  if (!fetchManifest(MANIFEST_URL, m)) {
    Serial.println("[OTA] manifest fetch failed");
    if (intact) bootOta1();
    waitWithBlink(RETRY_DELAY_MS, 500);
    return;
  }

  if (mode == 0 && badVer.length() > 0 && m.version == badVer) {
    if (intact) {
      Serial.printf("[OTA] skipping rolled-back version %s\n", m.version.c_str());
      bootOta1();
    }
    // ota_1 has nothing bootable: one automatic re-flash, then wait (BOOT press forces a retry)
    uint8_t rec = prefs.getUChar("rec_tries", 0);
    if (rec >= 1) {
      Serial.printf("[OTA] %s keeps failing, press BOOT to retry\n", m.version.c_str());
      if (!waitWithBlink(BAD_VER_WAIT_MS, 1000)) return;
    }
    prefs.putUChar("rec_tries", rec + 1);
    prefs.remove("bad_ver");
    Serial.printf("[OTA] no working firmware, re-flashing %s\n", m.version.c_str());
  }

  bool shouldFlash = !intact;
  if (!shouldFlash) {
    if (mode == 1 && (curVer.length() == 0 || curVer == "0.0.0-dev")) {
      shouldFlash = true;
    } else if (isNewerVersion(m.version, curVer)) {
      shouldFlash = true;
    }
  }

  if (!shouldFlash) {
    Serial.printf("[OTA] up to date (%s >= %s)\n", curVer.c_str(), m.version.c_str());
    bootOta1();
    waitWithBlink(RETRY_DELAY_MS, 500);
    return;
  }

  if (!flashFirmware(m, false)) {
    waitWithBlink(RETRY_DELAY_MS, 500);
  }
}
