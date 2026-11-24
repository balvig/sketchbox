// The screen and the three buttons.
//
// Three screens: TAPE (the recorder), SETUP (Wi-Fi, Dropbox and settings) and
// FILES (the takes on the card). The left and right buttons go to the screen
// before and after; the middle button acts on the screen that is showing. On
// SETUP it goes into the settings: left and right then move up and down, the
// middle button changes the marked setting, and holding it comes back out. A
// bar along the top always shows Wi-Fi, Dropbox and battery.
//
// Everything is drawn straight to the display, and only what has changed:
// there is no memory for an off-screen copy on a core without PSRAM.
#pragma once
#include <stdint.h>

namespace ui {

// What a button press asks of the recorder.
enum Action {
  kNothing,
  kArm,
  kGainUp,
  kGainDown,
  kThresholdUp,
  kThresholdDown,
  kVolumeUp,
  kVolumeDown,
  kMonitorSwitch,  // monitoring on if it is off, off if it is on
  kClearUploaded,  // delete the uploaded recordings from the card
  kClearWaiting,   // delete those not yet uploaded: they are gone for good
  kDeleteOne,      // delete one recording: chosen() says which
  kPlay,           // play one recording back: chosen() says which
  kStopPlaying,    // stop playing, if anything is
  kFormatCard,     // erase the card that cannot be read and format it
};

// What kind of thing the notice on TAPE is about: each has an icon.
enum Notice {
  kQuiet,      // nothing to say
  kSaved,      // a take was kept
  kSending,    // a take is on its way to Dropbox: shown with a progress bar
  kSent,       // it got there
  kSkipped,    // a take was too short to keep
  kRecovered,  // a take cut off by switching off was put right
  kProblem,    // something went wrong
  kCleared,    // something on the card was put right: it was formatted
};

// What the recorder is doing, as the screens show it.
struct Recorder {
  enum State { kOff, kReady, kRecording } state;
  bool cardReady;
  int takeNumber;      // of the take being recorded, or the next one
  uint32_t seconds;    // length of the take being recorded
  int level;           // input peak, 0 to 32767; in stereo, the left channel's
  bool clipped;
  int levelRight;      // in stereo only: the right channel's
  bool clippedRight;
  int threshold;       // the level that starts a take, same scale
  int gainDb;
  const char* notice;  // the last thing that happened, in a few words (22 letters at most)
  Notice noticeKind;
  int progress;        // percent, while noticeKind is kSending
  bool clearing;       // recordings are being deleted from the card
  int cleared;         // how many so far
  bool clearingWaiting;  // which: those not yet uploaded (true) or the uploaded ones
  bool cardUnreadable;   // a card is in the slot, but it cannot be read
  int cardAsked;         // goes up each time the screen should ask whether to format it
  bool formatting;       // it is about to be formatted: nothing moves until that is done
  int sending;           // the number of the recording being uploaded, 0 if none (progress says how far)
  bool stereo;           // takes are stereo (the cassette's label says which)
  uint32_t sampleRate;   // and their sample rate and bits, also for the label
  int bits;
  bool canPlay;          // this device can play recordings back (it needs PSRAM)
  int playing;           // the number of the recording being played back, 0 if none
  uint32_t playSeconds;  // how far into it
  int playLevel;         // how loud what is being played is just now: its peak, 0 to 32767
  int volumeDb;          // how loud the headphones are, or the built-in speaker while that is
                         // what sounds: 0 is the loudest, then -3, -6...
  bool monitorOn;        // the live input is played to the headphones (or the speaker)
};

void begin();

// The recording a kDeleteOne is about.
struct Chosen {
  int number;
  bool uploaded;
};
Chosen chosen();

// Call after M5.update(). Switches screens by itself.
Action buttons();

// The same, for a press that did not come from M5.update(): button 0, 1 or 2,
// pressed briefly or held.
Action press(int button, bool held);

// Call on every pass of the main loop.
void draw(const Recorder& recorder);

}  // namespace ui
