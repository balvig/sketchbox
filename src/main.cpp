// Sketchbox on an M5Stack core with Module Audio: a recorder that starts a
// take when it hears something on the line input and ends it after a few
// seconds of silence. Takes are sketchNNN.wav on the SD card, at the sample
// rate and bits set in config.h (48 kHz, 24 bits): stereo and 24 bits on a
// core with PSRAM (the Fire), mono and 16 bits without (the Basic).
//
// It starts armed. Disarming ends a take in progress.
// Finished takes are sent to Dropbox one by one, oldest first, and then moved
// to /sent on the card. A failed upload is tried again after 30 s.
// The screens and what the buttons do are in ui.cpp.

#include <M5Module_Audio.h>
#include <M5Unified.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <unistd.h>

#include <driver/i2s.h>

#include <atomic>

#include "config.h"
#include "byte_ring.h"
#include "card_watch.h"
#include "dropsync.h"
#include "held_blocks.h"
#include "lamp_fade.h"
#include "volume_steps.h"
#include "loud_steps.h"
#include "notices.h"
#include "play_convert.h"
#include "take_name.h"
#include "take_rules.h"
#include "takelist.h"
#include "wav_header.h"
#include "ui.h"

namespace {

constexpr uint32_t kSampleRate = config::kSampleRate;
static_assert(kSampleRate == 8000 || kSampleRate == 11025 || kSampleRate == 16000 || kSampleRate == 24000 ||
                  kSampleRate == 32000 || kSampleRate == 44100 || kSampleRate == 48000,
              "config::kSampleRate must be one the codec's library has");
static_assert(config::kBitsPerSample == 16 || config::kBitsPerSample == 24,
              "config::kBitsPerSample must be 16 or 24");
constexpr size_t kBlockFrames = 256;  // one read from the codec, 5 or 6 ms
// All set in setup(), before anything is recorded.
// As kept: 16 or 24 bits a sample (config::kBitsPerSample) and one channel
// or two (config::kStereo); 24 bits and stereo only with PSRAM.
int bits = 16;
int channels = 1;
size_t frameBytes = 2;                  // one moment of a take
size_t keptBytes = kBlockFrames * 2;    // one block of a take
// As read from the codec and played back to it: always two channels, each
// sample in 2 bytes, or in 4 for 24 bits (the sample in the top three).
size_t blockBytes = kBlockFrames * 4;
// Read, each pair is the jack's right channel and then its left (measured
// with a source, 17 Nov 2026). Played, it is the other way round: the left
// ear first (measured through the codec's own loop, 20 Nov 2026, at 2 and
// at 4 bytes a sample: see "48 kHz and 24 bits" in CLAUDE.md).
constexpr int kRightRead = 0, kLeftRead = 1;
constexpr int kLeftPlayed = 0, kRightPlayed = 1;
uint8_t* readBlock = nullptr;  // as read
uint8_t* playBlock = nullptr;  // as played back for monitoring
uint8_t* keptBlock = nullptr;  // as it goes into a take
#ifdef LEVELS
// For measuring: the loudest sample of each channel since last asked. Built
// only with PLATFORMIO_BUILD_FLAGS=-DLEVELS, which prints them once a second.
std::atomic<int> peakRight{0}, peakLeftRaw{0};
#endif
constexpr size_t kWriteBytes = 4096;  // one write to the card
constexpr uint32_t kFlushEveryMs = 2000;  // at most this much of a take is lost by switching off
constexpr uint32_t kCardLookEveryMs = 1000;  // while there is no card: how soon one put in is noticed
using wav::kHeaderSize;
constexpr uint8_t kModuleAddress = 0x33;  // the module's own controller
constexpr uint8_t kCodecAddress = 0x10;   // the ES8388 itself
constexpr uint32_t kI2cHz = 400000;
// What the I2S driver holds, each way: 6 x 256 frames (35 ms). If the capture
// task is away for longer than that, audio is lost before it reaches us. The
// library's own 8 x 512 took 32 KB, which the Basic needs for uploading.
constexpr int kDriverBuffers = 6;
constexpr int kDriverBufferFrames = 256;
constexpr uint32_t kDriverBufferMs = kDriverBuffers * kDriverBufferFrames * 1000 / kSampleRate;

// When a take starts and ends: the settings in config.h, in the units used
// here.
// How loud counts as sound: set on the SETUP screen, in these steps (percent
// of full scale, about -34 to -18 dB), and remembered. config.h has the
// level a new device starts with.
std::atomic<int> loudPercent{config::kLoudPercent};
std::atomic<int> loudLevel{loud_steps::level(config::kLoudPercent)};  // the same, as a sample value
constexpr uint32_t kSilenceFrames = kSampleRate * config::kSilenceMs / 1000;
constexpr uint32_t kTailFrames = kSampleRate * config::kTailMs / 1000;
constexpr uint32_t kShortestFrames = kSampleRate * config::kShortestMs / 1000;
constexpr size_t kLeadBlocks =
    (kSampleRate * config::kLeadMs / 1000 + kBlockFrames - 1) / kBlockFrames;  // rounded up

// As in m5drums: the built-in speaker's DAC is tied to I2S port 0.
M5ModuleAudio module(I2S_NUM_1);

// Audio waits here between the capture task and the card. Sizes are powers of
// two so the byte counters below can simply run on and wrap.
// (lib/recorder, which has tests.)
ByteRing ring;  // put in by the capture task, taken out by the main loop

// Disarmed: nothing is recorded. Listening: a file is open and waiting for
// sound. Recording: audio is going to the card. Finishing: the take is over
// and the main loop has to close the file.
// The capture task moves Listening -> Recording -> Finishing by itself; the
// main loop makes every other change.
enum Phase { kDisarmed, kListening, kRecording, kFinishing };
std::atomic<int> phase{kDisarmed};
std::atomic<uint32_t> keptFrames{0};      // frames put in the ring this take
std::atomic<uint32_t> lastLoudFrame{0};   // where in the take sound was last heard
std::atomic<uint32_t> loudFrames{0};      // how much of the take was loud

// The most recent blocks heard while listening, oldest overwritten first:
// what goes at the start of a take once it is decided that one has begun.
// (lib/recorder, which has tests.) Used by the capture task only.
HeldBlocks held;
uint32_t confirmFrames = 0; // how much sound there must be before the take starts
// Decides when a take starts (lib/take_rules, which has tests). Used by the
// capture task only, once setup() has given it its settings.
take_rules::Listener listener;
std::atomic<int> peak{0};
// In stereo, each channel's own, for the two bars on the screen.
std::atomic<int> peakOfLeft{0}, peakOfRight{0};
std::atomic<uint32_t> droppedFrames{0};  // no room in the ring
std::atomic<uint32_t> ringHighWater{0};  // most bytes waiting at once
std::atomic<uint32_t> longestGapUs{0};   // longest time between two reads
std::atomic<uint32_t> readErrors{0};


// ---- Playing a recording back (FILES, on a recording's own page) ----
// The main loop reads the file and turns it into audio of the kind the codec
// is given (pumpPlaying), into playRing; while playOn the capture task plays
// from there in place of the monitoring. Only with PSRAM, where the ring and
// the buffers live: 256 KB is two thirds of a second, which is how long the
// main loop may be busy with something else.
constexpr size_t kPlayRingBytes = 1 << 18;
constexpr size_t kPlayChunkFrames = 512;  // read from the file at a time
ByteRing playRing;                        // put in by the main loop, taken out by the capture task
std::atomic<bool> playOn{false};
std::atomic<uint32_t> playedFrames{0};    // how much the capture task has played
File playFile;
int playNumber = 0;          // the recording being played, 0 if none
uint32_t playFileLeft = 0;   // bytes of its audio not yet read
uint32_t playFrames = 0;     // its length, in frames as played
PlayConverter playConvert;   // (lib/recorder, which has tests)
uint8_t* playRaw = nullptr;  // a chunk of the file
int32_t* playOut = nullptr;  // the same as audio for playing; null: this device cannot play back
size_t playOutRoom = 0;      // frames
void stopPlaying();
void startPlaying(ui::Chosen chosen);

File take;
char takeName[16] = "";
int nextIndex = 1;   // number of the take that is open or will be opened next
bool armed = true;   // what the arm button asks for
uint32_t takeBytes = 0;
uint32_t takeStartedMs = 0;
uint32_t slowestWriteMs = 0;
bool cardReady = false;
// The card library has a card mounted. It goes on believing so after the card
// is pulled out; watchCard() is what finds out.
bool cardMounted = false;
CardWatch cardWatch;
// A card is in the slot but cannot be read: the screen asks whether to
// format it, each time cardAsked goes up (ui.cpp), and after a yes
// formatWanted is set until it has been done.
bool cardUnreadable = false;
int cardAsked = 0;
bool formatWanted = false;
Preferences settings;
int gainStep = 0;  // 0 to 4, in steps of 6 dB
int volumeStep = volume_steps::kTop;  // the headphones: lib/recorder/volume_steps.h
// What the TAPE screen says has happened. Things that happen close together
// take turns there (lib/recorder/notices.h, which has tests).
Notices notices;

void say(ui::Notice kind, const char* format, ...) {
  if (kind == ui::kQuiet) {
    notices.clear();
    return;
  }
  char words[27];
  va_list arguments;
  va_start(arguments, format);
  vsnprintf(words, sizeof(words), format, arguments);
  va_end(arguments);
  notices.say(kind, words, millis());
}

void raise(std::atomic<int>& target, int value) {
  if (value > target.load()) target.store(value);
}
void raise(std::atomic<uint32_t>& target, uint32_t value) {
  if (value > target.load()) target.store(value);
}

// Puts one block of a take's audio (mono, or left and right in turn) in the
// ring for the main loop to write out.
void keep(const uint8_t* block) {
  if (!ring.put(block, keptBytes)) {
    droppedFrames += kBlockFrames;
    return;
  }
  raise(ringHighWater, (uint32_t)ring.waiting());
  keptFrames += kBlockFrames;
}

// Reads the codec all the time, for the meter and monitoring, decides when a
// take starts and ends, and passes its audio on to the ring. Touches neither
// the card nor the display.
//
// What is read comes in pairs, one sample for each of the jack's channels
// (which is which: kRightRead). Stereo keeps both, as they arrive, and plays
// each back to its own ear. Mono keeps the right channel alone and plays it
// to both ears. (Before capacitor C9 came off the module the left arrived
// quieter, duller and noisy: see CLAUDE.md.)
// Levels, for the meter and for starting a take, are always on the 16-bit
// scale, whatever is recorded.
void captureTask(void*) {
  uint32_t lastReadUs = micros();
  const bool wide = bits == 24;
  const bool stereo = channels == 2;
  for (;;) {
    if (!module.record(readBlock, blockBytes)) {
      ++readErrors;
      vTaskDelay(1);
      continue;
    }
    uint32_t now = micros();
    int current = phase.load();
    if (current == kRecording) raise(longestGapUs, now - lastReadUs);
    lastReadUs = now;

    const int16_t* narrow = (const int16_t*)readBlock;
    const int32_t* wideIn = (const int32_t*)readBlock;
    uint8_t* out = keptBlock;
    // A sample goes into the file low byte first, in 2 bytes or 3.
    auto store = [&out, wide](int32_t sample) {
      *out++ = sample;
      *out++ = sample >> 8;
      if (wide) *out++ = sample >> 16;
    };
    int loudest = 0, loudestLeft = 0;
    for (size_t i = 0; i < kBlockFrames; ++i) {
      // 16 or 24 bits each, and how loud on the 16-bit scale.
      int32_t right = wide ? wideIn[2 * i + kRightRead] >> 8 : narrow[2 * i + kRightRead];
      int32_t left = wide ? wideIn[2 * i + kLeftRead] >> 8 : narrow[2 * i + kLeftRead];
      int rightLevel = abs(wide ? right >> 8 : right);
      int leftLevel = abs(wide ? left >> 8 : left);
      if (rightLevel > loudest) loudest = rightLevel;
#ifdef LEVELS
      raise(peakRight, rightLevel);
      raise(peakLeftRaw, leftLevel);
#endif
      if (stereo) {
        if (leftLevel > loudestLeft) loudestLeft = leftLevel;
        store(left);  // a WAV file has the left first
        store(right);
      } else {
        store(right);
      }
      // Monitoring: each channel to its own ear, or the one to both.
      if (wide) {
        int32_t* played = (int32_t*)playBlock + 2 * i;
        played[kRightPlayed] = wideIn[2 * i + kRightRead];
        played[kLeftPlayed] = wideIn[2 * i + (stereo ? kLeftRead : kRightRead)];
      } else {
        int16_t* played = (int16_t*)playBlock + 2 * i;
        played[kRightPlayed] = right;
        played[kLeftPlayed] = stereo ? left : right;
      }
    }
    if (stereo) {
      raise(peakOfRight, loudest);
      raise(peakOfLeft, loudestLeft);
      if (loudestLeft > loudest) loudest = loudestLeft;
    }
    raise(peak, loudest);
    // Monitoring, always on: play back what was read. The codec's own analogue
    // input-to-output path gave no sound on this module (see CLAUDE.md).
    // A recording being played back takes the place of the monitoring. (If
    // the main loop has fallen behind with it: silence, not the input.)
    if (playOn.load()) {
      if (playRing.waiting() >= blockBytes) {
        playRing.take(playBlock, blockBytes);
        playedFrames += kBlockFrames;
      } else {
        memset(playBlock, 0, blockBytes);
      }
    }
    module.play(playBlock, blockBytes);

    if (current == kListening) {
      held.add(keptBlock);

      // The take starts on a loud block once there has been enough sound (at
      // once if confirmFrames is 0). The main loop may disarm at the same
      // moment; whoever changes the phase first wins.
      if (listener.hear(loudest >= loudLevel.load()) &&
          phase.compare_exchange_strong(current, kRecording)) {
        // Everything since the sound started, and a little before (or as much
        // of it as is still held, if the sound was slow to add up).
        size_t blocks = min((size_t)listener.blocksToKeep(), held.count());
        for (size_t i = 0; i < blocks; ++i) {
          keep(held.block(blocks, i));
        }
        lastLoudFrame.store(keptFrames.load());
        loudFrames.store(listener.loudFrames());
        listener.forget();
        held.forget();
      }
    } else if (current == kRecording) {
      keep(keptBlock);
      uint32_t soFar = keptFrames.load();
      if (loudest >= loudLevel.load()) {
        lastLoudFrame.store(soFar);
        loudFrames += kBlockFrames;
      } else if (take_rules::ended(soFar, lastLoudFrame.load(), kSilenceFrames)) {
        phase.compare_exchange_strong(current, kFinishing);
      }
    } else {
      listener.forget();
      held.forget();
    }
  }
}

// Takes left without their header, because the device was switched off
// while recording, get one: the audio that reached the card (see the flush in
// drain) becomes a take that plays and is sent like any other. It is kept
// whole: how much of it was sound is no longer known.
void repairTakes() {
  char found[4][20];
  int count = 0;
  File root = SD.open("/");
  for (File file = root.openNextFile(); file && count < 4; file = root.openNextFile()) {
    const char* name = file.name();
    if (name[0] == '/') ++name;
    uint8_t start[4] = {};
    if (!file.isDirectory() && take_name::number(name) > 0 && strlen(name) < sizeof(found[0]) - 1 &&
        file.size() > kHeaderSize && file.read(start, 4) == 4 && !wav::hasHeader(start)) {
      snprintf(found[count++], sizeof(found[0]), "/%s", name);
    }
    file.close();
  }
  root.close();
  for (int i = 0; i < count; ++i) {
    File file = SD.open(found[i], "r+");  // as it is, not emptied
    // (Taken to be as this device records now: bits, mono or stereo.)
    uint32_t bytes = wav::audioBytes(file.size(), frameBytes);
    uint8_t header[kHeaderSize];
    wav::buildHeader(header, bytes, kSampleRate, channels, bits);
    bool ok = file && file.seek(0) && file.write(header, kHeaderSize) == kHeaderSize;
    file.close();
    Serial.printf("%s: was left unfinished, %s (%.1f s)\n", found[i] + 1, ok ? "repaired" : "could not be repaired",
                  bytes / (float)frameBytes / kSampleRate);
    char shown[12];
    take_name::stem(shown, sizeof(shown), found[i] + 1);
    if (ok) say(ui::kRecovered, "%s recovered", shown);
  }
}

bool mountCard() {
  // The card shares the display's SPI bus; M5Unified knows the chip-select pin.
  cardReady = SD.begin(M5.getPin(m5::pin_name_t::sd_spi_cs), SPI, 25000000);
  cardMounted = cardReady;
  if (cardReady) cardUnreadable = false;
  if (cardReady) repairTakes();
  return cardReady;
}

// Moves audio from the ring to the card. Normally a few writes per call, so
// the screen and buttons stay alive; everything when a take is being closed.
// Returns false if the card stops accepting data.
bool drain(bool everything) {
  static uint8_t chunk[kWriteBytes];
  for (int writes = 0; everything || writes < 8; ++writes) {
    size_t waiting = ring.waiting();
    if (waiting == 0 || (waiting < kWriteBytes && !everything)) break;
    size_t n = ring.take(chunk, kWriteBytes);
    uint32_t startedMs = millis();
    // The ESP32 is little-endian, as WAV requires.
    if (take.write(chunk, n) != n) return false;
    slowestWriteMs = max(slowestWriteMs, (uint32_t)(millis() - startedMs));
    takeBytes += n;
  }
  // Every two seconds the card is told how long the file has become. Without
  // that, switching the device off would leave an empty file: the length is
  // otherwise only recorded when the file is closed. (See repairTakes.)
  static uint32_t flushedAt = 0;
  if (takeBytes > 0 && !everything && millis() - flushedAt >= kFlushEveryMs) {
    uint32_t startedMs = millis();
    take.flush();
    flushedAt = millis();
    slowestWriteMs = max(slowestWriteMs, (uint32_t)(flushedAt - startedMs));
  }
  return true;
}

void takePath(char* path, size_t size, int index) {
  path[0] = '/';
  take_name::make(path + 1, size - 1, index);
}

bool holdsAudio(const char* path) {
  File file = SD.open(path, FILE_READ);
  bool audio = file && file.size() > kHeaderSize;
  file.close();
  return audio;
}

// Take numbers come from a counter kept in the device's own memory, so a
// number is not used twice even though sent takes leave the card's top
// folder. The first time, it starts after the takes already on the card.
void loadNextIndex() {
  static bool loaded = false;
  if (loaded) return;
  loaded = true;
  nextIndex = settings.getInt("next", 0);
  if (nextIndex >= 1) return;
  char path[20];
  for (nextIndex = 1; nextIndex <= 999; ++nextIndex) {
    takePath(path, sizeof(path), nextIndex);
    if (!SD.exists(path)) break;
  }
}

// Opens the file for the next take and starts listening. The file is opened
// now, not when sound arrives, so that nothing has to wait for the card then.
void startListening() {
  if (!cardReady && !mountCard()) {
    return;  // the lamp on TAPE says NO CARD: no notice as well (Jens)
  }
  loadNextIndex();
  // Never write over a take that is already there (another card, say). A file
  // with no audio in it, left by switching off while listening, is reused.
  char path[20];
  for (;; ++nextIndex) {
    takePath(path, sizeof(path), nextIndex);
    if (!SD.exists(path) || !holdsAudio(path)) break;
  }
  take = SD.open(path, FILE_WRITE);
  uint8_t header[kHeaderSize] = {};  // filled in when the take ends
  if (!take || take.write(header, kHeaderSize) != kHeaderSize) {
    say(ui::kProblem, "Card write failed");
    cardReady = false;
    return;
  }
  take_name::make(takeName, sizeof(takeName), nextIndex);
  takeBytes = 0;
  takeStartedMs = 0;
  slowestWriteMs = 0;
  ring.clear();
  keptFrames.store(0);
  lastLoudFrame.store(0);
  loudFrames.store(0);
  droppedFrames.store(0);
  ringHighWater.store(0);
  longestGapUs.store(0);
  phase.store(kListening);
}

// Closes the take: keeps it if it holds sound, cut off shortly after the sound
// ended, and throws it away otherwise. Then listens again if still armed.
void finishTake() {
  delay(15);  // let the capture task finish the block it is on
  bool ok = drain(true);
  char path[24];
  snprintf(path, sizeof(path), "/%s", takeName);
  uint32_t frames = takeBytes / frameBytes;
  uint32_t loud = loudFrames.load();  // how much sound there was
  // What to keep of it: nothing if there was too little sound, otherwise up
  // to shortly after the sound ended.
  uint32_t keepFrames =
      take_rules::framesToKeep(frames, lastLoudFrame.load(), loud, kShortestFrames, kTailFrames);
  if (ok && keepFrames > 0) {
    uint32_t keepBytes = keepFrames * frameBytes;
    uint8_t header[kHeaderSize];
    wav::buildHeader(header, keepBytes, kSampleRate, channels, bits);
    ok = take.seek(0) && take.write(header, kHeaderSize) == kHeaderSize;
    take.close();
    // Cut the silence off the end. The card is mounted at /sd.
    char full[32];
    snprintf(full, sizeof(full), "/sd%s", path);
    bool cut = truncate(full, kHeaderSize + keepBytes) == 0;
    if (ok) {
      char shown[12];
      take_name::stem(shown, sizeof(shown), takeName);
      say(ui::kSaved, "%s saved", shown);  // its length is on FILES
    } else {
      say(ui::kProblem, "Card error: take cut?");
    }
    Serial.printf("%s: %.1f s with %.1f s of sound%s, dropped %u frames, buffer peak %u of %u bytes, "
                  "slowest write %u ms, longest capture gap %u ms\n",
                  takeName, keepBytes / (float)frameBytes / kSampleRate, loud / (float)kSampleRate,
                  cut ? "" : " (silence not cut off)",
                  droppedFrames.load(), ringHighWater.load(), (unsigned)ring.size(), slowestWriteMs,
                  longestGapUs.load() / 1000);
    ++nextIndex;
    settings.putInt("next", nextIndex);
    dropsync::lookNow();  // send it straight away
    takelist::refresh();
  } else if (!ok) {
    // Leave whatever reached the card; it may be recoverable.
    take.close();
    say(ui::kProblem, "Card error");
    Serial.printf("%s: card error after %u bytes\n", takeName, takeBytes);
  } else {
    take.close();
    SD.remove(path);
    if (frames > 0) say(ui::kSkipped, "Too short");
    Serial.printf("%s: not kept (%.2f s of sound over %.2f s), dropped %u frames, buffer peak %u of %u bytes, "
                  "slowest write %u ms, longest capture gap %u ms\n",
                  takeName, loud / (float)kSampleRate, min(lastLoudFrame.load(), frames) / (float)kSampleRate,
                  droppedFrames.load(), ringHighWater.load(), (unsigned)ring.size(), slowestWriteMs,
                  longestGapUs.load() / 1000);
  }
  if (!ok) cardReady = false;
  phase.store(kDisarmed);
  if (armed && ok) startListening();
}

// The arm button.
void toggleArmed() {
  armed = !armed;
  say(ui::kQuiet, "");
  if (armed) {
    if (phase.load() == kDisarmed) startListening();
    return;
  }
  // If sound arrives at this very moment the capture task has already started
  // a take; then it is ended like any other.
  int expected = kListening;
  if (phase.compare_exchange_strong(expected, kFinishing) || expected == kRecording) {
    phase.store(kFinishing);
  }
}

// Is there a card in the slot? Asks whatever is there to reset itself, the
// first step of starting any card: a card answers "idle" within a few bytes.
// A millisecond or two, where the card library's own attempt takes over half
// a second to fail on an empty slot (which, done every second, would freeze
// the screen and lose button presses). Only for a slot the library has no
// card mounted in: the reset would pull a mounted card from under it.
bool cardAnswers() {
  const int select = M5.getPin(m5::pin_name_t::sd_spi_cs);
  static const uint8_t reset[] = {0x40, 0, 0, 0, 0, 0x95};  // "go idle", with its checksum
  uint8_t answer = 0xFF;
  pinMode(select, OUTPUT);
  digitalWrite(select, HIGH);
  SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
  for (int attempt = 0; attempt < 2 && answer != 0x01; ++attempt) {
    for (int i = 0; i < 10; ++i) SPI.transfer(0xFF);  // clocks, for a card that has just got power
    digitalWrite(select, LOW);
    for (uint8_t byte : reset) SPI.transfer(byte);
    answer = 0xFF;
    for (int i = 0; i < 16 && (answer & 0x80); ++i) answer = SPI.transfer(0xFF);
    digitalWrite(select, HIGH);
    SPI.transfer(0xFF);
  }
  SPI.endTransaction();
  return answer == 0x01;
}

// A card can be put in without switching off. Called about once a second,
// and only while the lamp says NO CARD: with a working card in the slot
// nothing is looked at (Jens did not want the card polled all the time), so
// a card taken out is found only when the next take cannot be written, as
// before. What to do about what is found is decided in
// lib/recorder/card_watch.h, which has tests. Nothing is said on the screen:
// the lamp on TAPE changes (Jens: the lamp is enough).
void watchCard() {
  bool there;
  if (cardMounted) {
    uint8_t sector[512];
    there = SD.readRAW(sector, 0);  // any read will do: it fails without a card
  } else {
    there = cardAnswers();
    if (!there) cardUnreadable = false;  // nothing in the slot
  }
  switch (cardWatch.look(cardMounted, there)) {
    case CardWatch::kLetGo: {
      // The card that failed has gone (one that failed but is still there
      // stays mounted: FILES can still list it and delete from it, if it is
      // full, say). Nothing may still hold a file when it is unmounted.
      if (take) take.close();
      stopPlaying();
      takelist::forget();
      SD.end();
      cardMounted = cardReady = false;
      takelist::refresh();
      Serial.println("card: taken out");
      break;
    }
    case CardWatch::kMount:
      if (!mountCard()) {
        Serial.println("card: one was put in, but it cannot be read");
        // That was its last try: the screen asks whether to format it.
        if (cardWatch.givenUp()) {
          cardUnreadable = true;
          ++cardAsked;
        }
        break;
      }
      Serial.println("card: put in");
      loadNextIndex();
      takelist::refresh();
      dropsync::lookNow();
      if (armed && phase.load() == kDisarmed) startListening();
      break;
    default:
      break;
  }
}

// Erases the card and gives it a file system this firmware can read: asked
// for on the screen, for a card that cannot be read. The card library does
// it as part of mounting, and only if the card really has no file system it
// knows; one that can be read after all is simply mounted, untouched. It
// takes a while, and the screen stands still meanwhile.
void formatCard() {
  if (cardMounted || phase.load() != kDisarmed) return;
  Serial.println("card: formatting, if it has no file system");
  uint32_t began = millis();
  cardReady = cardMounted =
      SD.begin(M5.getPin(m5::pin_name_t::sd_spi_cs), SPI, 25000000, "/sd", 5, true);
  Serial.printf("card: %s after %u ms\n", cardReady ? "ready" : "still cannot be read",
                (unsigned)(millis() - began));
  if (!cardReady) {
    say(ui::kProblem, "Could not format");
    return;
  }
  cardUnreadable = false;
  say(ui::kCleared, "Card formatted");
  loadNextIndex();
  takelist::refresh();
  dropsync::lookNow();
  if (armed) startListening();
}

// For the Dropbox syncing: a file in the card's top folder is ready to be
// sent if it is a take with audio in it and not the one open for writing.
bool readyToSend(const char* name, uint32_t size) {
  bool isTake = take_name::number(name) > 0;
  bool inUse = phase.load() != kDisarmed && strcmp(name, takeName) == 0;
  return isTake && !inUse && size > kHeaderSize;
}

// Replaces the I2S driver the library set up with one of our sample rate,
// with smaller buffers (see kDriverBuffers), and for 24 bits with 4 bytes a
// sample where the library has 2 (which doubles those buffers).
bool shrinkAudioDriver() {
  i2s_driver_uninstall(I2S_NUM_1);
  i2s_config_t setup = {};
  setup.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_RX);
  setup.sample_rate = kSampleRate;
  setup.bits_per_sample = bits == 24 ? I2S_BITS_PER_SAMPLE_32BIT : I2S_BITS_PER_SAMPLE_16BIT;
  setup.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
  setup.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  setup.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
  setup.dma_buf_count = kDriverBuffers;
  setup.dma_buf_len = kDriverBufferFrames;
  setup.use_apll = false;
  setup.tx_desc_auto_clear = true;
  setup.fixed_mclk = 0;
  // The pins the library uses on the classic cores (see its begin()).
  i2s_pin_config_t pins = {};
  pins.mck_io_num = M5.getPin(m5::pin_name_t::mbus_pin24);
  pins.bck_io_num = M5.getPin(m5::pin_name_t::mbus_pin22);
  pins.ws_io_num = M5.getPin(m5::pin_name_t::mbus_pin21);
  pins.data_out_num = M5.getPin(m5::pin_name_t::mbus_pin23);
  pins.data_in_num = M5.getPin(m5::pin_name_t::mbus_pin26);
  return i2s_driver_install(I2S_NUM_1, &setup, 0, nullptr) == ESP_OK &&
         i2s_set_pin(I2S_NUM_1, &pins) == ESP_OK;
}

