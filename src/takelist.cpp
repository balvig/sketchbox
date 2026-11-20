#include "takelist.h"

#include "take_name.h"
#include "wav_header.h"

#include <SD.h>

namespace takelist {

namespace {

constexpr uint32_t kHeaderSize = 44;  // a file this small holds no audio

// Two lists: the last complete reading, and the one being read into.
struct Reading {
  Take takes[kListed];
  int listed = 0;
  int all = 0, unsent = 0;
  uint64_t bytes = 0;
};
Reading readingsHeld[2];
int complete = 0;  // which of the two is the complete one
Reading& shown() { return readingsHeld[complete]; }
Reading& coming() { return readingsHeld[1 - complete]; }

bool stale = true;
bool busy = false;
bool inSent = false;  // which folder is being read
File folder;
uint32_t readings = 0;

// Keeps the list sorted, highest number first; the lowest falls off the end.
void add(const Take& take) {
  Reading& r = coming();
  int at = 0;
  while (at < r.listed && r.takes[at].number > take.number) ++at;
  if (at >= kListed) return;
  if (r.listed < kListed) ++r.listed;
  for (int i = r.listed - 1; i > at; --i) r.takes[i] = r.takes[i - 1];
  r.takes[at] = take;
}

void finish() {
  folder.close();
  busy = false;
  complete = 1 - complete;  // the new reading takes over, all at once
  ++readings;
}

}  // namespace

void refresh() { stale = true; }

void forget() {
  if (busy) folder.close();
  busy = false;
  stale = true;
}

void service(bool wanted) {
  if (!busy) {
    if (!stale || !wanted) return;
    stale = false;
    busy = true;
    inSent = false;
    Reading& r = coming();
    r.listed = r.all = r.unsent = 0;
    r.bytes = 0;
    folder = SD.open("/");
    if (!folder) finish();
    return;
  }
  File file = folder.openNextFile();
  if (!file) {
    folder.close();
    if (inSent) return finish();
    inSent = true;
    folder = SD.open("/sent");
    if (!folder) finish();
    return;
  }
  const char* name = file.name();
  if (name[0] == '/') ++name;
  int number = take_name::number(name);
  // The file open for the next take is still empty and is left out.
  if (!file.isDirectory() && number > 0 && file.size() > kHeaderSize) {
    // Its header says how much of the file is a second: mono and stereo
    // takes may both be on the card. Left without a header (switched off
    // while recording, or being recorded now): taken for mono.
    uint8_t start[32] = {};
    uint32_t aSecond = file.read(start, sizeof(start)) == sizeof(start) ? wav::bytesPerSecond(start) : 0;
    if (aSecond == 0) aSecond = 88200;
    uint32_t seconds = (file.size() - kHeaderSize) / aSecond;
    Take take;
    take.number = number;
    take.seconds = seconds > 32767 ? 32767 : seconds;
    take.sent = inSent;
    add(take);
    Reading& r = coming();
    ++r.all;
    if (!inSent) ++r.unsent;
    r.bytes += file.size();
  }
  file.close();
}

bool reading() { return busy || stale; }

int count() { return shown().listed; }

const Take& at(int index) { return shown().takes[index]; }

int total() { return shown().all; }

int waiting() { return shown().unsent; }

uint32_t megabytes() { return (shown().bytes + 524288) >> 20; }

uint32_t version() { return readings; }

}  // namespace takelist
