# Sketchbox on an M5Stack: the diary

This is CLAUDE.md as it stood on 20 Nov 2026, word for word, when it was
replaced by a shorter file that only says how things are now. It was
written as the work went, 17 to 20 Nov 2026, so it is in the order things
happened, and later sections overrule earlier ones. Read it for the why
behind a decision, the measurements behind a figure, and what was tried and
dropped. Add to the end of it when something worth the story happens; do
not tidy what is already here.

---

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
- Capacitor C9 is taken off the module (20 Nov 2026), which stereo needs:
  with it on, the jack's left channel is dull, quiet and noisy. The fault
  and the cure are written up, with photos of where C9 is, at
  https://yo3hjv.substack.com/p/ham5dsp-another-hw-problem-with-m5stack
  (Adrian YO3HJV, 15 June 2026). Our own measurements are under "C9 is off
  the module" below. A module that still has its C9 needs `config::kStereo`
  false.
- SD card on the display's SPI bus, chip select GPIO4.

### Fire pin clashes

Both are in the Fire's bottom (M5GO base), not the core itself. Since 19 Nov
2026 the Fire's core is used on the Basic's bottom, which has neither (see
"LED bars lit" below):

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
- Recording during an upload (one run): a 42 s take recorded while the 9.8
  MB upload ran lost no frames and used at most 10 KB of the 16 KB buffer;
  the upload held 277 KB/s. Free memory dipped to 43 KB without a stall, so
  the "about 50 KB" threshold above is not a sharp line. The log has no
  timestamps, so how much the two overlapped is from the take being started
  while the upload showed a percentage.

Step 3 (17 Nov 2026, flashed to the Basic, triggering not yet tried with
real sound): signal-triggered takes, as on the Pi. B arms and disarms
(starts armed). While listening, the next take's file is already open, so
nothing waits for the card when sound arrives. The capture task starts a
take on the first block that peaks above 3 % of full scale, with the 23 ms
before it, and ends it after 3 s below that. The main loop then closes the
file, cut off 0.5 s after the last sound (`truncate` on `/sd/...`), or
deletes it if the sound lasted under 0.5 s (chosen over the Pi version's
0.1 s, 17 Nov). Disarming ends a take in progress. Seen at start-up: the
codec's switch-on thump starts a take, which is then thrown away as too
short.

Triggering tried with real sound (17 Nov): takes start and stop as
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

Wait before starting (17 Nov 2026, builds for the Fire, never run): with
PSRAM and `kWaitBeforeStarting` true, the take only starts once a sound has
lasted `kShortestFrames` (0.5 s), as on the Pi; the audio since the sound
began is held back in PSRAM (about 3.5 s of room) and goes at the start of
the take, so "REC" never shows for a click. Without PSRAM the take starts
on the first loud block and is thrown away afterwards if too short. Both
keep the same takes. These settings, with the trigger level and silence
time, are in the committed `include/config.h` (by request: configurable in
code, not on the device).

Minimum length counts loud audio only (17 Nov 2026, flashed, not yet
tried): a take is kept if it holds at least `kShortestFrames` (0.5 s) of
loud blocks in total. Before, it was the time from the first loud block to
the last, so a few clicks spread over a second became a take (short
recordings were seen kept; the log showed takes of 1.7 s and 4.3 s). On the
Fire the take starts once that much loud audio has been heard.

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

Linking tried (17 Nov 2026): it works with the Pi version's Dropbox app,
whose app key is now in `include/config.h` (taken from the Pi version's
Rails credentials; the app secret was left there). After a restart the
device fetched an access token with the stored refresh token and sent two
waiting takes.

Memory on the Basic, again: the linking page and tokens cost about 10 KB, and
uploads stalled once more (least free memory 41 KB). Fixed by replacing the
library's I2S driver (8 x 512 frames each way, 32 KB) with one of 6 x 256
(12 KB) in `shrinkAudioDriver()`, and halving the upload hand-over buffer to
4 KB. Now 122 KB is free before an upload and 67 KB at the lowest point. The
smaller driver buffer holds 35 ms of audio where it held 93 ms. Not yet
confirmed after this change: that recording and monitoring still sound right,
and how long the capture gaps are.

Step 6 (17 Nov 2026, flashed to the Basic): Wi-Fi setup on the device. The
network's name and password are kept in NVS (`wifi`) and nowhere else:
there is no secrets file any more (removed 17 Nov, by decision). With none,
or if it cannot be joined within 30 s of switching on, the device opens an
open hotspot named after the device ("Sketchbox-M5") with a page for
entering them at 192.168.4.1; saving restarts the device. The page also has
"Change Wi-Fi network". Seen working: joining the built-in network, both
pages, and (by accident) the hotspot opening. The network was then set
through the hotspot (17 Nov): the device restarted, joined, was still
linked to Dropbox and sent a take recorded while it was offline.

Dropbox syncing is a library of its own, `lib/dropbox_sync` (17 Nov 2026):
it is wanted reusable in m5drums later, so keep it free of anything about
takes or recording. `dropsync.h` is its whole interface; the recorder hands
it the app key, the device name and a function saying which files are
ready. Its README lists what a host firmware must provide. Do not include
project headers (`config.h`) from inside it: PlatformIO does not put the
project's `include/` on a library's path.

Screens (18 Nov 2026, flashed to the Basic, layout checked from
screenshots, not yet used): `src/ui.cpp`. Three screens, TAPE (cassette
with turning reels, time, meter with the trigger level marked), SETUP
(Wi-Fi and Dropbox status; settings: setup page, input gain; monitoring is
always on, an option for it was not wanted, 18 Nov) and FILES (takes on the
card, read one file per loop pass by `src/takelist.cpp`). Left and right
buttons change screen; the middle one acts on the screen (arm/disarm; into
the settings; next page). In the settings left and right are up and down,
the middle button changes the marked one and holding it comes back out (the
owner's design, 18 Nov, as in m5drums). The reels only turn; the tape
winding across was not wanted. A top bar always shows Dropbox, Wi-Fi and
battery. A Teenage Engineering look was asked for: white line drawing on
black, small capitals, orange, red, green and blue as accents. Drawn
straight to the display, only what changed (no memory for a sprite on the
Basic).

The setup page is no longer always served (by request, 18 Nov): only while
"WEB PAGE" is on in the SETUP screen, which then shows the address and a QR
code. It starts on if the device is not linked to Dropbox, and is always on
in hotspot mode. The web server only exists while the page is on.

Screenshots: build with `PLATFORMIO_BUILD_FLAGS=-DSCREENSHOT` and the device
takes letters over serial: a, b, c press buttons, h holds the middle one, t
starts a take, s sends the display back as hex (reading the panel works on the
Basic). That is how the layout was checked without seeing the device.

After comments on the screenshots (18 Nov): the cassette is drawn large and
only its right half pokes in from the left, readout on the right; the top
left shows only the current screen's name; no signal figure, no placeholder
where the QR code goes, no header on FILES, and sent/waiting are icons
(cloud / arrow).

Patch cable (18 Nov, picked from three ideas): where the QR code goes when
the web page is off, SETUP shows two sockets, WI-FI and DROPBOX, joined by
an orange cable; an end hangs loose when that side is not connected, and a
dot runs along it during an upload. Only the both-connected state has been
seen on the device.

SETUP reworked (18 Nov, agreed): the patch cable is gone (too skeuomorphic)
and so is the "web page on/off" setting. The page is served only when there
is something to do on it, with a QR code on SETUP: on the hotspot, while
not linked to Dropbox (and a minute after linking), and after acting on the
WI-FI item until backing out. Offline, that restarts the device into the
hotspot (NVS `wifi` / `setup`, used once; the stored network is kept).
Unlinking is acting on the DROPBOX item twice. SETUP is one list of three
items, WI-FI, DROPBOX and INPUT GAIN, each showing its state; they are also
the menu (status and menu merged, by request). Wi-Fi and Dropbox each have
a lamp as on TAPE (solid green / hollow orange). On TAPE the meter is in
the right column under the gain (by request, 18 Nov). Problems are shown on
TAPE only by the struck-through icons in the top bar (decided so). Seen on
the device: the all-connected state and the menu; not the hotspot,
unlinking or changing network.

Threshold (18 Nov): the level that starts a take is now also an item on
SETUP (by request; earlier it was wanted in code only). Steps of 2, 3, 4,
6, 8 and 12 % of full scale, shown in dB, kept in NVS (`sketchbox` /
`loud`); `kLoudPercent` in config.h, now 4, is only the starting value. The
input gain is still not remembered across restarts.

Colours (18 Nov): a cool red was tried in place of the orange, the orange
was preferred, and a picker was asked for: COLOR on SETUP steps through six
accent colours (`kAccents` in ui.cpp, orange first), kept in NVS
(`sketchbox` / `colour`). The lamps beside WI-FI and DROPBOX on SETUP are
gone (by request); the lamp on TAPE stays.

SETUP layout (18 Nov, by request): five rows, name on the left and state on
the right (colour as swatches). The QR code no longer shares the screen:
when there is one it takes the whole of SETUP, with a few words on what to
do, shown only on acting on the WI-FI or DROPBOX row (it first also
appeared on arriving at SETUP, which was found surprising, 18 Nov); any
press of the middle button puts it away (and ends a change of network).

SETUP menu, third version (18 Nov, by request): in the menu the middle
label is the marked row's name. Pressing the middle button picks the row:
the others dim and left and right change its value (gain and threshold stop
at the ends; colour wraps). For WI-FI and DROPBOX left/right swap the value
for CHANGE or UNLINK, which the next middle press carries out. Holding goes
back one level; from a picked row that cancels, and the value returns to
what it was when the row was picked. The middle label on TAPE is just
"TAPE" (the button still arms and disarms) and on FILES "FILES 1/2".

The middle label in the bottom bar has a border only inside the menu, a
picked row or the code screen, meaning "hold to get out" (decided 18 Nov);
with a row picked it is a filled box, dark on light, one level further in.

Wi-Fi and Dropbox rows (18 Nov, by request): the left/right CHANGE and
UNLINK choice is gone. Picking either row serves the web page and goes
straight to its QR code; the page's front links or unlinks Dropbox and
`/wifi` changes the network. Nothing is unlinked on the device itself any
more.

Gain on TAPE (18 Nov, picked from four mock-ups): the "GAIN x dB" row is
gone and the meter sits directly under the counter. The gain is a third
line on the cassette's label, under 44.1 and MONO, in the same dim grey,
and only when it is not 0 dB.

Pink is the first accent colour and the one a fresh device starts with
(decided 18 Nov); the order is pink, red, orange, yellow, green, blue. The
colour is kept in NVS by name (`sketchbox` / `accent`, e.g. "pink"), not by
its place in the list (by request, 18 Nov), so the list can be reordered.
The older key `colour` held a place and is deleted at start-up.

Speaker crackle (18 Nov): crackling was heard when changing screens. Most
likely the built-in speaker: its amplifier is always on and, with the
speaker switched off in M5Unified, its input GPIO25 floats and picks up the
display's signals. GPIO25 is now held low at start-up. Written and built,
not yet flashed or confirmed; if the crackle is in the headphones instead,
this is not the cause.

Tests (18 Nov 2026, by request): `pio test -e native` runs on the computer,
no device needed. The rules for when a take starts, ends and how much of it
is kept were moved out of `src/main.cpp` into `lib/take_rules/take_rules.h`
(plain arithmetic, no Arduino) so the firmware and the tests use the same
code; 13 tests in `test/test_take_rules`. The move was meant to change
nothing; builds for both cores, not yet flashed or tried with a real take.
Anything else worth testing has to be pulled out of the Arduino code the
same way first.

More tests the same day (32 in all): `lib/recorder` now holds the buffer
between capture and card (`byte_ring.h`), the audio held back while
listening (`held_blocks.h`), the WAV header and the threshold steps, all
moved out of `src/main.cpp`; tests in `test/test_recorder`, including the
start of a take with all parts together (numbered blocks in, checked for
order and gaps), for the Basic's and the Fire's way of starting. One
behaviour changed: a remembered threshold that is not one of the steps
becomes the step above it at start-up (before, it was only kept within 2 to
12). Builds for both cores; not yet flashed or tried with a real take. Not
tested, by choice: drawing, the meter, Dropbox, the take list. The SETUP
menu would be worth it but is mixed in with drawing and needs separating
first.

Wi-Fi row and hotspot (18 Nov, after WI-FI was picked while it was
reconnecting and the device restarted, which looked like a crash): asking
for Wi-Fi while offline no longer restarts the device. The network task
opens the hotspot itself (`net::openSetup`; a few seconds, during which the
code screen says ONE MOMENT), and backing out of the code screen closes it
and goes back to the stored network (`net::closeSetup`). The NVS flag
`wifi` / `setup` is gone. The row reads RECONNECTING (nothing under it: no
small line was wanted there) while a stored network is being tried, and
DISCONNECTED on the hotspot or with no network stored ("NOT SET UP"
before). The top bar shows the struck-through Wi-Fi icon on the hotspot
too, no "AP" (by request). Builds for both cores and flashed to the Basic;
not yet seen working on the device.

Simulator (18 Nov 2026, a quicker way to work on the screens than flashing
was asked for): `pio run -e sim` builds the real `src/ui.cpp` and the real
display library (M5GFX, which can draw into an SDL2 window) for the Mac,
with made-up Wi-Fi, Dropbox, card and recorder behind them
(`sim/sim_main.cpp`; stand-ins for M5Unified, Arduino and Preferences in
`sim/shim`). `.pio/build/sim/program` opens a window (arrow keys are the
buttons; letter keys change the made-up state, listed at the top of
sim_main.cpp); `.pio/build/sim/program shots` writes every scene in
`kScenes` to `sim/shots/*.png` in about 20 s, each from a fresh start. Use
this for layout work, and add a scene for each new state. The pictures
matched the device's own screenshots where compared. It shows nothing about
the real panel's colours, the buttons' feel, or the real network and card
code: those still need the device. The SDL2 paths in platformio.ini are for
Homebrew on Apple silicon. If a function is added to dropsync.h or
takelist.h and used by ui.cpp, it needs a made-up version in sim_main.cpp.

No small lines under the WI-FI and DROPBOX rows on SETUP any more (by
request, 18 Nov): the last upload's outcome ("Sent take011.wav", or an
error) is shown only as the notice on TAPE. The DROPBOX row says only
LINKED or NOT LINKED, never "SENDING n%". Later the same day the cloud in
the top bar stopped turning blue with a percentage too (by request): an
upload shows as the notice on TAPE, "SENDING TAKE011 35%", and as arrows on
FILES. The upload speed is no longer shown anywhere (it is still in the
serial log).