#ifdef PROBE_INPUTS
// Diagnostic, built only with -DPROBE_INPUTS: is the LINE/MIC jack stereo?
// (It reads 16-bit samples, so this build records 16 bits; and its test
// tones were made to fit at 44.1 kHz: set config::kSampleRate to that.)
// With a test signal playing into it (440 Hz on the left, 880 Hz on the
// right), tries each way of connecting the codec's inputs and logs how much
// of each tone turns up on each recorded channel.
float toneLevel(const int16_t* samples, size_t frames, int channel, float hz) {
  // Goertzel: the strength of one frequency.
  float k = 2.0f * cosf(2.0f * PI * hz / kSampleRate), a = 0, b = 0;
  for (size_t i = 0; i < frames; ++i) {
    float now = samples[2 * i + channel] + k * a - b;
    b = a;
    a = now;
  }
  float power = a * a + b * b - k * a * b;
  float peak = 2.0f * sqrtf(power > 0 ? power : 0) / frames;
  return peak > 1 ? 20.0f * log10f(peak / 32768.0f) : -99.0f;
}

void probeInputs() {
  static int16_t audio[4096 * 2];  // 93 ms of stereo
  struct Choice { const char* name; uint8_t select; };
  const Choice choices[] = {{"L1 R1", 0x00}, {"L2 R2", 0x50}, {"L1 R2", 0x10}, {"L2 R1", 0x40}};
  for (int round = 0; round < 2; ++round) {
    for (const Choice& choice : choices) {
      M5.In_I2C.writeRegister8(kCodecAddress, ES8388_ADCCONTROL2, choice.select, kI2cHz);
      M5.In_I2C.writeRegister8(kCodecAddress, ES8388_ADCCONTROL3, 0x00, kI2cHz);
      delay(300);
      size_t got = 0;
      for (int i = 0; i < 12; ++i) i2s_read(I2S_NUM_1, audio, sizeof(audio), &got, 500);  // settle, then keep the last
      size_t frames = got / 4;
      for (int channel = 0; channel < 2; ++channel) {
        double sum = 0, squares = 0;
        int top = 0;
        for (size_t i = 0; i < frames; ++i) sum += audio[2 * i + channel];
        double mean = sum / frames;
        for (size_t i = 0; i < frames; ++i) {
          double v = audio[2 * i + channel] - mean;
          squares += v * v;
          if (fabs(v) > top) top = (int)fabs(v);
        }
        Serial.printf("PROBE %s: %s channel overall rms %.0f dB, peak %.0f dB, offset %d\n", choice.name,
                      channel ? "right" : "left", 10 * log10(squares / frames / (32768.0 * 32768.0) + 1e-12),
                      20 * log10(top / 32768.0 + 1e-6), (int)mean);
      }
      // Test tones that fit the 4096-frame window exactly: three on the
      // source's left (108, 1001, 5006 Hz) and two on its right (301, 3004 Hz).
      const float bin = kSampleRate / 4096.0f;
      const int tones[] = {10, 93, 465, 28, 279};
      for (int channel = 0; channel < 2; ++channel) {
        Serial.printf("PROBE %s: buffer channel %d:", choice.name, channel);
        for (int tone : tones) {
          Serial.printf("  %.0f Hz %.0f dB", tone * bin, toneLevel(audio, frames, channel, tone * bin));
        }
        Serial.println();
      }
    }
  }
  M5.In_I2C.writeRegister8(kCodecAddress, ES8388_ADCCONTROL2, 0x00, kI2cHz);
}
#endif

