// What a recording's file is called: sketchNNN.wav. Plain C++, so it is
// tested on a computer.
//
// Until 18 Nov 2026 the files were called takeNNN.wav. Cards still hold some
// of those, so both names are recognised; only the new one is written. (In
// the code a recording is still "a take".)
#pragma once
#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace take_name {

// "sketch012.wav" for 12.
inline void make(char* out, size_t size, int number) { snprintf(out, size, "sketch%03d.wav", number); }

// The same under the name used before 18 Nov 2026, for finding such a file.
inline void makeOld(char* out, size_t size, int number) { snprintf(out, size, "take%03d.wav", number); }

// The number in a recording's file name, without any folder in front. 0 if
// the name is not a recording's: numbers start at 1.
inline int number(const char* name) {
  size_t prefix = strncmp(name, "sketch", 6) == 0 ? 6 : strncmp(name, "take", 4) == 0 ? 4 : 0;
  if (prefix == 0) return 0;
  const char* at = name + prefix;
  int value = 0, digits = 0;
  for (; *at >= '0' && *at <= '9' && digits < 6; ++at, ++digits) value = value * 10 + (*at - '0');
  if (digits == 0 || strcmp(at, ".wav") != 0) return 0;
  return value;
}

// The name without ".wav", for showing: "sketch012".
inline void stem(char* out, size_t size, const char* name) {
  const char* dot = strrchr(name, '.');
  size_t length = dot ? (size_t)(dot - name) : strlen(name);
  if (length > size - 1) length = size - 1;
  memcpy(out, name, length);
  out[length] = 0;
}

}  // namespace take_name
