// The screens, run on a computer instead of the device: the real src/ui.cpp
// and the real display library, with made-up Wi-Fi, Dropbox, card and
// recorder behind them. For trying out layouts without flashing.
//
//   pio run -e sim                        build
//   .pio/build/sim/program                a window; keys below
//   .pio/build/sim/program shots [dir]    every picture in kScenes, as PNGs
//
// Keys in the window: left, down, right are the three buttons; up holds the
// middle one. W Wi-Fi (on, reconnecting, hotspot), D Dropbox linked, U an
// upload, R recorder (ready, recording, off), C card, G gain, T how many
// takes, B battery, S saves a picture.
//
// What it cannot show: the real panel's colours and brightness, how the
// buttons feel, and anything the real Wi-Fi, Dropbox or card code does.
#include <M5Unified.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

#include "dropsync.h"
#include "takelist.h"
#include "ui.h"

sim::Device M5;

namespace sim {

uint32_t clockMs = 100000;

// ---- The made-up world behind the screens ----

enum Wifi { kOnline, kReconnecting, kHotspot, kOpening };
int wifi = kOnline;
uint32_t openingAt = 0;
bool linked = true;
int percent = -1;  // of an upload; -1: none
bool pageWanted = false;
const char* syncStatus = "Sent sketch011.wav";
int takes = 11;
uint32_t listVersion = 1;  // goes up when the made-up card changes, as a new reading would
bool allUploaded = false;
std::vector<int> gone;  // the numbers of recordings deleted from the made-up card
extern ui::Recorder recorder;
void say(ui::Notice kind, const char* words);
ui::Recorder recorder = {ui::Recorder::kReady, true, 12, 0, 0, false, 0, false, 1310, 0, "", ui::kQuiet, 0, false, 0, false};
// As a fresh device has it: monitoring on.
const bool soundSettings = (recorder.monitorOn = true);
bool sound = false;  // a made-up signal on the input
int playingNumber = 0;       // the made-up recording being played back
uint32_t playingSince = 0, playingLength = 1;
uint32_t formatAt = 0;  // when the made-up formatting began (it takes 6 s)

void say(ui::Notice kind, const char* words) {
  recorder.noticeKind = kind;
  recorder.notice = words;
}

void tick(uint32_t ms) {
  clockMs += ms;
  // The hotspot takes a few seconds to open.
  if (wifi == kOpening && clockMs - openingAt > 3000) wifi = kHotspot;
  if (percent >= 0) {
    percent = (clockMs / 300) % 101;
    say(ui::kSending, "sketch010");
    recorder.progress = percent;
  }
  // The oldest of the two that are waiting goes first, as on the device.
  recorder.sending = percent >= 0 && !allUploaded && takes >= 2 ? takes - 1 : 0;
  if (recorder.state == ui::Recorder::kRecording) recorder.seconds = 754 + (clockMs - 100000) / 1000;
  if (recorder.formatting && clockMs - formatAt > 6000) {
    recorder.formatting = recorder.cardUnreadable = false;
    recorder.cardReady = true;
    say(ui::kCleared, "Card formatted");
  }
  // Something like music: a level that wanders.
  float wander = 0.5f + 0.5f * sinf(clockMs / 130.0f) * sinf(clockMs / 47.0f);
  // Playing back: it gets further by itself, and stops at the end.
  recorder.canPlay = true;
  uint32_t playedMs = clockMs - playingSince;
  if (playingNumber && playedMs >= playingLength * 1000) playingNumber = 0;
  recorder.playing = playingNumber;
  recorder.playSeconds = playingNumber ? playedMs / 1000 : 0;
  recorder.playLevel = playingNumber ? (int)(60 + 30000 * wander * wander * (0.6f + 0.4f * sinf(clockMs / 900.0f))) : 0;
  // As on the devices: 24 bits go with stereo (the Fire), 16 with mono.
  recorder.sampleRate = 48000;
  recorder.bits = recorder.stereo ? 24 : 16;
  bool heard = sound || recorder.state == ui::Recorder::kRecording;
  recorder.level = heard ? (int)(2000 + 20000 * wander) : 40;
  // The other channel in stereo: quieter, and wandering by itself.
  float other = 0.5f + 0.5f * sinf(clockMs / 90.0f) * sinf(clockMs / 61.0f);
  recorder.levelRight = heard ? (int)(600 + 6000 * other) : 40;
}

}  // namespace sim

