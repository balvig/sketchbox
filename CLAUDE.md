# Sketchbox on an M5Stack

A port of Sketchbox (`../sketchbox`, Raspberry Pi) to an M5Stack core with
Module Audio: hear a signal on the line input, record it, upload it to Dropbox.
The screen and three buttons replace the Pi version's panel, wiring and case.
`../m5drums` uses the same module and toolchain and is the reference for both.

## Hardware

- Target core: M5Stack Fire v2.7 (K007-V27), on order 17 Nov 2026. ESP32-D0WDQ6,
  16 MB flash, 8 MB PSRAM, 500 mAh battery, buttons A/B/C on GPIO39/38/37.
  Checked against docs.m5stack.com/en/core/fire_v2.7.
- Until it arrives: the M5Stack Basic v2.7 from m5drums (no PSRAM). Same pins.
- Module Audio (M144): ES8388 codec (I2C 0x10) and its own controller (0x33).
  I2S on the classic cores: WS GPIO12, BCK GPIO13, data out GPIO15, MCLK GPIO0,
  data in GPIO34 (from the library's `begin` and the Fire's M-Bus table).
- The module's LINE/MIC jack is stereo, although M5Stack's page
  (docs.m5stack.com/en/module/Module-Audio) calls it mono. Measured 17 Nov
  2026, see "Stereo" below.
- SD card on the display's SPI bus, chip select GPIO4.

### Fire pin clashes, not yet tested

Both are in the Fire's bottom (M5GO base), not the core itself:

- GPIO34 is also the built-in analogue microphone's output, on the same pin the
  codec sends recorded audio in on. If takes come out corrupted on the Fire,
  this is the first suspect. Swapping in the Basic's plain bottom removes it
  (and the 500 mAh battery with it).
- GPIO15 is also the LED bars' data line, and the codec's playback data. Playing
  sound may make the LEDs flicker. Nothing is played yet.
- GPIO16/17 belong to the PSRAM. The module does not use them.

## Toolchain

PlatformIO, Arduino framework, platform pinned as in m5drums (see its CLAUDE.md
for why and for the install notes). `pio run -e fire -t upload` or
`pio run -e basic -t upload`; logs with `pio device monitor`.

## State

Step 1 (17 Nov 2026, run on the Basic): `src/main.cpp` is a recording test.
B records the line input to `takeNNN.wav` (16-bit mono, 44.1 kHz, the left
channel only) while the screen shows a meter and how close it came to losing
audio; A steps the input gain; C turns monitoring on and off. The library's
automatic level control is switched off.

Found on the Basic, 17 Nov 2026:

- The LINE/MIC jack arrives on the codec's input 1. First taken for mono on
  the left channel with noise on the right; it is in fact stereo (see
  "Stereo" below).
- The codec's analogue monitoring path gives no sound, either straight from
  the input pin or after the input amplifier, although the codec reports the
  mixer bits as set (27 and 2A = D0). Cause unknown. Monitoring is done in
  firmware instead: the capture task plays back each block it reads (left to
  both ears), and that works. Delay not yet measured.
- Monitoring does not leak into the recording: the input levels were the same
  with it on and off. With the source silent the left channel peaks at about
  -70 dBFS; the right sits at about -37 dBFS, which is noise.
- Two takes (30 s and 45 s, stereo, monitoring on and off): no dropped frames,
  at most 19 % of the 64 KB buffer used, slowest card write 48 ms. Short takes,
  Wi-Fi off; a long take and one with Wi-Fi busy are still to do.

Step 2 (17 Nov 2026, run on the Basic): holding C sends the newest finished
take to Dropbox and shows the speed (`src/uploader.cpp`). Wi-Fi name, password
and a Dropbox access token go in `include/secrets.h`, which git ignores; copy
`include/secrets.example.h`. The network has its own task on core 0 and never
touches the SD card: the main loop reads the file and hands the bytes over,
because the card shares its SPI bus with the display. Audio capture is on
core 1, above the main loop. The server's certificate is not checked yet.

Found on the Basic, 17 Nov 2026:

- Speed: a 9.8 MB take uploads in about 36 s, 240 to 280 KB/s (five runs,
  router close by, -40 dBm). Roughly three times faster than real time for
  16-bit mono.
- Memory is the limit without PSRAM. With a 64 KB audio buffer the secure
  connection could not be set up at all ("SSL - Memory allocation failed").
  With 32 KB it connected, then the upload stalled for good after a random
  8 KB to 1.5 MB, nine times out of nine: one write blocks for the 30 s
  timeout, Wi-Fi stays joined, Dropbox sends no reply. Free memory during
  those transfers was about 45 to 51 KB. With 52 KB or more free (capture task
  removed, or the buffer cut to 4 KB or 16 KB) it completed five times out of
  five. It is not the audio reading: a capture task that only sleeps stalls it
  just the same. Why the network stalls rather than failing is not known.
