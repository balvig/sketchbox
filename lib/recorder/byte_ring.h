// Where audio waits between the task that captures it and the loop that
// writes it to the card: a circular buffer for exactly one writer and one
// reader, which may be different tasks. Plain C++, so it is tested on a
// computer (`pio test -e native`).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <atomic>

class ByteRing {
 public:
  // The size must be a power of two: the counters below then simply run on
  // and wrap by themselves.
  void begin(uint8_t* storage, size_t size) {
    storage_ = storage;
    size_ = size;
    clear();
  }

  // Only when neither side is using it.
  void clear() {
    written_.store(0);
    taken_.store(0);
  }

  size_t size() const { return size_; }
  size_t waiting() const { return written_.load() - taken_.load(); }

  // The writer's side. All of it or none: false if there is no room.
  bool put(const void* data, size_t bytes) {
    uint32_t w = written_.load();
    if (size_ - (w - taken_.load()) < bytes) return false;
    size_t at = w & (size_ - 1);
    size_t first = bytes < size_ - at ? bytes : size_ - at;
    memcpy(storage_ + at, data, first);
    memcpy(storage_, (const uint8_t*)data + first, bytes - first);
    written_.store(w + bytes);
    return true;
  }

  // The reader's side: moves up to `most` bytes out, oldest first, and says
  // how many.
  size_t take(uint8_t* out, size_t most) {
    uint32_t t = taken_.load();
    size_t bytes = written_.load() - t;
    if (bytes > most) bytes = most;
    size_t at = t & (size_ - 1);
    size_t first = bytes < size_ - at ? bytes : size_ - at;
    memcpy(out, storage_ + at, first);
    memcpy(out + first, storage_, bytes - first);
    taken_.store(t + bytes);
    return bytes;
  }

 private:
  uint8_t* storage_ = nullptr;
  size_t size_ = 0;
  std::atomic<uint32_t> written_{0};  // bytes put in, ever
  std::atomic<uint32_t> taken_{0};    // bytes taken out, ever
};
