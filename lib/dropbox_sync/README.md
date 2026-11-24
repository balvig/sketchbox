# dropbox_sync

Dropbox syncing for an ESP32 with an SD card, written for Sketchbox on the
M5Stack and kept free of anything about takes or recording so it can be
copied into another firmware (m5drums, say). Arduino framework, core 2.0.x.

Files that appear in the card's top folder are sent to the linked Dropbox app
folder, oldest name first, then moved to `/sent` on the card. A file goes in
pieces of 4 MB (a Dropbox upload session), so its size is not limited to the
150 MB of Dropbox's single upload call. A failed upload is retried after
30 s, and carries on from the last piece Dropbox confirmed.

## Using it

Copy this folder into the other project's `lib/`, then:

```cpp
#include "dropsync.h"

bool readyToSend(const char* name, uint32_t size) { /* a finished file of ours? */ }

void setup() {
  // ... mount the SD card ...
  dropsync::begin({"<Dropbox app key>", "Device name", readyToSend});
}

void loop() {
  dropsync::service();  // every pass
}
```

`dropsync.h` is the whole interface: also `lookNow()` after finishing a file,
`cancel()` to give up the upload under way (so that the file can be
deleted, say), and `busy()`, `status()`, `hint()` and `address()` for a
screen. A fourth
setting, `moving`, is optional: a function called just before a sent file is
moved to `/sent`, for a firmware that may have the file open itself.

## What the host firmware must provide

- The SD card mounted with the Arduino `SD` library, and **only the main loop
  using it**. `dropsync::service()` reads the card; the network task never
  does. (On M5Stack cores the card shares its SPI bus with the display.)
- Memory: about 50 KB of free heap at the lowest point of an upload, or it
  stalls (see the project's CLAUDE.md). Without PSRAM that takes care.

## Parts

| File | Does |
|---|---|
| `dropsync` | The interface; finds the next file, feeds it to the uploader, moves it when sent |
| `uploader` | The network task: one file to Dropbox over a checked secure connection, as an upload session |
| `upload_session.h` | The session's arithmetic: pieces, reading Dropbox's replies, when a session can be carried on. Plain C++, with tests in the host project |
| `dropbox` | Linking (PKCE, code pasted in, no app secret) and access tokens; refresh token in NVS `dropbox` |
| `network` | Joins the stored Wi-Fi (NVS `wifi`), or opens a setup hotspot named after the device |
| `portal` | The device's web page: Wi-Fi details and Dropbox linking |
| `dropbox_ca.h` | The certificate authorities Dropbox is checked against |
