# Sketchbox on an M5Stack: why things are as they are

What was learned from 17 to 30 Nov 2026: the reasons behind decisions, the
measurements behind figures, and what was tried and dropped. CLAUDE.md
says how things are now; from 30 Nov the story is in the commit log. The
full diary this was condensed from is in git (`git log -- docs/history.md`).

## Turned down, and why

The list in CLAUDE.md, with its reasons.

- **Small status lines under SETUP's rows, lamps beside them** (18 Nov):
  the last upload's outcome belongs to TAPE's notice; DROPBOX says only
  LINKED or NOT LINKED.
- **Upload speed or a percentage on any screen** (18 Nov): an upload shows
  as a bar (TAPE's notice, FILES' row). The speed is in the serial log.
- **Red warnings and grey second lines on the delete questions** (19 Nov):
  "NOT UPLOADED: GONE FOR GOOD." and the "kept" lines were found to be
  small print. A question is a heading and one accent line, nothing else.
  Do not put the warning back without asking.
- **A patch-cable picture on SETUP** (18 Nov): two sockets joined by a
  cable, ends hanging loose when not connected. Too skeuomorphic.
- **A "web page on/off" setting** (18 Nov): the page is served only when
  there is something to do on it instead.
- **Words on TAPE's middle button** (18 Nov): tried "TAPE",
  PAUSE/STOP/LISTEN, a small switch, LISTEN ON/OFF, ARMED/DISARMED with and
  without symbols. The tape deck's stop square and record dot won; the dot
  was red at first and made white.
- **Tape winding across the cassette**: the reels only turn.
- **The card polled while a working one is in** (19 Nov): a first version
  read the card every second while listening and was cut back.
- **A level meter on the module's lights** (20 Nov): sudden changes in the
  lights' current reach the recording (see "Measurements"). A quiet lamp
  was chosen.
- **Input gain below 0 dB** (20 Nov): the codec's input amplifier has
  nothing below 0. The automatic level control could perhaps act as a
  6.5 dB pad with a limiter (held between -12 and -6.5 dB), but the
  datasheet does not say it acts ahead of the converter, and the pin would
  clip from about plus or minus 4.5 V anyway. Decided: turn the synth down.
- **"Clear" and "sent" on the screens** (18 to 19 Nov): they say "delete"
  and "uploaded". The code still says clear and sent, and calls a
  recording a take.

Also dropped along the way:
- A cool red accent instead of orange; then a picker. Pink became the
  first accent (18 Nov). It is stored by name, not position, so the list
  can be reordered.
- A drawn memory card and cloud on the delete question; a dashed "empty
  deck" for no card; "BAD CARD" on the lamp (19 Nov).
- On FILES: pages ("FILES 1/2"), a hidden hold to clear, a CLEAR UPLOADED
  row at the end of the list (it felt like just another file), and per-row
  cloud and arrow icons. Two groups under headings replaced them (19 Nov).
- The mark entering the list on a heading (19 Nov) was reversed: it enters
  on the first recording (20 Nov).
- A playhead bar on a recording's page (20 Nov): a bar means uploading, so
  it became a strip of levels (21 Nov; picked over the TAPE meter and two
  turning reels). The strip's floor is -36 dB, not the meter's -60: with
  -60 nearly all music would fill it.
- A notice after a delete that worked (20 Nov): that it worked shows on
  FILES.
- Holding out of a picked SETUP row putting the value back (24 Nov): it
  keeps the value now.
- Two rows MONITOR and SPEAKER (OFF/AUTO/ON) (24 Nov): only MONITORING;
  the speaker follows the headphone jack.
- The jack marks: dim arrows beside the cassette, then filled arrowheads on
  its outline, then one-pixel chevrons (20 Nov). Thick chevrons were
  recommended, expecting thin ones to be faint; thin ones were chosen.
- A left-channel correction filter (`channel_fix.h`, 19 Nov): a
  first-order shelf, loss from 74 Hz complete at 468 Hz, fitted to within
  1 dB. Removed once C9 came off.

## The module's left channel and C9

- The LINE/MIC jack is stereo though M5Stack calls it mono (17 Nov, 440 Hz
  left and 880 Hz right from a Mac). The source's left arrived 12 dB
  quieter and tilted: -5 dB at 108 Hz, -15 dB at 1 kHz, -16 dB at 5 kHz
  against the flat channel.
- The schematic explains it: jack pin 3 goes through R9 (22 k) to LIN1,
  and C9 (100 nF) ties that net to the headset-microphone switch U6, which
  has R6 (3.3 k) to the supply. 22 k with 100 nF gives a corner at 72 Hz
  (measured 74 Hz) and a floor of -18 dB (measured -16).
- The same path brought in noise: with C9 on, the left channel idled at
  180 to 1300 (-46 to -28 dB) against 10 on the right, enough to start
  takes by itself (19 Nov). None of the module's switch settings changed it.
- A public write-up of the same fault and cure:
  https://yo3hjv.substack.com/p/ham5dsp-another-hw-problem-with-m5stack
