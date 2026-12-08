# Sketchbox on an M5Stack

A port of Sketchbox (`../sketchbox-pi`, Raspberry Pi) to an M5Stack core with
Module Audio: hear a signal on the line input, record it, upload it to Dropbox.
The screen and three buttons replace the Pi version's panel, wiring and case.
`../m5drums` uses the same module and toolchain and is the reference for both.

This file says how things are now (rewritten 20 Nov 2026). The why behind
decisions, the measurements behind figures and what was tried and dropped
are in the commit log, and up to 30 Nov 2026 in `docs/history.md`, which is
no longer added to. Read them before reopening a question that looks
settled here. When something changes, change the section here that
describes it, and commit with a message that carries the why.

## Working on this project

- Commit each finished change, with a message that says why. Do not push
  unless asked.
- The screens are the user's design, picked from mock-ups or pictures,
  often after several rounds; do not settle a look or a wording on their
  behalf. Where something here is marked "my choice", it has not been
  confirmed.
- The look: Teenage Engineering. White line drawing on black, small
  capitals, one accent colour, red and green only where they mean something.
  Few words, no small print, no ornament.
- After any change to `src/ui.cpp`: `pio run -e sim` and look at the
  pictures that should have changed. They are looked at in
  `sim/shots/index.html` or the simulator's window. Do not publish the pictures to an artifact.
- `sim/shots/` is committed on purpose (the pictures are the history of the
  screens). Do not add it to `.gitignore`.
- Anything that could come out loud in headphones (test tones, a change
  to the input wiring): say to take them off first.
- Say what was measured, what was only seen in the simulator, and what
  nobody has tried.
- Settings belong in `include/config.h`, in code, unless they are on SETUP.

Things turned down, so they are not proposed again without a reason
(details in the history): small status
lines under SETUP's rows and lamps beside them; the upload speed or a
percentage on any screen; warnings in red or grey second lines on the delete
questions; a patch-cable picture on SETUP; a "web page on/off" setting;
words on TAPE's middle button; tape winding across the cassette; the card
being polled while a working one is in; a level meter on the module's
lights; a step of input gain below 0 dB; "clear" and "sent" as words on the
screens (they are "delete" and "uploaded"; the code still says clear and
sent, and calls a recording a take).

## Hardware

The device as used: the core of an M5Stack Fire v2.7 (ESP32-D0WDQ6, 16 MB
flash, 8 MB PSRAM, buttons A/B/C on GPIO39/38/37) on the plain bottom of an
M5Stack Basic (110 mAh), with a battery module (capacity not known) and the
Module Audio in the stack. The Fire's own bottom is not used: its LED bars
share GPIO15 with the codec's playback data and lit up, and its microphone
shares GPIO34 with the codec's recorded data. Those clashes come back if
that bottom goes back on; the firmware does nothing about them.

The second device is the M5Stack Basic v2.7 from m5drums: same pins, no
PSRAM. The firmware builds for it and has run on it, but it has none of the
changes of 20 Nov 2026 (last flashed 19 Nov).

Module Audio (M144): ES8388 codec (I2C 0x10) and its own controller (0x33).
- I2S: WS GPIO12, BCK GPIO13, data out GPIO15, MCLK GPIO0, data in GPIO34.
- Everything on it runs off the bus's 3.3 V; it uses neither the 5 V nor
  the battery line. It has a plain green light (LED1) that is on whenever
  there is 3.3 V, and three colour lights driven by its controller.
- Schematic: m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1141/M144_sch_moduleaudio_v10.pdf
- The LINE/MIC jack is stereo, though M5Stack's page calls it mono. It
  arrives on the codec's input 1. Read from the codec, each pair of samples
  is the jack's right channel and then its left; played, the left ear comes
  first.
- Capacitor C9 is off the module in use (20 Nov 2026), and by accident the
  resistor beside it, so the HEADPHONE jack is output only. With C9 on, the
  jack's left channel is dull, quiet and noisy: a module that still has it
  needs `config::kStereo` false. The fault and the cure, with photos:
  https://yo3hjv.substack.com/p/ham5dsp-another-hw-problem-with-m5stack
- The codec's input 2 is wired to its own headphone output, not to a jack;
  only the right side of that loop carries anything. It lets the output be
  measured without ears (see "Test builds").
- The input amplifier goes from 0 to +24 dB, nothing below 0. Full scale at
  the jack is about 2.1 Vrms; a modular synth's plus or minus 5 V is about
  4.5 dB over: the synth is turned down.