#ifdef LEVELS
// Does what is played come out as it should? The codec's input 2 is wired to
// its own headphone output, so it can be measured without ears: silence,
// then a 1 kHz tone at 1 % of full scale on both channels, on the first of
// each pair only, and on the second only. Printed: the loudest sample that
// came back at each place in the pair. Only the right channel's loop
// carries anything (20 Nov 2026): a tone played second comes back first, at
// about 19, the same at 16 and at 24 bits. Played at a low volume, which
// this build then keeps, in case it comes out wrong.
void checkOutput() {
  module.setSpeakerVolume(40);
  module.setMicInputLine(ADC_INPUT_LINPUT2_RINPUT2);
  delay(300);
  const bool wide = bits == 24;
  const char* names[] = {"silence", "tone on both", "tone on the first", "tone on the second"};
  float angle = 0;
  for (int pass = 0; pass < 4; ++pass) {
    int back[2] = {0, 0};
    for (uint32_t n = 0; n < kSampleRate / 2 / kBlockFrames; ++n) {
      for (size_t i = 0; i < kBlockFrames; ++i) {
        int tone = (int)(328 * sinf(angle));
        angle += 2 * PI * 1000 / kSampleRate;
        if (angle > 2 * PI) angle -= 2 * PI;
        for (int place = 0; place < 2; ++place) {
          int value = pass == 1 || pass == 2 + place ? tone : 0;
          if (wide) {
            ((int32_t*)playBlock)[2 * i + place] = value * 65536;
          } else {
            ((int16_t*)playBlock)[2 * i + place] = value;
          }
        }
      }
      module.play(playBlock, blockBytes);
      if (!module.record(readBlock, blockBytes) || n < 20) continue;
      for (size_t i = 0; i < kBlockFrames * 2; ++i) {
        int level = abs(wide ? ((int32_t*)readBlock)[i] >> 16 : ((int16_t*)readBlock)[i]);
        if (level > back[i & 1]) back[i & 1] = level;
      }
    }
    Serial.printf("output, %s: came back first %d, second %d\n", names[pass], back[0], back[1]);
  }
  module.setMicInputLine(ADC_INPUT_LINPUT1_RINPUT1);
}
#endif

