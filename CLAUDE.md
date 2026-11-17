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
- The module's LINE/MIC jack is mono according to M5Stack's page
  (docs.m5stack.com/en/module/Module-Audio). Not yet confirmed on the device.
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

- The LINE/MIC jack arrives on the codec's input 1, left channel only (mono).
  The right channel of input 1 carries a weaker signal that is not a plain copy
  of the left (the ratio between them changes); where it comes from is unknown.
  Record the left channel only.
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
These are constants at the top of `src/main.cpp` (Jens wants them configurable
in code, not on the device).

Next, in order: Wi-Fi setup and Dropbox linking on the device (with a refresh
token); a proper screen. On the Fire, repeat the upload test alone and during
a take.
