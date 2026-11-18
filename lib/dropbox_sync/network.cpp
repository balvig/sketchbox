#include "network.h"

#include <DNSServer.h>
#include <Preferences.h>
#include <WiFi.h>

#include <atomic>

namespace net {

namespace {

constexpr uint32_t kFirstWaitMs = 30000;  // as on the Pi
constexpr uint32_t kRejoinWaitMs = 20000;
constexpr uint32_t kRejoinEveryMs = 10000;

Preferences store;
DNSServer names;
String deviceName = "Device";
String wifiName, wifiPassword;  // of the network to join
String seen;
std::atomic<bool> hotspot{false};
uint32_t triedAt = 0;

bool join(uint32_t waitMs) {
  if (WiFi.status() == WL_CONNECTED) return true;
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // faster, at the cost of battery
  WiFi.begin(wifiName.c_str(), wifiPassword.c_str());
  uint32_t began = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - began < waitMs) delay(100);
  bool joined = WiFi.status() == WL_CONNECTED;
  Serial.printf("wifi: %s \"%s\" after %u ms, signal %d dBm\n", joined ? "joined" : "could not join",
                wifiName.c_str(), (unsigned)(millis() - began), WiFi.RSSI());
  triedAt = millis();
  return joined;
}

String escaped(const String& text) {
  String out;
  for (char c : text) {
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '\'') out += "&#39;";
    else if (c == '"') out += "&quot;";
    else out += c;
  }
  return out;
}

void openHotspot() {
  // Look around first: the list helps the user pick, and scanning while the
  // hotspot is up would cut its clients off.
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  int found = WiFi.scanNetworks();
  for (int i = 0; i < found && i < 15; ++i) {
    String option = "<option value='" + escaped(WiFi.SSID(i)) + "'>";
    if (seen.indexOf(option) < 0) seen += option;
  }
  WiFi.scanDelete();
  WiFi.mode(WIFI_AP);
  WiFi.softAP(deviceName.c_str());
  delay(100);
  // Every name leads to the device, which is how phones find the setup page.
  names.start(53, "*", WiFi.softAPIP());
  hotspot.store(true);
  Serial.printf("wifi: hotspot \"%s\" open, page at http://%s\n", deviceName.c_str(),
                WiFi.softAPIP().toString().c_str());
}

}  // namespace

void setName(const char* given) { deviceName = given; }

const char* name() { return deviceName.c_str(); }

void start() {
  store.begin("wifi");
  if (store.isKey("name")) {
    wifiName = store.getString("name", "");
    wifiPassword = store.getString("password", "");
  }
  // Asked for from the device (setupNextStart): straight to the hotspot, once.
  bool asked = store.getBool("setup", false);
  if (asked) store.remove("setup");
  if (asked || wifiName.isEmpty() || !join(kFirstWaitMs)) openHotspot();
}

void keepUp() {
  if (hotspot.load() || WiFi.status() == WL_CONNECTED) return;
  if (millis() - triedAt > kRejoinEveryMs) join(kRejoinWaitMs);
}

bool online() { return !hotspot.load() && WiFi.status() == WL_CONNECTED; }

bool setupMode() { return hotspot.load(); }

String address() {
  if (hotspot.load()) return WiFi.softAPIP().toString();
  return WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String();
}

const String& seenNetworks() { return seen; }

String storedName() { return wifiName; }

void save(const String& newName, const String& newPassword) {
  store.putString("name", newName);
  store.putString("password", newPassword);
}

void setupNextStart() { store.putBool("setup", true); }

void service() {
  if (hotspot.load()) names.processNextRequest();
}

}  // namespace net