- The codec's analogue monitoring path gives no sound (cause unknown), so
  monitoring is done in firmware.
- Where the jacks are against the screen, from M5Stack's size drawings:
  both on the left edge, the input level with row 40 of the 240 and the
  headphones with row 196, good to about 4 rows.

SD card on the display's SPI bus, chip select GPIO4. Only the main loop may
use the card, because of that shared bus. The slot has no card-present
signal, as far as known.

Built-in speaker: 1 W, in the core, on GPIO25 through an amplifier that is
always on, fed by the chip's own 8-bit converter (I2S port 0; the module
has port 1). Used on the Fire (see "The built-in speaker"). On the Basic it
is not, and GPIO25 is held low there to stop it crackling. A faint hiss
remains at rest (not looked into).

Power: an IP5306 chip (I2C 0x75). Register 0x01 is set at start-up: bit 5
on and bit 7 off, so one short press of the red button switches on and off
(as in m5drums); bit 2 off, so the chip does not start the 5 V again after
USB is taken away (decided 22 Nov 2026, for a while; on until then). It reads 0x39 in the start-up log. The chip keeps its settings
while a battery is connected.
- The red button also resets the processor and cannot be read by the
  firmware.
- Plugging USB in while running interrupts nothing. Taking USB away
  switches the device off, and the red button switches it on again on
  battery. (The chip cuts the power for about a second on unplugging
  whatever bit 2 says; with the bit on, the device restarts after it.)
- Off, only the power chip draws from the battery: 50 uA by a mirrored copy
  of its datasheet, some three months for 110 mAh. Not measured.
- The battery level is only reported in quarters.

Ports: the Fire is `/dev/cu.usbserial-5B1E0203021`, the Basic
`...5B212226541`. With both plugged in, give `--upload-port`.

## Toolchain

PlatformIO, Arduino framework, platform pinned as in m5drums (its CLAUDE.md
has why, and the install notes).

- `pio run -e fire -t upload` (about 20 s) or `pio run -e basic -t upload`.
- `pio test -e native`: 97 tests on the computer, no device.
- `pio run -e sim`: the simulator, and all its pictures again.
- Logs: `pio device monitor`. Opening the port restarts the device. To read
  it without a restart, open it with pyserial leaving DTR and RTS alone
  (setting them false is what restarts it).
- To try an upload speed, call esptool.py with `--baud`;
  `PLATFORMIO_UPLOAD_SPEED` does not override platformio.ini.
