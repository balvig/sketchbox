#include "uploader.h"

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <freertos/stream_buffer.h>

#include <atomic>

#include "dropbox.h"
#include "dropbox_ca.h"

#include "network.h"
#include "upload_session.h"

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

// ---- The session: what Dropbox has of the file so far ----
// Kept between tries at the same file (same name and size), so that a try
// that failed is carried on from the last piece Dropbox confirmed. Only in
// memory: after a restart the file starts again. Written by the network
// task, and by start() and cancel() while that task is idle.
char sessionId[200] = "";
char sessionFile[sizeof(fileName)] = "";
uint32_t sessionSize = 0;
uint32_t sessionOffset = 0;   // bytes Dropbox has confirmed
uint32_t startOffset = 0;     // where this try carries on from

void forgetSession() {
  sessionId[0] = 0;
  sessionOffset = 0;
}

// ---- One connection, used for call after call ----

bool connect(WiFiClientSecure& client) {
  client.stop();
  uint32_t began = millis();
  if (!client.connect(kHost, 443)) return false;
  Serial.printf("upload: connected in %u ms\n", (unsigned)(millis() - began));
  return true;
}

// Exactly `n` bytes of a reply's body, the first few hundred kept in `body`.
bool readBody(WiFiClientSecure& client, long n, String& body) {
  uint32_t last = millis();
  while (n > 0) {
    int c = client.read();
    if (c < 0) {
      if (!client.connected() || millis() - last > 5000) return false;
      delay(2);
      continue;
    }
    last = millis();
    --n;
    if (body.length() < 400) body += (char)c;
  }
  return true;
}

// Reads the whole of Dropbox's reply to one call, so that the connection can
// take the next: the status code (0 if there is no reply) and the start of
// the body. `reusable` says whether the connection is still good for another
// call; if not, it is made again.
int readReply(WiFiClientSecure& client, String& body, bool& reusable) {
  body = "";
  reusable = false;
  // readStringUntil only waits a second, so wait for the reply to start first.
  for (uint32_t waited = 0; waited < 30000 && client.connected() && !client.available(); waited += 20) {
    delay(20);
  }
  String status = client.readStringUntil('\n');
  status.trim();
  int code = status.length() > 12 ? status.substring(9, 12).toInt() : 0;
  if (!code) return 0;
  long length = -1;
  bool inChunks = false, closing = false;
  for (;;) {
    String header = client.readStringUntil('\n');
    header.trim();
    if (!header.length()) break;
    header.toLowerCase();
    if (header.startsWith("content-length:")) {
      length = header.substring(15).toInt();
    } else if (header.startsWith("transfer-encoding:") && header.indexOf("chunked") > 0) {
      inChunks = true;
    } else if (header.startsWith("connection:") && header.indexOf("close") > 0) {
      closing = true;
    }
  }
  bool whole = false;
  if (inChunks) {
    // Each part: its size in hex on a line, the bytes, an empty line; a part
    // of size 0 ends it.
    for (;;) {
      String sizeLine = client.readStringUntil('\n');
      sizeLine.trim();
      if (!sizeLine.length()) break;
      long part = strtol(sizeLine.c_str(), nullptr, 16);
      if (part == 0) {
        client.readStringUntil('\n');
        whole = true;
        break;
      }
      if (!readBody(client, part, body)) break;
      client.readStringUntil('\n');
    }
  } else if (length >= 0) {
    whole = readBody(client, length, body);
  } else {
    body = client.readString().substring(0, 400);  // until Dropbox hangs up
  }
  reusable = whole && !closing;
  if (code == 401) dropbox::rejected();  // a new access token next time
  if (code != 200) Serial.printf("upload: reply \"%s\": %s\n", status.c_str(), body.c_str());
  return code;
}

// The head of one call of the upload session, saying `length` bytes follow.
// (No "Connection: close": the connection carries the next call too.)
void sendHead(WiFiClientSecure& client, const String& token, const char* call, const char* argument,
              uint32_t length) {
  client.printf("POST /2/files/upload_session/%s HTTP/1.1\r\n"
                "Host: %s\r\n"
                "Authorization: Bearer %s\r\n"
                "Dropbox-API-Arg: %s\r\n"
                "Content-Type: application/octet-stream\r\n"
                "Content-Length: %u\r\n\r\n",
                call, kHost, token.c_str(), argument, length);
}

// How a call that Dropbox did not accept ends the try: the session is kept
// for the next one or not (upload_session.h), at the place Dropbox says it
// has got to if it says so.
void refused(int code, const String& reply) {
  int64_t right = upload_session::correctOffset(reply.c_str());
  if (!upload_session::carriesOn(code, reply.c_str())) {
    forgetSession();
  } else if (code == 409 && right >= 0 && right <= fileSize) {
    sessionOffset = (uint32_t)right;
  }
  if (code) return finish(kFailed, "Dropbox said %d", code);
  finish(kFailed, "No reply from Dropbox");
}

