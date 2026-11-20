// Turns the audio of a take's file into audio for playing: whatever the file
// holds (16 or 24 bits, mono or stereo, any sample rate) becomes pairs of
// left and right at the rate being played at, each sample 24 bits in an
// int32. A different rate is met by drawing straight lines between the
// file's samples, which is plain but good enough for listening back.
// It is fed the file a piece at a time and remembers where it was. Plain C++,
// so it is tested on a computer.
#pragma once
#include <stddef.h>
#include <stdint.h>

class PlayConverter {
 public:
  void begin(uint32_t fileRate, int channels, int bits, uint32_t playRate) {
    channels_ = channels;
    sampleBytes_ = bits / 8;
    step_ = (uint32_t)(((uint64_t)fileRate << 16) / playRate);
    along_ = 0;
    loaded_ = 0;
  }

  size_t frameBytes() const { return (size_t)channels_ * sampleBytes_; }

  // The most frames `frames` of the file can turn into (for sizing).
  size_t most(size_t frames) const { return (size_t)(((uint64_t)frames << 16) / step_) + 2; }

  // Converts `frames` whole frames at `in`, writing left and right in turn to
  // `out`, which has room for `room` frames. Returns how many it wrote, and
  // in `used` how many of the file's frames it has taken in: call again with
  // the rest if that is fewer than `frames`.
  // (The file's last frame is only ever the end of a line, never played
  // itself: one sample.)
  size_t convert(const uint8_t* in, size_t frames, size_t& used, int32_t* out, size_t room) {
    size_t made = 0;
    used = 0;
    for (;;) {
      if (made == room) return made;
      // Two of the file's frames are needed, the one before and the one
      // after where we are.
      while (loaded_ < 2 || along_ >= 65536) {
        if (used == frames) return made;
        before_[0] = after_[0];
        before_[1] = after_[1];
        read(in + used * frameBytes());
        ++used;
        if (loaded_ < 2) {
          ++loaded_;
        } else {
          along_ -= 65536;
        }
      }
      for (int side = 0; side < 2; ++side) {
        int64_t rise = (int64_t)(after_[side] - before_[side]) * along_;
        out[2 * made + side] = before_[side] + (int32_t)(rise >> 16);
      }
      ++made;
      along_ += step_;
    }
  }

 private:
  // One sample at `p`, as 24 bits.
  int32_t sample(const uint8_t* p) const {
    if (sampleBytes_ == 3) return (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8;
    return (int32_t)(int16_t)(p[0] | p[1] << 8) * 256;
  }
  void read(const uint8_t* frame) {
    after_[0] = sample(frame);
    after_[1] = channels_ == 2 ? sample(frame + sampleBytes_) : after_[0];
  }

  int channels_ = 1, sampleBytes_ = 2;
  uint32_t step_ = 65536;   // how far along the file one played frame goes, in 65536ths of a frame
  uint32_t along_ = 0;      // how far we are from before_ to after_, likewise
  int loaded_ = 0;
  int32_t before_[2] = {0, 0}, after_[2] = {0, 0};
};
