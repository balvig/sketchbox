// Sketchbox on an M5Stack core with Module Audio: a recorder that starts a
// take when it hears something on the line input and ends it after a few
// seconds of silence. Takes are takeNNN.wav on the SD card, 16-bit mono,
// 44.1 kHz.
//
// B arms and disarms; it starts armed. Disarming ends a take in progress.
// A steps the input gain. C turns monitoring on and off.
// Finished takes are sent to Dropbox one by one, oldest first, and then moved
// to /sent on the card. A failed upload is tried again after 30 s.
// The screen is still the test readout: how close it came to losing audio.

#include <M5Module_Audio.h>
#include <M5Unified.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <unistd.h>

#include <atomic>

#include "uploader.h"

namespace {

constexpr uint32_t kSampleRate = 44100;
constexpr size_t kBlockFrames = 256;  // one read from the codec, about 6 ms
constexpr size_t kBlockBytes = kBlockFrames * 4;  // as read: 16-bit stereo
constexpr size_t kMonoBytes = kBlockFrames * 2;   // as kept: the left channel
constexpr size_t kWriteBytes = 4096;  // one write to the card
constexpr size_t kHeaderSize = 44;
constexpr uint8_t kModuleAddress = 0x33;  // the module's own controller
constexpr uint8_t kCodecAddress = 0x10;   // the ES8388 itself
constexpr uint32_t kI2cHz = 400000;
// The I2S driver holds 8 x 512 frames (93 ms). If the capture task is away
// for longer than that, audio is lost before it reaches us.
constexpr uint32_t kDriverBufferMs = 8 * 512 * 1000 / kSampleRate;

// When a take starts and ends. The level and the 3 s are the Pi version's
// (SoX: silence 1 0.1 3% 1 3.0 3%).
constexpr int kLoud = 32768 * 3 / 100;               // 3 % of full scale, about -30 dB
constexpr uint32_t kSilenceFrames = kSampleRate * 3; // this much quiet ends a take
constexpr uint32_t kTailFrames = kSampleRate / 2;    // quiet kept at the end of the file
// A sound has to last this long to become a take; anything shorter is a click
// or a bump. Half a second, longer than the Pi version's 0.1 s (Jens, 17 Nov).
constexpr uint32_t kShortestFrames = kSampleRate / 2;
// Audio kept from just before the sound started, so its attack is not cut.
constexpr size_t kLeadBlocks = 4;  // 23 ms
// With enough memory (PSRAM), wait until a sound has lasted kShortestFrames
// before starting the take, as the Pi version does, holding the audio back
// meanwhile. Without, or with this set to false, the take starts at once and
// is thrown away afterwards if the sound turns out too short.
constexpr bool kWaitBeforeStarting = true;

// As in m5drums: the built-in speaker's DAC is tied to I2S port 0.
M5ModuleAudio module(I2S_NUM_1);

// Audio waits here between the capture task and the card. Sizes are powers of
// two so the byte counters below can simply run on and wrap.
uint8_t* ring = nullptr;
size_t ringSize = 0;
std::atomic<uint32_t> written{0};  // bytes put in, by the capture task
std::atomic<uint32_t> drained{0};  // bytes taken out, by the main loop

// Disarmed: nothing is recorded. Listening: a file is open and waiting for
// sound. Recording: audio is going to the card. Finishing: the take is over
// and the main loop has to close the file.
// The capture task moves Listening -> Recording -> Finishing by itself; the
// main loop makes every other change.
enum Phase { kDisarmed, kListening, kRecording, kFinishing };
std::atomic<int> phase{kDisarmed};
std::atomic<uint32_t> keptFrames{0};      // frames put in the ring this take
std::atomic<uint32_t> lastLoudFrame{0};   // where in the take sound was last heard

// The most recent blocks heard while listening, oldest overwritten first:
// what goes at the start of a take once it is decided that one has begun.
int16_t* held = nullptr;
size_t heldBlocks = 0;      // how many it has room for
uint32_t confirmFrames = 0; // how long a sound must last before the take starts
std::atomic<int> peak{0};
std::atomic<uint32_t> droppedFrames{0};  // no room in the ring
std::atomic<uint32_t> ringHighWater{0};  // most bytes waiting at once
std::atomic<uint32_t> longestGapUs{0};   // longest time between two reads
std::atomic<uint32_t> readErrors{0};


File take;
char takeName[16] = "";
int nextIndex = 1;   // number of the take that is open or will be opened next
bool armed = true;   // what the arm button asks for
uint32_t takeBytes = 0;
uint32_t takeStartedMs = 0;
uint32_t slowestWriteMs = 0;
bool cardReady = false;
File outgoing;  // the take being uploaded
char outgoingPath[24] = "";
uint32_t outgoingLeft = 0;
uint32_t uploadCheckAt = 0;  // when to look for the next take to send
constexpr uint32_t kUploadCheckMs = 5000;
constexpr uint32_t kUploadRetryMs = 30000;  // as on the Pi
Preferences settings;
// Monitoring: the capture task plays back what it reads. The codec's own
// analogue input-to-output path gave no sound on this module (see CLAUDE.md).
std::atomic<bool> monitoring{true};
int gainStep = 0;  // 0 to 4, in steps of 6 dB
char notice[27] = "";

void raise(std::atomic<int>& target, int value) {
  if (value > target.load()) target.store(value);
}
void raise(std::atomic<uint32_t>& target, uint32_t value) {
  if (value > target.load()) target.store(value);
}

// Puts one block of mono audio in the ring for the main loop to write out.
void keep(const int16_t* mono) {
  uint32_t w = written.load();
  uint32_t waiting = w - drained.load();
  if (ringSize - waiting < kMonoBytes) {
    droppedFrames += kBlockFrames;
    return;
  }
  size_t at = w & (ringSize - 1);
  size_t first = min(kMonoBytes, ringSize - at);
  memcpy(ring + at, mono, first);
  memcpy(ring, (const uint8_t*)mono + first, kMonoBytes - first);
  written.store(w + kMonoBytes);
  raise(ringHighWater, waiting + kMonoBytes);
  keptFrames += kBlockFrames;
}

// Reads the codec all the time, for the meter and monitoring, decides when a
// take starts and ends, and passes its audio on to the ring. Touches neither
// the card nor the display.
//
// The LINE/MIC jack is mono and arrives on the left channel; the right only
// carries noise. So the left is all that is kept, and it is played to both ears.
void captureTask(void*) {
  static uint8_t block[kBlockBytes];
  static int16_t mono[kBlockFrames];
  static int16_t both[kBlockFrames * 2];
  size_t heldAt = 0, heldCount = 0;  // where the next block goes; how many are held
  bool heard = false;                // a sound has started but is not yet a take
  uint32_t sinceFirst = 0;           // blocks since that sound started
  uint32_t sinceLoud = 0;            // blocks since it was last loud
  uint32_t lastReadUs = micros();
  for (;;) {
    if (!module.record(block, kBlockBytes)) {
      ++readErrors;
      vTaskDelay(1);
      continue;
    }
    uint32_t now = micros();
    int current = phase.load();
    if (current == kRecording) raise(longestGapUs, now - lastReadUs);
    lastReadUs = now;

    const int16_t* samples = (const int16_t*)block;
    int loudest = 0;
    for (size_t i = 0; i < kBlockFrames; ++i) {
      int16_t v = samples[2 * i];
      mono[i] = v;
      both[2 * i] = both[2 * i + 1] = v;
      if (abs((int)v) > loudest) loudest = abs((int)v);
    }
    raise(peak, loudest);
    if (monitoring.load()) module.play((const uint8_t*)both, kBlockBytes);

    if (current == kListening) {
      memcpy(held + heldAt * kBlockFrames, mono, kMonoBytes);
      heldAt = (heldAt + 1) % heldBlocks;
      if (heldCount < heldBlocks) ++heldCount;

      bool loud = loudest >= kLoud;
      if (heard) {
        ++sinceFirst;
        sinceLoud = loud ? 0 : sinceLoud + 1;
        // The same rule as for ending a take: after this much quiet, whatever
        // comes next is a new sound.
        if (sinceLoud * kBlockFrames >= kSilenceFrames) heard = false;
      } else if (loud) {
        heard = true;
        sinceFirst = sinceLoud = 0;
      }
      // The take starts on a loud block once the sound has lasted long enough
      // (at once if confirmFrames is 0). The main loop may disarm at the same
      // moment; whoever changes the phase first wins.
      if (heard && loud && sinceFirst * kBlockFrames >= confirmFrames &&
          phase.compare_exchange_strong(current, kRecording)) {
        // Everything since the sound started, and a little before.
        size_t blocks = min((size_t)sinceFirst + 1 + kLeadBlocks, heldCount);
        for (size_t i = 0; i < blocks; ++i) {
          keep(held + ((heldAt + heldBlocks - blocks + i) % heldBlocks) * kBlockFrames);
        }
        lastLoudFrame.store(keptFrames.load());
        heard = false;
        heldCount = 0;
      }
    } else if (current == kRecording) {
      keep(mono);
      uint32_t kept = keptFrames.load();
      if (loudest >= kLoud) {
        lastLoudFrame.store(kept);
      } else if (kept - lastLoudFrame.load() >= kSilenceFrames) {
        phase.compare_exchange_strong(current, kFinishing);
      }
    } else {
      heard = false;
      heldCount = 0;
    }
  }
}

void put16(uint8_t* p, uint16_t v) {
  p[0] = v;
  p[1] = v >> 8;
}
void put32(uint8_t* p, uint32_t v) {
  put16(p, v);
  put16(p + 2, v >> 16);
}

// Canonical 44-byte header for 16-bit mono PCM.
void buildHeader(uint8_t* h, uint32_t dataBytes) {
  memcpy(h, "RIFF", 4);
  put32(h + 4, 36 + dataBytes);
  memcpy(h + 8, "WAVEfmt ", 8);
  put32(h + 16, 16);  // fmt chunk size
  put16(h + 20, 1);   // PCM
  put16(h + 22, 1);   // mono
  put32(h + 24, kSampleRate);
  put32(h + 28, kSampleRate * 2);  // bytes per second
  put16(h + 32, 2);                // bytes per frame
  put16(h + 34, 16);               // bits per sample
  memcpy(h + 36, "data", 4);
  put32(h + 40, dataBytes);
}

bool mountCard() {
  // The card shares the display's SPI bus; M5Unified knows the chip-select pin.
  cardReady = SD.begin(M5.getPin(m5::pin_name_t::sd_spi_cs), SPI, 25000000);
  return cardReady;
}

// Moves audio from the ring to the card. Normally a few writes per call, so
// the screen and buttons stay alive; everything when a take is being closed.
// Returns false if the card stops accepting data.
bool drain(bool everything) {
  static uint8_t chunk[kWriteBytes];
  for (int writes = 0; everything || writes < 8; ++writes) {
    uint32_t d = drained.load();
    size_t waiting = written.load() - d;
    size_t n = min(waiting, kWriteBytes);
    if (n == 0 || (n < kWriteBytes && !everything)) break;
    size_t at = d & (ringSize - 1);
    size_t first = min(n, ringSize - at);
    memcpy(chunk, ring + at, first);
    memcpy(chunk + first, ring, n - first);
    uint32_t startedMs = millis();
    // The ESP32 is little-endian, as WAV requires.
    if (take.write(chunk, n) != n) return false;
    slowestWriteMs = max(slowestWriteMs, (uint32_t)(millis() - startedMs));
    drained.store(d + n);
    takeBytes += n;
  }
  return true;
}

void takePath(char* path, size_t size, int index) {
  snprintf(path, size, "/take%03d.wav", index);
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
  settings.begin("sketchbox");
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
    strcpy(notice, "No SD card");
    return;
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
    strcpy(notice, "Card write failed");
    cardReady = false;
    return;
  }
  snprintf(takeName, sizeof(takeName), "take%03d.wav", nextIndex);
  takeBytes = 0;
  takeStartedMs = 0;
  slowestWriteMs = 0;
  written.store(0);
  drained.store(0);
  keptFrames.store(0);
  lastLoudFrame.store(0);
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
  uint32_t frames = takeBytes / 2;
  uint32_t sound = min(lastLoudFrame.load(), frames);
  if (ok && sound >= kShortestFrames) {
    uint32_t keepBytes = min(frames, sound + kTailFrames) * 2;
    uint8_t header[kHeaderSize];
    buildHeader(header, keepBytes);
    ok = take.seek(0) && take.write(header, kHeaderSize) == kHeaderSize;
    take.close();
    // Cut the silence off the end. The card is mounted at /sd.
    char full[32];
    snprintf(full, sizeof(full), "/sd%s", path);
    bool cut = truncate(full, kHeaderSize + keepBytes) == 0;
    snprintf(notice, sizeof(notice), ok ? "Saved %.8s %.1f s" : "Card error: take cut?", takeName,
             keepBytes / 2.0f / kSampleRate);
    Serial.printf("%s: %.1f s%s, dropped %u frames, buffer peak %u of %u bytes, "
                  "slowest write %u ms, longest capture gap %u ms\n",
                  takeName, keepBytes / 2.0 / kSampleRate, cut ? "" : " (silence not cut off)",
                  droppedFrames.load(), ringHighWater.load(), (unsigned)ringSize, slowestWriteMs,
                  longestGapUs.load() / 1000);
    ++nextIndex;
    settings.putInt("next", nextIndex);
    uploadCheckAt = millis();  // send it straight away
  } else if (!ok) {
    // Leave whatever reached the card; it may be recoverable.
    take.close();
    strcpy(notice, "Card error");
    Serial.printf("%s: card error after %u bytes\n", takeName, takeBytes);
  } else {
    take.close();
    SD.remove(path);
    if (frames > 0) strcpy(notice, "Too short: not kept");
    Serial.printf("%s: not kept (%.2f s of sound)\n", takeName, sound / (float)kSampleRate);
  }
  if (!ok) cardReady = false;
  phase.store(kDisarmed);
  if (armed && ok) startListening();
}

