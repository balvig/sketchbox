// The most recent blocks of audio heard while listening, the oldest
// overwritten first: what goes at the start of a take once it is decided that
// one has begun. For one task only. Plain C++, so it is tested on a computer.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

class HeldBlocks {
 public:
  // Room for `blocks` blocks of `blockFrames` samples each.
  void begin(int16_t* storage, size_t blocks, size_t blockFrames) {
    storage_ = storage;
    blocks_ = blocks;
    blockFrames_ = blockFrames;
    next_ = count_ = 0;
  }

  size_t room() const { return blocks_; }
  size_t count() const { return count_; }
  void forget() { count_ = 0; }

  void add(const int16_t* block) {
    memcpy(storage_ + next_ * blockFrames_, block, blockFrames_ * sizeof(int16_t));
    next_ = (next_ + 1) % blocks_;
    if (count_ < blocks_) ++count_;
  }

  // One of the latest `latest` blocks (no more than count()), numbered from
  // the oldest of them: 0 is the oldest, latest - 1 the one added last.
  const int16_t* block(size_t latest, size_t i) const {
    return storage_ + ((next_ + blocks_ - latest + i) % blocks_) * blockFrames_;
  }

 private:
  int16_t* storage_ = nullptr;
  size_t blocks_ = 0, blockFrames_ = 0;
  size_t next_ = 0;   // where the next block goes
  size_t count_ = 0;  // how many are held
};
