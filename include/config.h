// Settings, all fine to commit. The Wi-Fi name and password are not here:
// they are entered on the device's own page and kept in its memory.
#pragma once
#include <stdint.h>

namespace config {

// The "App key" of the Dropbox app takes are sent to, from its page in the
// Dropbox app console. Not a secret: it only says which app is asking, and it
// appears in the address the user opens when linking. (The app secret is not
// used and must never be put on the device.) The app needs the
// files.content.write permission. Empty: nothing is uploaded.
// The device's name: the heading of its web page and the name of the hotspot
// it opens for Wi-Fi setup.
constexpr char kDeviceName[] = "Sketchbox";

constexpr char kDropboxAppKey[] = "itcb22kycicimai";

// ---- When a take starts and ends ----
// The level and the silence are the Pi version's (SoX: silence 1 0.1 3% 1 3.0 3%).

// How loud counts as sound, in percent of full scale, until it is changed on
// the device's SETUP screen (which then remembers it). 4 % is about -28 dB.
// (The Pi version uses 3 %; a little more was asked for here, 18 Nov 2026.)
constexpr int kLoudPercent = 4;
// While a take is being recorded, anything below this counts as silence, in
// percent of full scale. Separate from the level that starts a take, as in
// SoX, which is given the two apart (both 3 % in the Pi version): raising
// the start level on SETUP does not make takes end sooner. (If the start
// level is set lower than this, that lower level is silence too.)
constexpr int kQuietPercent = 3;
// This much silence ends a take.
constexpr uint32_t kSilenceMs = 3000;
// Quiet left at the end of the file after the last sound.
constexpr uint32_t kTailMs = 500;
// A take needs this much sound in it, counting only the loud parts, so a few
// clicks or bumps with quiet in between do not add up to one. The Pi version
// uses 100; 500 was chosen for this one (17 Nov 2026), and 200 is on trial
// (21 Nov 2026). With PSRAM it is also how long a sound must have been loud
// before the take starts (see kWaitBeforeStarting below).
constexpr uint32_t kShortestMs = 200;
// Audio kept from just before the sound started, so its attack is not cut.
constexpr uint32_t kLeadMs = 23;
// With enough memory (PSRAM, so the Fire but not the Basic), wait until there
// has been kShortestMs of sound before starting the take, as the Pi version
// does, holding the audio back meanwhile. Without PSRAM, or with this false,
// the take starts at once and is thrown away afterwards if it was too short.
constexpr bool kWaitBeforeStarting = true;
// At switch-on the codec thumps (up to full scale), and the noise takes a
// while to die away. Nothing listens or is monitored until the input has
// stayed below this level for half a second, 3 s at most: on the 16-bit
// scale with the gain at 0 dB (66 is 0.2 % of full scale, -54 dB; the input
// at rest peaks at 9 to 12), and twice as high for each 6 dB of gain. A
// first guess (27 Nov 2026).
constexpr int kSettledLevel = 66;


// ---- How fine the recording is ----
// How many times a second the sound is measured. 44100 (a CD's) or 48000;
// the codec's library also has 8000, 11025, 16000, 24000 and 32000.
constexpr uint32_t kSampleRate = 48000;
// How finely each measurement is written down: 16 or 24 bits. 24 makes
// files half as big again, and like stereo it is only used with PSRAM (the
// Fire); without, takes are 16 bits whatever this says.
constexpr int kBitsPerSample = 24;

// ---- The built-in speaker ----
// It plays what the headphones would, while nothing is plugged into the
// headphone jack (only with PSRAM: the Fire). It rests when what it is given
// has stayed below this level (on the 16-bit scale: 33 is 0.1 % of full
// scale, -60 dB) for this long, because kept running on silence its 8-bit
// converter buzzes; the next sound above the level starts it again. The
// input at rest peaks at 9 to 12 with the gain at 0 dB. Both figures are a
// first guess (24 Nov 2026).
constexpr int kSpeakerRestLevel = 33;
constexpr uint32_t kSpeakerRestMs = 2000;

// ---- The audio module's three lights ----
// They are a lamp: green while a sound would start a take, red while
// recording, dark otherwise. How bright, 0 to 100; 0 leaves them dark.
constexpr int kLampBrightness = 25;
constexpr uint32_t kLampReady = 0x00FF00;      // as 0xRRGGBB
constexpr uint32_t kLampRecording = 0xFF0000;

// ---- Stereo ----
// With enough memory (PSRAM again: the Fire, not the Basic) takes are
// stereo, twice the size. Without it, or with this false, mono: the jack's
// right channel.
// This needs capacitor C9 off the audio module (done on the one in use,
// 20 Nov 2026, see CLAUDE.md): with it on, the jack's left channel arrives noisy,
// and duller and quieter than the right. Nothing is done to either channel.
// The fault and the cure, with photos:
// https://yo3hjv.substack.com/p/ham5dsp-another-hw-problem-with-m5stack
constexpr bool kStereo = true;

}  // namespace config