// The arm button.
void toggleArmed() {
  armed = !armed;
  notice[0] = 0;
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

// Looks in the card's top folder for the oldest finished take.
bool findPending(char* path, size_t size) {
  File root = SD.open("/");
  if (!root) return false;
  char oldest[20] = "";
  for (File file = root.openNextFile(); file; file = root.openNextFile()) {
    const char* name = file.name();
    if (name[0] == '/') ++name;
    size_t length = strlen(name);
    bool isTake = !file.isDirectory() && length > 8 && length < sizeof(oldest) &&
                  strncmp(name, "take", 4) == 0 && strcmp(name + length - 4, ".wav") == 0;
    // Not the one that is open for the next take, and nothing without audio.
    bool inUse = phase.load() != kDisarmed && strcmp(name, takeName) == 0;
    if (isTake && !inUse && file.size() > kHeaderSize &&
        (!oldest[0] || strcmp(name, oldest) < 0)) {
      strcpy(oldest, name);
    }
    file.close();
  }
  root.close();
  if (!oldest[0]) return false;
  snprintf(path, size, "/%s", oldest);
  return true;
}

// Starts sending the oldest finished take, if there is one and nothing is
// being sent already.
void startNextUpload() {
  if (!uploader::configured() || uploader::busy() || outgoing || !cardReady) return;
  if ((int32_t)(millis() - uploadCheckAt) < 0 || phase.load() == kFinishing) return;
  uploadCheckAt = millis() + kUploadCheckMs;
  if (!findPending(outgoingPath, sizeof(outgoingPath))) return;
  outgoing = SD.open(outgoingPath, FILE_READ);
  if (!outgoing) return;
  outgoingLeft = outgoing.size();
  uploader::start(outgoingPath + 1, outgoingLeft);
}

// Hands the next part of the file to the uploader, a little per call so
// recording, the screen and the buttons carry on, and deals with the outcome.
void serviceUpload() {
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
    if (uploader::state() == uploader::kConnecting) {
      strcpy(notice, "Upload: connecting");
    } else {
      snprintf(notice, sizeof(notice), "Upload %u%%  %u KB/s",
               (unsigned)(uploader::sentBytes() * 100ull / (total ? total : 1)),
               (unsigned)(ms ? uploader::sentBytes() / 1024.0f * 1000 / ms : 0));
    }
    return;
  }
  outgoing.close();
  if (uploader::state() != uploader::kDone) {
    strlcpy(notice, uploader::result(), sizeof(notice));
    uploadCheckAt = millis() + kUploadRetryMs;
    return;
  }
  // Dropbox has it: move it out of the way, so it is not sent again.
  char sent[32];
  snprintf(sent, sizeof(sent), "/sent%s", outgoingPath);
  if (!SD.exists("/sent")) SD.mkdir("/sent");
  if (SD.exists(sent)) SD.remove(sent);
  if (!SD.rename(outgoingPath, sent)) {
    Serial.printf("%s: sent, but could not be moved to /sent; deleted instead\n", outgoingPath + 1);
    SD.remove(outgoingPath);
  }
  snprintf(notice, sizeof(notice), "Sent %s", outgoingPath + 1);
  uploadCheckAt = millis();  // on to the next one
}