// The module's three lights are a lamp: green while a sound would start a
// take, red while recording, dark otherwise (config.h has the colours and
// the brightness). It changes over a third of a second and never blinks:
// sudden changes of the lights reach the recording as noise (CLAUDE.md).
LampFade lamp;

void showLamp(int current) {
  static uint32_t steppedAt = 0;
  if (config::kLampBrightness <= 0) return;
  lamp.aim(current == kRecording ? config::kLampRecording : current == kListening ? config::kLampReady : 0);
  uint32_t now = millis();
  if (now - steppedAt < 40) return;
  steppedAt = now;
  if (lamp.step()) module.setAllRGBLED(lamp.colour());
}

// How loud the headphones are, for the live input and for playing back alike.
void applyVolume() {
  module.setSpeakerVolume(volume_steps::percent(volumeStep));
}

void applyGain() {
  // The enum counts in 3 dB steps.
  module.setMicGain((es_mic_gain_t)(gainStep * 2));
}

#ifdef SCREENSHOT
// For working on the screens, built only with -DSCREENSHOT: letters sent over
// the serial port press buttons (a, b, c; h holds the middle one), t starts a
// take and s sends
// back what is on the display, one line of hex (RGB565) per row.
// For checking playback without ears: g writes three test recordings into
// /sent (2 s of a 1 kHz tone at a tenth of full scale: 900 as 44.1 kHz 16-bit
// mono, 901 as 48 kHz 24-bit stereo with the tone on the left only, 902 the
// same on the right only), p, q and r play them, x stops and removes them,
// and i and I switch the codec to its input 2, which hears its own headphone
// output (the right side only), and back. Use with -DLEVELS, which prints
// what comes in and keeps the volume low.
void writeTestRecording(int number, uint32_t rate, int channels, int bits, bool left, bool right) {
  char path[32];
  snprintf(path, sizeof(path), "/sent/sketch%03d.wav", number);
  SD.mkdir("/sent");
  File file = SD.open(path, "w");
  const uint32_t frames = rate * 2;
  const int frame = bits / 8 * channels;
  uint8_t header[kHeaderSize];
  wav::buildHeader(header, frames * frame, rate, channels, bits);
  file.write(header, kHeaderSize);
  static uint8_t chunk[600];
  size_t filled = 0;
  for (uint32_t i = 0; i < frames; ++i) {
    int32_t tone = (int32_t)(3277 * sinf(2 * PI * 1000 * i / rate));  // on the 16-bit scale
    for (int side = 0; side < channels; ++side) {
      int32_t sample = channels == 1 || (side == 0 ? left : right) ? tone : 0;
      if (bits == 24) sample *= 256;
      chunk[filled++] = sample;
      chunk[filled++] = sample >> 8;
      if (bits == 24) chunk[filled++] = sample >> 16;
    }
    if (filled == sizeof(chunk)) {
      file.write(chunk, filled);
      filled = 0;
    }
  }
  file.write(chunk, filled);
  file.close();
  Serial.printf("test: wrote %s\n", path);
}
ui::Action serialCommand() {
  if (!Serial.available()) return ui::kNothing;
  switch (Serial.read()) {
    case 'a': return ui::press(0, false);
    case 'b': return ui::press(1, false);
    case 'c': return ui::press(2, false);
    case 'h': return ui::press(1, true);
    case 'g':
      writeTestRecording(900, 44100, 1, 16, true, true);
      writeTestRecording(901, 48000, 2, 24, true, false);
      writeTestRecording(902, 48000, 2, 24, false, true);
      break;
    case 'p': startPlaying({900, true}); break;
    case 'q': startPlaying({901, true}); break;
    case 'r': startPlaying({902, true}); break;
    case 'x':
      stopPlaying();
      for (int number = 900; number <= 902; ++number) {
        char path[32];
        snprintf(path, sizeof(path), "/sent/sketch%03d.wav", number);
        SD.remove(path);
      }
      takelist::refresh();
      Serial.println("test: removed");
      break;
    case 'i': module.setMicInputLine(ADC_INPUT_LINPUT2_RINPUT2); Serial.println("test: input 2"); break;
    case 'I': module.setMicInputLine(ADC_INPUT_LINPUT1_RINPUT1); Serial.println("test: input 1"); break;
    case 't': {  // start a take without a sound; it ends as too short
      int expected = kListening;
      phase.compare_exchange_strong(expected, kRecording);
      break;
    }
    case 's': {
      static uint16_t row[320];
      Serial.println("SCREEN BEGIN");
      for (int y = 0; y < 240; ++y) {
        M5.Display.readRect(0, y, 320, 1, row);
        for (uint16_t pixel : row) Serial.printf("%04x", pixel);
        Serial.println();
      }
      Serial.println("SCREEN END");
    }
  }
  return ui::kNothing;
}
#endif

