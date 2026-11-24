#include "dropsync.h"

#include <Arduino.h>
#include <SD.h>
#include <WiFi.h>

#include "dropbox.h"
#include "network.h"
#include "portal.h"
#include "uploader.h"

namespace dropsync {

namespace {

constexpr uint32_t kLookEveryMs = 5000;
constexpr uint32_t kRetryMs = 30000;  // as on the Pi Sketchbox
constexpr char kSentFolder[] = "/sent";

Settings settings = {};
File outgoing;  // the file being sent
char outgoingPath[40] = "";
uint32_t outgoingLeft = 0;
uint32_t lookAt = 0;  // when to look for the next file
char line[27] = "";
char sendingName[16] = "";  // the file being sent or sent last, without its ending
bool lastFailed = false;
int percentSent = -1;  // of the file being sent; -1 when none is

// Finds the ready file with the name that sorts first.
bool findNext(char* path, size_t size) {
  File root = SD.open("/");
  if (!root) return false;
  char first[sizeof(outgoingPath) - 1] = "";
  for (File file = root.openNextFile(); file; file = root.openNextFile()) {
    const char* name = file.name();
    if (name[0] == '/') ++name;
    if (!file.isDirectory() && strlen(name) < sizeof(first) && settings.ready(name, file.size()) &&
        (!first[0] || strcmp(name, first) < 0)) {
      strcpy(first, name);
    }
    file.close();
  }
  root.close();
  if (!first[0]) return false;
  snprintf(path, size, "/%s", first);
  return true;
}

void startNext() {
  if (!uploader::configured() || !dropbox::linked() || !net::online()) return;
  if (uploader::busy() || outgoing) return;
  if ((int32_t)(millis() - lookAt) < 0) return;
  lookAt = millis() + kLookEveryMs;
  if (!findNext(outgoingPath, sizeof(outgoingPath))) return;
  outgoing = SD.open(outgoingPath, FILE_READ);
  if (!outgoing) return;
  outgoingLeft = outgoing.size();
  if (!uploader::start(outgoingPath + 1, outgoingLeft)) {
    outgoing.close();
    return;
  }
  // A try that failed part of the way is carried on: Dropbox has the start.
  uint32_t from = uploader::startsAt();
  if (from && outgoing.seek(from)) {
    outgoingLeft -= from;
  } else if (from) {
    cancel();
  }
}

// Hands the next part of the file to the uploader, a little per call so the
// rest of the main loop carries on, and deals with the outcome.
void carryOn() {
  static uint8_t chunk[2048];
  if (!outgoing) return;
  if (uploader::busy()) {
    for (int reads = 0; reads < 4 && outgoingLeft > 0 && uploader::room() >= sizeof(chunk); ++reads) {
      size_t n = outgoing.read(chunk, min((uint32_t)sizeof(chunk), outgoingLeft));
      if (n == 0) break;
      uploader::feed(chunk, n);
      outgoingLeft -= n;
    }
    uint32_t total = outgoing.size();
    uint32_t ms = uploader::elapsedMs();
    percentSent = uploader::sentBytes() * 100ull / (total ? total : 1);
    // "Sending take011 35%": the file's name without what follows the dot.
    const char* name = outgoingPath + 1;
    const char* dot = strrchr(name, '.');
    int length = min((int)(dot ? dot - name : strlen(name)), 13);
    snprintf(sendingName, sizeof(sendingName), "%.*s", length, name);
    if (uploader::state() == uploader::kConnecting) {
      snprintf(line, sizeof(line), "Sending %.*s...", length, name);
    } else {
      snprintf(line, sizeof(line), "Sending %.*s %d%%", length, name, percentSent);
    }
    (void)ms;
    return;
  }
  outgoing.close();
  percentSent = -1;
  lastFailed = uploader::state() != uploader::kDone;
  if (lastFailed) {
    strlcpy(line, uploader::result(), sizeof(line));
    lookAt = millis() + kRetryMs;
    return;
  }
  // Dropbox has it: move it out of the way, so it is not sent again.
  char sent[sizeof(outgoingPath) + sizeof(kSentFolder)];
  snprintf(sent, sizeof(sent), "%s%s", kSentFolder, outgoingPath);
  if (!SD.exists(kSentFolder)) SD.mkdir(kSentFolder);
  if (SD.exists(sent)) SD.remove(sent);
  if (settings.moving) settings.moving(outgoingPath + 1);  // nobody may have it open
  if (!SD.rename(outgoingPath, sent)) {
    Serial.printf("%s: sent, but could not be moved to %s; deleted instead\n", outgoingPath + 1,
                  kSentFolder);
    SD.remove(outgoingPath);
  }
  snprintf(line, sizeof(line), "Sent %.20s", outgoingPath + 1);
  lookAt = millis();  // on to the next one
}

}  // namespace

void begin(const Settings& given) {
  settings = given;
  net::setName(settings.deviceName);
  dropbox::begin(settings.appKey);
  uploader::begin();
}

void service() {
  startNext();
  carryOn();
  portal::handle();
}

void lookNow() { lookAt = millis(); }

void cancel() {
  if (!outgoing) return;
  uploader::cancel();
  outgoing.close();
  percentSent = -1;
  lastFailed = false;
  snprintf(line, sizeof(line), "Cancelled %.16s", outgoingPath + 1);
  lookAt = millis();  // on to the next one, once the uploader has let go
}

bool busy() { return outgoing; }

const char* status() { return line; }

const char* fileName() { return sendingName; }

bool failed() { return lastFailed; }

const char* hint() {
  static char text[27];
  if (net::setupMode()) {
    snprintf(text, sizeof(text), "Wi-Fi: join %.13s", net::name());
    return text;
  }
  if (uploader::configured() && !dropbox::linked() && net::online()) return "Dropbox: link at address";
  return "";
}

const char* address() {
  static char text[16];
  strlcpy(text, net::address().c_str(), sizeof(text));
  return text;
}

void changeWifi() {
  if (net::online()) {
    portal::show(true);
  } else {
    net::openSetup();
  }
}

bool settingUp() { return net::setupOpening(); }

void keepWifi() { net::closeSetup(); }

void unlink() { dropbox::unlink(); }

bool online() { return net::online(); }

bool setupMode() { return net::setupMode(); }

const char* networkName() {
  static char text[33];
  strlcpy(text, net::setupMode() ? net::name() : net::storedName().c_str(), sizeof(text));
  return text;
}

int signal() { return net::online() ? WiFi.RSSI() : 0; }

bool linked() { return dropbox::linked(); }

int percent() { return percentSent; }

void showPage(bool on) { portal::show(on); }

bool pageShown() { return portal::shown(); }

}  // namespace dropsync
