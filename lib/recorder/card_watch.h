// Noticing a card being put in while the device is on, so that it needs no
// restart. While it has no working card the firmware looks at the slot now
// and then and asks here what to do about what it found. Plain C++, so it is
// tested on a computer; the looking itself is in main.cpp.
#pragma once

class CardWatch {
 public:
  enum Step { kNothing, kLetGo, kMount };

  // mounted: the card library has a card mounted (it goes on believing so
  // after the card is pulled out). there: a card answered just now.
  //   kLetGo: the mounted card has gone; let go of it.
  //   kMount: a card has appeared; try to mount it.
  // Pushing a card in is not clean: the first try can come while its
  // contacts are still settling (seen on the Fire, 19 Nov 2026: the try at
  // the moment the card went in failed to start it). So a card gets a few
  // tries, one at each look. One that still will not mount (not formatted,
  // say) is then left alone until it has been taken out and put back.
  static constexpr int kTries = 3;

  Step look(bool mounted, bool there) {
    if (mounted) {
      if (there) return kNothing;
      tries_ = 0;
      return kLetGo;
    }
    if (!there) {
      tries_ = 0;
      return kNothing;
    }
    if (tries_ >= kTries) return kNothing;
    ++tries_;
    return kMount;
  }

  // The card in the slot has had its last try. If that one failed too, the
  // card cannot be read.
  bool givenUp() const { return tries_ >= kTries; }

 private:
  int tries_ = 0;  // made on the card in the slot now
};