Pictures keep themselves up to date (18 Nov 2026, by request): every build
of the simulator (`pio run -e sim`) runs `sim/after_build.py`, which takes
all the pictures again and writes `sim/shots/index.html`, one page with all
of them. So after any change to `src/ui.cpp`: run `pio run -e sim` and look
at the pictures that should have changed. Do not publish them to an
artifact: asked not to keep one in sync any more (18 Nov 2026); the
pictures are looked at in `sim/shots/index.html` or the simulator's window.

Hotspot only on request, and gain remembered (18 Nov 2026): the hotspot no
longer opens by itself at switch-on (before: with no network stored, or
none joined within 30 s). It is up only while the WI-FI row's code is on
the screen: picking the row while offline opens it, and the middle button
or changing screen closes it. With no network stored the row says
DISCONNECTED and nothing else happens until it is picked. This replaces
what Step 6 above says about the hotspot. The input gain is now kept in NVS
(`sketchbox` / `gain`, 0 to 4 steps of 6 dB). Both built for both cores;
NOT yet flashed (the device was off USB) or tried.

Switching off during a take (18 Nov 2026, agreed): while recording, the
file is flushed every 2 s so the card knows its length, and at start-up
(whenever the card is mounted) any `take*.wav` longer than its header that
does not begin with "RIFF" gets a header for all the audio in it
(`repairTakes` in main.cpp). So a take cut off by the power button should
survive, less its last 2 s at most, untrimmed. Built for both cores; NOT
yet flashed or tried. To check on the device: that the flush does not drop
frames on the Basic (the take's log line has "dropped" and "slowest write",
which now includes flushes; the 16 KB buffer holds 190 ms), and that a take
switched off mid-way comes back and plays.

Notices on TAPE (18 Nov 2026, icons and a progress bar picked from several
ideas): the line under the meter is an icon, a few words, and while a take
is being sent a bar in place of the percentage. Icons are 9 x 7 pixels
(`drawNotice` in ui.cpp), on the same seven rows as the capitals and the
bar. Kinds (`ui::Notice`): saved (green tick, "TAKE011 SAVED"; no length:
it is gone in a moment anyway, and FILES has it), sending (arrow, name,
bar), sent (heart in the accent colour, by request), too short (grey
cross), recovered (green tick), problem (red triangle, red words). A new
notice slides up into place; the one before it first slides down and away,
after at least 1.2 s on show (by request). For that the strip has an
off-screen copy of 158 x 10 pixels, 3 KB, the one exception to "no
sprites": watch the Basic's free memory during uploads. If it cannot be
allocated, notices just appear. Words are white; only problems are red. The
recorder sets them with `say(kind, ...)` in main.cpp; dropsync gained
`fileName()` and `failed()` for it. Seen in the simulator only; built for
both cores, not yet flashed.

Notices take turns (18 Nov 2026, after the question of what happens when
two things happen at once): before, the newest notice simply replaced the
one there, and an upload's progress replaced everything on every pass of
the loop, so "saved" was never seen when online and "too short" never
during an upload. Now `lib/recorder/notices.h` (11 tests): each thing that
happens is shown for at least 2 s before the next, up to four wait, the
last one slides away by itself after 5 s (by request; problems too). A
missing card has no notice at all, only the NO CARD lamp (by request); a
take being sent is the background, shown when nothing is waiting and again
after an interruption. Starting a take still clears them. Built for both
cores, 45 tests pass, not yet flashed.

Tried on the Basic (18 Nov 2026, evening), all reported good: a take of 10
s or more recorded and listened to (after the audio path was moved into
lib/ and the 2 s flush added); the notices sliding through saved, sending
with its bar, and sent, with the upload completing; a take switched off
mid-way coming back as recovered and playing; the hotspot opening from
RECONNECTING and closing on backing out; the gain surviving a restart; no
speaker crackle when changing screens. This supersedes the "not yet flashed
/ not yet tried" remarks in the sections above from the same day. Not
measured: the dropped-frames figure with the flush (nobody read the log
during that take).

`sim/shots/` is committed on purpose (by request, 18 Nov 2026): the
pictures are the history of how the screens looked. Do not add it to
`.gitignore`. The project is a git repository and the owner commits it.

Middle label on TAPE (18 Nov 2026, decided after several tries): no word,
only a tape deck's button for what pressing does: the stop square while
armed (listening or recording), the record dot while disarmed, both white
(the dot was red at first; changed by request, 19 Nov). Tried and dropped:
"TAPE", PAUSE/STOP/LISTEN, a small switch, LISTEN ON/OFF, ARMED/DISARMED
with and without symbols.

Files are called sketchNNN.wav (18 Nov 2026, by request; takeNNN.wav
before). The screens say SKETCH 012 too, on the cassette, on FILES and in
the notices. Files named takeNNN.wav already on a card are still listed,
sent and repaired (`lib/recorder/take_name.h`, with tests); the numbering
carries on from the same counter. In the code and in these notes a
recording is still "a take". Older sections above that say takeNNN.wav
describe the name as it was.