void applyGain() {
  // The enum counts in 3 dB steps.
  module.setMicGain((es_mic_gain_t)(gainStep * 2));
}

// ---- Screen ---------------------------------------------------------------

constexpr int kMeterX = 30;
constexpr int kMeterWidth = 190;  // leaves room for "-99 dB" at 12 px a letter
constexpr int kMeterHeight = 16;
constexpr float kMeterFloorDb = -60.0f;

float toDb(int peak) {
  return peak > 0 ? 20.0f * log10f(peak / 32768.0f) : -99.0f;
}

void drawMeter(int y, const char* label, int peak, bool clipped) {
  float db = toDb(peak);
  int filled = (int)((db - kMeterFloorDb) / -kMeterFloorDb * kMeterWidth);
  filled = constrain(filled, 0, kMeterWidth);
  uint16_t colour = db > -3 ? TFT_RED : db > -12 ? TFT_YELLOW : TFT_GREEN;
  M5.Display.fillRect(kMeterX, y, filled, kMeterHeight, colour);
  M5.Display.fillRect(kMeterX + filled, y, kMeterWidth - filled, kMeterHeight, 0x2104);
  // The level that starts a take, as a line across the bar and a little beyond.
  int mark = kMeterX + (int)((toDb(kLoud) - kMeterFloorDb) / -kMeterFloorDb * kMeterWidth);
  M5.Display.drawFastVLine(mark, y - 4, kMeterHeight + 8, TFT_WHITE);
  M5.Display.setTextColor(clipped ? TFT_RED : TFT_WHITE, TFT_BLACK);
  M5.Display.setCursor(4, y);
  M5.Display.print(label);
  M5.Display.setCursor(kMeterX + kMeterWidth + 8, y);
  if (clipped) {
    M5.Display.print("CLIP   ");
  } else {
    M5.Display.printf("%4d dB", (int)max(db, -99.0f));
  }
}