- C9 came off on 20 Nov, with the resistor beside it by accident. The left
  channel then idled at 9 to 12 (-70 dB), the same as the right. Stereo
  went on that day. Its frequency response has not been measured since.
- The jack's microphone power feed (Q1, R16, `setMICStatus`) put DC on the
  source. It has been off since 17 Nov, with no change in level.
- The codec's analogue monitoring path gives no sound although the mixer
  bits read as set (27 and 2A = D0). Cause unknown, so monitoring is done
  in firmware.
- Which ear is which: a tone played second in each pair came back first in
  the codec's loop, so playing is left ear first and reading is right
  channel first (20 Nov). Until then stereo monitoring had each channel in
  the wrong ear. Not confirmed by ear.

## The Basic's memory and uploads

- Uploads stall for good, rather than fail, when free memory falls to
  about 45 to 51 KB during one (17 Nov, nine out of nine with a 32 KB
  audio buffer). With 52 KB or more free, five out of five went through. It
  is not the audio reading: a capture task that only sleeps stalls it just
  the same. Once, 43 KB went through, so the line is not sharp.
- That set the 16 KB audio buffer, the smaller I2S driver (6 x 256 frames
  instead of 8 x 512, `shrinkAudioDriver`) and the 4 KB hand-over buffer.
  After those: 122 KB free before an upload, 67 KB at the lowest.
- A 42 s take recorded during an upload lost no frames on the Basic and
  used at most 10 KB of the 16 KB buffer, while the upload held 277 KB/s.
- Restarting after a Wi-Fi change used to give uploads fresh memory. That
  restart is gone (19 Nov), so watch the Basic's uploads after a change of
  network.

## Power, starting and the dark start

- The red button resets the processor and cannot be read, so a take cut off
  by it loses its header. Hence the flush every 2 s and the header repair
  at start-up (18 Nov). A cut-off take came back and played on the Basic.
- The dark start (screen dark, module's green light on) first appeared on
  20 Nov, when unplugging USB made the power chip bring the 5 V back by
  itself a second later. When the processor was then started by hand, it
  ran normally. Suspects at the time were GPIO0 (MCLK) and GPIO12 (WS),
  read at reset, but the boot line read as it should.
- Bit 2 of IP5306 register 0x01 decides whether the 5 V comes back after
  USB is taken away. It was set and cleared several times: cleared to
  switch off on unplugging (20 Nov), set again because a restart was
  wanted, cleared again on 22 Nov "to live with for a while". With it
  cleared, a device started on USB cannot be carried off running. The
  chip's gap on unplugging happens either way.
- On 22 Nov, on the branch `dark-starts`: the firmware runs but M5.begin
  does not find the display when power has only just arrived. That
  branch's restart-once remedy has been in main since 27 Nov. Its status
  answer over serial (`?`, `tools/ask.py`) stays on the branch.
- To look at a dark device without restarting it: plug USB in (seamless)
  and open the port leaving DTR and RTS alone. The ROM's sync at 115200 (c0
  00 08 24 00 00 00 00 00 07 07 12 20, 32 times 55, c0) answers c0 01 08 if
  the processor is waiting for a download. The lamp tells whether the
  firmware is running behind a dead screen.
- Takes at switch-on were seen once (19 Nov) and not in three tries after
  that. The thump peaked at about 2040 against a threshold of 1310 and the
  wait ended 0.5 to 0.7 s later. The gain is applied only after the wait
  because of it. The speaker's static at switch-on led to silence until
  settled and the -54 dB settle level (27 Nov).

## The built-in speaker

- Crackle when changing screens (18 Nov): GPIO25, the always-on
  amplifier's input, floats and picks up the display. Holding it low cured
  it.
- No sound at first, then a buzz (24 Nov): `i2s_driver_uninstall` on port 1
  (in `shrinkAudioDriver`) switches the chip's converter off. Toggling
  MONITORING brought it back by restarting the speaker driver. That is why
  M5.Speaker.begin comes after shrinkAudioDriver. m5drums never takes a
  driver out, which is why it never hit this.
- A buzz at rest: the 8-bit converter is noisy while running, hence the
  rest after 2 s below -60 dB.
- A noise while recording and uploading, with monitoring off: M5Unified
  switches the converter off a second after the last sound, leaving GPIO25
  floating again. Hence the pin held low at rest. If the noise is there
  while the speaker sounds, it is the converter's own (its reference is the
  chip's supply).
- A test tone made with sinf per sample took longer than a block, so the
  capture task never slept and the main loop froze. A 48-sample table
  cured the test.
- A measurement that the speaker does not leak into the input was made
  while the speaker was silent, and says nothing.
- The speaker got its own volume because the headphones sat at -30 dB,
  where the speaker could hardly be heard.

## Card

- A card pushed in failed its first try (commands 0x37 and 0x29
  unanswered, contacts settling), hence three tries a second apart (19 Nov).