// Deleting the uploaded recordings from the card (asked for on FILES): one
// file per pass of the main loop, so that nothing else waits for the card,
// and not during a take.
bool clearing = false;
bool clearingWaiting = false;  // which: those not yet uploaded, or (false) the uploaded ones in /sent
int cleared = 0;

void clearStep() {
  char path[40] = "";
  File folder = SD.open(clearingWaiting ? "/" : "/sent");
  for (File file = folder.openNextFile(); file; file = folder.openNextFile()) {
    const char* name = file.name();
    if (name[0] == '/') ++name;
    // Only recordings: anything else someone put there is left alone.
    bool recording = !file.isDirectory() && take_name::number(name) > 0 && strlen(name) < 30;
    if (recording && clearingWaiting) {
      // Not the file the next take goes into, and not the one on its way to
      // Dropbox this moment: that one ends up uploaded instead.
      char shown[16];
      take_name::stem(shown, sizeof(shown), name);
      recording = readyToSend(name, file.size()) && !(dropsync::busy() && strcmp(shown, dropsync::fileName()) == 0);
    }
    if (recording) snprintf(path, sizeof(path), clearingWaiting ? "/%s" : "/sent/%s", name);
    file.close();
    if (recording) break;
  }
  folder.close();
  if (path[0] && SD.remove(path)) {
    ++cleared;
    return;
  }
  // None left, or one that would not go (and would be found again for ever).
  clearing = false;
  if (path[0]) {
    say(ui::kProblem, "Could not delete");
  } else {
    say(ui::kCleared, "%d deleted", cleared);
  }
  Serial.printf("card: %d %s recordings deleted%s\n", cleared, clearingWaiting ? "waiting" : "uploaded",
                path[0] ? ", then one would not go" : "");
  takelist::refresh();
}

// Deleting one recording from the card (asked for on FILES).
void stopPlaying() {
  if (!playNumber) return;
  playOn.store(false);
  delay(15);  // let the capture task finish the block it is on
  playFile.close();
  playRing.clear();
  Serial.printf("playing: stopped after %.1f s\n", playedFrames.load() / (float)kSampleRate);
  playNumber = 0;
}