Clearing the card, and "uploaded" (18 Nov 2026, by request): a recording
that has reached Dropbox is called UPLOADED on the screens, not "sent" (the
card's folder is still `/sent`, and so are names in the code). On FILES,
holding the middle button asks whether to delete the uploaded recordings
from the card; a press then does it, anything else cancels. The question is
short (less wordy, but also less ornament, by request; a drawn memory card
and cloud were tried and dropped): the number of uploaded sketches in the
counter's big digits, "DELETE FROM CARD?", and a line for those still
waiting, which are kept; while deleting, the number counts down. That the
hold is hidden was accepted for now: making it visible is an open question
(ideas offered: a summary line saying HOLD TO CLEAR, a CARD page after the
list, a cursor in the list). The deleting is `clearStep` in main.cpp: one
file of `/sent` per loop pass, recordings only, paused during a take; those
not yet uploaded are never touched. Seen in the simulator only.

FILES is a list you go into (18 Nov 2026, by request; the hidden hold did
not feel right): no pages any more. A press of the middle button goes into
the list, as on SETUP: left and right move a mark up and down, round at the
ends, the rows scroll, the middle label is the marked row's name, and
holding comes back out. After the last recording is a row CLEAR UPLOADED
with the number of them; pressing the middle button on it asks the question
described above, answered NO with the left button and YES with the right
(by request); the middle button also puts it away. From the top of the list
it is one press up. Pressing on a recording does nothing yet. This replaces
holding the middle button on FILES. Seen in the simulator only.

Takes at switch-on again (19 Nov 2026, reported: it started recording when
powered on again, and a pop from the built-in speaker at switch-on). Not
diagnosed: the device was not on USB. First guess, WRONG: that the gain,
remembered since the day before, made the codec's switch-on thump outlast
the 3 s wait. The gain was at 0 dB. The cause is still unknown; the log now
also says when each take started and at what level. Changed on that guess,
and kept because it is right for a raised gain anyway: the codec starts at
0 dB, the wait runs, then the remembered gain is applied and the wait runs
again; the log line now gives the loudest level heard and says "still loud"
if the wait ran out. Built, not flashed, not confirmed. If it still
happens, read that log line while it is switched on with USB attached. The
speaker pop is not looked into: the amplifier is powered before the
firmware runs, so some pop may be the hardware's; GPIO25 going from
floating to low when the firmware starts could add to it.

Not reproduced (19 Nov 2026): three switch-ons on battery with the logging
build, no take started; the thump peaked at about 2040 against a threshold
of 1310 (or was absent), and the wait ended 0.5 to 0.7 s later each time.
Cause of the sighting still unknown. The temporary logging to the card is
removed again (decided to leave it), and so is its file. What stays: the
remembered gain is applied only after the start-up wait, and the "input
settled" log line gives the loudest level heard. If it comes back, the way
to catch it is to write the first minute's log lines to a file on the card
and print it at the next start: a real switch-on cannot be watched over
USB, because on USB power the device never switches off.

FILES in two groups (19 Nov 2026, picked from three mock-ups; the CLEAR
UPLOADED row at the end of the list felt awkward as just another file row):
the list is WAITING (with its count) and UPLOADED (with its count), each
under a small heading, newest first within each; the per-row cloud and
arrow are gone. In the list the UPLOADED heading carries a DELETE button
("delete", not "clear", on every screen, by request; the code still says
clear): the mark can sit on that heading, and pressing the middle button
there asks the NO / YES question. The mark skips the WAITING heading. The
row logic is `lib/recorder/file_rows.h` (10 tests). This replaces the CLEAR
UPLOADED row described above.

Many files (asked: does it cope with hundreds?): the list holds the newest
200 (`takelist::kListed`, 70 before); more than that are counted, uploaded
and cleared like the rest but shown only as a last row "+ 140 OLDER, NOT
LISTED". A take now costs 4 bytes in the list, and there are two lists so
that a reading in progress never shows half-done (about 2 KB in all on the
Basic, 0.6 KB before). Holding a side button in the list keeps stepping
(after 0.4 s, every 70 ms); moving the mark redraws only the two rows
concerned. Not measured, an estimate: with around a thousand files in
`/sent`, moving a file there after an upload could take long enough (FAT
folders are searched from the start) to drop audio from a take being
recorded on the Basic, whose buffer holds 190 ms. Clearing the card now and
then avoids it. All of this seen in the simulator only; the hold-to-step
cannot be tried there at all.

FILES headings, second round (19 Nov 2026, by request): both headings,
WAITING and UPLOADED, end in the word DELETE, already before going into the
list. Going in puts the mark on the top row, a heading, not on the first
recording, and the mark can sit on either heading. The DELETE is no longer
a rounded button (it looked out of place): it is the plain word, dim, and
with the mark on its heading the word on a light box, the same as the
screen's name in the top bar (`tag` in ui.cpp). Deleting the WAITING group
is for using the device offline: those recordings exist nowhere else, so
its question says in red "NOT UPLOADED: GONE FOR GOOD." In main.cpp it is
the same `clearStep`, on the card's top folder; it leaves alone the file
the next take goes into and a file that is being uploaded at that moment
(which then ends up uploaded). Seen in the simulator only; flashed to the
Basic. Then (by request, same day): no icons on the headings, the word is
"DELETE?" (also as the middle button's label), and it shows only in the
list, not before going in, reversing that part.

Deleting one recording (19 Nov 2026, by request): in the FILES list the
marked row, whichever it is, shows "DELETE?" on a light box at its right
end (on a recording, in place of its length), and nowhere else; the middle
button's label is "DELETE?" on every row. Pressing on a recording asks
about that one ("SKETCH 010 / 2:57 / DELETE FROM CARD?", with the red "NOT
UPLOADED: GONE FOR GOOD." if it is still waiting); YES is `ui::kDeleteOne`,
with `ui::chosen()` saying which, and `deleteOne` in main.cpp removes the
file (under either name, sketchNNN or takeNNN; not if a take is going into
it or it is being uploaded). Presses in the list are ignored while the card
is being read again. After a delete the mark stays on the same row of the
screen, which may then be a heading. Seen in the simulator only; flashed to
the Basic.

Garbled countdown (19 Nov 2026, seen on the device during a bulk delete, so
that has now been run on a real card): when the number lost a digit (10 to
9) the words beside it moved left and the old ones were not cleared
("UPLOADEDED / SKETCHESHES"). Now the words stay where the starting number
put them and the number is right-aligned against them, drawn over what was
there. The simulator did not show it because its pictures were of single
states; `k` in a scene's presses now steps the countdown
(`files-clearing-10-to-9`, `files-clearing-2-to-1`). When something on a
screen changes in place, give it a scene that makes the change.

Bulk delete tried on the device (19 Nov 2026): it worked, the right
recordings went and the list came back correctly.

Empty FILES (19 Nov 2026, picked from three mock-ups): with no recordings
the page shows a small cassette in a dotted outline, a place where
something will be, over "NO SKETCHES YET"; no further words (the hint line
was not wanted). A red stroke across the cassette came first and was found
heavy-handed; dotted was picked from four quieter ideas. While the card is
read for the first time: the same cassette in a plain outline, over
"READING..." (`drawNoFiles` in ui.cpp), but only if the reading takes more
than 0.4 s: it usually takes less, and the one picture flashing by before
the other looked like a glitch. The one is changed into the other without
clearing the screen in between. Both sets of words are dim. Then it was
tried with that wait at 0 (`kReadingAfterMs` in drawFiles), so that
"READING..." always shows first, and kept that way (it looked good): the
changing in place was what cured the glitch. So the "only if it takes more
than 0.4 s" above no longer holds. The dashes are drawn along each line (4
pixels on, 3 off, carried round the corners; `dashShape`, `dashCircle`): a
first version cut an ordinary outline up with slanting black lines and lost
bits of the slanted and curved parts (dots were seen missing).

Less small print on the delete questions (19 Nov 2026, by request): the red
"NOT UPLOADED: GONE FOR GOOD." line is gone from both the WAITING group's
question and a single recording's, and so is "9 UPLOADED: KEPT." So the
question for a recording that was never uploaded now looks the same as for
one that was; only the group's question still says WAITING. Do not put the
warning back without asking. The uploaded group's question lost its "2 NOT
YET UPLOADED: KEPT." line too, a little later (by request): every delete
question is now only what is to go and "DELETE FROM CARD?".

The Fire arrived (19 Nov 2026) and the `fire` build runs on it, flashed
over USB (its port is `/dev/cu.usbserial-5B1E0203021`; the Basic's is
`...5B212226541`; with both plugged in, give `--upload-port`). From its
start-up log, nothing else tried yet: PSRAM is found (2048 KB buffer, 3.5 s
held back, so takes start the Fire's way, after 0.5 s of sound); the Module
Audio is found and set up; the idle input peaks at 11 to 14, the same as
on the Basic, so the built-in microphone on GPIO34 does not obviously
disturb the codec's data at rest (a take still has to be recorded and
listened to); the power chip answers with the same setting, 0x3D. No card
was in it, and the battery read 0 % while charging (new and empty, or
misread: see whether it climbs). Its memory is its own: no Wi-Fi network,
no Dropbox link, sketch counter at 1, default colour and settings. Still
to do on it, in order: card in, Wi-Fi and Dropbox set up on SETUP, a take
recorded and listened to, the upload alone and during a take, whether the
LED bars flicker (GPIO15 carries the monitoring sound, always on now), and
the power button.

LED bars lit (19 Nov 2026, the first thing seen on the Fire): the lights in
the base were on. Almost certainly the GPIO15 clash listed under Hardware:
monitoring sends every block to the codec over that pin, and the bars read
it as colour data. Not confirmed by experiment. The bars keep the last
thing they were told, so stopping the sound alone would not darken them:
they must also be sent a proper "all off" once, on that pin, before the
audio driver takes it. No fix chosen yet. Ways out: monitor through the
codec's analogue path so nothing goes over GPIO15 (did not work on 17 Nov,
cause unknown; it can be measured without ears, because the codec's input 2
is wired to its headphone output); or the Basic's bottom on the Fire (no
bars, no microphone, but 110 mAh instead of 500).

