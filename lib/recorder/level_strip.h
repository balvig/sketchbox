// A strip of bars for how loud a recording being played back has just been:
// one bar for each short stretch of time, the newest at the right, the others
// moving left to make room. Plain C++, so it is tested on a computer.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

struct LevelStrip {
  static constexpr int kBars = 72;
  static constexpr int kTallest = 30;  // rows above the middle row, and as many below
  // This quiet, or quieter, is the middle row alone. Higher than the floor
  // of the meter on TAPE (-60 dB), so that music does not just fill the
  // strip from top to bottom: half height is -18 dB. A guess, not yet seen
  // with real sound.
  static constexpr float kFloorDb = -36.0f;
  static constexpr int8_t kNothing = -1;  // no bar here yet

  int8_t bars[kBars];

  LevelStrip() { clear(); }

  void clear() { memset(bars, kNothing, sizeof(bars)); }

  // A level (0 to 32767, a peak) as rows either side of the middle.
  static int rows(int level) {
    if (level <= 0) return 0;
    float db = 20.0f * log10f(level / 32768.0f);
    int tall = (int)lroundf((db - kFloorDb) / -kFloorDb * kTallest);
    return tall < 0 ? 0 : tall > kTallest ? kTallest : tall;
  }

  void push(int level) {
    memmove(bars, bars + 1, kBars - 1);
    bars[kBars - 1] = (int8_t)rows(level);
  }
};