// One line of text, padded so it covers whatever was there before.
void drawLine(int row, uint16_t colour, const char* format, ...) {
  char text[27];
  va_list args;
  va_start(args, format);
  vsnprintf(text, sizeof(text), format, args);
  va_end(args);
  M5.Display.setTextColor(colour, TFT_BLACK);
  M5.Display.setCursor(4, row);
  M5.Display.printf("%-26s", text);
}

void drawStatus() {
  switch (phase.load()) {
    case kRecording: {
      uint32_t seconds = (millis() - takeStartedMs) / 1000;
      drawLine(4, TFT_RED, "REC %02u:%02u  %s", seconds / 60, seconds % 60, takeName);
      break;
    }
    case kListening:
      drawLine(4, TFT_GREEN, "Listening");
      break;
    default:
      drawLine(4, TFT_WHITE, "Disarmed  %s", cardReady ? "" : "(no SD card)");
  }
  uint32_t dropped = droppedFrames.load();
  uint32_t gapMs = longestGapUs.load() / 1000;
  drawLine(84, TFT_LIGHTGREY, "Size      %.1f MB", takeBytes / 1048576.0f);
  drawLine(102, TFT_LIGHTGREY, "Buffer    %u%% of %u KB",
           (unsigned)(ringHighWater.load() * 100ull / ringSize), (unsigned)(ringSize / 1024));
  drawLine(120, TFT_LIGHTGREY, "Card      %u ms slowest", slowestWriteMs);
  drawLine(138, gapMs >= kDriverBufferMs ? TFT_RED : TFT_LIGHTGREY, "Capture   %u ms gap", gapMs);
  drawLine(156, dropped ? TFT_RED : TFT_GREEN, "Dropped   %u frames", dropped);
  drawLine(174, TFT_LIGHTGREY, "Gain +%d dB   monitor %s", gainStep * 6,
           monitoring.load() ? "on" : "off");
  drawLine(196, TFT_YELLOW, "%s", notice);
}