The bottom swap was chosen (19 Nov 2026): the Fire's core now sits on the
Basic's plain bottom, with a battery module in the stack (no lights since).
So neither clash under "Fire pin clashes" applies to the device as it is
used; they come back if the Fire's own bottom goes back on, and the
firmware does nothing about them. Start-up log after the swap: battery 100
% (the 0 % before was the Fire bottom's battery), PSRAM as before, idle
input peak 7, still no card in it.

A card put in without a restart (19 Nov 2026, asked: does a card need a
restart?; before, the card was tried only at switch-on and on arming).
While the lamp says NO CARD, and only then, the firmware looks at the slot
once a second (`watchCard` in main.cpp, rules in
`lib/recorder/card_watch.h`, 6 tests) and mounts a card that appears; if
armed it starts listening. The card polled all the time was not wanted, so
with a working card in nothing is looked at: a card taken out is still
found only when the next take cannot be written. A first version that read
the card every second while listening was cut back for that reason; do not
bring it back without asking. The look at an empty slot is a "go idle"
command sent by hand (`cardAnswers`, a millisecond or two), because the
card library's own attempt takes 0.6 s to fail and freezes the screen and
buttons for that long; it is only ever sent to a slot the library has
nothing mounted in. A card that fails but is still there stays mounted
(FILES must still be able to delete from a full card); one that has gone is
unmounted first. The slot has no card-present signal of its own, as far as
known. Also: with no card (or after a card error) a press of the middle
button on TAPE now tries the card at once; before, the first press disarmed
without showing anything. Built for both cores, flashed to the Fire.

First try with a real card, on the Fire (19 Nov 2026): the look saw the
card the moment it was pushed in, but it was never mounted, for two reasons
the log gave. The try at the moment of insertion failed to start the card
(commands 0x37 and 0x29 unanswered: contacts still settling), so a card now
gets three tries, a look apart (`CardWatch::kTries`). And the card itself
has "no valid FAT volume" (the same at switch-on with it in): it needs
formatting as FAT32 with a Master Boot Record. So a card going in and being
MOUNTED has still not been seen. The lamp says NO CARD for such a card too,
which is why it looked as if nothing was happening.

A card that cannot be read raises a question (19 Nov 2026, asked for: a
dialog when an unreadable card is inserted, after turning down "BAD CARD"
on the lamp and seeing mock-ups of UNREADABLE on the lamp, a FORMAT? label
on the middle button, and a blank cassette with a question mark; the dashed
"empty deck" for no card was in those mock-ups too and was not taken up).
When a card in the slot has failed its three tries, the question comes up
by itself over whatever screen is showing: "CARD / CANNOT BE READ / ERASE
AND FORMAT?", NO on the left, YES on the right, the middle button puts it
away, laid out like the delete questions (`drawCardQuestion` in ui.cpp;
`ui::Recorder` has `cardUnreadable`, `cardAsked`, which goes up each time
the screen should ask, and `formatting`). Presses are ignored for its first
second: it may come up just as a button is being pressed for something
else, and a yes erases the card. After NO the lamp on TAPE says UNREADABLE
(NO CARD is for an empty slot only), and a press of the middle button there
tries the card once more and asks again. Taking the card out puts the
question away. YES is `ui::kFormatCard`: the screen says "MAY TAKE A MINUTE
/ FORMATTING..." and stands still (card and display share their wires)
while `formatCard` in main.cpp mounts the card with the library's
format-if-empty option, which formats only a card with no file system it
knows and leaves a readable one untouched; then "Card formatted" as a
notice, or "Could not format" as a problem. In the simulator: `q` in a
scene's presses puts such a card in (scenes `card-*`), and C in the window
goes through card, no card, unreadable card.

Tried on the Fire (19 Nov 2026) with the card that had no FAT volume: the
question came up (also at switch-on with the card in, about 3 s after the
start), YES formatted it in 7.9 s and it was mounted; after a restart it
mounted normally. So the words while formatting are now "ONE MOMENT", not
"MAY TAKE A MINUTE". The card's size is not known here; a much larger one
will take longer in proportion. Not yet seen: NO and the UNREADABLE lamp,
the question over other screens, a failed format. Note for testing: opening
the serial port from the Mac restarts the device.

The pictures page has a group for the card question (19 Nov 2026, by
request): `sim/shots/index.html` is put together from the scenes' names, by
the word before the first hyphen, and `card-*` had no group, so those five
pictures were taken but left off the page. `GROUPS` in `sim/after_build.py`
now has it, and the build stops with a message if a scene's name fits no
group. A scene with a new first word needs a group there.

No dim second lines on the questions (19 Nov 2026, by request): a question
is a heading in large capitals and one line in the accent colour, nothing
in grey between them. One recording: "SKETCH 010 / DELETE FROM CARD?" (its
length is gone from the question; the list has it). The card: "CARD
UNREADABLE / ERASE AND FORMAT?", and while formatting "CARD /
FORMATTING..." ("ONE MOMENT" is gone with the rest). This replaces the
wording given for both in the sections above. Spacing (by request, same
day): the heading starts on the same row as the group questions' big number
(43) and the accent line comes the same 23 empty rows under it, so at 87
where the group questions have it at 112 (`kQuestionTop`, `kQuestionAsks`
in ui.cpp). Flashed to the Fire.

No restart after entering a Wi-Fi network (19 Nov 2026, asked: does the
device have to restart after setting up Wi-Fi?; it did not, the restart
dated from before the hotspot could be opened and closed while running).
Saving on the page now hands the name and password to the network task
(`net::save`, then `keepUp` in network.cpp), which half a second later, so
that the page's reply goes out, closes the hotspot, or leaves the network
it was on, and joins the new one. A take being recorded carries on; before,
it was ended. The page says "The device is joining that network now", its
button is "Save", and it stops being served for Wi-Fi once saved. The code
on the screen goes away by itself when the hotspot closes and SETUP shows
the WI-FI row, RECONNECTING until joined. `dropsync::restartWanted()` is
gone from the library, its README and main.cpp. As before, a wrong password
is not noticed: the row stays on RECONNECTING and the old network is
forgotten. Built for both cores and flashed to the Fire; NOT yet tried,
neither from the hotspot nor from a network the device is on. To watch on
the Basic when it is tried there: uploads after a change of network, since
the restart also gave them fresh memory (they stall below about 50 KB
free). This replaces "saving restarts the device" in Step 6 above.

A bar on FILES for the recording being uploaded, and NOT UPLOADED (19 Nov
2026, asked for: progress bars on the files list too, and perhaps a better
heading than WAITING). The row of the recording on its way to Dropbox has a
bar at its right end in place of its length, the same kind as the notice's
on TAPE (`drawRowBar` in ui.cpp; `ui::Recorder::sending` is its number, 0
if none). Only the bar is drawn again as the upload gets on. With the mark
on that row the bar stays (no "DELETE?"), the middle label says UPLOADING
and a press does nothing: main.cpp would refuse to delete it anyway.
Uploads go oldest first, so the bar is on the group's bottom row. The
group's heading is NOT UPLOADED, my choice of word, not yet confirmed:
WAITING did not fit a recording that is on its way. Its delete question
reads "2 NOT UPLOADED / SKETCHES". In the code and in older sections here
the group is still "waiting". Scenes `files-sending*`. Seen in the
simulator only; flashed to the Fire, which has no Wi-Fi or Dropbox set up
yet.

Flashing the Fire is faster (19 Nov 2026, by request): `upload_speed =
1500000` in `[env:fire]`. Measured: the firmware goes over in 10.8 s, five
times out of five, where 460800 took 20.8 s; an upload with nothing to
compile takes 19 s in all through PlatformIO, 25 s before. 921600 fails on
the Fire as on the Basic; 2000000 worked the once it was tried (9.2 s). The
Basic stays at 460800: it was not on USB to try. To try a speed without
touching platformio.ini, call esptool.py itself with `--baud`; the
`PLATFORMIO_UPLOAD_SPEED` variable does not override the file.

Headphone volume 100 (19 Nov 2026, the output from the Fire seemed quiet,
and 100 was chosen for now): `setSpeakerVolume(100)` in main.cpp, 82
before, as in m5drums. The library turns that into the codec's output
steps, 0x21 now and 0x1B before; by the ES8388 datasheet as remembered, not
re-checked, that is 9 dB louder and the most there is. Whether the Fire
really was quieter than the Basic is not known: the firmware is the same on
both, and nothing was measured. If it comes up again: the codec's input 2
is wired to its headphone output, so the output can be measured with a test
build. Flashed to the Fire. The same day noise was heard with the device on
USB; cause not looked into (see the ground loop remark under "Stereo"; the
louder output also lifts whatever noise there is by the same 9 dB).

Stereo tried on the Fire and switched off again (19 Nov 2026, by request;
then loud noise was reported coming through). The code is in and stays:
`config::kStereo` (now false) with PSRAM gives two-channel takes, left
first in the file, the cassette's label says STEREO, FILES reads each
file's length from its header so mono and stereo takes can share a card
(`wav::bytesPerSecond`), and the left channel's loss is undone by
`lib/recorder/channel_fix.h` (a first-order shelf fitted to the 17 Nov
measurements, +16 dB above about 470 Hz, with tests). What stops it is
noise on the left input itself, not the loss: with the gain at +6 dB the
right channel idles at a peak of about 10 (-70 dB) and the left, as it
arrives, at 160 to 1300 (-46 to -28 dB), coming and going; the correction
turns that up to -30 to -15 dB, which is also above the threshold, so a
take of noise started by itself (sketch004 on the Fire's card, 22.7 s). So
the 17 Nov note that this channel "sits at about -37 dBFS, which is noise"
was right after all. Not caused by any of the module's switches: all eight
settings of setHPMICStatus, setMICStatus and setHPMode gave 180 to 450 on
the left and 10 on the right. Guess, not tested: the left input's branch to
the headset-microphone circuit (C9, U6, R6 to the supply) brings the
supply's noise in, so removing C9 might cure both the noise and the loss;
that needs soldering. Not known: whether a source was plugged into the jack
during these measurements (a low source impedance would short some of it
out, but through 22 k not much). The measuring code is in main.cpp, built
only with `PLATFORMIO_BUILD_FLAGS=-DLEVELS`: each channel's peak once a
second, and at start-up the eight switch settings for 3 s each. Do not turn
kStereo on again without first saying to take the headphones off.

The left-channel correction is gone again (19 Nov 2026, by request):
`channel_fix.h`, its four tests and its two settings in config.h are
deleted, and the paragraph above is out of date on that point. With kStereo
on, the left channel would now be recorded as it arrives. 72 tests. If the
correction is ever wanted: a first-order shelf, loss from 74 Hz complete at
468 Hz, fitted the 17 Nov measurements to within 1 dB.

Removing C9, looked up (19 Nov 2026, wanted tried, by someone not practised
at soldering). The schematic again, read from the PDF this time: jack J1
pin 3 goes through R9 (22 k) to MIC_MONO_IN and on through C14 to the
codec's LIN1. C9 (100 nF) joins MIC_MONO_IN to a node that has R6 (3.3 k)
to AUDIO_VDD and goes to U6, an FSUSB42 switch, which connects that node to
one of the HEADPHONE jack's two sleeve contacts (HP_P1, HP_P2) and ground
to the other: it is the headset-microphone input and its power feed. So
through C9 the left line input is tied to the supply by 3.3 k and to the
headphone jack's ground side. C9 has no other job; without it only a
headset's microphone stops working. Not known: where C9 is on the board
(the schematic has no layout, and no board drawing was found), its size
(the schematic says only 100nF/50V), and, strictly, whether the noise comes
in through it: the other candidate is the jack side (Q1 and R16, the
microphone power feed on pin 3, or simply nothing plugged in). A source
plugged in and silent shorts the jack side out, so noise that stays with a
source attached comes in after R9, which leaves C9. Check that with the
-DLEVELS build before anything is unsoldered.

C9 on the board, from photos of both sides (19 Nov 2026; board "ModuleAudio
V1.0 20250311"). A reading of the photo, NOT confirmed with a multimeter:
U6 is the 10-pin chip with legs on two sides between the two jacks, on the
side with the codec. Its pin-1 dot is at the corner nearest the headphone
jack and the board's edge. Two tan (capacitor) parts sit beside it: the one
on the codec side, between the chip's legs and a black resistor, is taken
for C9 with R6 next to it; the one on the board-edge side, by pin 1, for
C17. The reasoning is only that the schematic has two capacitors at U6 and
the photo two tan parts there, C17 belonging at the supply pin. C9 could
instead be among the capacitors beside the codec. The test that settles it,
power off, a cable in the INPUT jack: one end of C9 reads 22 k to the
cable's tip and neither end is joined to its sleeve; C17 has one end joined
to the sleeve. Size, measured against the chip's 0.5 mm leg spacing: about
1.0 x 0.5 mm (0402), with 0.4 to 0.5 mm to the chip's legs on one side and
to the resistor on the other. The numbers back C9 as the cause of the loss:
22 k and 100 nF give a corner at 72 Hz (measured: from 74 Hz), and R6
behind it a floor of -18 dB (measured: -16). By the same sum the supply's
noise would reach the left input almost whole even with a source plugged
in. Marked crops were made in the session's scratchpad, not kept in the
project.

Confirmed by someone else's write-up (19 Nov 2026):
https://yo3hjv.substack.com/p/ham5dsp-another-hw-problem-with-m5stack
(Adrian YO3HJV, 15 June 2026). Same module, same fault: the tip (left)
channel tilted, "approx. -6db at around 200 Hz and -17db above 500 Hz", the
ring flat; his cure was removing C9, after which both channels work
equally. His photo circles the same part as the photo reading above: the
tan one between the 10-pin chip and the resistor, on the codec's side of
the chip (his picture is the board turned half round). He left the
capacitor standing on one pad so it can be put back. He says nothing about
noise, so that C9 also brings the noise in is still not shown by anyone.

C9 is off the module, and the noise went with it (20 Nov 2026). C9 was
unsoldered, and by accident the black resistor beside it, taken for R6,
which only fed the same headset-microphone circuit; so the HEADPHONE jack
is now output only. Measured straight after with the -DLEVELS build on the
Fire, gain +6 dB, mono: the left channel as it arrives idles at a peak of 9
to 12 (-70 dB), the same as the right, in all eight switch settings and for
20 s after; it was 180 to 450 before. Not known: what was plugged into
either jack during this. Not yet measured or heard: that the left channel's
loss is gone too (that needs a source), and a stereo take. kStereo is still
false and the measuring build is on the Fire (it behaves as the normal one
after a 24 s switch test at start-up). The rule about saying to take the
headphones off before turning kStereo on still stands.

Stereo is on (20 Nov 2026): `config::kStereo` is true and the normal build
is on the Fire; the Basic, without PSRAM, stays mono. Checked first with
the measuring build in stereo: both channels idle at 9 to 13 (-70 dB)
through the eight switch settings and after, and no take started by itself.
One new thing in the log: the codec's switch-on thump now reaches full
scale ("loudest 32768", 4322 in mono, where only the right channel is
looked at); the start-up wait covers it (settled after 780 ms). Not yet
done by anyone: a stereo take recorded and listened to, the left channel's
frequency response with C9 off, FILES showing the right length for stereo
takes, a stereo upload. A stereo take is twice the size, so uploads take
twice as long. This replaces "switched off again" in the sections above. A
module that still has its C9 needs kStereo false.

The battery's outline is green while charging (20 Nov 2026, by request: so
it shows even with no bars): outline and bars both green then, where only
the bars were (`drawBattery` in ui.cpp). Scenes `tape-charging` and
`tape-charging-empty`. Seen in the simulator; flashed to the Fire.

One meter bar per channel in stereo (20 Nov 2026, by request): on TAPE the
meter is two thin bars in the space of the one, 5 rows each with 2 between,
the left channel above the right (`Bar` and `drawMeter` in ui.cpp); in mono
it is the one bar as before. No L or R beside them: there is no room at the
column's edge, and they were not asked for. Each bar has its own red end
for clipping. The mark for the level that starts a take is still one
triangle above both; a take starts when either channel passes it.
`ui::Recorder` has `levelRight` and `clippedRight`, and in stereo `level`
is the left channel's. Scenes `tape-stereo*`. Seen in the simulator;
flashed to the Fire, not yet looked at there.

The two bars at the single bar's height (20 Nov 2026, asked for: the same
height as the one bar): each is 12 rows, 2 between them, the top one where
the mono bar is, and in stereo the notice sits 14 rows lower (184,
`kNoticeStereoY`), its last row level with the cassette's. Mono is
unchanged. Shown beside the thin version, and this one was chosen. The thin
version was 5 rows each in the mono bar's 12, with the notice left where it
was. Scenes `tape-stereo-sending` and `tape-stereo-saved` show the moved
notice. Flashed to the Fire.

48 kHz and 24 bits (20 Nov 2026, decided: 48/24, set in a config file):
`config::kSampleRate` (48000) and `config::kBitsPerSample` (24) in
`include/config.h`. The rate applies to both cores. 24 bits, like stereo,
is only used with PSRAM, so the Fire records 48 kHz, 24 bits, stereo (288
KB a second, 3.3 times a 44.1/16 mono take) and the Basic 48 kHz, 16 bits,
mono. For 24 bits the I2S driver runs with 4 bytes a sample, the sample in
the top three, and the codec is set to 24 bits; the file has 3 bytes a
sample. Levels, the meter and the level that starts a take stay on the
16-bit scale. `wav::buildHeader` takes the bits, and `HeldBlocks` holds
bytes. The cassette's label says "48/24" (the rate in whole kHz, so 44.1
would read "44/16"). 73 tests. Measured on the Fire, without ears, with the
-DLEVELS build:
- Input at rest: 10 to 12 on both channels (-70 dB), as before.
- Output: the codec's input 2 really is wired to its headphone output,
  but only one channel's loop carries anything. A 1 kHz tone at 1 % of
  full scale, played at volume 40, comes back at 18 to 20, the same at 16
  and at 24 bits: so what is played at 24 bits is in the right form.