// The file goes as an upload session: start (which gives the session its
// id), one append for each piece of the file, and finish, which is when the
// file appears in Dropbox. All the data goes in the appends; start and
// finish carry none.
void sendOne() {
  static uint8_t chunk[kSendBytes];
  static char argument[420];
  if (!net::online()) return finish(kFailed, "No Wi-Fi");
  String token;
  if (!dropbox::accessToken(token)) {
    return finish(kFailed, dropbox::linked() ? "No Dropbox access" : "Dropbox not linked");
  }

  WiFiClientSecure client;
  client.setCACert(kDropboxRoots);
  Serial.printf("upload: free memory %u, largest block %u\n", (unsigned)ESP.getFreeHeap(),
                (unsigned)ESP.getMaxAllocHeap());
  if (!connect(client)) return finish(kFailed, "Dropbox not reachable");
  // Given up: leaving here closes the connection. A session that is never
  // finished leaves nothing in Dropbox.
  if (givenUp.load()) return finish(kCancelled, "Cancelled");

  String reply;
  bool reusable = true;
  int code = 0;
  if (!sessionId[0]) {
    sendHead(client, token, "start", "{\"close\":false}", 0);
    code = readReply(client, reply, reusable);
    if (code != 200) return refused(code, reply);
    if (!upload_session::id(reply.c_str(), sessionId, sizeof(sessionId))) {
      forgetSession();
      return finish(kFailed, "No session from Dropbox");
    }
    strlcpy(sessionFile, fileName, sizeof(sessionFile));
    sessionSize = fileSize;
    sessionOffset = 0;
  } else {
    Serial.printf("upload: carrying on at %u of %u bytes\n", (unsigned)sessionOffset, (unsigned)fileSize);
  }

  startedMs.store(millis());
  current.store(kSending);
  uint32_t offset = sessionOffset;
  while (offset < fileSize) {
    uint32_t piece = upload_session::piece(offset, fileSize);
    if (!reusable || !client.connected()) {
      if (!connect(client)) return finish(kFailed, "Connection lost");
    }
    snprintf(argument, sizeof(argument), "{\"cursor\":{\"session_id\":\"%s\",\"offset\":%u},\"close\":false}",
             sessionId, (unsigned)offset);
    sendHead(client, token, "append_v2", argument, piece);
    uint32_t left = piece;
    while (left > 0) {
      // (Waited for a little at a time, to notice being given up. Never more
      // than is left of this piece: what follows belongs to the next call.)
      size_t n = 0;
      size_t most = left < kSendBytes ? left : kSendBytes;
      for (uint32_t waited = 0; n == 0 && waited < kStarvedMs && !givenUp.load(); waited += 100) {
        n = xStreamBufferReceive(handover, chunk, most, pdMS_TO_TICKS(100));
      }
      if (givenUp.load()) {
        forgetSession();
        return finish(kCancelled, "Cancelled");
      }
      if (n == 0) return finish(kFailed, "Card gave no data");
      // A reply before the piece is through means Dropbox has refused it.
      if (client.available()) return refused(readReply(client, reply, reusable), reply);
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
        if (givenUp.load()) {
          forgetSession();
          return finish(kCancelled, "Cancelled");
        }
        if (w > 0) {
          done += w;
          lastProgress = millis();
        } else if (!client.connected() || millis() - lastProgress > kStalledMs) {
          // Dropbox hangs up early when it refuses the request; it says why first.
          if (client.available()) return refused(readReply(client, reply, reusable), reply);
          return finish(kFailed, "Connection lost");
        } else {
          delay(5);
        }
      }
      sent += n;
      left -= n;
    }
    code = readReply(client, reply, reusable);
    if (code != 200) return refused(code, reply);
    offset += piece;
    sessionOffset = offset;  // Dropbox has it: a later try carries on from here
  }
  uint32_t sendingMs = millis() - startedMs.load();

  if (!reusable || !client.connected()) {
    if (!connect(client)) return finish(kFailed, "Connection lost");
  }
  snprintf(argument, sizeof(argument),
           "{\"cursor\":{\"session_id\":\"%s\",\"offset\":%u},"
           "\"commit\":{\"path\":\"/%s\",\"mode\":\"add\",\"autorename\":true}}",
           sessionId, (unsigned)fileSize, fileName);
  sendHead(client, token, "finish", argument, 0);
  code = readReply(client, reply, reusable);
  if (code != 200) return refused(code, reply);
  forgetSession();
  uint32_t went = fileSize - startOffset;
  float seconds = sendingMs / 1000.0f;
  finish(kDone, "Sent %.1f MB at %d KB/s", fileSize / 1048576.0f,
         (int)(went / 1024.0f / (seconds > 0 ? seconds : 1)));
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
  // The same file as the last try, which got part of the way: carry on.
  if (!sessionId[0] || strcmp(sessionFile, name) != 0 || sessionSize != size) forgetSession();
  startOffset = sessionOffset;
  sent.store(startOffset);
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

uint32_t startsAt() { return startOffset; }

void cancel() {
  if (busy()) {
    givenUp.store(true);  // the network task forgets the session
  } else {
    forgetSession();
  }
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
