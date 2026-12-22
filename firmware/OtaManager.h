#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <esp_partition.h>

#ifndef FW_VERSION
#define FW_VERSION "0.0.0-dev"
#endif

class OtaManager {
public:
  void begin();
  void update(bool stripOn, bool fadingOut);
  void triggerManual();
  bool isSupported() const { return supported; }
  bool isAutoEnabled() const { return autoEnabled; }
  void setAutoEnabled(bool en);

private:
  Preferences prefs;
  const esp_partition_t* ota0 = nullptr;
  bool supported = false;
  bool autoEnabled = true;
  bool needHealthConfirm = false;
  bool needHwConfirm = false;
  uint32_t bootMs = 0;
  uint32_t nextCheckMs = 0;
  uint32_t offSinceMs = 0;

  void startUpdater(bool manual);
  bool checkForUpdate();
};