// ---- What the screens ask of the Dropbox library ----

namespace dropsync {
void begin(const Settings&) {}
void service() {}
void lookNow() {}
bool busy() { return sim::percent >= 0; }
const char* status() { return sim::syncStatus; }
const char* hint() { return ""; }
const char* address() {
  return sim::wifi == sim::kOnline ? "192.168.1.50" : sim::wifi == sim::kHotspot ? "192.168.4.1" : "";
}
bool pageShown() { return sim::pageWanted || !sim::linked || sim::wifi == sim::kHotspot; }
void showPage(bool on) { sim::pageWanted = on; }
void changeWifi() {
  if (sim::wifi == sim::kOnline) {
    sim::pageWanted = true;
  } else if (sim::wifi != sim::kHotspot) {
    sim::wifi = sim::kOpening;
    sim::openingAt = sim::clockMs;
  }
}
bool settingUp() { return sim::wifi == sim::kOpening; }
void keepWifi() {
  if (sim::wifi == sim::kHotspot || sim::wifi == sim::kOpening) sim::wifi = sim::kReconnecting;
}
void unlink() { sim::linked = false; }
bool online() { return sim::wifi == sim::kOnline; }
bool setupMode() { return sim::wifi == sim::kHotspot; }
const char* networkName() { return sim::wifi == sim::kHotspot ? "Sketchbox-M5" : "HomeNetwork"; }
int signal() { return online() ? -52 : 0; }
bool linked() { return sim::linked; }
int percent() { return sim::percent; }
}  // namespace dropsync

// ---- ... and of the list of takes on the card ----

namespace takelist {
namespace {
// The made-up card: recordings 1 to sim::takes, less those deleted, the two
// newest still waiting. Made again whenever sim::listVersion goes up.
std::vector<Take> made;
uint32_t madeVersion = 0;
int madeWaiting = 0;
void make() {
  if (madeVersion == sim::listVersion) return;
  madeVersion = sim::listVersion;
  made.clear();
  madeWaiting = 0;
  for (int number = sim::takes; number >= 1; --number) {  // newest first
    if (std::find(sim::gone.begin(), sim::gone.end(), number) != sim::gone.end()) continue;
    Take take;
    take.number = number;
    take.sent = sim::allUploaded || number <= sim::takes - 2;
    take.seconds = 7 + (number * 37) % 200;
    if (!take.sent) ++madeWaiting;
    made.push_back(take);
  }
}
}  // namespace
void refresh() {}
void service(bool) {}
bool reading() { return false; }
int count() {
  make();
  return min((int)made.size(), (int)kListed);
}
const Take& at(int index) {
  make();
  return made[index];
}
int total() {
  make();
  return made.size();
}
int waiting() {
  make();
  return madeWaiting;
}
uint32_t megabytes() { return total() * 4; }
uint32_t version() { return sim::listVersion; }
}  // namespace takelist

