#include "takelist.h"

#include <SD.h>

namespace takelist {

namespace {

constexpr uint32_t kHeaderSize = 44;  // a file this small holds no audio

Take takes[kListed];
int listed = 0;
int all = 0, unsent = 0;
uint64_t bytes = 0;
bool stale = true;
bool busy = false;
bool inSent = false;  // which folder is being read
File folder;
uint32_t readings = 0;

// Keeps the list sorted, highest number first; the lowest falls off the end.
void add(const Take& take) {
  int at = 0;
  while (at < listed && takes[at].number > take.number) ++at;
  if (at >= kListed) return;
  if (listed < kListed) ++listed;
  for (int i = listed - 1; i > at; --i) takes[i] = takes[i - 1];
  takes[at] = take;
}

void finish() {
  folder.close();
  busy = false;
  ++readings;
}

}  // namespace

void refresh() { stale = true; }

void service(bool wanted) {
  if (!busy) {
    if (!stale || !wanted) return;
    stale = false;
    busy = true;
    inSent = false;
    listed = all = unsent = 0;
    bytes = 0;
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
  size_t length = strlen(name);
  // The file open for the next take is still empty and is left out.
  if (!file.isDirectory() && length > 8 && strncmp(name, "take", 4) == 0 &&
      strcmp(name + length - 4, ".wav") == 0 && file.size() > kHeaderSize) {
    add({(uint16_t)atoi(name + 4), inSent, (uint32_t)file.size()});
    ++all;
    if (!inSent) ++unsent;
    bytes += file.size();
  }
  file.close();
}

bool reading() { return busy || stale; }

int count() { return listed; }

const Take& at(int index) { return takes[index]; }

int total() { return all; }

int waiting() { return unsent; }

uint32_t megabytes() { return (bytes + 524288) >> 20; }

uint32_t version() { return readings; }

}  // namespace takelist
