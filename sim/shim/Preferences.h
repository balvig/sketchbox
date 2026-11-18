// Stand-in for the device's settings memory in the simulator: forgets
// everything when the simulator ends.
#pragma once
#include <map>
#include <string>

#include "Arduino.h"

class Preferences {
 public:
  bool begin(const char*) { return true; }
  void putString(const char* key, const char* value) { values()[key] = value; }
  String getString(const char* key, const char* fallback) {
    auto found = values().find(key);
    return found == values().end() ? String(fallback) : found->second;
  }
  void putInt(const char* key, int value) { values()[key] = std::to_string(value); }
  int getInt(const char* key, int fallback) {
    auto found = values().find(key);
    return found == values().end() ? fallback : std::stoi(found->second);
  }
  void remove(const char* key) { values().erase(key); }
  bool isKey(const char* key) { return values().count(key) > 0; }

 private:
  static std::map<std::string, std::string>& values() {
    static std::map<std::string, std::string> all;
    return all;
  }
};
