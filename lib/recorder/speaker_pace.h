// The built-in speaker plays what the codec is given, but off a clock of its
// own, so the two never run at quite the same rate. The audio waits in a
// small buffer between them, and each chunk handed to the speaker is given a
// rate a little above or below the real one, to keep what is waiting near
// what is wanted: more waiting, play a touch faster. At most 0.4 % either
// way (7 cents), reached when the waiting is off by as much as is wanted.
// Plain C++, so it is tested on a computer.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace speaker_pace {

inline uint32_t rate(uint32_t real, size_t waitingFrames, size_t wantedFrames) {
  long off = (long)waitingFrames - (long)wantedFrames;
  long most = (long)wantedFrames;
  if (most <= 0) return real;
  if (off > most) off = most;
  if (off < -most) off = -most;
  return (uint32_t)((long)real + (long)(real / 250) * off / most);
}

// One sample for the speaker from the two a pair of ears gets: their mean.
inline int16_t mono(int32_t left, int32_t right) { return (int16_t)((left + right) / 2); }

}  // namespace speaker_pace
