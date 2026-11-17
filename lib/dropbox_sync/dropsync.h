// Dropbox syncing for a device with an SD card: files that appear in the
// card's top folder are sent to the linked Dropbox app folder, oldest name
// first, and then moved to /sent on the card. A failed upload is tried again
// after 30 s. This header is all a firmware needs; see README.md here.
//
// Everything is called from the main loop, which must also be the only user
// of the SD card (it usually shares its SPI bus with the display). The
// network runs in a task of its own that never touches the card.
#pragma once
#include <stdint.h>

namespace dropsync {

struct Settings {
  // The Dropbox app's "App key" (not its secret). Empty: nothing is sent.
  const char* appKey;
  // Shown as the page's heading and used as the setup hotspot's name.
  const char* deviceName;
  // Says whether a file in the card's top folder is ready to be sent: the
  // right kind of file, complete, and not open for writing.
  bool (*ready)(const char* name, uint32_t size);
};

// Call once from setup(), after the card is mounted (or not: it is checked
// again on every look).
void begin(const Settings& settings);

// Call on every pass of the main loop. Does a little work at a time.
void service();

// A file has just been finished: look for it now, not at the next interval.
void lookNow();

// True while a file is being sent.
bool busy();

// One short line (26 letters at most) on the upload under way or how the last
// one ended; empty before the first.
const char* status();

// What stands in the way of uploading, in a few words, or empty: the device
// needs putting on Wi-Fi, or linking to Dropbox, on its own page.
const char* hint();

// Where the device's page is (an IP address), empty while it has none.
const char* address();

// True once new Wi-Fi details were saved on the page: finish what is going on
// and restart the device (ESP.restart()).
bool restartWanted();

}  // namespace dropsync