- Which is which: a tone played as the second of each pair comes back as
  the first read. The first read is the jack's right channel (17 Nov, with
  a source). So, taking the loop to join the same side's output and input,
  as the board's printing says, playing goes left ear first and reading
  right channel first. Until now monitoring played pairs back as read,
  which in stereo (a day old) put each channel in the wrong ear; now each
  goes to its own (`kRightRead`, `kLeftPlayed` in main.cpp). NOT confirmed
  by ear: to be checked with a source on one side only. The files' left and
  right do not depend on this.
- The card keeps up: two 3 s takes started over serial (the SCREENSHOT
  build's `t`), 288 KB a second: no frames dropped, 5 KB of the 2 MB
  buffer used at most, slowest write 9 ms. Short takes, nothing uploading.
Not yet done: a take recorded and listened to, a long take, an upload
(288 KB a second is more than the 250 KB a second uploads have managed,
so sending now takes longer than the take lasted), the Basic at 48 kHz
(builds, not flashed: its 16 KB buffer now holds 170 ms). The library's
`setSampleRate` treats 44.1 and 48 kHz differently (a clock-halving bit
at 44.1 only); not looked into, 48 kHz measures fine. The -DLEVELS build
no longer tries the module's eight switch settings; it runs the output
check at start-up instead and stays at volume 40. The -DPROBE_INPUTS
build records 16 bits, and its test tones were made for 44.1 kHz.
A take that is not kept now logs the card's figures too.

The module's three lights, looked into (20 Nov 2026, asked: could they do
something fun, such as mimicking the meter, and what would it cost in
battery). Nothing built yet; what they should show is not decided. Facts:
three WS2812C-2020 on the module's 3.3 V supply (its schematic), driven by
the module's own controller, set over I2C with the library's `setRGBLED`,
`setAllRGBLED` and `setRGBBrightness` (0 to 100). By the part's datasheet
(mirrored copies), 5 mA a colour at full, so 15 mA a light on full white
and 45 mA for all three, under 0.5 mA each when dark. Measured on the Fire
with the -DLEVELS build, input at rest, gain +6 dB, peak of each channel:
lights off 10 to 11; steady white, full or a third, 10 to 12, so no noise
from lights that stay as they are; all three switched between full white
and off 25 times a second, 18 to 20 (about 6 dB more noise); the same at a
third brightness, 12 to 14. So sudden changes of the lights' current reach
the recording, in proportion to the size of the step. A meter on them
should be dim, one colour, and fade, and be measured the same way before it
is kept. That the lights actually lit was not seen by anyone (the noise
changing says the current did). The device's own current has never been
measured (the power chip only reports the battery in quarters), so any
percentage for battery life is an estimate. The -DLEVELS build now runs
this lights test at start-up (20 s).

The lights are a lamp (20 Nov 2026, the quieter alternative was chosen over
a meter on them): all three green while a sound would start a take, red
while recording, dark otherwise (disarmed, no card, while a take is being
closed). Never blinking, and each change faded over a third of a second,
red rising as green falls so the lights' current stays level
(`lib/recorder/lamp_fade.h`, 4 tests; `showLamp` in main.cpp). Brightness
and the two colours are in config.h (`kLampBrightness`, 25 of 100, a guess:
nobody has said how bright that looks; 0 leaves them dark). Measured with
the -DLEVELS build, which now tries the lamp's own changes in place of the
white flashing: dark, steady green, green to red and back once a second
(faded, and all at once), dark to green and back: the input at rest stayed
at 9 to 12 on both channels in every case, the same as dark. So no noise
from the lamp that can be measured this way. By the datasheet's figures one
colour on three lights at a quarter brightness is about 4 mA. 77 tests.
Flashed to the Fire; NOT yet seen by anyone, so whether the lights light,
which colour is which, and how bright they are is still to be said.

The lamp was seen working the same day.

Negative gain, looked up (20 Nov 2026, asked for: negative gain, for a
modular synth that is very hot). Nothing changed yet. From the ES8388
datasheet (rev 5.0, July 2018) and its user guide (2011), read as text this
time, not from memory:
- The input amplifier we set (ADC control 1) goes from 0 to +24 dB in 3 dB
  steps. There is no setting below 0.
- Full scale at the codec's pin is AVDD/3.3 Vrms, so 1 Vrms; its input
  impedance is 20 k. With the module's 22 k in series that puts full scale
  at the jack at about 2.1 Vrms, plus or minus 3 V. A modular's usual plus
  or minus 5 V is about 4.5 dB over that. (The module's 22 k also limits
  what such a signal can push into the pin to a fraction of a milliamp.)
- The digital volume after the converter (ADC control 8 and 9) goes down
  to -96 dB, but cannot undo clipping that happened before it.
- The automatic level control, which we switch off, moves "the PGA gain"
  between a least and a most that can be set: least -12 to +30 dB, most
  -6.5 to +35.5 dB. Held between -12 and -6.5 dB it would be a pad of 6.5
  dB with a limiter taking up to 5.5 dB more. NOT known: whether that
  gain really acts ahead of the converter (the documents call it the PGA
  and speak of preventing clipping, but do not say so outright), and
  whether the pin itself clips first, which by my estimate it would from
  about plus or minus 4.5 V at the jack. Untried.
A way to test without a synth: the right channel's loop from the headphone
output to input 2 has about no loss, so a full-scale tone at full volume
overloads the input by 4.5 dB. That tone is very loud in headphones: only
with them unplugged, and only after saying so first. Decided (20 Nov 2026):
the synth gets turned down instead. So no step below 0 dB is being built
and the test above was not run.

Which jack is which, on the screen (20 Nov 2026, asked for because which
jack is in and which is out kept being forgotten: shown subtly, without
ruining the tape screen, ideally part of it). Where the jacks are, as
reported: with the screen facing you and the buttons at the bottom, both
are on the LEFT edge, INPUT above, headphones below. By my measuring of a
photo the input jack is level with roughly the middle of the screen's upper
half and the headphone jack with the strip below the screen; not exact. The
module's lights are then on the top edge. The left edge is where the
cassette comes in, so the marks go on the cassette: an arrow pointing in at
the left edge of its window, at the reel's height, and a mark in the little
box at its bottom left. Three mock-ups shown (drawn onto a picture, not
built): A arrows only, B arrows with IN and OUT, C arrow in and a
headphones sign for out. I recommended C.

The answer: ideally right next to the jacks, and simple arrows are fine. So
position came first and the marks left the cassette. Where the jacks are
against the screen, measured on M5Stack's own size drawings (the module's,
M144_Model_sizel, and the Fire's, "module size.jpg", both linked from their
pages), which supersedes my guess from the photo above: the screen's
picture area starts 12.1 mm below the device's top edge and is 30.2 mm
tall; the jacks' centres are 17.2 and 36.9 mm below the same edge, 20 mm
apart. That puts the input level with row 40 of the 240 and the headphones
with row 196, taking the module's outline to sit flush with the core's;
good to perhaps 4 rows (half a millimetre). Those rows are the cassette's
top and bottom edges, so the arrows sit just clear of it: a small dim arrow
pointing in at row 39 and one pointing out at row 201, 4 wide and 7 high,
at the left edge (`jackArrow`, `kJackInY`, `kJackOutY` in ui.cpp). On TAPE
only. Built for both cores and seen in the simulator; NOT flashed: the Fire
was off USB when it was ready. Whether they line up with the real jacks is
still to be said (8 rows to a millimetre).

Then, the same day, asked for: the whole thing done together, the tape
design tweaked too, without spoiling its look. The cassette's top and
bottom edges are at rows 45 and 194, so they already run past the two jacks
to within 5 and 2 rows (0.6 and 0.25 mm, inside what the measuring is good
for). Idea shown as three mock-ups, drawn onto a picture, not built:
arrowheads riding on the cassette's own outline at the left edge, pointing
in on the top edge and out on the bottom one, so the outline reads as the
way the sound takes. 1: white like the outline, cassette untouched (my
recommendation). 2: the same in the accent colour. 3: white, with the
cassette stretched to rows 40 to 196 so its edges are exactly level with
the jacks. Waiting for a pick.

1 was picked to try. Built: `jackArrow` in ui.cpp draws a white arrowhead,
4 wide and 7 high, on the cassette's top edge pointing in and on its bottom
edge pointing out, 5 pixels from the screen's left edge (`kShellTop`,
`kShellBottom`). The separate dim arrows are gone. The simulator's picture
is the mock-up pixel for pixel. Flashed to the Fire; not yet said whether
it lines up and reads well on the device.

Hiss from the built-in speaker (20 Nov 2026, reported: a little, with an
ear close by). Not looked into beyond the code: the speaker's amplifier is
always powered and its input, GPIO25, is held low since 18 Nov, so what is
left is taken to be the amplifier's own noise. As far as I know this core
has no pin that switches the amplifier off (from memory of M5Unified, not
checked). It is not in the recordings or the headphones, which come from
the module. If it is to go: unplug the speaker inside the core. Not known:
whether it changes with Wi-Fi or uploads.