- The web installer: `tools/make_site.sh` builds `_site/` (the product page
  from `mockups/` as index.html, its sticker showing the latest `v*` tag, and the Fire's firmware merged into one
  image with a manifest for ESP Web Tools). `python3 -m http.server -d
  _site` and Chrome on localhost to try it (not the page opened as a
  file). The installer writes the four pieces at their offsets, not the
  merged image: that one covers NVS (0x9000) and wiped Wi-Fi and Dropbox
  (27 Nov). Chrome's port list shows only WCH and Silicon Labs chips. `.github/workflows/site.yml`
  puts it on GitHub Pages when a `v*` tag is pushed, and makes a GitHub
  release with the whole image, the app alone (for updates over the air)
  and SHA256SUMS, under the same names every time; the page is at
  https://balvig.github.io/sketchbox/ and the repository is public, MIT
  licensed (30 Nov 2026). The `github-pages` environment allows tags `v*`
  to deploy (without that rule, a tag's deploy is refused). Fire only.

Test builds, with `PLATFORMIO_BUILD_FLAGS=`:
- `-DLEVELS`: prints each channel's peak once a second.
- `-DSCREENSHOT`: letters over serial press buttons (a, b, c; h holds the
  middle one), t starts a take, s sends the display back as hex. Also the
  playback test: g writes three test recordings, p, q, r play them, x
  removes them, i and I switch the codec to its input 2 and back. The test
  tones are loud: turn VOLUME down first. Those playback letters can go
  once someone has listened to a sketch played back.

Do not name anything `word` in code the device builds: Arduino has a macro
of that name (it broke `readFormat` on the device while the tests passed).

## What the firmware does

Settings are in `include/config.h`. What the device remembers is in NVS:
`sketchbox` (`next`, `loud`, `gain`, `volume`, `spkvol`, `monitor`,
`accent`), `wifi`, and
`dropbox` (`refresh`).

### Recording

- With PSRAM (the Fire): 48 kHz, 24 bits, stereo, 288 KB a second. Without
  (the Basic): 48 kHz, 16 bits, mono, the jack's right channel. Levels, the
  meter and the threshold are on the 16-bit scale either way.
- It starts disarmed (4 Dec 2026: levels are checked first); the middle
  button on TAPE arms it. At start-up it waits until the input has stayed below
  `kSettledLevel` (-54 dB at 0 dB gain) for 0.5 s, 3 s at most, so the
  codec's switch-on thump and its fading noise start nothing and are not
  monitored: headphones and speaker are silent until then. The remembered
  gain is applied only after that, and the wait runs again.
- While listening, the next take's file is already open. There are two
  levels, as in the Pi version's SoX command (`silence 1 0.1 3% 1 3.0
  3%`). A take starts when a block peaks above the threshold (set on
  SETUP; either channel, in stereo). It ends after 3 s of silence, which is
  anything below `kQuietPercent` in config.h (3 %, or the threshold if
  that is lower), and is cut off 0.5 s after the last sound above that.
  It is kept if it holds at least 0.2 s of blocks above the threshold in
  total (`kShortestMs`; 0.5 until 21 Nov, 0.2 on trial);
  otherwise it is deleted.
- With PSRAM the take only starts once that 0.2 s of loud audio has been
  heard; the audio since the sound began is held back (3.5 s of room) and
  goes at the start. Without, it starts on the first loud block and is
  thrown away afterwards if too short. Both keep the same takes. The rules
  are `lib/take_rules/take_rules.h`.
- Files are `sketchNNN.wav` in the card's top folder, numbered from a
  counter in NVS so numbers are not reused (deleting files does not lower
  it). Whenever a card is mounted, the counter is raised past the highest
  number on the card, `/sent` included (4 Dec 2026; before, only when the
  counter was empty, so a card with sketch040 got sketch011 next). FILES
  sorts by number, as there is no clock to date files by. A number is skipped if
  the top folder has that recording with audio in it, or `/sent` has it. Files named `takeNNN.wav` (the
  name before 18 Nov) are not recognised any more.
- While recording, the file is flushed every 2 s. At start-up, and whenever
  a card is mounted, a recording without its header gets one, so a take cut
  off by the power button survives, less its last 2 s at most.
- Audio capture is a task on core 1, above the main loop. It hands audio to
  the main loop through a buffer: 2 MB in PSRAM on the Fire, 16 KB on the
  Basic (170 ms). The library's I2S driver is replaced by a smaller one
  (6 x 256 frames, `shrinkAudioDriver`), for the Basic's memory.
- Monitoring: the capture task plays back each block it reads, each
  channel to its own ear. MONITORING on SETUP turns it off (remembered; on
  for a fresh device): then the live input is not heard, on headphones or
  speaker, and only recordings played back are.
- Input gain: 0 to +24 dB in steps of 6. The library's automatic level
  control and the jack's microphone power feed are switched off.
- Headphone volume: eleven steps of 3 dB from the codec's loudest, for the
  live input and playback alike (`lib/recorder/volume_steps.h`). The
  speaker has a volume of its own on the same steps.
- The module's three lights are a lamp: green while a sound would start a
  take, red while recording, dark otherwise, each change faded over a third
  of a second (`lamp_fade.h`; colours and brightness in config.h).

### Card

- No card, or one that fails: the lamp on TAPE says NO CARD and nothing is
  recorded. While it says so, and only then, the slot is looked at once a
  second (`watchCard`, rules in `card_watch.h`) and a card that appears is
  mounted, after up to three tries. A press of the middle button on TAPE
  tries at once.
- A working card is never polled: one taken out is found only when the next
  take cannot be written.
- A card that is there but cannot be read raises a question over whatever
  screen is showing, and YES formats it (`formatCard`; it only formats a
  card with no file system it knows). After NO the lamp says UNREADABLE.
- Recordings that have reached Dropbox are moved to `/sent`.
- Deleting from FILES is one file per pass of the main loop, paused during
  a take. It never touches the file the next take goes into. A recording
  that is being uploaded can be deleted, one by itself or with its group:
  the upload is given up first (`dropsync::cancel`, `giveUpUpload` in
  main.cpp), so Dropbox keeps nothing of it, unless its last byte had
  just gone.

### Wi-Fi and Dropbox

All in `lib/dropbox_sync`, a library of its own, to be reused in
m5drums: keep it free of anything about takes or recording, and do not
include project headers (`config.h`) from inside it. `dropsync.h` is its
whole interface and its README says what a host firmware must provide.

- The network's name and password are entered on the device's own web page
  and kept in NVS; there is no secrets file. It joins at start-up.
- With no network, or to change it: picking WI-FI on SETUP while offline
  opens an open hotspot, "Sketchbox", with the page at 192.168.4.1.
  Saving hands the details to the network task, which joins the new network
  without a restart. Backing out closes the hotspot. The hotspot never opens
  by itself. A wrong password is not noticed: the row stays on RECONNECTING
  and the old network is forgotten.
- Dropbox linking is on the same page: a link to Dropbox's approval page
  and a box for the code it shows. PKCE, so only the app key is built in
  (`kDropboxAppKey`, the Pi version's app; not a secret) and never the app
  secret. The refresh token is kept in NVS; access tokens are fetched as
  needed and after a 401. Unlinking is on the page too.
- The page is served only when there is something to do on it: on the
  hotspot, while not linked, and while its code is on the screen. The web
  server exists only then.
- Finished recordings are sent automatically, oldest first, then moved to
  `/sent`. Each goes as an upload session (start, an append_v2 for every
  4 MB, finish; the arithmetic is `upload_session.h`, which has tests), over
  one connection, so there is no 150 MB limit as with Dropbox's single
  upload call. A failure is tried again after 30 s and carries on from the
  last piece Dropbox confirmed, as long as the device has not restarted in
  between. Dropbox's certificate is checked against two DigiCert roots
  (`dropbox_ca.h`).
- The network has its own task on core 0 and never touches the card: the
  main loop reads the file and hands the bytes over.

### Playing back

Only with PSRAM. From a recording's page on FILES, sound comes out of the
module's headphone jack in place of the monitoring. The main loop reads the
file a little at a time, converts it to what the codec is being given (any
of 16 or 24 bits, mono or stereo, any rate; `play_convert.h`) and the
capture task plays it. Recording comes first (my choice): a take that
starts ends the playing, and nothing plays during a take. A recording can
be played while it is being uploaded: when the upload ends, dropsync says
so just before it moves the file to `/sent` (`Settings::moving`), playback
closes the file (`aboutToMove`) and opens it again where it then is.

### The built-in speaker

Only with PSRAM (it and its buffer want some 20 KB). While the module says
nothing is in its headphone jack (`getHPInsertStatus`, asked three times a
second), the speaker plays what the jack is given: the live input if
MONITORING is on, or a recording being played back, the two channels as one.
There is no setting for it: it follows the jack.
- The capture task puts each block in a small buffer; `speakerTask` hands
  it to M5Unified's speaker driver, which resamples to the converter.
  The two run off different clocks, so each block is passed on as a touch
  faster or slower than 48 kHz to keep about two blocks waiting
  (`lib/recorder/speaker_pace.h`). About 40 ms behind the jack, by
  arithmetic.
- It rests when what it is given has stayed below -60 dB for 2 s
  (`kSpeakerRestLevel`, `kSpeakerRestMs` in config.h, both a first guess),
  because kept running on silence the converter buzzes.
- Its volume is remembered apart from the headphones' (`spkvol`; a fresh
  device starts at -12 dB): VOLUME on SETUP shows and changes whichever of
  the two is sounding (my choice). Top is a full-scale sample at the
  converter's full swing, by the driver's source.
- At rest the speaker's pin (GPIO25) is held low by `speakerTask`.
  M5Unified switches the converter off a second after the last sound,
  which leaves the amplifier's input connected to nothing, and it then
  picks up the card and Wi-Fi: the speaker made a noise while recording
  and uploading.
- M5.Speaker.begin must come after `shrinkAudioDriver`: taking an I2S
  driver out, on either port, switches the converter off (measured; the
  start-up log says "converter 0x02400000" when it is on).

## Screens

`src/ui.cpp`, drawn straight to the display, only what changed. No
off-screen copies, for the Basic's memory; the one exception is the notice
strip on TAPE (3 KB).

Three screens, TAPE, SETUP and FILES; left and right change screen, the
middle button acts on the screen. A top bar shows the screen's name, then
Dropbox, Wi-Fi and battery (struck through when there is a problem; the
battery green while charging). A problem is said on whatever screen is
showing: on TAPE in its notice line, on SETUP and FILES in the top bar
after the screen's name, in red with the warning sign, for as long as the
notice lasts (the top bar as the place is my choice). A delete that worked
has no notice. A bottom bar says what the buttons do. Its
middle label has a border inside a menu or list, meaning "hold to get out",
and is a filled box one level further in.

TAPE
- A large cassette, its right half poking in from the left, reels turning.
  Its label: SKETCH 012, "48/24", MONO or STEREO, and the gain when not 0.
- On the right: the take's time, the meter with the threshold marked (two
  bars in stereo, left above right), a lamp, and a notice line.
- Thin white chevrons on the cassette's outline at the left edge point in
  at the top and out at the bottom, level with the two jacks.
- The middle button arms and disarms. Its label is a tape deck's symbol:
  the stop square while armed, the record dot while disarmed.
- Notices: an icon and a few words for saved, sending (with a bar),
  uploaded, too short, recovered, problem. They take turns: each shows at
  least 2 s, up to four wait, the last goes after 5 s; a recording being
  sent is the background (`lib/recorder/notices.h`).

SETUP
- Seven rows, name left and state right: WI-FI, DROPBOX, INPUT GAIN,
  THRESHOLD, MONITORING, VOLUME, COLOR (27 pixels apart; my spacing).
- The middle button goes into the menu; left and right move the mark; the
  middle button picks the row, the others dim, and left and right change
  its value, which takes effect at once. Holding goes back one level;
  from a picked row that is the same as a press, and the value stays.
- WI-FI and DROPBOX are not changed on the device: picking either serves
  the web page and gives the whole screen to a code to scan, until the
  middle button puts it away.
- THRESHOLD is the level that starts a take: 2, 3, 4, 6, 8 or 12 % of full
  scale, shown in dB. MONITORING is ON or OFF; picked, either side button
  switches it to the other. VOLUME is the headphones', or the
  speaker's while nothing is plugged in. COLOR is the accent: pink (the
  default), red, orange, yellow, green, blue.

FILES
- Two groups under small headings, NOT UPLOADED and UPLOADED, each with its
  count, newest first. The newest 200 are listed; more are counted, sent
  and deleted like the rest but shown as one last row.
- White is for what the mark is on or means; every other row is grey, also
  before going into the list.
- A press goes into the list, onto the first recording. Left and right
  move the mark, round at the ends, over recordings and headings alike;
  holding a side button keeps stepping; holding the middle button comes
  back out. The middle label is the marked row's name.
- With the mark on a heading, that row is filled white from edge to
  edge, its words in black with DELETE? at the right, and it has no bar at
  its left. All the recordings of its group turn white (without the
  mark's bar). A press asks
  whether to delete the whole group from the card. NO is the left button,
  YES the right, the middle one puts the question away.
- A press on a recording opens its page: its name, "0:07 / 2:57" and,
  while it plays, a strip of bars for how loud it has just been, newest at
  the right (`lib/recorder/level_strip.h`; a faint dotted line at rest).
  Left is DELETE (which asks), right is PLAY, STOP while it plays; the
  middle button goes back and ends the playing. There is no playhead bar:
  on this page, as in the list, a bar means uploading.
- The recording being uploaded has a bar in place of its length. Its page
  opens like any other and it can be played, and deleted (the question is
  the same as for any other); the page shows the upload as an arrow and a
  bar at the right end of the name's row.
- With no recordings: a small cassette in a dotted outline over NO
  SKETCHES YET; while the card is first read, a plain outline over
  READING...
- Every question is a heading in large capitals and one line in the accent
  colour, nothing else.
- The row logic is `lib/recorder/file_rows.h`.

## Simulator and pictures

`pio run -e sim` builds the real `src/ui.cpp` and the real display library
for the Mac, with made-up Wi-Fi, Dropbox, card and recorder behind them
(`sim/sim_main.cpp`, stand-ins in `sim/shim`). `.pio/build/sim/program`
opens a window: arrow keys are the buttons, letter keys change the made-up
state (listed at the top of sim_main.cpp).

Every build takes all the pictures again (`sim/after_build.py`): each scene
in `kScenes`, from a fresh start, into `sim/shots/*.png`, with
`sim/shots/index.html` showing them all.
- Add a scene for each new state, and for anything that changes in place a
  scene that makes the change.
- The page groups scenes by the word before the first hyphen; a new first
  word needs a group in `GROUPS` in after_build.py, or the build stops.
- A function added to dropsync.h or takelist.h and used by ui.cpp needs a
  made-up version in sim_main.cpp.
- It shows nothing about the real panel's colours, the buttons' feel, held
  buttons, or the real network and card code.

## Where things are

| Where | What |
|---|---|
| `src/main.cpp` | The recorder: capture task, takes, card, playback, lamp, settings |
| `src/ui.cpp`, `ui.h` | The screens and buttons |
| `src/takelist.cpp` | The recordings on the card, read one file per loop pass |
| `include/config.h` | Settings |
| `lib/dropbox_sync` | Wi-Fi, the web page, Dropbox linking and uploading |
| `lib/take_rules` | When a take starts and ends and how much is kept |
| `lib/recorder` | The plain-arithmetic parts, all tested: buffers, WAV header, notices, FILES rows, names, card watching, playback conversion, lamp fade, threshold and volume steps, the speaker's pacing |
| `test/` | The tests for the two above, and for `upload_session.h` |
| `sim/` | The simulator and its pictures |
| `docs/history.md` | Why things are as they are, to 30 Nov 2026 |

Anything else worth testing has to be pulled out of the Arduino code into
`lib/` first. Not tested, by choice: drawing, the meter, Dropbox, the take
list.

## Measured, and worth knowing

- The Basic's memory is the limit. Uploads stall for good when free memory
  falls below roughly 50 KB during one (the secure connection). As last
  measured there: 122 KB free before an upload, 67 KB at the lowest point.
  Anything that costs memory on the Basic needs that figure checked.
- Uploads run at 240 to 280 KB a second. The Fire records 288 KB a second,
  so sending a recording takes longer than it lasted.
- The Fire's card keeps up with 288 KB a second: no frames dropped, slowest
  write 9 ms (two short takes, nothing uploading).
- The input at rest peaks at 9 to 12 on both channels (-70 dB), with C9
  off. The steady lamp and its faded changes add nothing measurable; all
  three lights flashing full white did, so sudden changes in the lights'
  current reach the recording.
- A 1 kHz tone played at 1 % of full scale and volume 40 comes back through
  the codec's loop at 18 to 20. That is the reference for checking output.
- Formatting a card took 7.9 s. Connecting to Dropbox takes about 4 s.
- From Dropbox's documentation, not measured: its single upload call is
  for files under 150 MB, about 9 minutes at 288 KB a second. That is why
  recordings go as upload sessions since 24 Nov 2026. One request may
  carry at most 150 MiB, and a session is valid for 7 days.
- A folder of a thousand files on the Fire's card (8 Dec 2026, a test
  folder of empty files): creating them took 349 s, about 0.35 s each on
  average and more as the folder fills; removing them 166 s. Reading the
  folder's names only (`getNextFileName`) took 235 ms; opening each file
  as well (`openNextFile`) 120 s, about 0.12 s a file. So with a thousand
  files in `/sent`, moving one more there likely takes the best part of a
  second (fine for the Fire's 7 s buffer, too long for the Basic's
  170 ms), and FILES, which opens each file for its length, would take
  about two minutes to fill, 0.12 s per loop pass. Not tried with a
  thousand real recordings in `/sent`.

## Not yet tried or confirmed

Take an item off this list when someone has done it.

On the Fire, the device as used:
- Nobody has listened to a take since stereo and 48/24 went in. Also
  untried: a long take, an upload alone and during a take, FILES showing the
  right length for stereo takes, the left channel's frequency response now
  that C9 is off.
- Monitoring puts each channel in its own ear by measurement; not checked
  by ear with a source on one side only.
- Playing back: nobody has listened to it. Untried: a real sketch, a long
  one, the page on the device. The strip of bars has only been seen in the
  simulator with a made-up level: whether it moves well with real sound
  (its range, -36 dB to full scale, is a guess), and whether drawing it
  holds the playing up, is not known. Playing a recording while it uploads, and
  carrying on when its file is moved at the end, has never been run at
  all: it builds, and was not tried on the device (that would have put a
  test file in the real Dropbox).
- VOLUME: that the steps are 3 dB is from the datasheet as remembered, and
  whether changing it clicks is not known.
- The speaker (24 Nov). Heard once, by accident of a restart, with a
  buzz at rest; since the fix for the converter and the rest after 2 s of
  silence, the only report is a noise while recording and uploading
  (monitoring off), and nothing else. The cure for that noise, the pin
  held low at rest, builds but has NOT been flashed or run (the Fire was
  off USB): not known whether it cures it, or whether the speaker still
  starts properly after a rest. Not known: how it sounds, how loud
  the steps are, whether the rest cuts in and out audibly, whether 40 ms
  behind is a nuisance, whether it leaks into recordings (the one
  measurement of that was made while the speaker was silent, so it says
  nothing). Whether `getHPInsertStatus` works on the module in use (C9 and a
  resistor are off it): it read "nothing plugged in" throughout, and
  whether headphones were in is not known. If it never reads plugged in,
  the speaker cannot be silenced except by MONITORING off and not playing.
- MONITORING: switched off and on once on the Fire (that is what
  brought the speaker to life before the fix). Whether OFF silences the
  live input on headphones and speaker, and leaves playback alone, has
  not been reported. The seven rows have only been looked at in the
  simulator's pictures.
- Changing the Wi-Fi network without a restart: never tried.
- The card question: only YES has been seen. Not NO and the UNREADABLE
  lamp, the question over other screens, a format that fails. A good card
  pushed in while running has not been seen mounting either.
- FILES as changed on 20 Nov, seen in the simulator only: the mark starting
  on the first recording, a marked heading lighting its group, grey rows
  before going in. Also the bar for the recording being uploaded, and the
  heading NOT UPLOADED (my word, where it said WAITING).
- Uploading in pieces (24 Nov): one recording has gone through it on the
  Fire, a short one in a single piece (see the history). Still to see: a
  recording of more than one piece (over 15 s), one over 150 MB (over 9
  minutes), carrying on after Wi-Fi is cut part of the way, and the
  Basic's memory during one. Nobody has looked in Dropbox for the file.
- Deleting a recording while it uploads (24 Nov): flashed to the Fire,
  never run. Not known: that Dropbox really keeps nothing of it, how long
  the next upload waits for the cancelled one to let go, what happens when
  it is cancelled while still connecting.
- A problem showing in the top bar on SETUP and FILES: seen in the
  simulator only, never with a real failure.
- Silence with a level of its own, and 0.2 s before a take starts (both
  21 Nov): flashed to the Fire, no take recorded with either yet.
- Whether the jack chevrons on TAPE line up with the real jacks, and
  whether they are too faint on the real panel (one pixel thin).
- The lamp's brightness (25 of 100) is a guess nobody has commented on.

Start-up (27 Nov), flashed to the Fire with the installer, not yet
reported on: whether the burst of static at
switch-on (speaker and meter) is gone; how long the longer wait
takes (the "input settled after" log line); whether the dark-start
restart ever steps in and brings the screen back.

The web installer (27 Nov): flashed the Fire from localhost in four
pieces, settings kept. Not known: how it behaves on
https from GitHub Pages; whether the erase question's yes wipes NVS as
it should. The workflow ran for v1.0 (30 Nov 2026) and published the
page, manifest and release; flashing from that page not yet tried.

On the Basic: nothing of 20 Nov has been flashed (48 kHz, the lamp, the
volume, the clear-out, FILES). Its card may still hold `takeNNN.wav` files,
which are now ignored. Whether the flush every 2 s drops frames there was
never read from the log.

## Open

- Dark start: back (27 Nov 2026: sometimes a start with no picture, only
  the module's green light). Measured on 22 Nov: the
  firmware running, the display not found by M5.begin. Cause not known.
  The branch `dark-starts`'s remedy is now in main: setup restarts the
  processor once if the display was not found after power arrived (log:
  "display: not found ... restarting"). The branch's status answer over
  serial (`?`, `tools/ask.py`) was not brought over; it is there if the
  remedy does not do it.
- Takes starting at switch-on: seen once on 19 Nov, not reproduced
  in three tries, cause unknown. A real switch-on cannot be watched over
  USB; to catch it, write the first minute's log to the card.
- Whether the Basic stays a Sketchbox. A fair amount of code exists only
  for it (mono, 16 bits, the small buffer, no playback).

## Next

- Nothing waiting. (The speaker and MONITORING went in on 24 Nov; what is
  untried about them is in the list above.)

## Parked

- The Pi version's Dropbox linking could also have the code pasted in,
  which would remove its self-signed certificate step (the user's idea).

Next, in order: whatever comes up about the screens; then the untried
list above, starting with listening to a stereo take and to one played
back.
