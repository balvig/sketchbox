// The rules for when a take starts, when it ends and how much of it is kept.
//
// Plain arithmetic on purpose: nothing here knows about the codec, the card or
// the ESP32, so the same code runs in the tests on a computer (`pio test -e
// native`) and in the capture task. Audio arrives one block at a time; all
// this needs to know about a block is whether it was loud.
#pragma once
#include <stdint.h>

namespace take_rules {

struct Settings {
  uint32_t blockFrames;    // frames in one block
  uint32_t silenceFrames;  // this much quiet ends a sound
  uint32_t confirmFrames;  // loud audio needed before a take starts; 0: none
  uint32_t leadBlocks;     // blocks kept from before the sound started
};

// Listens for the start of a take. Tell it about every block heard while
// listening; forget() when not listening.
class Listener {
 public:
  void begin(const Settings& settings) {
    settings_ = settings;
    forget();
  }

  void forget() { heard_ = false; }

  // One more block. True when a take should start with this block: it is
  // loud, and the sound it belongs to has by now been loud for long enough.
  // Quiet as long as the silence that ends a take ends the sound too, and
  // whatever comes after it is counted from nothing.
  bool hear(bool loud) {
    if (heard_) {
      ++sinceFirst_;
      if (loud) ++loudBlocks_;
      sinceLoud_ = loud ? 0 : sinceLoud_ + 1;
      if (sinceLoud_ * settings_.blockFrames >= settings_.silenceFrames) heard_ = false;
    } else if (loud) {
      heard_ = true;
      sinceFirst_ = sinceLoud_ = 0;
      loudBlocks_ = 1;
    }
    return heard_ && loud && loudBlocks_ * settings_.blockFrames >= settings_.confirmFrames;
  }

  // When hear() has said yes: how many of the latest blocks belong at the
  // start of the take (everything since the sound started, and the lead
  // before it), and how much of that was loud.
  uint32_t blocksToKeep() const { return sinceFirst_ + 1 + settings_.leadBlocks; }
  uint32_t loudFrames() const { return loudBlocks_ * settings_.blockFrames; }

 private:
  Settings settings_ = {};
  bool heard_ = false;       // a sound has started but is not yet a take
  uint32_t sinceFirst_ = 0;  // blocks since that sound started
  uint32_t loudBlocks_ = 0;  // how many of them were loud
  uint32_t sinceLoud_ = 0;   // blocks since it was last loud
};

// While recording, after a quiet block: has it been quiet long enough to end
// the take? Both positions are in frames from the start of the take.
inline bool ended(uint32_t keptFrames, uint32_t lastLoudFrame, uint32_t silenceFrames) {
  return keptFrames - lastLoudFrame >= silenceFrames;
}

// When a take is over: how many of its frames to keep. 0 means throw it away,
// because it held less loud audio than a take must. Otherwise it is cut off a
// little after the last sound.
inline uint32_t framesToKeep(uint32_t frames, uint32_t lastLoudFrame, uint32_t loudFrames,
                             uint32_t shortestFrames, uint32_t tailFrames) {
  if (loudFrames < shortestFrames) return 0;
  uint32_t sound = lastLoudFrame < frames ? lastLoudFrame : frames;
  uint32_t keep = sound + tailFrames;
  return keep < frames ? keep : frames;
}

}  // namespace take_rules
