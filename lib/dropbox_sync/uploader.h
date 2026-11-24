// Sends one file at a time to Dropbox over Wi-Fi.
//
// The network runs in its own task and never touches the SD card, which shares
// its SPI bus with the display and must stay with the main loop. The main loop
// reads the file and hands the bytes over with room() and feed().
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace uploader {

enum State { kIdle, kConnecting, kSending, kDone, kFailed, kCancelled };

// Call once from setup().
void begin();

// False when config.h has no Dropbox app key.
bool configured();

// Starts sending `size` bytes to Dropbox as `name`. False if one is already
// under way or nothing is configured.
// The file goes in pieces (an upload session), and Dropbox keeps the pieces
// it has: if the last try at this same file (same name and size) failed part
// of the way, this one carries on from there. startsAt() says from which
// byte, 0 for the beginning; feed() must be given the file from that byte.
bool start(const char* name, uint32_t size);
uint32_t startsAt();

State state();
// True from start() until the upload has finished, failed or been given up.
bool busy();

// Gives up the upload under way: the session is never finished, so the file
// does not appear in Dropbox, and it is not carried on later. It takes the network task a
// moment (up to a few seconds while it is still connecting); busy() stays
// true until then. Too late once the last byte has gone.
void cancel();

// How many bytes can be handed over right now, and handing them over.
size_t room();
void feed(const uint8_t* data, size_t n);

uint32_t sentBytes();
uint32_t elapsedMs();  // of the sending itself, without connecting
// A short description of how it ended, for the screen.
const char* result();

}  // namespace uploader
