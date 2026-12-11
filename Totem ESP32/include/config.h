#pragma once
#include <Arduino.h>
#include <Preferences.h>

struct Config {
  String server = "https://mdi.360bh.com.br";
  String wifiSsid;
  String wifiPassword;
  String emitterToken;
  uint8_t normalPin = 25;
  uint8_t priorityPin = 26;
  uint8_t callPin = 27;
  uint8_t modeNormal = 0; // 0=entrada para GND; reserved for future UI
  bool configured() const { return wifiSsid.length() > 0; }
};

inline Config loadConfig() {
  Preferences p;
  p.begin("mdi360", true);
  Config c;
  c.server = p.getString("server", c.server);
  c.wifiSsid = p.getString("ssid", "");
  c.wifiPassword = p.getString("pass", "");
  c.emitterToken = p.getString("token", "");
  c.normalPin = p.getUChar("normal", c.normalPin);
  c.priorityPin = p.getUChar("priority", c.priorityPin);
  c.callPin = p.getUChar("call", c.callPin);
  p.end();
  return c;
}

inline void saveConfig(const Config& c) {
  Preferences p;
  p.begin("mdi360", false);
  p.putString("server", c.server);
  p.putString("ssid", c.wifiSsid);
  p.putString("pass", c.wifiPassword);
  p.putString("token", c.emitterToken);
  p.putUChar("normal", c.normalPin);
  p.putUChar("priority", c.priorityPin);
  p.putUChar("call", c.callPin);
  p.end();
}