Playing sketches back, being thought through (20 Nov 2026). Nothing built.
Asked: could the built-in speaker play when nothing is plugged in, for
hearing the input live and for playing sketches back; then decided to wait
with the speaker and think about how to play files first. Speaker facts for
later: the module's library has `getHPInsertStatus` (untried); the core's
speaker runs off I2S port 0 and the module off port 1; M5Unified's speaker
driver by its defaults holds 8 buffers of 256 and a task, 10 to 15 KB by my
estimate, which matters on the Basic only. Proposal shown as three mock-ups
(`play_mock.py` in the session's scratchpad draws them onto the simulator's
pictures with the display's own font): pressing a sketch on FILES opens its
page, "SKETCH 010 / PLAY OR DELETE?", DELETE on the left button (which then
asks the question there is now) and PLAY on the right; and two places for
the playing to show: X on the cassette, TAPE saying PLAY with a play sign
for the lamp, the sketch's name on the label, the counter running, the
meters moving and the notice line showing how far (my recommendation), or Y
on the sketch's own page in FILES with the time and a bar. Open questions
put: X or Y; and what a sound on the input does while a sketch plays (I
suggested: it starts a take as always and ends the playing). To build it:
the main loop reads the file (the card shares its wires with the display)
into a buffer the capture task plays from in place of the monitoring;
sketches from before 20 Nov are 44.1 kHz, 16-bit, mono and need converting
on the way.

Playing sketches back is built (20 Nov 2026), as then chosen: Y, the left
button delete, the right play (changing to stop), and no "play or delete"
on the page, only the time and a playhead. Pressing a recording in the
FILES list opens its own page: its name, "0:07 / 2:57" in the accent
colour, and a bar. Left is DELETE, which asks the question there was before
(NO goes back to the page); right is PLAY, STOP while it plays; the middle
button goes back to the list and ends the playing. This replaces "pressing
on a recording asks about deleting it"; the marked row shows its length
again, no DELETE? tag (the headings keep theirs). Sound comes out of the
module, in place of the monitoring, so in the headphones; nothing on the
built-in speaker.
- What a take does to it (asked: what happens when playing while recording;
  my rule, not confirmed): recording comes first. A take that starts ends
  the playing, and during a take the right button says RECORDING and does
  nothing.
- How: `startPlaying`, `pumpPlaying`, `stopPlaying` in main.cpp. The main
  loop reads the file in chunks of 512 frames, for at most 10 ms a pass,
  turns it into audio as the codec is given it (`lib/recorder/
  play_convert.h`: any of 16 or 24 bits, mono or stereo, any rate, by
  straight lines between samples; 6 tests) and puts it in a ring of 256
  KB (two thirds of a second) that the capture task plays from while
  `playOn`. `wav::readFormat` reads a file's header. Only with PSRAM: on
  the Basic the page has DELETE alone (`ui::Recorder::canPlay`). It looks
  for the file in the folder the list had it in and then the other, since
  an upload may have moved it.
- Measured on the Fire, without ears, through the codec's own loop (the
  -DSCREENSHOT build's letters g, p, q, r, x, i, I, with -DLEVELS for a
  low volume): three test recordings written by the device, 2 s of a 1
  kHz tone at a tenth of full scale. The old kind (44.1 kHz, 16 bits,
  mono) and the new (48 kHz, 24 bits, stereo, tone on the right only)
  both came back at 112, for 2.0 s; the one with the tone on the left
  only did not come back, as it should not (only the right side loops).
  Stopping half way works. 112 of 3277 is the same share as the output
  check's tone once the input's own noise is taken off its 18 to 20, so
  the level is right.
- A trap found on the way: a helper named `word` inside `readFormat`
  worked in the tests and gave wrong numbers on the device, because
  Arduino has a macro of that name. Do not name things `word` in code the
  device builds.
- Not yet done by anyone: listening to it; a real sketch, old or new; a
  long one; playing during an upload; the page on the device itself.
  83 tests.