- So the Basic runs with a 16 KB audio buffer (a fifth of a second), which
  leaves about 51 KB free at the lowest point. That is close to the edge. On
  the Fire the buffer lives in PSRAM; check the free-memory figure in its log.
- Recording during an upload (one run): a 42 s take recorded while the 9.8 MB
  upload ran lost no frames and used at most 10 KB of the 16 KB buffer; the
  upload held 277 KB/s. Free memory dipped to 43 KB without a stall, so the
  "about 50 KB" threshold above is not a sharp line. The log has no
  timestamps, so how much the two overlapped is from Jens starting the take
  while the upload showed a percentage.

Step 3 (17 Nov 2026, flashed to the Basic, triggering not yet tried with real
sound): signal-triggered takes, as on the Pi. B arms and disarms (starts
armed). While listening, the next take's file is already open, so nothing
waits for the card when sound arrives. The capture task starts a take on the
first block that peaks above 3 % of full scale, with the 23 ms before it, and
ends it after 3 s below that. The main loop then closes the file, cut off
0.5 s after the last sound (`truncate` on `/sd/...`), or deletes it if the
sound lasted under 0.5 s (Jens chose this over the Pi version's 0.1 s, 17 Nov). Disarming ends a take in progress. Seen at start-up:
the codec's switch-on thump starts a take, which is then thrown away as too
short.

Triggering tried with real sound by Jens (17 Nov): takes start and stop as
intended. At start-up the firmware waits until the input has been quiet for
0.5 s before listening, so the codec's thump no longer starts a take.

Step 4 (17 Nov 2026, run on the Basic): finished takes are sent to Dropbox
automatically, oldest first, then moved to `/sent` on the card; a failure is
retried after 30 s. Dropbox's certificate is checked against two DigiCert
roots in `src/dropbox_ca.h` (connecting takes about 4 s with the check, 1.5 s
without). Take numbers come from a counter in NVS (`sketchbox` / `next`), so
they are not reused once takes have left the top folder. Three takes on the
card went up in a row at 250 to 270 KB/s. Still uses the four-hour token in
`include/secrets.h`.

Wait before starting (17 Nov 2026, builds for the Fire, never run): with PSRAM
and `kWaitBeforeStarting` true, the take only starts once a sound has lasted
`kShortestFrames` (0.5 s), as on the Pi; the audio since the sound began is
held back in PSRAM (about 3.5 s of room) and goes at the start of the take, so
"REC" never shows for a click. Without PSRAM the take starts on the first loud
block and is thrown away afterwards if too short. Both keep the same takes.
These settings, with the trigger level and silence time, are in the committed
`include/config.h` (Jens wants them configurable in code, not on the device).

Minimum length counts loud audio only (17 Nov 2026, flashed, not yet tried by
Jens): a take is kept if it holds at least `kShortestFrames` (0.5 s) of loud
blocks in total. Before, it was the time from the first loud block to the
last, so a few clicks spread over a second became a take (Jens saw short
recordings kept; the log showed takes of 1.7 s and 4.3 s). On the Fire the
take starts once that much loud audio has been heard.

Step 5 (17 Nov 2026, flashed to the Basic, linking itself not yet tried):
Dropbox linking on the device (`src/dropbox.cpp`, `src/portal.cpp`). The
device serves a page at its address (shown on the top line of the screen) with
a link to Dropbox's approval page and a box for the code Dropbox then shows.
PKCE, so only the app key is built in (`kDropboxAppKey` in the committed
`include/config.h`; it is not a secret), no app secret. The refresh token is kept in NVS
(`dropbox` / `refresh`); access tokens are fetched as needed and after a 401.
The four-hour `DROPBOX_TOKEN` is no longer used. Wi-Fi now joins at start-up,
not at the first upload. The Pi version's Dropbox app can be reused if its app
key is put in; it must allow PKCE (on by default).

Linking tried by Jens (17 Nov 2026): it works with the Pi version's Dropbox
app, whose app key is now in `include/config.h` (taken from the Pi version's
Rails credentials; the app secret was left there). After a restart the device
fetched an access token with the stored refresh token and sent two waiting
takes.

Memory on the Basic, again: the linking page and tokens cost about 10 KB, and
uploads stalled once more (least free memory 41 KB). Fixed by replacing the
library's I2S driver (8 x 512 frames each way, 32 KB) with one of 6 x 256
(12 KB) in `shrinkAudioDriver()`, and halving the upload hand-over buffer to
4 KB. Now 122 KB is free before an upload and 67 KB at the lowest point. The
smaller driver buffer holds 35 ms of audio where it held 93 ms. Not yet
confirmed after this change: that recording and monitoring still sound right,
and how long the capture gaps are.

Step 6 (17 Nov 2026, flashed to the Basic): Wi-Fi setup on the device. The
network's name and password are kept in NVS (`wifi`) and nowhere else: there
is no secrets file any more (removed 17 Nov; Jens's call). With none, or if it cannot be
joined within 30 s of switching on, the device opens an open hotspot named
after the device ("Sketchbox-M5") with a page for entering them at
192.168.4.1; saving restarts the device. The page also has "Change Wi-Fi
network". Seen working: joining the built-in network, both pages, and (by
accident) the hotspot opening. Jens then set the network through the hotspot
(17 Nov): the device restarted, joined, was still linked to Dropbox and sent
a take recorded while it was offline.

Dropbox syncing is a library of its own, `lib/dropbox_sync` (17 Nov 2026):
Jens wants it reusable in m5drums later, so keep it free of anything about
takes or recording. `dropsync.h` is its whole interface; the recorder hands
it the app key, the device name and a function saying which files are ready. Its README lists what a host firmware must
provide. Do not include project headers (`config.h`) from inside it: PlatformIO does
not put the project's `include/` on a library's path.

Next, in order: a proper screen. On the Fire, repeat the upload test alone
and during a take. Since the audio driver's buffers were shrunk, a take on
the Basic recorded with no dropped frames and a longest capture gap of 5 ms;
nobody has yet listened to one.

Stereo (measured 17 Nov 2026 on the Basic; Jens wants stereo at some point):
with 440 Hz on the left and 880 Hz on the right played from the Mac into the
LINE/MIC jack, the codec's input 1 (ADC control 2 = 0x00) records the source's
right channel on its left channel at -17 dB and the source's left channel on
its right channel at -29 dB, with more than 50 dB between them. So both
channels arrive, swapped, and the source's left is 12 dB quieter. Input 2
carries nothing. The earlier notes that the input is mono and the right
channel "noise" were wrong: that was the source's left channel. Not yet known:
how noisy the quieter channel is once its gain is made up (the codec can set
the gain of each channel separately, ADC control 1), measured without the Mac
attached (USB plus the headphone cable makes a ground loop). The firmware
still records mono, the codec's left channel, which is the source's right.
Stereo doubles the data: too much for the Basic's 16 KB buffer, fine with
PSRAM. The measuring code is `probeInputs()` in `src/main.cpp`, built only
with `PLATFORMIO_BUILD_FLAGS=-DPROBE_INPUTS`; the test file was 45 s of the
two tones at a quarter of full scale.

Why one channel is quieter, from the module's schematic
(m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1141/M144_sch_moduleaudio_v10.pdf,
linked from M5Stack's page) and confirmed by measurement, 17 Nov 2026:

- Jack J1 pin 6 goes through R8 (22 k) and C13 to the codec's RIN1 and nothing
  else: a flat input. Measured flat: 301 Hz and 3 kHz both at -23 dB for a
  -18 dB source.
- Jack J1 pin 3 goes through R9 (22 k) to the net MIC_MONO_IN and C14 to LIN1.
  MIC_MONO_IN also has C9 (100 nF) to the headset-microphone switch U6, whose
  input has R6 (3.3 k) to the supply. That loads the signal more the higher
  the frequency. Measured against the flat channel: -5 dB at 108 Hz, -15 dB at
  1 kHz, -16 dB at 5 kHz. So this channel is both quieter and bass-heavy.
  Removing C9 should make it match the other; not tried, and it gives up the
  headset microphone.
- The same pin has a switchable 3.3 k pull-up to the supply (Q1, R16), meant
  to power a microphone. `setMICStatus(AUDIO_MIC_OPEN)` turns it on; it only switches the
  pull-up, not the signal. The board's printed diagram calls this the MIC /
  LINE switch, with "OFFSET". The firmware had it on, which put DC on the
  source's output; it is off since 17 Nov 2026, and the levels on both
  channels measured exactly the same with it off.
- The I2S buffer's first sample of each pair is the codec's right channel
  (RIN1), the second its left (LIN1), going by which input selection silences
  which. So "the left channel" in older notes here and in the code means RIN1,
  the flat input: the mono takes so far came from the good one.
- The codec's input 2 is wired to the headphone output (R14, R15), not to a
  jack.

Idea for the Pi version, for later (Jens, 17 Nov 2026): its Dropbox linking
could also leave out the redirect address and have the code pasted in, which
would remove the self-signed certificate step from linking. Not started.
