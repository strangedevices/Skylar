#include "Config.h"
#include <SD.h>
#include <ArduinoJson.h>

Config config;

bool Config::load() {
  loaded = false; error = "";
  File f = SD.open("/skylar.json", FILE_READ);
  if (!f) { error = "no /skylar.json"; return false; }
  JsonDocument doc;
  auto err = deserializeJson(doc, f);
  f.close();
  if (err) { error = String("json: ") + err.c_str(); return false; }
  deviceName = doc["device_name"] | "Skylar";
  wifi.clear();
  for (JsonObject w : doc["wifi"].as<JsonArray>())
    wifi.push_back({String(w["ssid"] | ""), String(w["pass"] | "")});
  voiceProvider = doc["voice"]["provider"] | "elevenlabs";
  elevenApiKey = doc["voice"]["elevenlabs"]["api_key"] | "";
  elevenAgentId = doc["voice"]["elevenlabs"]["agent_id"] | "";
  openaiApiKey = doc["voice"]["openai"]["api_key"] | "";
  openaiModel = doc["voice"]["openai"]["model"] | "gpt-realtime";
  volume = doc["audio"]["volume"] | 96;
  brightness = doc["display"]["brightness"] | 128;
  pitchHome = doc["gimbal"]["pitch_home"] | 45;
  timezone = doc["timezone"] | "AEST-10AEDT,M10.1.0,M4.1.0/3";
  loaded = true;
  return true;
}