- The library's own look at an empty slot takes 0.6 s to fail and freezes
  the screen, so an empty slot is checked by sending "go idle" by hand
  (`cardAnswers`), only ever to a slot with nothing mounted.
- The card question ignores presses for its first second, because it can
  come up mid-press and a YES erases.
- A card that fails but is still there stays mounted, so FILES can still
  delete from a full card.
- Takes started over serial at 288 KB/s: no frames dropped, 5 KB of the 2
  MB buffer used at most, slowest write 9 ms. The Basic's slowest write was
  48 ms, with 19 % of a 64 KB buffer used (17 Nov, before the buffer was
  cut).

## Takes

- Shortest take: 0.5 s at first (over the Pi's 0.1 s), then 0.2 s on trial
  (21 Nov). It counts loud audio only: before, a few clicks spread over a
  second became a take of 1.7 s or 4.3 s.
- Silence got its own level (21 Nov). With one level for both, raising the
  threshold to keep noise from starting takes also cut takes short when
  music stayed under it for 3 s. The Pi's SoX command (`silence 1 0.1 3% 1
  3.0 3%`) keeps the two apart too.
- Numbering after NVS is wiped (30 Nov): it once took the first free
  number in the top folder, ignoring `/sent`, so an upload could delete an
  older recording of the same name there. It now starts after the highest
  number in both folders.

## Wi-Fi, Dropbox, web

- Without a certificate check, connecting took 1.5 s. With DigiCert roots
  it takes about 4 s.
- Uploads: 240 to 280 KB/s at -40 dBm, so the Fire's 288 KB/s takes upload
  slower than real time.
- The hotspot opening by itself at switch-on was dropped (18 Nov). Picking
  WI-FI while reconnecting used to restart the device, which looked like a
  crash.
- Dropbox's single upload call is for files under 150 MB (about 9 min at
  48/24 stereo), hence upload sessions (24 Nov). The parts from memory, not
  the spec: header names, Content-Type, reply bodies. The first session
  upload (sketch038, 0.9 MB, one piece) logged "connected in 3807 ms ...
  299 KB/s ... least free memory 80244". Nobody looked in Dropbox for it.
- The merged firmware image fills 0x9000 to 0xE000 (NVS) with blank bytes,
  which wiped Wi-Fi and Dropbox (27 Nov). The installer writes four pieces
  instead. Opened as a file the page cannot reach its manifest; it has to be
  served. Chrome listed Bluetooth and system ports, hence the WCH and
  Silicon Labs filter.
- The `github-pages` environment allowed only main to deploy. Tags `v*`
  were added with `gh api` for v1.0 (30 Nov).
- Security, read 30 Nov and left as is: the setup page has no password
  (anyone on the network can link an unlinked device to their Dropbox, or
  unlink it, or change its network while the page is up), the hotspot is
  open and the page plain HTTP, and the credentials sit in NVS unencrypted.
  The stored network name was escaped then. The repository went public the
  same day: no secret was ever committed, and the Dropbox app key is public
  by design.

## Measurements

- Input at rest: 9 to 12 on both channels (-70 dB) with C9 off.
- The module's lights: steady at any brightness, no change to the noise.
  Switched between full white and off 25 times a second, 18 to 20 (about
  6 dB more). Switched at a third brightness, 12 to 14. The lamp's faded
  changes add nothing measurable. Three lights at a quarter brightness,
  one colour, draw about 4 mA by the datasheet.
- Output through the codec's own loop: a 1 kHz tone at 1 % played at
  volume 40 comes back at 18 to 20, the same at 16 and 24 bits. Playback
  test files at a tenth of full scale came back at 112 for both the old
  format and the new.
- Battery off: 50 uA by a mirrored IP5306 datasheet, about three months for
  110 mAh. The module draws nothing from the battery line. Its green LED1
  draws about 0.06 mA from 3.3 V.
- Flashing: 1500000 baud took 10.8 s for the Fire's firmware (5 of 5);
  460800 took 20.8 s; 921600 fails on both; 2000000 worked once (9.2 s).
- Formatting a card: 7.9 s.
- The headphone volume was raised from 82 to 100 (codec 0x1B to 0x21, about
  9 dB) when the Fire seemed quiet. Nothing was measured, and noise rises
  with it.

## Traps

- Do not name anything `word`: Arduino's macro broke `readFormat` on the
  device while the tests passed.
- PlatformIO does not put the project's `include/` on a library's path, so
  `lib/dropbox_sync` cannot include `config.h`.
- The card library's locking is off in this build: nothing stops a file
  being moved while open (hence `Settings::moving`).
- A screen change made in place needs a scene that makes the change. The
  countdown garbled ("UPLOADEDED") when the number lost a digit, and single
  pictures did not show it.
- USB plus the headphone cable to a computer makes a ground loop. Measure
  noise without the computer attached.
- The library's `setSampleRate` treats 44.1 and 48 kHz differently (a
  clock-halving bit at 44.1 only). Not looked into; 48 kHz measures fine.