void drawButtonLabels() {
  M5.Display.setTextColor(TFT_DARKGREY, TFT_BLACK);
  M5.Display.setTextDatum(top_center);
  M5.Display.drawString("gain", 65, 222);
  M5.Display.drawString("arm", 160, 222);
  M5.Display.drawString("monitor", 255, 222);
  M5.Display.setTextDatum(top_left);
}

void halt(const char* message) {
  M5.Display.setTextColor(TFT_RED, TFT_BLACK);
  M5.Display.setCursor(4, 100);
  M5.Display.print(message);
  Serial.println(message);
  for (;;) delay(1000);
}

}  // namespace

void setup() {
  auto cfg = M5.config();
  cfg.serial_baudrate = 115200;
  // Neither is used, and on the Fire the built-in microphone sits on GPIO34,
  // the pin the module sends its audio in on.
  cfg.internal_spk = false;
  cfg.internal_mic = false;
  M5.begin(cfg);
  M5.Display.fillScreen(TFT_BLACK);
  M5.Display.setTextSize(2);
  M5.Display.setTextWrap(false);

  // 2 MB (24 s of audio) with PSRAM. Without, only 16 KB (a fifth of a
  // second): the upload stalls when less than roughly 50 KB of memory is free
  // while it runs, and 32 KB here was already too much (see CLAUDE.md).
  if (psramFound()) {
    ringSize = 1 << 21;
    ring = (uint8_t*)ps_malloc(ringSize);
  } else {
    ringSize = 1 << 14;
    ring = (uint8_t*)malloc(ringSize);
  }
  if (!ring) halt("No memory for the buffer");

  // Room to hold a sound back until it has proved long enough: the longest
  // case is a short sound, almost kSilenceFrames of quiet, then more sound.
  if (kWaitBeforeStarting && psramFound()) {
    confirmFrames = kShortestFrames;
    heldBlocks = kLeadBlocks + (confirmFrames + kSilenceFrames) / kBlockFrames + 2;
    held = (int16_t*)ps_malloc(heldBlocks * kMonoBytes);
  } else {
    heldBlocks = kLeadBlocks + 1;
    held = (int16_t*)malloc(heldBlocks * kMonoBytes);
  }
  if (!held) halt("No memory to hold audio");

  if (!M5.In_I2C.scanID(kModuleAddress)) halt("Module Audio not found");
  // Sets up I2S on the core's standard audio pins, and the codec, at 44.1 kHz.
  if (!module.begin(M5.In_I2C)) halt("Module Audio setup failed");

  // Input: the LINE/MIC jack, not the headset microphone.
  module.setHPMICStatus(AUDIO_MIC_CLOSE);
  module.setMICStatus(AUDIO_MIC_OPEN);
  module.setMicInputLine(ADC_INPUT_LINPUT1_RINPUT1);
  // The library turns on the codec's automatic level control with settings
  // meant for speech. Off: it would pump music and lift the noise in quiet
  // passages. (ADC control 10, bits 7-6, per the ES8388 datasheet.)
  M5.In_I2C.bitOff(kCodecAddress, ES8388_ADCCONTROL10, 0xC0, kI2cHz);
  applyGain();
  module.setMicAdcVolume(100);  // digital level: 0 dB
  module.setBitsSample(ES_MODULE_ADC_DAC, BIT_LENGTH_16BITS);
  module.setSampleRate(SAMPLE_RATE_44K);

  // Output, for monitoring. As in m5drums.
  module.setHPMode(AUDIO_HPMODE_NATIONAL);
  module.setSpeakerOutput(DAC_OUTPUT_OUT1);
  module.setSpeakerVolume(82);
  if (mountCard()) loadNextIndex();
  Serial.printf("ready: buffer %u KB (%s), holding back %u ms, card %s\n", (unsigned)(ringSize / 1024),
                psramFound() ? "PSRAM" : "no PSRAM",
                (unsigned)(heldBlocks * kBlockFrames * 1000 / kSampleRate), cardReady ? "ok" : "missing");

  drawButtonLabels();
  drawStatus();
  // On the main loop's core but above it in priority, so drawing and card
  // writes are interrupted for it. Core 0 is left to Wi-Fi.
  xTaskCreatePinnedToCore(captureTask, "capture", 4096, nullptr, 10, nullptr, 1);
  uploader::begin();

  // The codec thumps when it is switched on, loudly enough to start a take.
  // Wait until the input has been quiet for half a second (3 s at most, in
  // case something is already playing) before listening.
  uint32_t began = millis(), quietSince = began;
  while (millis() - began < 3000 && millis() - quietSince < 500) {
    delay(20);
    if (peak.exchange(0) >= kLoud) quietSince = millis();
  }
  Serial.printf("input settled after %u ms\n", (unsigned)(millis() - began));
  if (armed) startListening();
}

