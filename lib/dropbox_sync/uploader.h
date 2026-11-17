// Sends one file at a time to Dropbox over Wi-Fi.
//
// The network runs in its own task and never touches the SD card, which shares
// its SPI bus with the display and must stay with the main loop. The main loop
// reads the file and hands the bytes over with room() and feed().
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace uploader {

enum State { kIdle, kConnecting, kSending, kDone, kFailed };

// Call once from setup().
void begin();

// False when config.h has no Dropbox app key.
bool configured();

// Starts sending `size` bytes to Dropbox as `name`. False if one is already
// under way or nothing is configured.
bool start(const char* name, uint32_t size);

State state();
// True from start() until the upload has finished or failed.
bool busy();

// How many bytes can be handed over right now, and handing them over.
size_t room();
void feed(const uint8_t* data, size_t n);

uint32_t sentBytes();
uint32_t elapsedMs();  // of the sending itself, without connecting
// A short description of how it ended, for the screen.
const char* result();

}  // namespace uploader
