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

// Canonical header for 16-bit mono PCM with this many bytes of audio after it.
inline void buildHeader(uint8_t* h, uint32_t dataBytes, uint32_t sampleRate) {
  memcpy(h, "RIFF", 4);
  put32(h + 4, 36 + dataBytes);
  memcpy(h + 8, "WAVEfmt ", 8);
  put32(h + 16, 16);  // fmt chunk size
  put16(h + 20, 1);   // PCM
  put16(h + 22, 1);   // mono
  put32(h + 24, sampleRate);
  put32(h + 28, sampleRate * 2);  // bytes per second
  put16(h + 32, 2);               // bytes per frame
  put16(h + 34, 16);              // bits per sample
  memcpy(h + 36, "data", 4);
  put32(h + 40, dataBytes);
}

}  // namespace wav