void loop() {
  static uint32_t meterAt = 0, statusAt = 0, clippedAt = 0;

  M5.update();
  if (M5.BtnB.wasPressed()) {
    toggleArmed();
    statusAt = 0;
  }
  if (M5.BtnA.wasPressed()) {
    gainStep = (gainStep + 1) % 5;
    applyGain();
    statusAt = 0;
  }
  if (M5.BtnC.wasClicked()) {
    monitoring.store(!monitoring.load());
    statusAt = 0;
  }

  int current = phase.load();
  if (current == kRecording) {
    if (takeStartedMs == 0) {
      takeStartedMs = millis();
      notice[0] = 0;
      statusAt = 0;
    }
    if (!drain(false)) phase.store(kFinishing);  // card error: finishTake reports it
  }
  if (phase.load() == kFinishing) {
    finishTake();
    statusAt = 0;
  }
  startNextUpload();
  serviceUpload();

  uint32_t now = millis();
  if (now - meterAt >= 50) {
    meterAt = now;
    int level = peak.exchange(0);
    if (level >= 32760) clippedAt = now;
    drawMeter(40, "In", level, clippedAt && now - clippedAt < 1000);
  }
  if (now - statusAt >= 500 || statusAt == 0) {
    statusAt = now ? now : 1;
    drawStatus();
  }
  delay(1);
}