// Reads on from the file being played and puts it in the ring as audio for
// the codec, for a few milliseconds at most. False if the card will not give
// it.
bool pumpPlaying() {
  const size_t fileFrame = playConvert.frameBytes(), playedFrame = blockBytes / kBlockFrames;
  size_t chunk = kPlayChunkFrames;
  while (playConvert.most(chunk) > playOutRoom) chunk /= 2;
  uint32_t began = millis();
  while (playFileLeft >= fileFrame && millis() - began < 10) {
    size_t frames = min((uint32_t)chunk, (uint32_t)(playFileLeft / fileFrame));
    if (playRing.size() - playRing.waiting() < playConvert.most(frames) * playedFrame) break;  // full enough
    if (playFile.read(playRaw, frames * fileFrame) != frames * fileFrame) return false;
    playFileLeft -= frames * fileFrame;
    size_t used = 0;
    size_t made = playConvert.convert(playRaw, frames, used, playOut, playOutRoom);
    // As the codec is given it: 24 bits at the top of 4 bytes, or 16 bits in
    // 2, the left ear first (see kLeftPlayed).
    if (bits == 24) {
      for (size_t i = 0; i < made; ++i) {
        int32_t left = playOut[2 * i], right = playOut[2 * i + 1];
        playOut[2 * i + kLeftPlayed] = left * 256;
        playOut[2 * i + kRightPlayed] = right * 256;
      }
    } else {
      int16_t* narrow = (int16_t*)playOut;  // written behind where it is read
      for (size_t i = 0; i < made; ++i) {
        int32_t left = playOut[2 * i], right = playOut[2 * i + 1];
        narrow[2 * i + kLeftPlayed] = left >> 8;
        narrow[2 * i + kRightPlayed] = right >> 8;
      }
    }
    playRing.put(playOut, made * playedFrame);
  }
  return true;
}

// Plays one recording back through the module, in place of the monitoring.
// A take that starts meanwhile ends it (the main loop sees to that).
void startPlaying(ui::Chosen chosen) {
  stopPlaying();
  int current = phase.load();
  if (!playOut || !cardReady || current == kRecording || current == kFinishing || clearing) return;
  // In the folder the list had it in, or the other one (an upload may have
  // moved it since); under its name of today, or the one from before the
  // renaming.
  char name[16], path[32];
  for (int attempt = 0; attempt < 4 && !playFile; ++attempt) {
    bool uploaded = chosen.uploaded != (attempt >= 2);
    if (attempt & 1) {
      take_name::makeOld(name, sizeof(name), chosen.number);
    } else {
      take_name::make(name, sizeof(name), chosen.number);
    }
    snprintf(path, sizeof(path), uploaded ? "/sent/%s" : "/%s", name);
    if (SD.exists(path)) playFile = SD.open(path, "r");
  }
  uint8_t header[kHeaderSize] = {};
  wav::Format format = {0, 0, 0, 0};
  size_t got = playFile ? playFile.read(header, kHeaderSize) : 0;
  if (got == kHeaderSize) format = wav::readFormat(header);
  if (!format.channels) {
    if (playFile) playFile.close();
    say(ui::kProblem, "Could not play it");
    Serial.printf("playing: recording %d cannot be played (%s, %s)\n", chosen.number, path,
                  got == kHeaderSize ? "not audio this can play" : "could not be read");
    return;
  }
  playConvert.begin(format.sampleRate, format.channels, format.bits, kSampleRate);
  playFileLeft = min(format.dataBytes, (uint32_t)(playFile.size() - kHeaderSize));
  playFrames = (uint32_t)((uint64_t)(playFileLeft / playConvert.frameBytes()) * kSampleRate / format.sampleRate);
  playedFrames.store(0);
  playRing.clear();
  playNumber = chosen.number;
  Serial.printf("playing %s: %u Hz, %d bits, %s, %.1f s\n", path, (unsigned)format.sampleRate, format.bits,
                format.channels == 2 ? "stereo" : "mono", playFrames / (float)kSampleRate);
  if (!pumpPlaying()) {
    stopPlaying();
    return;
  }
  playOn.store(true);
}

void deleteOne(ui::Chosen chosen) {
  char name[16], path[32], shown[16] = "";
  bool done = false, inUse = false;
  // Under its name of today, or the one from before the renaming.
  for (int old = 0; old < 2 && !done && !inUse; ++old) {
    if (old) {
      take_name::makeOld(name, sizeof(name), chosen.number);
    } else {
      take_name::make(name, sizeof(name), chosen.number);
    }
    snprintf(path, sizeof(path), chosen.uploaded ? "/sent/%s" : "/%s", name);
    if (!SD.exists(path)) continue;
    take_name::stem(shown, sizeof(shown), name);
    // Not the file a take is going into, nor one on its way to Dropbox.
    if (!chosen.uploaded) {
      inUse = !readyToSend(name, 1000000) || (dropsync::busy() && strcmp(shown, dropsync::fileName()) == 0);
    }
    if (!inUse) done = SD.remove(path);
  }
  if (done) {
    say(ui::kCleared, "%s deleted", shown);
  } else {
    say(ui::kProblem, inUse ? "In use: not deleted" : "Could not delete");
  }
  Serial.printf("card: recording %d %s\n", chosen.number, done ? "deleted" : inUse ? "in use, not deleted" : "not deleted");
  takelist::refresh();
}

void act(ui::Action action) {
  static int gainBefore = 0, loudBefore = config::kLoudPercent, volumeBefore = volume_steps::kTop;  // for cancelling a change
  switch (action) {
    case ui::kArm:
      // Armed but not listening (no card, or the card failed): the button
      // shows the record dot, and a press tries the card again. Before, it
      // disarmed, which showed nothing, and it took a second press to try.
      if (armed && phase.load() == kDisarmed) {
        say(ui::kQuiet, "");
        startListening();
      } else {
        toggleArmed();
      }
      // Still nothing, although a card is in the slot: ask (again) whether
      // to format it.
      if (armed && !cardReady && !cardMounted && cardAnswers()) {
        cardUnreadable = true;
        ++cardAsked;
      }
      break;
    case ui::kFormatCard:
      stopPlaying();
      formatWanted = true;
      break;
    case ui::kPlay:
      startPlaying(ui::chosen());
      break;
    case ui::kStopPlaying:
      stopPlaying();
      break;
    case ui::kDeleteOne:
      stopPlaying();
      deleteOne(ui::chosen());
      break;
    case ui::kClearUploaded:
    case ui::kClearWaiting:
      stopPlaying();
      clearing = true;
      clearingWaiting = action == ui::kClearWaiting;
      cleared = 0;
      break;
    case ui::kThresholdUp:
    case ui::kThresholdDown: {
      // One step along the choices, stopping at the ends.
      int percent = loud_steps::step(loudPercent.load(), action == ui::kThresholdUp ? 1 : -1);
      loudPercent.store(percent);
      loudLevel.store(loud_steps::level(percent));
      settings.putInt("loud", percent);
      break;
    }
    case ui::kRemember:
      gainBefore = gainStep;
      loudBefore = loudPercent.load();
      volumeBefore = volumeStep;
      break;
    case ui::kRestore:
      if (gainStep != gainBefore) settings.putInt("gain", gainBefore);
      gainStep = gainBefore;
      applyGain();
      if (loudBefore != loudPercent.load()) {
        loudPercent.store(loudBefore);
        loudLevel.store(loud_steps::level(loudBefore));
        settings.putInt("loud", loudBefore);
      }
      if (volumeStep != volumeBefore) {
        volumeStep = volumeBefore;
        settings.putInt("volume", volumeStep);
        applyVolume();
      }
      break;
    case ui::kVolumeUp:
    case ui::kVolumeDown: {
      int wanted = volume_steps::step(volumeStep, action == ui::kVolumeUp ? 1 : -1);
      if (wanted == volumeStep) break;
      volumeStep = wanted;
      settings.putInt("volume", volumeStep);  // remembered, like the gain
      applyVolume();
      break;
    }
    case ui::kGainUp:
    case ui::kGainDown:
      gainStep = constrain(gainStep + (action == ui::kGainUp ? 1 : -1), 0, 4);
      settings.putInt("gain", gainStep);  // remembered, like the threshold
      applyGain();
      break;
    default:
      break;
  }
}

void halt(const char* message) {
  M5.Display.setFont(&fonts::Font0);
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(TFT_RED, TFT_BLACK);
  M5.Display.setCursor(4, 100);
  M5.Display.print(message);
  Serial.println(message);
  for (;;) delay(1000);
}

}  // namespace

