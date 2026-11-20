// The colour of a lamp that changes gently: it is given a colour to aim at
// and gets there a step at a time. (Sudden changes of the audio module's
// lights reach the recording as noise: see CLAUDE.md.) Plain C++, so it is
// tested on a computer.
#pragma once
#include <stdint.h>

class LampFade {
 public:
  // Colours are 0xRRGGBB.
  void aim(uint32_t colour) { target_ = colour; }
  uint32_t colour() const { return now_; }
  bool arrived() const { return now_ == target_; }

  // Moves each of red, green and blue towards the colour aimed at, by no
  // more than `most`. Says whether the colour changed.
  bool step(int most = 32) {
    if (arrived()) return false;
    uint32_t next = 0;
    for (int shift = 16; shift >= 0; shift -= 8) {
      int from = (now_ >> shift) & 0xFF, to = (target_ >> shift) & 0xFF;
      int moved = to > from ? (to - from > most ? from + most : to) : (from - to > most ? from - most : to);
      next |= (uint32_t)moved << shift;
    }
    now_ = next;
    return true;
  }

 private:
  uint32_t now_ = 0, target_ = 0;
};
