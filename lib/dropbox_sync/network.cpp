#include "network.h"

#include <DNSServer.h>
#include <Preferences.h>
#include <WiFi.h>

#include <atomic>
#include <mutex>

namespace net {

namespace {

constexpr uint32_t kFirstWaitMs = 30000;  // as on the Pi
constexpr uint32_t kRejoinWaitMs = 20000;
constexpr uint32_t kRejoinEveryMs = 10000;

Preferences store;
DNSServer names;
String deviceName = "Device";
String wifiName, wifiPassword;  // of the network to join
// New details saved on the page, waiting for the network task to take them
// up. `details` guards these and wifiName, which the main loop reads.
String newName, newPassword;
std::atomic<bool> changed{false};
std::mutex details;
String seen;
std::atomic<bool> hotspot{false};
// What the main loop has asked the network task for: 1, open the hotspot;
// 2, close it and go back to the stored network.
std::atomic<int> asked{0};
uint32_t triedAt = 0;

bool join(uint32_t waitMs) {
  if (WiFi.status() == WL_CONNECTED) return true;
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // faster, at the cost of battery
  WiFi.begin(wifiName.c_str(), wifiPassword.c_str());
  uint32_t began = millis();
  // (Gives up early if the hotspot is asked for meanwhile.)
  while (WiFi.status() != WL_CONNECTED && millis() - began < waitMs && asked.load() != 1) delay(100);
  bool joined = WiFi.status() == WL_CONNECTED;
  Serial.printf("wifi: %s \"%s\" after %u ms, signal %d dBm\n", joined ? "joined" : "could not join",
                wifiName.c_str(), (unsigned)(millis() - began), WiFi.RSSI());
  triedAt = millis();
  return joined;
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

void setName(const char* given) { deviceName = given; }

const char* name() { return deviceName.c_str(); }

void start() {
  store.begin("wifi");
  if (store.isKey("name")) {
    wifiName = store.getString("name", "");
    wifiPassword = store.getString("password", "");
  }
  if (store.isKey("setup")) store.remove("setup");  // a flag older firmware left here
  // No hotspot by itself: only when asked for (openSetup). Until then a
  // stored network is simply tried again and again.
  if (!wifiName.isEmpty()) join(kFirstWaitMs);
}

void keepUp() {
  // Another network was entered on the page: leave the hotspot, or the
  // network the device is on, and join that one. No restart, so a take
  // being recorded carries on.
  if (changed.exchange(false)) {
    {
      std::lock_guard<std::mutex> lock(details);
      wifiName = newName;
      wifiPassword = newPassword;
    }
    delay(500);  // let the page's reply go out
    if (hotspot.load()) {
      hotspot.store(false);
      delay(100);
      names.stop();
      WiFi.softAPdisconnect(true);
      Serial.println("wifi: hotspot closed");
    } else {
      WiFi.disconnect();
      // (join() does nothing while the old network still counts as joined.)
      for (int i = 0; i < 20 && WiFi.status() == WL_CONNECTED; ++i) delay(50);
    }
    Serial.printf("wifi: changing to \"%s\"\n", wifiName.c_str());
    triedAt = millis() - kRejoinEveryMs - 1;  // join straight away
  }
  int wanted = asked.load();
  if (wanted == 1 && !hotspot.load()) {
    openHotspot();
  } else if (wanted == 2 && hotspot.load()) {
    // The main loop stops answering name lookups once this is false; give
    // the lookup it may be in the middle of time to finish.
    hotspot.store(false);
    delay(100);
    names.stop();
    WiFi.softAPdisconnect(true);
    Serial.println("wifi: hotspot closed");
    triedAt = millis() - kRejoinEveryMs - 1;  // join straight away
  }
  // (Unless another request came in meanwhile.)
  asked.compare_exchange_strong(wanted, 0);
  if (hotspot.load() || wifiName.isEmpty() || WiFi.status() == WL_CONNECTED) return;
  if (millis() - triedAt > kRejoinEveryMs) join(kRejoinWaitMs);
}

bool online() { return !hotspot.load() && WiFi.status() == WL_CONNECTED; }

bool setupMode() { return hotspot.load(); }

String address() {
  if (hotspot.load()) return WiFi.softAPIP().toString();
  return WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String();
}

const String& seenNetworks() { return seen; }

String storedName() {
  std::lock_guard<std::mutex> lock(details);
  return wifiName;
}

void save(const String& name, const String& password) {
  store.putString("name", name);
  store.putString("password", password);
  std::lock_guard<std::mutex> lock(details);
  newName = name;
  newPassword = password;
  changed.store(true);
}

void openSetup() {
  if (!hotspot.load()) asked.store(1);
}

void closeSetup() {
  if (hotspot.load()) asked.store(2);
}

bool setupOpening() { return asked.load() == 1 && !hotspot.load(); }

void service() {
  if (hotspot.load()) names.processNextRequest();
}

}  // namespace net