The middle button shows how deep you are, on FILES as on SETUP (20 Nov
2026, asked for: SETUP's highlighted button three levels deep used
throughout, and on the files list the sketch's name on the middle button).
In the list it is the marked row's name in a border (SKETCH 010, NOT
UPLOADED, UPLOADED; "DELETE?" and my "OPEN" before). On a recording's page
and on the delete questions it is the name on a filled box (the group's
name for a group's question). The row being uploaded shows its name too,
where it said UPLOADING; pressing it still does nothing. Not changed: the
question about a card that cannot be read, which comes up over any screen
and is not a level you go into. Seen in the simulator; flashed to the Fire.

Cleared out (20 Nov 2026, asked for: delete the cruft that had built up,
takeNNN.wav included). Gone from the code, so the sections above that
describe them are history:
- The -DPROBE_INPUTS build and `probeInputs()` (the 17 Nov stereo probe).
- From the -DLEVELS build: the output check at start-up (`checkOutput`)
  and the lamp and lights tests. What is left of -DLEVELS is each
  channel's peak once a second. It no longer starts at a low volume: turn
  VOLUME down on SETUP before playing test tones.
- Files named takeNNN.wav: not listed, uploaded, repaired, played or
  deleted any more; one left on a card just stays there. Only
  sketchNNN.wav is a recording (`take_name.h`). Not checked: whether the
  Basic's card still holds any.
- The start-up line that removed the NVS key `colour`, and the
  `include/secrets.h` line in `.gitignore`.
Kept on purpose: the -DSCREENSHOT build, with its playback test letters
until someone has listened to a sketch played back (then g, p, q, r, x,
i, I can go too). Offered and not done: rewriting this file as "how it is
now" with the history moved to a file that is not read every session;
and dropping the Basic-only code if the Basic is retired. 85 tests.
`src/main.cpp` went from 1516 to 1350 lines. Flashed to the Fire; the
Basic has none of 20 Nov's changes.

Next, in order: more comments on the screens, if any. On the Fire, repeat
the upload test alone and during a take. Since the audio driver's buffers
were shrunk, a take on the Basic recorded with no dropped frames and a
longest capture gap of 5 ms; nobody has yet listened to one.

Stereo (measured 17 Nov 2026 on the Basic; stereo is wanted at some point):
with 440 Hz on the left and 880 Hz on the right played from the Mac into
the LINE/MIC jack, the codec's input 1 (ADC control 2 = 0x00) records the
source's right channel on its left channel at -17 dB and the source's left
channel on its right channel at -29 dB, with more than 50 dB between them.
So both channels arrive, swapped, and the source's left is 12 dB quieter.
Input 2 carries nothing. The earlier notes that the input is mono and the
right channel "noise" were wrong: that was the source's left channel. Not
yet known: how noisy the quieter channel is once its gain is made up (the
codec can set the gain of each channel separately, ADC control 1), measured
without the Mac attached (USB plus the headphone cable makes a ground
loop). The firmware still records mono, the codec's left channel, which is
the source's right. Stereo doubles the data: too much for the Basic's 16 KB
buffer, fine with PSRAM. The measuring code is `probeInputs()` in
`src/main.cpp`, built only with `PLATFORMIO_BUILD_FLAGS=-DPROBE_INPUTS`;
the test file was 45 s of the two tones at a quarter of full scale.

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

Power button (17 Nov 2026): one short press of the red button turns the
device on and off, set up as in m5drums (IP5306 register 0x01, bit 5 on,
bit 7 off). The firmware cannot see the press, so switching off during a take
leaves that take without its header. The Fire also has an IP5306 at 0x75
(M5Stack's page); whether the same setting behaves the same there is untried.

Battery use while off, looked up (20 Nov 2026), not measured: off means the
power chip stops making 5 V, so the ESP32, screen, card and module get
nothing, but the chip itself stays on the battery to watch the button. A
mirrored copy of the IP5306 datasheet gives 50 uA from the battery in
standby (VIN 0 V, VBAT 3.7 V); the official one was not opened. That is
about 1.2 mAh a day: some three months for the Basic bottom's 110 mAh, over
a year for 500 mAh, before the cell's own self-discharge. The Module Audio
draws nothing from the battery line: on its schematic the bus's BAT and 5V
pins go nowhere, and everything on it (codec, controller, the three lights)
hangs off the bus's 3.3 V. It also has a plain green light of its own,
LED1, through 22 k from that 3.3 V (about 0.06 mA), lit whenever the core's
3.3 V is there. Not known: what the battery module draws.

OPEN, seen on the Fire the same day (20 Nov 2026): on unplugging USB the
display went off but the light on the audio module stayed lit; on plugging
USB in, the module's light came on but not the display; a push of the power
button brought the display on as well. Every light on the module runs off
the core's 3.3 V, so in that dark state the core has power but the firmware
is not showing anything, and the battery is being used (the standby figure
above does not apply). The red button also resets the processor, and a
reset with the power already up starts the firmware. So the guess, NOT
tested: the processor fails to start when power arrives, and only then.
Unplugging counts as power arriving: the power chip's register 0x01 reads
0x3D, whose bit 2 by the chip's register list (from memory) means "start
the 5 V again after USB is taken away". Switching on with the red button on
battery works because the button holds the reset while it is pressed.
Suspects are the pins the processor reads once at reset that the module is
wired to: GPIO0 (the module's MCLK; low at reset means wait for a download,
dark screen) and GPIO12 (WS; high at reset sets the flash supply wrong, no
start). On a reset with power up the start-up line reads boot:0x17, both as
they should be. Not known: which light was meant (LED1 or the lamp),
whether the Basic does the same, whether it did before the module's C9 and
resistor came off. How to look without restarting it, worked out the same
day: open the port with pyserial leaving DTR and RTS as they are (setting
them false is what restarts the device; with them left alone nothing came
over the port and no start-up log appeared), listen a few seconds for a
start-up loop, then send the ROM's sync command (c0 00 08 24 00 00 00 00 00
07 07 12 20, 32 times 55, c0) at 115200: a reply containing c0 01 08 means
it is waiting for a download. Tried only on the running firmware (no reply,
as expected); the dark state has not been probed yet. Until this is
understood: after unplugging, a lit light on the module means the device is
on; a press of the red button on battery then switches it off.

Narrowed down, and worked round, the same evening. Unplugged: everything
went off for a second, then the green light came on, screen dark; a press
of the red button put the light out (so it was on, and that switched it
off). Plugged back in from properly off: light and screen both came on, and
the port showed the firmware's own start-up log without anyone resetting
it. So the processor fails to start only when the power chip brings the 5 V
back by itself a second after USB is taken away; why is still not known
(the suspects above stand; it cannot be probed, since the USB that would
carry the probe is what has just been removed). The dark state has never
been probed. Worked round: the firmware now clears bit 2 (0x04) of the
power chip's register 0x01, which M5Stack's own library calls
VIN_ENABLE_BIT (`setPowerVin`), so the 5 V is not started again and taking
USB away switches the device off; the red button switches it on. The
register now reads 0x39 in the start-up log. The chip cuts the power on
unplugging either way, so nothing is lost by this that worked before, but a
device started on USB cannot be carried off running. Flashed to the Fire;
built for the Basic, not flashed there. Tried on the Fire straight after:
plugging in is seamless and just starts charging, unplugging turns it off.
So going onto USB while running on battery interrupts nothing; only coming
off USB does, and that now ends in a clean off. The gap on unplugging is
the power chip's (a power-bank chip with separate charge and boost modes),
as far as known not something a setting removes; asked whether it should
not in theory just carry on working, the answer was this.

Restart after unplugging, being looked into (20 Nov 2026, asked for: the
restart made to work, instead of switching off). Wrong above: the dark
state CAN be probed, because plugging USB back in is seamless and so
carries it onto the port. A test build for that,
`PLATFORMIO_BUILD_FLAGS=-DRESTART_TEST`: it sets bit 2 again, and a task
prints "alive: up N ms, reset reason R, in setup/loop" once a second. Read
with the port opened leaving DTR and RTS alone; that was checked to restart
nothing (the uptime carried on). First try with it: unplugged, and this
time it restarted; read after plugging in again: up 18 s, reset reason 1
(power on), in the loop. So the failure does not happen every time: twice
dark (the normal build, bit 2 as the chip had it), once fine (the test
build). Not known what decides it. Then it was tried more times and worked
every time; the cause is not known and is being watched for. So the cause
is NOT found and the fault may come back. Left like this: the normal build
sets bit 2 again (the restart is wanted, not the switching off; the "worked
round" paragraph above is undone, and the start-up log should read 0x3D).
The alive line and its -DRESTART_TEST flag are taken out again (as cruft,
by request); the paragraph above describes a build that no longer exists.
If the dark screen with the green light is seen again, plug in WITHOUT
pressing the red button, and before anything is flashed or the port is
opened any other way: the ROM's sync, as described above, says whether the
processor is waiting for a download; and the lamp says whether the firmware
is running behind a dead screen (three lights green, red when there is
sound, dark after a press of the middle button). Only "stuck in setup"
against "frozen" cannot be told apart that way; for that, a task started
straight after M5.begin that prints the uptime once a second did the job.
Not known whether the Basic does any of this.

Headphone volume (20 Nov 2026, asked for: a volume control, mainly for
hearing what is being recorded, and for playback too): VOLUME is a sixth
row on SETUP, between THRESHOLD and COLOR, picked and changed like INPUT
GAIN. One volume for the live input and for playing back, since both come
out of the module's headphone jack. Eleven steps of 3 dB, shown as "0 dB"
(the codec's loudest, what it was fixed at and what a fresh device starts
with) down to "-30 dB"; there is no off (my choice: an option to turn
monitoring off was not wanted). Kept in NVS (`sketchbox` / `volume`, 0 to
10). `lib/recorder/volume_steps.h` turns a step into what the module's
library wants (3 tests, 86 in all). The rows on SETUP are now 32 pixels
apart, 38 before. The 1.5 dB per codec setting is from the ES8388 datasheet
as remembered; not measured (it could be, through the codec's own loop).
Not known: whether changing it clicks. The -DLEVELS build still starts at
its own low volume. Scene `setup-volume-picked`. Flashed to the Fire; not
yet tried.

Idea for the Pi version, for later (the owner's, 17 Nov 2026): its Dropbox
linking could also leave out the redirect address and have the code pasted
in, which would remove the self-signed certificate step from linking. Not
started.

---

Added after the diary was moved here.

CLAUDE.md rewritten (20 Nov 2026, agreed after it was named the biggest
piece of cruft: 1,359 lines read in full every session, many overruled by
later ones). It now says only how things are, with lists of what is untried
and what is open; everything above is the old file, unchanged.

FILES list, the mark and the headings again (20 Nov 2026, asked for, a
change of mind: the list starts on the first file, not the heading; marking
a heading lights all the files in its group too, white but without the
accent border or buttons; and perhaps greyer rows "zoomed out"). Going into
the list puts the mark on the first recording (`file_rows::firstMark`),
reversing "onto the top row, a heading" of 19 Nov. With the mark on a
heading, the recordings of its group are white like a marked row, without
the accent bar at the left (`file_rows::lit`); the heading itself still has
the bar and DELETE?. "Zoomed out" was taken to mean the FILES screen before
going into the list: the recordings' names are grey there now, where they
were white, so white only ever means marked or meant. That reading is mine;
it has not been confirmed. Scene `files-on-not-uploaded` is new and the
other files scenes' presses were shifted by one. 86 tests. Seen in the
simulator; flashed to the Fire, not yet looked at there.

No notice for a delete that worked (20 Nov 2026, by request: no "17
deleted" notice on TAPE). Deleting a group or one recording says nothing on
TAPE any more; that it worked shows on FILES. Only a failure is still said
("Could not delete", "In use: not deleted"). The request named the group's
message; taking the single recording's "SKETCH010 DELETED" away with it was
my reading. The scene `tape-cleared` is gone. The tick notice is still used
for "Card formatted".

Problems on the screen you are looking at (20 Nov 2026, asked straight
after the above: should a problem not show on the screen being looked at,
such as the delete screen?). Until now every notice was on TAPE only, so
"Could not delete" or "In use: not deleted" was never seen from FILES. Now
a notice of the problem kind is also drawn on SETUP and FILES, in the top
bar between the screen's name and the icons: the red warning sign and the
words in red capitals, for as long as the notice lasts (`drawTrouble` in
ui.cpp). The top bar was my pick, because it is on every screen and nothing
has to move for it; the pictures (`files-problem`, `setup-problem`) were
shown and nothing has been said yet. Other kinds of notice (saved,
uploaded) stay on TAPE only. An upload that fails says so every 30 s, so
offline with recordings waiting the red line comes and goes on these
screens too.

Chevrons for the jack pointers (20 Nov 2026, asked: would chevrons look
better than arrows? Then B was picked). Shown four versions drawn onto the
simulator's TAPE picture: A the filled arrowheads as they were, B a chevron
one pixel thin, C a chevron two pixels thick, D the thick one with the
cassette's outline cut either side. I recommended C, expecting B to be
faint on the real panel (the mark is about half a millimetre wide); B was
chosen. Same place and size, 4 wide and 7 high, on the cassette's top and
bottom edges (`jackArrow`).

Playing a recording while it uploads (21 Nov 2026, asked for; the day
before the question was whether one could, and the answer was no: a press
on that row did nothing, a rule from before there was any playing). Now a
press opens its page like any other; PLAY works; the left button offers no
DELETE while the upload runs (main.cpp would refuse it anyway). The catch
was the end of the upload, when the file is moved to /sent: a file must not
be moved while open (the card library's own locking is switched off in this
build, so nothing would have refused it). So dropsync got a fourth,
optional setting, `moving`, a function it calls just before the move; the
recorder's `aboutToMove` closes the file if it is the one playing, and
`pumpPlaying` opens it again in /sent and seeks to where it was. The ring
holds two thirds of a second of audio, which should cover the moment. The
page also takes the recording's entry afresh whenever the card has been
read again, so that after the move it knows the recording is an uploaded
one (before, a delete from a page left open across the move would have
looked in the wrong folder). NONE of this has run on the device: trying it
means a real upload, which would put a test file in the owner's Dropbox.
Scenes `files-sketch-uploading` and `files-sketch-uploading-playing`.

The same message asked for the page to change: the playhead bar to go,
because a bar should mean uploading, perhaps a visualizer instead and just
the time while playing. Mock-ups made (`page_mock.py` in the session's
scratchpad): 1 a strip of bars for how loud it has just been, newest at the
right; 2 the meter from TAPE, a bar a channel; 3 two reels that turn. The
upload in all three: the arrow and a 64-pixel bar at the right end of the
name's row. Waiting for a pick. And: the built-in speaker for playback when
nothing is plugged in is next, with a way to switch it off.

The page with the strip (21 Nov 2026, 1 picked of the three mock-ups).
Built as drawn: the bar under the time is gone; while a recording plays, 72
bars two pixels wide show how loud it has just been, one bar for each 80
ms, the newest at the right, so the strip is 5.8 s long; at rest a faint
dotted line. The capture task notes the peak of each block it plays
(`playPeak`), the main loop hands it to the screen
(`ui::Recorder::playLevel`), and `lib/recorder/level_strip.h` keeps the
bars (3 tests, 89 in all). Only the ends of bars that changed are drawn, so
nothing flickers. `playPermille` is gone. The upload on this page is the
arrow and a 64-pixel bar at the right end of the name's row. One thing
changed after the mock-up, mine: with the TAPE meter's range (-60 dB to
full scale) nearly all music would have filled the strip top to bottom, so
its floor is -36 dB; a guess. Seen in the simulator, whose level is made
up; flashed to the Fire, not yet seen or heard there.

Silence gets its own level (21 Nov 2026, asked whether recording stops when
the sound drops below the threshold, then: the threshold is for when to
start; stopping should be after some seconds of silence, compared with the
SoX command in the Pi version). Compared: the Pi version runs `sox ...
silence 1 0.1 3% 1 3.0 3%` (recorder/src/audio_recorder.rb): it starts
after 0.1 s above 3 % and stops after 3.0 s below 3 %. So SoX's silence is
also "below a level", but the two levels are given apart, and on the Pi
neither can be changed on the device. Here there was one level for both,
and it is the THRESHOLD on SETUP (2 to 12 %): turning it up to keep noise
from starting takes also made a take end as soon as the music stayed under
that for 3 s. Now `config::kQuietPercent` (3, the Pi's) is what counts as
silence during a take, for ending it and for where it is cut off; THRESHOLD
only starts takes and counts the loud audio a take needs to be kept. If
THRESHOLD is below 3 %, silence is that lower level. The 3 % is the Pi's
figure, not a picked one. 90 tests (the change itself is in the capture
task, which the tests do not reach; one test covers which level counts as
silence). Built for both cores; NOT flashed: the Fire was off USB when it
was ready.

0.2 s before a take starts (21 Nov 2026, asked how long before it starts
recording, told 0.5 s of loud sound on the Fire, and 0.2 was chosen to
try). `kShortestMs` is 200. It is one setting with two jobs: how much loud
sound must have been heard before the take starts (with PSRAM), and how
much a take must hold to be kept. So clicks and bumps between 0.2 and 0.5 s
long now make takes, which they did not before. Flashed to the Fire
together with the silence level above, which had waited for the Fire to be
back on USB. No take recorded with either yet.

Off on unplugging, again (22 Nov 2026, on main; asked for, to live with for
a while). Bit 2 of the power chip's register 0x01 is cleared again, as for
a few hours on 20 Nov: taking USB away switches the device off, the red
button switches it on. The start-up log should read 0x39. This is on main,
which does not have the dark-start remedy (that is on the branch
`dark-starts`, with what was measured: the firmware runs but M5.begin does
not find the display when power has only just arrived). So on main,
unplugging no longer ends in a dark start, but plugging in while off still
can, and so, possibly, can switching on with the red button.

Holding out of a setting keeps it (24 Nov 2026, a change of mind about
holding out of a setting putting it back). Until now, holding the middle
button on a picked SETUP row put the gain, threshold, volume or colour back
to what it was when the row was picked. Now it only goes back to the menu,
like a press; the value stays as set. The remembering and putting back are
gone from the code (`kRemember`, `kRestore`). A press and a hold now do the
same thing on a picked row.

The built-in speaker, and MONITOR (24 Nov 2026). Asked for: playback and
monitoring through the speaker, and a monitoring on/off setting for both
speaker and headphones. So the option to turn monitoring off, turned down
earlier, is wanted now. I first built two rows, MONITOR and SPEAKER (OFF /
AUTO / ON); on seeing that mentioned: only a monitoring row, the speaker
going off whenever the headphone jack is in use (always auto). So one row,
MONITOR, and the speaker follows the headphone jack with no setting. How it
is built: M5Unified's own speaker driver (as m5drums uses it: the chip's
8-bit converter on GPIO25, I2S port 0, three buffers in turn), fed by a
task of ours from a small ring the capture task fills with what it gives
the codec, mixed to one channel. Only with PSRAM. The stated rate of each
block is nudged by up to 0.4 % to keep two blocks waiting
(`speaker_pace.h`), since the speaker and the codec have clocks of their
own. Free memory on the Fire with it running: 142 KB of the internal heap.
What went wrong on the way, all measured on the Fire:
- A test tone I made in the capture task with sinf for every sample took
  longer than a block lasts, so that task never slept and the main loop
  stopped (no log, no buttons) until I reset the device. A table of 48
  samples cured the test. Nothing of it is left in the code.
- Reported: no sound from it at first; then a little crackle when a sketch
  played, but not the sound itself; then, after MONITOR was switched off
  and on, it came on, and now made a noise all the time (a buzz even when
  idle). Read from the chip: with the audio being fed, SENS_SAR_DAC_CTRL1
  was 0 and the pad's converter was unpowered. Printed after each step of
  setup: 0x02400000 after M5.Speaker.begin and after module.begin, 0 after
  `shrinkAudioDriver`. So `i2s_driver_uninstall`, called there for port 1,
  switches the converter off (m5drums never takes a driver out, which is
  why it works there). Toggling MONITOR let the speaker driver go idle and
  start again, which switched it back on. Cure: M5.Speaker.begin now comes
  after shrinkAudioDriver; the start-up log then read "converter
  0x02400000".
- My measurement that a tone on the speaker does not leak into the input
  (input stayed at 7 to 10) was made BEFORE that cure, with the speaker
  silent. It says nothing. To be done again.
- The buzz at rest: with MONITOR on the speaker was being fed the silent
  input all the time, and the 8-bit converter is noisy while it runs
  (m5drums's notes say the same). So the feed now stops when what it would
  play has stayed below -60 dB for 2 s and starts on the next sound above
  that (config.h; both figures my first guess). Not listened to.
Volume: the headphone volume was at its lowest step (-30 dB), where the
speaker would hardly be heard, so the speaker has a remembered volume of
its own (`spkvol`, -12 dB to start with) and the VOLUME row changes
whichever output is sounding; my choice, not yet seen described. The driver
squares its volume and, by its source, 255 plays a full-scale sample at the
converter's full swing, so the steps are 255, 215, 181 ... 45 (3 tests
more, 93 in all). SETUP has seven rows now, 27 pixels apart where six were
32; MONITOR sits between THRESHOLD and VOLUME, and picked, its side buttons
say OFF and ON (all my choice). Scenes `setup-monitor-picked` and
`setup-monitor-off`. `getHPInsertStatus` read 0 (nothing plugged in) every
time; not known what was in the jack.

MONITORING, and its buttons (24 Nov 2026, by request: MONITORING, not
MONITOR, and left or right simply switches it, not right for ON). The row
is named MONITORING; picked, either side button switches it to the other
state, and the side labels are the plain < and > again, as for COLOR (those
two marks are what was there already, not something chosen for this row).
Scenes renamed `setup-monitoring-picked` and `setup-monitoring-off`.

A marked heading on FILES (24 Nov 2026, by request: no accent border on a
marked heading, the whole row filled white instead, its words and DELETE?
on it as before). The marked heading has no accent bar at its left any
more; the row is filled white edge to edge (20 of its 24 rows of pixels, so
the words sit in the middle of the white), with the name and count in black
at the left and DELETE? in black at the right, where it was a small white
box. The recordings of the group still turn white. `drawHeading` in ui.cpp;
seen in the simulator (`files-on-uploaded`, `files-on-not-uploaded`).

Noise from the speaker while recording and uploading (24 Nov 2026,
reported: a noise while recording, even with monitoring off, and also while
uploading). Not measured; reasoned from M5Unified's source. A second after
the last sound its speaker task stops the I2S and switches the converter
off (`_spk_i2s_set_dac(port, false, false)`), which leaves GPIO25 as an RTC
pad driven by nothing. That pin is the amplifier's input, and floating it
picks up whatever is busy nearby: the same thing as the crackle of 18 Nov,
which was cured then by holding the pin low, and that cure was lost when
the speaker took the pin over. Now `speakerTask` holds the pin low
(rtc_gpio_deinit, output, low) 1.5 s after the last block it passed on, and
switches the converter's output on again (`dac_output_enable`) before the
first block of the next sound, in case M5Unified had not yet got as far as
switching it off and so would not switch it on. Builds for both cores. NOT
flashed: the Fire was off USB. If the noise is also there while the speaker
is sounding (monitoring on), that is the converter itself, which takes the
chip's supply as its reference, and this does nothing for it.

Deleting a recording that is being uploaded (24 Nov 2026). Asked: should a
recording that is uploading be deletable, cancelling the upload first? Told
why it seemed worth it (on the Fire an upload takes longer than the take
lasted, and once it is up, deleting from the card does not take it out of
Dropbox) and asked whether the question should read differently for such a
recording: decided to keep it the same and build it. So:
`dropsync::cancel()` gives up the upload under way, and is all the library
knows about it (nothing about deleting, so it stays reusable). It tells the
uploader, closes the file at once and leaves it where it is; the network
task notices within a tenth of a second while sending (it now waits for
data 100 ms at a time), or after the connection is made if it was still
connecting, and drops the connection. Each file is one POST to
/2/files/upload with its length given, so a connection dropped short of
that leaves nothing in Dropbox, by how HTTP works; not tried. Too late once
the last byte has gone. The next file is not started until the uploader has
let go. In main.cpp `giveUpUpload` calls it when the file about to be
deleted is the one being sent, from `deleteOne` and from the group delete,
which used to leave that file behind; and the main loop says nothing on
TAPE when an upload ends that way (it said "uploaded" for any upload that
ended without failing). On the recording's page DELETE is offered while it
uploads, with the same question. Scenes `files-sketch-uploading-delete` and
`-deleted`. Flashed to the Fire, not run there: it would need a real upload
cancelled, and a look in Dropbox. Seen in the `-deleted` picture, and not
new: after the last recording of a group is deleted the mark is left on the
row that moves up into its place, which can be the next group's heading.

Product talk, and two things that came out of it (24 Nov 2026). Asked: what
would it take to make this more of a product; the answer is not kept here
beyond these. The dark start was closed: switching off when USB is
unplugged has fixed it, and that is fine (the branch `dark-starts` with the
restart remedy stays unmerged). And while listing what a product would need
I noticed that recordings are sent with /2/files/upload, which Dropbox's
performance guide says is for files under 150 MB: about 9 minutes of 48 kHz
24-bit stereo. Looked up, not tried; no take that long has been made.
Chunked uploads were asked about; explained, not built.

Uploading in pieces (24 Nov 2026, agreed). Recordings are no longer sent
with one /2/files/upload but as an upload session, all inside
lib/dropbox_sync: `start` with nothing in it gives a session id, one
`append_v2` carries each 4 MB of the file at its offset, and `finish` with
nothing in it names the file, which is when it appears in Dropbox. All the
data is in the appends because whether start and finish may carry any could
not be settled: the documentation page with the examples would not load for
the lookup, and the published spec (files.stone) was read only in part.
From that spec, verbatim: a session's cursor is `session_id` and `offset`;
a wrong offset is refused with `correct_offset`; sessions are valid for 7
days; one request at most 150 MiB. The header names, the Content-Type and
the reply bodies are from memory of the same API. The connection is now
kept open from call to call (it was closed after each file), which means
reading each reply to its end: by its Content-Length, or in chunks, and if
neither is given the connection is made again for the next call. The
session's id and how far Dropbox has confirmed are remembered in memory for
the file, so the retry 30 s after a failure carries on from there
(`uploader::startsAt`, and dropsync seeks the file to it); a refusal that
says the session is gone starts the file again, and one that says the
offset is wrong adopts the offset Dropbox gives. Cancelling forgets the
session, which leaves nothing in Dropbox. `upload_session.h` holds the
parts that are plain arithmetic, with 4 tests (97 in all); the native test
build now leaves dropbox_sync out and that test includes the header by its
path. Flashed to the Fire. No recording was waiting on its card, so NOTHING
HAS BEEN UPLOADED THIS WAY YET: until one has, uploads may not work at all.
The first one, the same evening: a take was made and the log read
"sketch038.wav: 3.1 s with 0.5 s of sound", "upload: connected in 3807 ms",
"upload sketch038.wav: Sent 0.9 MB at 299 KB/s (896684 of 896684 bytes,
least free memory 80244)". So start, one append and finish were all
accepted by Dropbox, and on one connection (it connected once for the three
calls). One piece only; nothing longer has gone yet, and nobody has looked
in Dropbox for the file.

Static at switch-on, and the dark start back (27 Nov 2026). Reported:
sometimes a burst of static from the built-in speaker at switch-on (and on
the meters), and sometimes still a start with no picture on the screen,
only the green light, perhaps the matter of the `dark-starts` branch. Not
measured; reasoned from the code. The capture task, which monitors, starts
before the start-up wait, so the codec's switch-on thump (full scale in
stereo, 20 Nov) went to the headphones and, since 24 Nov, the speaker. And
the wait ended once the input was below the threshold (4 %, -28 dB) for 0.5
s, while the meter shows down to -60 dB: the fading noise after it was on
the meter and in the speaker. Changed: monitoring is silent until the wait
is over (`settled` in main.cpp), and the wait is for the input below
`kSettledLevel` in config.h (66, -54 dB, doubled per 6 dB of gain; a first
guess), still 3 s at most. If the noise fades slowly the wait now runs to 3
s every time; the log line says. The dark start: the remedy from the branch
`dark-starts` (restart once if M5.begin found no display after power
arrived) is now in main, without the branch's status task. With bit 2 of
the power chip off, power arrives on a press of the red button or on
plugging in while off, so those are the starts it covers. Built for the
Fire and the Basic, 97 tests pass; not flashed.

The web installer's first flash (27 Nov 2026). Opened as a file, the page
could not reach its manifest; served on localhost it did. Chrome's port
list showed Bluetooth and system ports too, which made it hard to know
which to pick: the page now asks for WCH (vendor 0x1A86; the Fire's CH9102
is 0x55D4) and Silicon Labs (0x10C4) chips only, since ESP Web Tools has no
filter of its own; the filtered list has not been seen by me. Then
reported: installing wiped the Wi-Fi and Dropbox settings, even without the
erase box ticked. Cause: the merged image runs from 0 to the end of the app
and fills the gap at 0x9000-0xE000, where NVS is, with blank bytes. The
manifest now lists the four pieces at their offsets as PlatformIO writes
them (bootloader 0x1000, partitions 0x8000, boot_app0 0xE000, app 0x10000),
so only the erase question touches the settings. Not yet flashed. The
merged image stays on the release, for esptool, and wipes settings. The
version shown is `git describe`; v1.0 is to be tagged by the owner.

The name (27 Nov 2026, decided: the product's name is Sketchbox): the
hotspot and the device's web page say "Sketchbox", no longer "Sketchbox-M5"
(`kDeviceName`), and the screens page is "Sketchbox screens". The
repository keeps its name.

The installer in four pieces, flashed to the Fire from localhost (27 Nov
2026). Reported to have worked, taken to mean the flash went through with
the Wi-Fi and Dropbox settings kept. That flash also carried the start-up
changes (silent until settled, the dark-start restart) and the hotspot's
new name; nothing has been reported on those yet.

Repositories swapped (30 Nov 2026): on GitHub, the Pi version is now
`balvig/sketchbox-pi` and this one `balvig/sketchbox`. The product page's
links and CLAUDE.md's `../sketchbox-pi` follow; the folders on disk are
renamed by hand. The old Pi address no longer redirects, since this
repository took the name.

A security read of the network code (30 Nov 2026). One fix: the stored
network's name went into the web page's Wi-Fi form unescaped, so a name
with a `'` could break the page or run script in it; it now goes through
`net::escaped`, as the list of networks seen already did. Left as they
are, for now: the page has no password, so anyone on the same network can
link the device to their own Dropbox while it is unlinked, or unlink it
or change its network while the page is up; the hotspot is open and the
page plain HTTP, so the Wi-Fi password can be overheard while it is
typed; the password and the Dropbox token are in NVS unencrypted,
readable over USB.

Numbering after the counter is wiped (30 Nov 2026). With NVS empty (the
whole image flashed, the installer's erase, a card moved to another
device), numbering started at the first number free in the card's top
folder, without looking in `/sent`. Uploaded recordings' numbers then came
round again, and moving the new one to `/sent` deleted the old one of the
same name there (Dropbox kept both, by autorename). Now an empty counter
starts after the highest number in the top folder and `/sent` together,
and a number whose recording is in `/sent` is skipped before recording.
Builds for both; not run on a device.

The repository made public (30 Nov 2026), with an MIT license. Checked
first: no secret has ever been committed (the Pi-era `secrets.h` was never
tracked). Known and accepted: the Dropbox app key is now public, so anyone
building the firmware as it is links through the Pi version's Dropbox app
(their recordings go to their own Dropbox); the setup page's weaknesses
(see the security read above) are now easy to find.
Pages set to GitHub Actions the same day; no tag pushed yet, so the workflow has still never run.

v1.0, the workflow's first run (30 Nov 2026). The build and release went
through; the deploy was refused ("Tag "v1.0" is not allowed to deploy to
github-pages due to environment protection rules"): the environment GitHub
made allowed only main. A rule for tags `v*` was added with `gh api` and the
deploy job run again. The page, `firmware/manifest.json` and the release's
three files are all there. Nobody has flashed from the published page yet.

The product page's 3D model (30 Nov 2026): pressing one of its buttons
turned the box a little, since every press started a drag and a button
was only pressed on release if the pointer had moved under 6 pixels. Now
a press that lands on a button presses it at once and starts no drag;
only a press elsewhere on the model turns it.
