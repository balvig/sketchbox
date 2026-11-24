#include "uploader.h"

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <freertos/stream_buffer.h>

#include <atomic>

#include "dropbox.h"
#include "dropbox_ca.h"

#include "network.h"

namespace uploader {

namespace {

constexpr char kHost[] = "content.dropboxapi.com";
constexpr size_t kHandoverBytes = 4096;
constexpr size_t kSendBytes = 4096;
constexpr uint32_t kStarvedMs = 10000;  // no data from the main loop
constexpr uint32_t kStalledMs = 30000;  // the network takes nothing

StreamBufferHandle_t handover = nullptr;
TaskHandle_t task = nullptr;
std::atomic<int> current{kIdle};
std::atomic<bool> givenUp{false};  // the main loop no longer wants this upload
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
  if (code == 401) dropbox::rejected();  // a new access token next time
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
  if (!net::online()) return finish(kFailed, "No Wi-Fi");
  String token;
  if (!dropbox::accessToken(token)) {
    return finish(kFailed, dropbox::linked() ? "No Dropbox access" : "Dropbox not linked");
  }

  WiFiClientSecure client;
  client.setCACert(kDropboxRoots);
  Serial.printf("upload: free memory %u, largest block %u\n", (unsigned)ESP.getFreeHeap(),
                (unsigned)ESP.getMaxAllocHeap());
  uint32_t began = millis();
  if (!client.connect(kHost, 443)) return finish(kFailed, "Dropbox not reachable");
  Serial.printf("upload: connected in %u ms\n", (unsigned)(millis() - began));
  // Given up: leaving here closes the connection, and Dropbox throws away a
  // file that stops short of the length it was told.
  if (givenUp.load()) return finish(kCancelled, "Cancelled");

  client.printf("POST /2/files/upload HTTP/1.1\r\n"
                "Host: %s\r\n"
                "Authorization: Bearer %s\r\n"
                "Dropbox-API-Arg: {\"path\":\"/%s\",\"mode\":\"add\",\"autorename\":true}\r\n"
                "Content-Type: application/octet-stream\r\n"
                "Content-Length: %u\r\n"
                "Connection: close\r\n\r\n",
                kHost, token.c_str(), fileName, fileSize);

  startedMs.store(millis());
  current.store(kSending);
  while (sent.load() < fileSize) {
    // (Waited for a little at a time, to notice being given up.)
    size_t n = 0;
    for (uint32_t waited = 0; n == 0 && waited < kStarvedMs && !givenUp.load(); waited += 100) {
      n = xStreamBufferReceive(handover, chunk, kSendBytes, pdMS_TO_TICKS(100));
    }
    if (givenUp.load()) return finish(kCancelled, "Cancelled");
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
      if (givenUp.load()) return finish(kCancelled, "Cancelled");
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
  net::start();
  for (;;) {
    // Wakes for an upload, and twice a second to keep Wi-Fi up (the device's
    // page needs it) and to exchange a linking code if one has come in.
    bool upload = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500)) > 0;
    net::keepUp();
    if (net::online()) dropbox::work();
    if (upload) sendOne();
  }
}

}  // namespace

void begin() {
  handover = xStreamBufferCreate(kHandoverBytes, 1);
  // The secure connection needs a deep stack. On core 0, with the Wi-Fi
  // stack; audio capture and the main loop are on core 1.
  xTaskCreatePinnedToCore(run, "upload", 12288, nullptr, 2, &task, 0);
}

bool configured() { return dropbox::configured(); }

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
  givenUp.store(false);
  xStreamBufferReset(handover);
  current.store(kConnecting);
  xTaskNotifyGive(task);
  return true;
}

State state() { return (State)current.load(); }

void cancel() {
  if (busy()) givenUp.store(true);
}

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
