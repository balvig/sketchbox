// The 44 bytes at the start of a take's file. Plain C++, so it is tested on a
// computer.
#pragma once
#include <stdint.h>
#include <string.h>

namespace wav {

constexpr size_t kHeaderSize = 44;

inline void put16(uint8_t* p, uint16_t v) {
  p[0] = v;
  p[1] = v >> 8;
}
inline void put32(uint8_t* p, uint32_t v) {
  put16(p, v);
  put16(p + 2, v >> 16);
}

// Canonical header for PCM of 16 or 24 bits, mono or stereo, with this many
// bytes of audio after it.
inline void buildHeader(uint8_t* h, uint32_t dataBytes, uint32_t sampleRate, int channels = 1, int bits = 16) {
  const int frame = bits / 8 * channels;
  memcpy(h, "RIFF", 4);
  put32(h + 4, 36 + dataBytes);
  memcpy(h + 8, "WAVEfmt ", 8);
  put32(h + 16, 16);  // fmt chunk size
  put16(h + 20, 1);   // PCM
  put16(h + 22, channels);
  put32(h + 24, sampleRate);
  put32(h + 28, sampleRate * frame);  // bytes per second
  put16(h + 32, frame);               // bytes per frame
  put16(h + 34, bits);                // bits per sample
  memcpy(h + 36, "data", 4);
  put32(h + 40, dataBytes);
}

// Whether the start of a file is such a header, filled in. A take's file
// starts as 44 zero bytes, and keeps them if the device is switched off
// before the take is closed.
inline bool hasHeader(const uint8_t* start) { return memcmp(start, "RIFF", 4) == 0; }

// How many bytes of audio to claim for a file of this size that was left
// without its header: all of it, less a last part of a frame if there is
// one. A frame is 2 bytes in 16-bit mono, 6 in 24-bit stereo.
inline uint32_t audioBytes(uint32_t fileSize, uint32_t frameBytes = 2) {
  return fileSize > kHeaderSize ? (fileSize - kHeaderSize) / frameBytes * frameBytes : 0;
}

// How many bytes a second of audio takes in the file this header starts
// (the first 32 bytes are enough): 88200 for 16-bit mono at 44.1 kHz,
// 288000 for 24-bit stereo at 48 kHz. 0 if it is not a header.
inline uint32_t bytesPerSecond(const uint8_t* start) {
  if (!hasHeader(start)) return 0;
  return (uint32_t)start[28] | (uint32_t)start[29] << 8 | (uint32_t)start[30] << 16 | (uint32_t)start[31] << 24;
}

// What a header says of the audio after it, for playing a take back.
// `channels` is 0 if it is not a header this firmware could have written
// (16 or 24 bits, one channel or two).
struct Format {
  uint32_t sampleRate;
  int channels;
  int bits;
  uint32_t dataBytes;
};

inline Format readFormat(const uint8_t* h) {
  // (Not called "word": Arduino has a macro of that name, which quietly
  // gave the wrong numbers on the device and not in the tests.)
  auto two = [h](int at) -> uint32_t { return (uint32_t)h[at] | (uint32_t)h[at + 1] << 8; };
  auto four = [&two](int at) -> uint32_t { return two(at) | two(at + 2) << 16; };
  Format none = {0, 0, 0, 0};
  if (!hasHeader(h) || memcmp(h + 8, "WAVEfmt ", 8) != 0 || memcmp(h + 36, "data", 4) != 0) return none;
  Format format = {four(24), (int)two(22), (int)two(34), four(40)};
  bool known = two(20) == 1 && (format.channels == 1 || format.channels == 2) &&
               (format.bits == 16 || format.bits == 24) && format.sampleRate >= 8000 && format.sampleRate <= 96000;
  return known ? format : none;
}

}  // namespace wav
