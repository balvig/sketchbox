#include "uploader.h"

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <freertos/stream_buffer.h>

#include <atomic>

#include "dropbox_ca.h"

#if __has_include("secrets.h")
#include "secrets.h"
#define HAVE_SECRETS 1
#else
#define HAVE_SECRETS 0
#define WIFI_SSID ""
#define WIFI_PASSWORD ""
#define DROPBOX_TOKEN ""
#endif

namespace uploader {

namespace {

constexpr char kHost[] = "content.dropboxapi.com";
constexpr size_t kHandoverBytes = 8192;
constexpr size_t kSendBytes = 4096;
constexpr uint32_t kWifiWaitMs = 20000;
constexpr uint32_t kStarvedMs = 10000;  // no data from the main loop
constexpr uint32_t kStalledMs = 30000;  // the network takes nothing

StreamBufferHandle_t handover = nullptr;
TaskHandle_t task = nullptr;
std::atomic<int> current{kIdle};
std::atomic<uint32_t> sent{0};
std::atomic<uint32_t> startedMs{0};
std::atomic<uint32_t> finishedMs{0};
char fileName[24];
uint32_t fileSize = 0;
char outcome[27] = "";

void finish(State how, const char* format, ...) {
  va_list args;
  va_start(args, format);
  vsnprintf(outcome, sizeof(outcome), format, args);
  va_end(args);
  finishedMs.store(millis());
  Serial.printf("upload %s: %s (%u of %u bytes, least free memory %u)\n", fileName, outcome,
                sent.load(), fileSize, (unsigned)ESP.getMinFreeHeap());
  current.store(how);
}

bool joinWifi() {
  if (WiFi.status() == WL_CONNECTED) return true;
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // faster, at the cost of battery
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  uint32_t began = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - began < kWifiWaitMs) delay(100);
  Serial.printf("wifi: %s after %u ms, signal %d dBm\n",
                WiFi.status() == WL_CONNECTED ? "joined" : "not joined",
                (unsigned)(millis() - began), WiFi.RSSI());
  return WiFi.status() == WL_CONNECTED;
}

// Reads Dropbox's reply: the status code, with the start of its explanation
// in the log when it is not 200. 0 if there is no reply.
int readReply(WiFiClientSecure& client) {
  // readStringUntil only waits a second, so wait for the reply to start first.
  for (uint32_t waited = 0; waited < 30000 && client.connected() && !client.available(); waited += 20) {
    delay(20);
  }
  String status = client.readStringUntil('\n');
  status.trim();
  int code = status.length() > 12 ? status.substring(9, 12).toInt() : 0;
  if (code != 200) {
    while (client.connected() && client.readStringUntil('\n').length() > 1) {
    }  // skip the headers
    Serial.printf("upload: reply \"%s\": %s\n", status.c_str(),
                  client.readString().substring(0, 300).c_str());
  }
  return code;
}

void sendOne() {
  static uint8_t chunk[kSendBytes];
  if (!joinWifi()) return finish(kFailed, "No Wi-Fi");

  WiFiClientSecure client;
  client.setCACert(kDropboxRoots);
  Serial.printf("upload: free memory %u, largest block %u\n", (unsigned)ESP.getFreeHeap(),
                (unsigned)ESP.getMaxAllocHeap());
  uint32_t began = millis();
  if (!client.connect(kHost, 443)) return finish(kFailed, "Dropbox not reachable");
  Serial.printf("upload: connected in %u ms\n", (unsigned)(millis() - began));

  client.printf("POST /2/files/upload HTTP/1.1\r\n"
                "Host: %s\r\n"
                "Authorization: Bearer %s\r\n"
                "Dropbox-API-Arg: {\"path\":\"/%s\",\"mode\":\"add\",\"autorename\":true}\r\n"
                "Content-Type: application/octet-stream\r\n"
                "Content-Length: %u\r\n"
                "Connection: close\r\n\r\n",
                kHost, DROPBOX_TOKEN, fileName, fileSize);

  startedMs.store(millis());
  current.store(kSending);
  while (sent.load() < fileSize) {
    size_t n = xStreamBufferReceive(handover, chunk, kSendBytes, pdMS_TO_TICKS(kStarvedMs));
    if (n == 0) return finish(kFailed, "Card gave no data");
    // An early reply means Dropbox has refused the upload.
    if (client.available()) return finish(kFailed, "Dropbox said %d", readReply(client));
    static uint32_t loggedAt = 0;
    if (millis() - loggedAt > 2000) {
      loggedAt = millis();
      Serial.printf("upload: %u bytes, free %u, largest %u, wifi %d dBm\n", sent.load(),
                    (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap(), WiFi.RSSI());
    }
    size_t done = 0;
    uint32_t lastProgress = millis();
    while (done < n) {
      uint32_t writeBegan = millis();
      size_t w = client.write(chunk + done, n - done);
      if (millis() - writeBegan > 1000) {
        Serial.printf("upload: a write took %u ms and sent %u; wifi status %d, %d dBm, free %u\n",
                      (unsigned)(millis() - writeBegan), (unsigned)w, (int)WiFi.status(), WiFi.RSSI(),
                      (unsigned)ESP.getFreeHeap());
      }
      if (w > 0) {
        done += w;
        lastProgress = millis();
      } else if (!client.connected() || millis() - lastProgress > kStalledMs) {
        // Dropbox hangs up early when it refuses the request; it says why first.
        int code = client.available() ? readReply(client) : 0;
        if (code) return finish(kFailed, "Dropbox said %d", code);
        return finish(kFailed, "Connection lost");
      } else {
        delay(5);
      }
    }
    sent += n;
  }
  uint32_t sendingMs = millis() - startedMs.load();

  int code = readReply(client);
  if (code != 200) return finish(kFailed, code ? "Dropbox said %d" : "No reply from Dropbox", code);
  float seconds = sendingMs / 1000.0f;
  finish(kDone, "Sent %.1f MB at %d KB/s", fileSize / 1048576.0f,
         (int)(fileSize / 1024.0f / (seconds > 0 ? seconds : 1)));
}

void run(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    sendOne();
  }
}

}  // namespace

void begin() {
  handover = xStreamBufferCreate(kHandoverBytes, 1);
  // The secure connection needs a deep stack. On core 0, with the Wi-Fi
  // stack; audio capture and the main loop are on core 1.
  xTaskCreatePinnedToCore(run, "upload", 12288, nullptr, 2, &task, 0);
}

bool configured() { return HAVE_SECRETS; }

bool busy() {
  int s = current.load();
  return s == kConnecting || s == kSending;
}

bool start(const char* name, uint32_t size) {
  if (!configured() || busy() || !task) return false;
  strlcpy(fileName, name, sizeof(fileName));
  fileSize = size;
  sent.store(0);
  startedMs.store(0);
  finishedMs.store(0);
  outcome[0] = 0;
  xStreamBufferReset(handover);
  current.store(kConnecting);
  xTaskNotifyGive(task);
  return true;
}

State state() { return (State)current.load(); }

size_t room() { return busy() ? xStreamBufferSpacesAvailable(handover) : 0; }

void feed(const uint8_t* data, size_t n) { xStreamBufferSend(handover, data, n, 0); }

uint32_t sentBytes() { return sent.load(); }

uint32_t elapsedMs() {
  uint32_t from = startedMs.load();
  if (!from) return 0;
  uint32_t to = finishedMs.load();
  return (to ? to : millis()) - from;
}

const char* result() { return outcome; }

}  // namespace uploader
