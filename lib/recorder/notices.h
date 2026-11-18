// Which notice the TAPE screen shows when several things happen close
// together. Plain C++, so it is tested on a computer.
//
// Things that happen (a take was saved, one was too short, a problem) are
// said once and wait their turn: each is shown for at least kReadMs before
// the next takes its place, and the last one goes by itself after kStayMs. Something that goes on for a while (a take being sent) is the
// background: it shows whenever nothing is waiting to be read, and comes back
// after anything that interrupts it.
#pragma once
#include <stdint.h>
#include <string.h>

struct Notice {
  int kind;  // 0: nothing to show
  char words[27];
};

class Notices {
 public:
  static constexpr uint32_t kReadMs = 2000;
  static constexpr uint32_t kStayMs = 5000;

  // Something happened. The same thing said twice in a row is said once.
  void say(int kind, const char* words, uint32_t now) {
    const Notice& newest = waiting_ > 0 ? queue_[(first_ + waiting_ - 1) % kRoom] : shown_;
    if (newest.kind == kind && strcmp(newest.words, words) == 0) return;
    // No room: the one that has waited longest gives way.
    if (waiting_ == kRoom) {
      first_ = (first_ + 1) % kRoom;
      --waiting_;
    }
    Notice& slot = queue_[(first_ + waiting_) % kRoom];
    slot.kind = kind;
    strncpy(slot.words, words, sizeof(slot.words) - 1);
    slot.words[sizeof(slot.words) - 1] = 0;
    ++waiting_;
    (void)now;
  }

  // What is going on for a while, or kind 0 when nothing is.
  void background(int kind, const char* words) {
    background_.kind = kind;
    strncpy(background_.words, kind ? words : "", sizeof(background_.words) - 1);
    background_.words[sizeof(background_.words) - 1] = 0;
  }

  // Forgets everything that happened. The background stays.
  void clear() {
    waiting_ = 0;
    shown_.kind = 0;
    shown_.words[0] = 0;
  }

  // What to show now. Call regularly: this is where turns are taken.
  const Notice& current(uint32_t now) {
    bool read = shown_.kind == 0 || now - shownAt_ >= kReadMs;
    if (waiting_ > 0 && read) {
      shown_ = queue_[first_];
      first_ = (first_ + 1) % kRoom;
      --waiting_;
      shownAt_ = now;
    } else if (shown_.kind != 0 && ((background_.kind != 0 && read) || now - shownAt_ >= kStayMs)) {
      // It has had its time: the background takes over, or there has been
      // nothing new for a while. It does not come back.
      shown_.kind = 0;
      shown_.words[0] = 0;
    }
    return shown_.kind != 0 ? shown_ : background_;
  }

 private:
  static constexpr int kRoom = 4;
  Notice queue_[kRoom] = {};
  int first_ = 0, waiting_ = 0;
  Notice shown_ = {};
  Notice background_ = {};
  uint32_t shownAt_ = 0;
};