namespace sim {

// What the recorder does with what the screens ask for.
void act(ui::Action action) {
  switch (action) {
    case ui::kClearUploaded:
    case ui::kClearWaiting:
      if (action == ui::kClearWaiting) percent = -1;  // the one being uploaded goes too, and its upload with it
      for (int i = 0; i < takelist::total(); ++i) {
        if ((takelist::at(i).sent != 0) == (action == ui::kClearUploaded)) gone.push_back(takelist::at(i).number);
      }
      ++listVersion;
      break;
    case ui::kPlay:
      playingNumber = ui::chosen().number;
      playingSince = clockMs;
      playingLength = 1;
      for (int i = 0; i < takelist::count(); ++i) {
        if (takelist::at(i).number == playingNumber) playingLength = takelist::at(i).seconds ? takelist::at(i).seconds : 1;
      }
      break;
    case ui::kStopPlaying:
      playingNumber = 0;
      break;
    case ui::kDeleteOne:
      if (ui::chosen().number == recorder.sending) percent = -1;  // deleting it gives its upload up
      gone.push_back(ui::chosen().number);
      ++listVersion;
      break;
    case ui::kArm:
      // With a card that cannot be read, the press brings the question back.
      if (recorder.cardUnreadable) {
        ++recorder.cardAsked;
        break;
      }
      recorder.state = recorder.state == ui::Recorder::kOff ? ui::Recorder::kReady : ui::Recorder::kOff;
      break;
    case ui::kFormatCard:
      recorder.formatting = true;
      formatAt = clockMs;
      break;
    case ui::kGainUp:
      recorder.gainDb = min(recorder.gainDb + 6, 24);
      break;
    case ui::kGainDown:
      recorder.gainDb = max(recorder.gainDb - 6, 0);
      break;
    case ui::kThresholdUp:
      recorder.threshold = min(recorder.threshold * 3 / 2, 3932);
      break;
    case ui::kThresholdDown:
      recorder.threshold = max(recorder.threshold * 2 / 3, 655);
      break;
    case ui::kVolumeUp:
      recorder.volumeDb = min(recorder.volumeDb + 3, 0);
      break;
    case ui::kVolumeDown:
      recorder.volumeDb = max(recorder.volumeDb - 3, -30);
      break;
    case ui::kMonitorSwitch:
      recorder.monitorOn = !recorder.monitorOn;
      break;
    default:
      break;
  }
}

void frames(int count) {
  for (int i = 0; i < count; ++i) {
    tick(20);
    ui::draw(recorder);
  }
}

bool savePicture(const std::string& path) {
  size_t length = 0;
  void* png = M5.Display.createPng(&length, 0, 0, 320, 240);
  if (!png) return false;
  FILE* file = fopen(path.c_str(), "wb");
  bool ok = file && fwrite(png, 1, length, file) == length;
  if (file) fclose(file);
  free(png);
  return ok;
}

// ---- Pictures: a starting state, then button presses ----

struct Scene {
  const char* name;
  void (*arrange)();   // changes to the made-up world, or nullptr
  const char* presses;  // a, b, c: the buttons; h: hold the middle one; w: wait 4 s; n: a new notice; k: one more deleted; l: the card has been read
};

const Scene kScenes[] = {
    {"tape", nullptr, ""},
    {"tape-recording", [] { recorder.state = ui::Recorder::kRecording; }, ""},
    {"tape-off", [] { recorder.state = ui::Recorder::kOff; }, ""},
    {"tape-gain", [] { recorder.gainDb = 12; sound = true; }, ""},
    {"tape-stereo", [] { recorder.stereo = true; }, ""},
    {"tape-stereo-gain", [] { recorder.stereo = true; recorder.gainDb = 12; sound = true; }, ""},
    {"tape-stereo-recording", [] { recorder.stereo = true; recorder.state = ui::Recorder::kRecording; }, ""},
    {"tape-stereo-clipped", [] { recorder.stereo = true; sound = true; recorder.clippedRight = true; }, ""},
    {"tape-stereo-sending", [] { recorder.stereo = true; percent = 0; }, ""},
    {"tape-stereo-saved", [] { recorder.stereo = true; say(ui::kSaved, "sketch011 saved"); }, ""},
    {"tape-saved", [] { say(ui::kSaved, "sketch011 saved"); }, ""},
    {"tape-sent", [] { say(ui::kSaved, "sketch011 saved"); }, "n"},
    {"tape-too-short", [] { say(ui::kSkipped, "Too short"); }, ""},
    {"tape-recovered", [] { say(ui::kRecovered, "sketch012 recovered"); }, ""},
    {"tape-upload-failed", [] { say(ui::kProblem, "No reply from Dropbox"); }, ""},
    {"tape-no-card", [] { recorder.cardReady = false; }, ""},
    {"tape-offline-unlinked", [] { wifi = kReconnecting; linked = false; }, ""},
    {"tape-sending", [] { percent = 0; M5.Power.level = 40; }, ""},
    {"tape-charging", [] { M5.Power.level = 50; M5.Power.charging = true; }, ""},
    {"tape-charging-empty", [] { M5.Power.level = 0; M5.Power.charging = true; }, ""},
    {"setup", nullptr, "c"},
    {"setup-menu", nullptr, "cbc"},
    {"setup-gain-picked", nullptr, "cbccbc"},
    {"setup-threshold-picked", nullptr, "cbcccb"},
    {"setup-monitoring-picked", nullptr, "cbccccb"},
    {"setup-monitoring-off", nullptr, "cbccccbc"},
    {"setup-volume-picked", nullptr, "cbcccccbaa"},
    {"setup-colour-picked", nullptr, "cbccccccbc"},
    {"setup-reconnecting", [] { wifi = kReconnecting; }, "c"},
    {"setup-problem", [] { say(ui::kProblem, "No reply from Dropbox"); }, "c"},
    {"setup-unlinked", [] { linked = false; syncStatus = ""; }, "c"},
    {"setup-sending", [] { percent = 0; syncStatus = "Upload 43%  262 KB/s"; }, "c"},
    {"code-change-wifi", nullptr, "cbb"},
    {"code-opening-hotspot", [] { wifi = kReconnecting; }, "cbb"},
    {"code-hotspot", [] { wifi = kReconnecting; }, "cbbw"},
    {"code-hotspot-backed-out", [] { wifi = kReconnecting; }, "cbbwb"},
    {"code-link-dropbox", [] { linked = false; syncStatus = ""; }, "cbcb"},
    {"code-dropbox-linked", nullptr, "cbcb"},
    {"files", nullptr, "a"},
    {"files-in-list", nullptr, "ab"},
    {"files-on-sketch", nullptr, "abc"},
    {"files-problem", [] { say(ui::kProblem, "In use: not deleted"); }, "ab"},
    {"files-on-not-uploaded", nullptr, "aba"},
    {"files-on-uploaded", nullptr, "abcc"},
    {"files-sketch", nullptr, "abcb"},
    {"files-sketch-playing", nullptr, "abcbc"},
    {"files-sketch-playing-further", nullptr, "abcbcww"},
    {"files-sketch-played-to-the-end", nullptr, "abbcwwww"},
    {"files-sketch-stopped", nullptr, "abcbcwc"},
    {"files-sketch-while-recording", [] { recorder.state = ui::Recorder::kRecording; }, "abcbc"},
    {"files-delete-one", nullptr, "abcba"},
    {"files-delete-one-uploaded", nullptr, "abcccba"},
    {"files-delete-one-no", nullptr, "abcbaa"},
    {"files-one-deleted", nullptr, "abcbac"},
    {"files-scrolled", nullptr, "abccccccccc"},
    {"files-sending", [] { percent = 0; }, "a"},
    {"files-sending-further", [] { percent = 0; }, "awww"},
    {"files-sending-marked", [] { percent = 0; }, "abc"},
    {"files-sketch-uploading", [] { percent = 0; }, "abcb"},
    {"files-sketch-uploading-playing", [] { percent = 0; }, "abcbc"},
    {"files-sketch-uploading-delete", [] { percent = 0; }, "abcba"},
    {"files-sketch-uploading-deleted", [] { percent = 0; }, "abcbac"},
    {"files-all-uploaded", [] { allUploaded = true; }, "ab"},
    {"files-hundreds", [] { takes = 340; }, "a"},
    {"files-hundreds-end", [] { takes = 340; }, "abaa"},
    {"files-few", [] { takes = 3; }, "a"},
    {"files-empty", [] { takes = 0; }, "a"},
    {"files-reading", [] { takes = 0; listVersion = 0; }, "a"},
    {"files-reading-then-empty", [] { takes = 0; listVersion = 0; }, "awl"},
    {"files-reading-then-list", [] { listVersion = 0; }, "awl"},
    {"files-all-deleted", [] { takes = 3; allUploaded = true; }, "ababc"},
    {"files-clear", nullptr, "abccb"},
    {"files-clear-waiting", nullptr, "abab"},
    {"files-waiting-cleared", nullptr, "ababc"},
    {"files-cleared", nullptr, "abccbc"},
    {"files-clearing", [] { recorder.clearing = true; recorder.cleared = 4; }, "a"},
    {"files-clearing-10-to-9", [] { takes = 12; recorder.clearing = true; }, "ak"},
    {"files-clearing-2-to-1", [] { takes = 4; recorder.clearing = true; }, "ak"},
    {"files-clearing-waiting", [] { recorder.clearing = true; recorder.clearingWaiting = true; recorder.cleared = 1; }, "a"},
    // A card that cannot be read is put in: the question comes up by itself.
    {"card-question", nullptr, "q"},
    {"card-question-over-files", nullptr, "aq"},
    {"card-question-no", nullptr, "qwa"},
    {"card-formatting", nullptr, "qwc"},
    {"card-formatted", nullptr, "qwcww"},
};

void press(char key) {
  if (key == 'a') act(ui::press(0, false));
  if (key == 'b') act(ui::press(1, false));
  if (key == 'c') act(ui::press(2, false));
  if (key == 'h') act(ui::press(1, true));
  if (key == 'l') ++listVersion;  // the card has been read (again)
  if (key == 'q') {  // a card that cannot be read is put in
    recorder.cardReady = false;
    recorder.cardUnreadable = true;
    ++recorder.cardAsked;
  }
  if (key == 'k') ++recorder.cleared;  // one more recording deleted, during a countdown
  if (key == 'n') {  // the notice changes: the old one slides away, the new one in
    say(ui::kSent, "sketch011 uploaded");
    return;
  }
  frames(key == 'w' ? 200 : 10);
}

int shoot(const Scene& scene, const std::string& folder) {
  if (scene.arrange) scene.arrange();
  ui::begin();
  frames(10);
  for (const char* key = scene.presses; *key; ++key) press(*key);
  // SIM_FRAMES=n: stop after n frames (of 20 ms) instead, to catch something moving.
  frames(getenv("SIM_FRAMES") ? atoi(getenv("SIM_FRAMES")) : 150);
  std::string path = folder + "/" + scene.name + ".png";
  bool ok = savePicture(path);
  printf("%s %s\n", ok ? "saved" : "FAILED", path.c_str());
  return ok ? 0 : 1;
}

// ---- The window ----

int live(bool* running) {
  ui::begin();
  const uint8_t* keys = SDL_GetKeyboardState(nullptr);
  static const SDL_Scancode kWatched[] = {
      SDL_SCANCODE_LEFT, SDL_SCANCODE_DOWN, SDL_SCANCODE_RIGHT, SDL_SCANCODE_UP, SDL_SCANCODE_W,
      SDL_SCANCODE_D,    SDL_SCANCODE_U,    SDL_SCANCODE_R,     SDL_SCANCODE_C,  SDL_SCANCODE_G,
      SDL_SCANCODE_T,    SDL_SCANCODE_B,    SDL_SCANCODE_S,
  };
  bool was[sizeof(kWatched) / sizeof(kWatched[0])] = {};
  int pictures = 0;
  while (*running) {
    for (size_t i = 0; i < sizeof(was); ++i) {
      bool down = keys[kWatched[i]];
      bool pressed = down && !was[i];
      was[i] = down;
      if (!pressed) continue;
      switch (kWatched[i]) {
        case SDL_SCANCODE_LEFT: act(ui::press(0, false)); break;
        case SDL_SCANCODE_DOWN: act(ui::press(1, false)); break;
        case SDL_SCANCODE_RIGHT: act(ui::press(2, false)); break;
        case SDL_SCANCODE_UP: act(ui::press(1, true)); break;
        case SDL_SCANCODE_W: wifi = wifi == kOnline ? kReconnecting : wifi == kReconnecting ? kHotspot : kOnline; break;
        case SDL_SCANCODE_D: linked = !linked; break;
        case SDL_SCANCODE_U: percent = percent < 0 ? 0 : -1; break;
        case SDL_SCANCODE_R:
          recorder.state = recorder.state == ui::Recorder::kReady ? ui::Recorder::kRecording
                           : recorder.state == ui::Recorder::kRecording ? ui::Recorder::kOff
                           : ui::Recorder::kReady;
          break;
        case SDL_SCANCODE_C:  // in and read, none, in but cannot be read
          if (recorder.cardReady) {
            recorder.cardReady = false;
          } else if (!recorder.cardUnreadable) {
            recorder.cardUnreadable = true;
            ++recorder.cardAsked;
          } else {
            recorder.cardUnreadable = false;
            recorder.cardReady = true;
          }
          break;
        case SDL_SCANCODE_G: recorder.gainDb = (recorder.gainDb + 6) % 30; break;
        case SDL_SCANCODE_T:
          takes = takes == 11 ? 340 : takes == 340 ? 3 : takes == 3 ? 0 : 11;
          ++listVersion;
          break;
        case SDL_SCANCODE_B:
          M5.Power.level = M5.Power.level > 20 ? M5.Power.level - 25 : 100;
          M5.Power.charging = M5.Power.level == 100 && !M5.Power.charging;
          break;
        case SDL_SCANCODE_S: {
          char name[40];
          snprintf(name, sizeof(name), "sim-picture-%d.png", ++pictures);
          printf("%s %s\n", savePicture(name) ? "saved" : "FAILED", name);
          break;
        }
        default: break;
      }
    }
    frames(1);
    SDL_Delay(20);
  }
  return 0;
}

std::string folder = "sim/shots";
const Scene* scene = nullptr;

int run(bool* running) {
  M5.Display.init();
  if (!scene) return live(running);
  int result = shoot(*scene, folder);
  fflush(stdout);
  // One picture per run: the screens keep their state in statics. Straight
  // out, without the usual tidying up: that runs while the window's own
  // thread is still going, and now and then crashed, failing the build.
  _exit(result);
}

}  // namespace sim

int main(int argc, char** argv) {
  if (argc >= 2 && strcmp(argv[1], "shots") == 0) {
    // Every scene, each in a run of its own, so that each starts afresh.
    std::string folder = argc >= 3 ? argv[2] : sim::folder;
    mkdir(folder.c_str(), 0755);
    int failed = 0;
    for (const sim::Scene& scene : sim::kScenes) {
      std::string command = std::string("'") + argv[0] + "' shot " + scene.name + " '" + folder + "'";
      failed += system(command.c_str()) != 0;
    }
    return failed;
  }
  if (argc >= 3 && strcmp(argv[1], "shot") == 0) {
    for (const sim::Scene& scene : sim::kScenes) {
      if (strcmp(scene.name, argv[2]) == 0) sim::scene = &scene;
    }
    if (!sim::scene) {
      fprintf(stderr, "no scene called %s\n", argv[2]);
      return 2;
    }
    if (argc >= 4) sim::folder = argv[3];
    setenv("SDL_VIDEODRIVER", "dummy", 1);  // no window for a picture
  }
  return lgfx::Panel_sdl::main(sim::run, 0);
}