#ifdef RESTART_TEST
// For finding out why the processor sometimes does not start when the power
// chip brings the 5 V back after USB is taken away (20 Nov 2026): a line a
// second says the firmware is alive, for how long, why it last started and
// how far it has got. Read it after plugging back in, with the port opened
// so that nothing is restarted.
const char* volatile stage = "setup";
void sayAlive(void*) {
  for (;;) {
    Serial.printf("alive: up %lu ms, reset reason %d, in %s\n", (unsigned long)millis(), (int)esp_reset_reason(), stage);
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}
#endif

void setup() {
  auto cfg = M5.config();
  cfg.serial_baudrate = 115200;
  // Neither is used, and on the Fire the built-in microphone sits on GPIO34,
  // the pin the module sends its audio in on.
  cfg.internal_spk = false;
  cfg.internal_mic = false;
  M5.begin(cfg);
#ifdef RESTART_TEST
  xTaskCreatePinnedToCore(sayAlive, "alive", 3072, nullptr, 1, nullptr, 0);
#endif

  // The built-in speaker's amplifier is always on, and its input (GPIO25) is
  // otherwise left floating: it then picks up the display's signals and
  // crackles whenever the screen is drawn. Held low, it has nothing to amplify.
  pinMode(25, OUTPUT);
  digitalWrite(25, LOW);

  // Red power button: one short press turns the device on, and off again, as
  // in m5drums. These are settings in the IP5306 power chip (I2C 0x75,
  // register 0x01): bit 5 = on/off with one short press; bit 7 = long press
  // instead of double press, which must stay clear (with it set, the Gray
  // would not turn on from battery). The chip keeps the settings while the
  // battery is connected. The button also resets the processor and cannot be
  // read, so switching off cuts a take in progress short: disarm first.
  M5.In_I2C.bitOff(0x75, 0x01, 0x80, 100000);
  M5.In_I2C.bitOn(0x75, 0x01, 0x20, 100000);
  // Bit 2 = start the 5 V again by itself after USB is taken away, so that
  // unplugging restarts the device on battery (the chip cuts the power for
  // a second whatever this says). Jens wants the restart. Twice on 20 Nov
  // 2026 the processor did not start when the power came back (dark screen,
  // the module's light on, battery draining), then it worked every time;
  // cause not known. For a little while that day this bit was cleared, and
  // the chip remembers, so it is set here, not just left alone.
  M5.In_I2C.bitOn(0x75, 0x01, 0x04, 100000);
  ui::begin();
  settings.begin("sketchbox");
  loudPercent.store(loud_steps::valid(settings.getInt("loud", config::kLoudPercent)));
  loudLevel.store(loud_steps::level(loudPercent.load()));
  gainStep = constrain(settings.getInt("gain", 0), 0, 4);  // applied when the codec is set up
  volumeStep = volume_steps::valid(settings.getInt("volume", volume_steps::kTop));  // the same

  // Stereo and 24 bits need the room PSRAM gives: up to three times the
  // audio to hold and to write, and twice the audio driver's buffers.
  if (psramFound()) {
    if (config::kStereo) channels = 2;
    bits = config::kBitsPerSample;
  }
#ifdef PROBE_INPUTS
  bits = 16;
#endif
  frameBytes = bits / 8 * channels;
  keptBytes = kBlockFrames * frameBytes;
  blockBytes = kBlockFrames * (bits == 24 ? 8 : 4);
  readBlock = (uint8_t*)malloc(blockBytes);
  playBlock = (uint8_t*)malloc(blockBytes);
  keptBlock = (uint8_t*)malloc(keptBytes);
  if (!readBlock || !playBlock || !keptBlock) halt("No memory for audio blocks");

  // 2 MB (7 s of 24-bit stereo at 48 kHz) with PSRAM. Without, only 16
  // KB (a sixth of a second): the upload stalls when less than roughly 50 KB
  // of memory is free while it runs, and 32 KB here was already too much
  // (see CLAUDE.md).
  size_t ringSize = 0, heldBlocks = 0;
  uint8_t* ringStorage = nullptr;
  uint8_t* heldStorage = nullptr;
  if (psramFound()) {
    ringSize = 1 << 21;
    ringStorage = (uint8_t*)ps_malloc(ringSize);
  } else {
    ringSize = 1 << 14;
    ringStorage = (uint8_t*)malloc(ringSize);
  }
  if (!ringStorage) halt("No memory for the buffer");
  ring.begin(ringStorage, ringSize);
  // For playing recordings back, with PSRAM only. (Room for a file at 8 kHz
  // played at 48: six frames out for each one in.)
  if (psramFound()) {
    uint8_t* storage = (uint8_t*)ps_malloc(kPlayRingBytes);
    playRaw = (uint8_t*)ps_malloc(kPlayChunkFrames * 6);
    playOutRoom = kPlayChunkFrames * 6 + 2;
    playOut = (int32_t*)ps_malloc(playOutRoom * 2 * sizeof(int32_t));
    if (storage && playRaw && playOut) {
      playRing.begin(storage, kPlayRingBytes);
    } else {
      playOut = nullptr;
    }
  }

  // Room to hold a sound back until it has proved long enough: the longest
  // case is a short sound, almost kSilenceFrames of quiet, then more sound.
  if (config::kWaitBeforeStarting && psramFound()) {
    confirmFrames = kShortestFrames;
    heldBlocks = kLeadBlocks + (confirmFrames + kSilenceFrames) / kBlockFrames + 2;
    heldStorage = (uint8_t*)ps_malloc(heldBlocks * keptBytes);
  } else {
    heldBlocks = kLeadBlocks + 1;
    heldStorage = (uint8_t*)malloc(heldBlocks * keptBytes);
  }
  if (!heldStorage) halt("No memory to hold audio");
  held.begin(heldStorage, heldBlocks, keptBytes);
  listener.begin({(uint32_t)kBlockFrames, kSilenceFrames, confirmFrames, (uint32_t)kLeadBlocks});

  if (!M5.In_I2C.scanID(kModuleAddress)) halt("Module Audio not found");
  // Sets up I2S on the core's standard audio pins, and the codec. (The rate
  // and bits are set just below, and the I2S again in shrinkAudioDriver.)
  if (!module.begin(M5.In_I2C)) halt("Module Audio setup failed");

  // Input: the LINE/MIC jack. Both of the module's "microphone" settings stay
  // off: per its schematic they do not switch the signal, only a power feed
  // for microphones (a 3.3 k pull-up to the supply), which has no business on
  // a line source's output.
  module.setHPMICStatus(AUDIO_MIC_CLOSE);
  module.setMICStatus(AUDIO_MIC_CLOSE);
  module.setMicInputLine(ADC_INPUT_LINPUT1_RINPUT1);
  // The library turns on the codec's automatic level control with settings
  // meant for speech. Off: it would pump music and lift the noise in quiet
  // passages. (ADC control 10, bits 7-6, per the ES8388 datasheet.)
  M5.In_I2C.bitOff(kCodecAddress, ES8388_ADCCONTROL10, 0xC0, kI2cHz);
  // Without the remembered gain at first: see the settling below.
  int wantedGain = gainStep;
  gainStep = 0;
  applyGain();
  module.setMicAdcVolume(100);  // digital level: 0 dB
  module.setBitsSample(ES_MODULE_ADC_DAC, bits == 24 ? BIT_LENGTH_24BITS : BIT_LENGTH_16BITS);
  module.setSampleRate(kSampleRate == 8000 ? SAMPLE_RATE_8K : kSampleRate == 11025 ? SAMPLE_RATE_11K
                       : kSampleRate == 16000 ? SAMPLE_RATE_16K : kSampleRate == 24000 ? SAMPLE_RATE_24K
                       : kSampleRate == 32000 ? SAMPLE_RATE_32K : kSampleRate == 44100 ? SAMPLE_RATE_44K
                       : SAMPLE_RATE_48K);

  // Output, for monitoring. As in m5drums, but for the volume: 82 there and
  // here until 19 Nov 2026, when Jens found the headphones quiet. 100 is the
  // codec's loudest output setting (0x21 of 0x21 in its registers 46 and 47),
  // and what a fresh device starts with; since 20 Nov it is a setting on
  // SETUP, remembered.
  module.setHPMode(AUDIO_HPMODE_NATIONAL);
  module.setSpeakerOutput(DAC_OUTPUT_OUT1);
  applyVolume();
  module.setRGBBrightness(constrain(config::kLampBrightness, 0, 100));
  module.setAllRGBLED(0x000000);  // dark until showLamp says otherwise
  if (!shrinkAudioDriver()) halt("Audio driver setup failed");
#ifdef LEVELS
  checkOutput();
#endif
#ifdef PROBE_INPUTS
  probeInputs();
#endif
  if (mountCard()) loadNextIndex();
  Serial.printf("power: battery %d%%, charging %d, power chip setting 0x%02X\n",
                (int)M5.Power.getBatteryLevel(), (int)M5.Power.isCharging(),
                M5.In_I2C.readRegister8(0x75, 0x01, 100000));
  Serial.printf("ready: %u Hz, %d bits, %s, buffer %u KB (%s), holding back %u ms, card %s\n",
                (unsigned)kSampleRate, bits, channels == 2 ? "stereo" : "mono", (unsigned)(ringSize / 1024),
                psramFound() ? "PSRAM" : "no PSRAM",
                (unsigned)(heldBlocks * kBlockFrames * 1000 / kSampleRate), cardReady ? "ok" : "missing");

  // On the main loop's core but above it in priority, so drawing and card
  // writes are interrupted for it. Core 0 is left to Wi-Fi.
  xTaskCreatePinnedToCore(captureTask, "capture", 4096, nullptr, 10, nullptr, 1);
  dropsync::begin({config::kDropboxAppKey, config::kDeviceName, readyToSend});

  // The codec thumps when it is switched on, loudly enough to start a take.
  // Wait until the input has been quiet for half a second (3 s at most, in
  // case something is already playing) before listening.
  auto settle = [](const char* when) {
    uint32_t began = millis(), quietSince = began;
    int loudest = 0;
    while (millis() - began < 3000 && millis() - quietSince < 500) {
      delay(20);
      int heard = peak.exchange(0);
      loudest = max(loudest, heard);
      if (heard >= loudLevel.load()) quietSince = millis();
    }
    bool quiet = millis() - quietSince >= 500;
    Serial.printf("input %s after %u ms %s (loudest %d, threshold %d)\n", quiet ? "settled" : "still loud",
                  (unsigned)(millis() - began), when, loudest, loudLevel.load());
  };
  settle("at 0 dB");
  // The remembered gain only now: with it on from the start the thump is
  // that much louder and outlasts the wait (seen 19 Nov 2026, the day after
  // the gain began to be remembered: takes started at switch-on again).
  // Changing the gain can click, so wait once more.
  if (wantedGain > 0) {
    gainStep = wantedGain;
    applyGain();
    char when[24];
    snprintf(when, sizeof(when), "at +%d dB", gainStep * 6);
    settle(when);
  }
#ifdef LEVELS
  // Does the lamp put noise on the input? Each case for 3 s: the quietest
  // and loudest second of each channel. Steady, then changing between ready
  // and recording once a second: gently, as showLamp does, and all at once.
  // (All three lights flashing full white 25 times a second raised the
  // input's rest level from 10 to about 19, 20 Nov 2026.)
  struct LampCase { const char* name; uint32_t one, other; bool gently; };
  const LampCase cases[] = {{"dark", 0, 0, false},
                            {"ready, steady", config::kLampReady, config::kLampReady, false},
                            {"ready to recording and back, gently", config::kLampReady, config::kLampRecording, true},
                            {"ready to recording and back, at once", config::kLampReady, config::kLampRecording, false},
                            {"dark to ready and back, gently", 0, config::kLampReady, true},
                            {"dark again", 0, 0, false}};
  for (const LampCase& c : cases) {
    LampFade fade;
    fade.aim(c.one);
    while (fade.step(255)) {}
    module.setAllRGBLED(fade.colour());
    delay(500);
    peakRight.store(0);
    peakLeftRaw.store(0);
    int leftLow = 99999, leftHigh = 0, rightLow = 99999, rightHigh = 0;
    for (int second = 0; second < 3; ++second) {
      fade.aim(second & 1 ? c.one : c.other);
      for (int step = 0; step < 25; ++step) {
        delay(40);
        if (fade.step(c.gently ? 32 : 255)) module.setAllRGBLED(fade.colour());
      }
      int right = peakRight.exchange(0), left = peakLeftRaw.exchange(0);
      leftLow = min(leftLow, left);
      leftHigh = max(leftHigh, left);
      rightLow = min(rightLow, right);
      rightHigh = max(rightHigh, right);
    }
    Serial.printf("lamp %s: left %d to %d, right %d to %d\n", c.name, leftLow, leftHigh, rightLow, rightHigh);
  }
  module.setAllRGBLED(0x000000);
#endif
  if (armed) startListening();
}

void loop() {
  static uint32_t meterAt = 0, clippedAt = 0, clippedRightAt = 0;
  static int level = 0, levelRight = 0;

  M5.update();
  act(ui::buttons());
#ifdef RESTART_TEST
  stage = "loop";
#endif
#ifdef SCREENSHOT
  act(serialCommand());
#endif

  int current = phase.load();
  if (current == kRecording) {
    if (takeStartedMs == 0) {
      takeStartedMs = millis();
      say(ui::kQuiet, "");
    }
    if (!drain(false)) phase.store(kFinishing);  // card error: finishTake reports it
  }
  if (phase.load() == kFinishing) finishTake();
  // Playing a recording back: keep its audio coming. It ends at its end, at
  // a card error, and when a take starts: recording always comes first.
  if (playNumber) {
    bool over = playFileLeft < playConvert.frameBytes() && playRing.waiting() < blockBytes;
    if (over || phase.load() == kRecording || !cardReady || !pumpPlaying()) stopPlaying();
  }
  if (clearing && phase.load() != kRecording) clearStep();
  // No card, or it failed: has one been put in? Only looked at then, and
  // not while an upload or a delete may still hold a file on the old one.
  static uint32_t cardLookedAt = 0;
  if (!cardReady && phase.load() == kDisarmed && !clearing && !dropsync::busy() &&
      millis() - cardLookedAt >= kCardLookEveryMs) {
    cardLookedAt = millis();
    watchCard();
  }
  // Dropbox syncing. An upload's progress is the notice while it runs, and
  // its outcome when it ends.
  static bool wasSending = false;
  dropsync::service();
  // A take being sent shows whenever nothing else is waiting to be read.
  notices.background(dropsync::busy() ? ui::kSending : ui::kQuiet, dropsync::fileName());
  if (wasSending && !dropsync::busy()) {
    if (dropsync::failed()) {
      say(ui::kProblem, "%s", dropsync::status());
    } else {
      say(ui::kSent, "%s uploaded", dropsync::fileName());
    }
    takelist::refresh();
  }
  wasSending = dropsync::busy();

  uint32_t now = millis();
  if (now - meterAt >= 40) {
    meterAt = now;
    level = peak.exchange(0);
    if (channels == 2) {  // one bar for each channel; `level` is the left's
      level = peakOfLeft.exchange(0);
      levelRight = peakOfRight.exchange(0);
      if (levelRight >= 32760) clippedRightAt = now ? now : 1;
    }
    if (level >= 32760) clippedAt = now ? now : 1;
  }
  current = phase.load();
  showLamp(current);
  ui::Recorder view = {};
  view.state = current == kRecording ? ui::Recorder::kRecording
               : current == kListening ? ui::Recorder::kReady : ui::Recorder::kOff;
  view.cardReady = cardReady;
  view.takeNumber = nextIndex;
  view.seconds = takeStartedMs ? (now - takeStartedMs) / 1000 : 0;
  view.level = level;
  view.clipped = clippedAt && now - clippedAt < 1000;
  view.levelRight = levelRight;
  view.clippedRight = clippedRightAt && now - clippedRightAt < 1000;
  view.threshold = loudLevel.load();
  view.gainDb = gainStep * 6;
  view.volumeDb = volume_steps::db(volumeStep);
  view.stereo = channels == 2;
  view.sampleRate = kSampleRate;
  view.bits = bits;
  view.canPlay = playOut != nullptr;
  view.playing = playNumber;
  uint32_t played = playedFrames.load();
  view.playSeconds = played / kSampleRate;
  view.playPermille = playFrames ? (int)min((uint64_t)1000, (uint64_t)played * 1000 / playFrames) : 0;
#ifdef LEVELS
  static uint32_t levelsAt = 0;
  if (now - levelsAt >= 1000) {
    levelsAt = now;
    auto dB = [](int peak) { return peak > 0 ? 20.0f * log10f(peak / 32768.0f) : -99.0f; };
    int right = peakRight.exchange(0), left = peakLeftRaw.exchange(0);
    Serial.printf("levels: right %5d (%.0f dB), left %5d (%.0f dB)\n", right, dB(right), left, dB(left));
  }
#endif
  const Notice& notice = notices.current(millis());
  view.notice = notice.words;
  view.noticeKind = (ui::Notice)notice.kind;
  view.progress = dropsync::percent();
  // Which recording is on its way: the digits in its name ("sketch012").
  view.sending = 0;
  if (dropsync::busy()) {
    const char* digits = dropsync::fileName();
    while (*digits && (*digits < '0' || *digits > '9')) ++digits;
    view.sending = atoi(digits);
  }
  view.clearing = clearing;
  view.cleared = cleared;
  view.clearingWaiting = clearingWaiting;
  view.cardUnreadable = cardUnreadable;
  view.cardAsked = cardAsked;
  view.formatting = formatWanted;
  ui::draw(view);
  // Formatting was asked for: the screen says so now, and nothing more
  // happens here until it is done.
  if (formatWanted) {
    formatWanted = false;
    formatCard();
  }
  delay(1);
}
