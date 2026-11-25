// /skylar.json on the SD card root. Missing file or keys fall back to defaults.
#pragma once
#include <Arduino.h>
#include <vector>

struct WifiEntry { String ssid; String pass; };

struct Config {
  String deviceName = "Skylar";
  std::vector<WifiEntry> wifi;
  String voiceProvider = "elevenlabs";   // elevenlabs | openai
  String elevenApiKey, elevenAgentId;
  String openaiApiKey, openaiModel = "gpt-realtime";
  int volume = 160;       // 0..255, general (tones); speech and playback set their own
  int brightness = 128;   // 0..255
  int pitchHome = 45;     // degrees
  String timezone = "AEST-10AEDT,M10.1.0,M4.1.0/3";   // POSIX TZ; default Sydney

  bool loaded = false;    // true when /skylar.json parsed
  String error;           // parse problem, if any
  bool load();
};

extern Config config;
