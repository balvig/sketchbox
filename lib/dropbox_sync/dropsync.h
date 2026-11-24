// Dropbox syncing for a device with an SD card: files that appear in the
// card's top folder are sent to the linked Dropbox app folder, oldest name
// first, and then moved to /sent on the card. A failed upload is tried again
// after 30 s, carrying on from where it got to. This header is all a
// firmware needs; see README.md here.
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
  // Optional. Called just before a file that has been sent is moved to
  // /sent: a firmware that has that file open (to play it, say) must close
  // it here, and can open it again in /sent afterwards.
  void (*moving)(const char* name);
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

// Gives up the upload under way, if there is one: Dropbox keeps nothing of
// the file (unless the last of it had just gone), and the file on the card
// is let go of at once and stays where it is. A firmware that wants it gone
// deletes it straight after; left there, it is found and sent again like
// any other. The `moving` hook is not called. busy() is false afterwards,
// and the next file is not started until the network has let this one go.
void cancel();

// One short line (26 letters at most) on the upload under way or how the last
// one ended; empty before the first.
const char* status();

// The file being sent, or the one sent last: its name without what follows
// the dot. Empty before the first. And whether the last upload to end failed
// (status() then says why; it is tried again later).
const char* fileName();
bool failed();

// What stands in the way of uploading, in a few words, or empty: the device
// needs putting on Wi-Fi, or linking to Dropbox, on its own page.
const char* hint();

// Where the device's page is (an IP address), empty while it has none.
const char* address();

// The device's page, for entering Wi-Fi details and linking to Dropbox, is
// served only when needed: on the setup hotspot, and while the device is not
// linked. pageShown() says whether it is, for showing its address().
bool pageShown();

// showPage(true) serves the page at other times too, until showPage(false):
// its front is for linking and unlinking Dropbox, and <address>/wifi is for
// changing the network.
void showPage(bool on);

// The user wants another Wi-Fi network. On the network: showPage(true). Off
// it: opens the setup hotspot, which takes a few seconds; settingUp() is true
// until setupMode() is. Once new details are saved on the page the device
// leaves the hotspot (or the network it was on) and joins that network by
// itself, without a restart; the page is then no longer shown.
void changeWifi();
bool settingUp();

// The user is done with changing the network, or does not want to after all:
// closes the setup hotspot, if it is open, and goes back to trying the stored
// network, if there is one.
void keepWifi();

// Forgets the Dropbox authorisation. The page is then served for linking.
void unlink();

// For a status display. online(): on the user's Wi-Fi. setupMode(): running
// the setup hotspot instead. networkName(): of the Wi-Fi network, or of the
// hotspot. signal(): in dBm, 0 when not online. linked(): to Dropbox.
// percent(): how much of the file being sent has gone, -1 when none is.
bool online();
bool setupMode();
const char* networkName();
int signal();
bool linked();
int percent();

}  // namespace dropsync
