// The takes on the card, for the files screen: those waiting in the top
// folder and those already sent (/sent), newest first.
//
// Reading the card's folders takes time, and on a core without PSRAM a take
// being recorded cannot wait long for the card. So the list is read one file
// per call of service(). Main loop only, like everything that uses the card.
#pragma once
#include <stdint.h>

namespace takelist {

struct Take {
  uint16_t number;  // the NNN of takeNNN.wav
  bool sent;
  uint32_t bytes;
};

// The card's contents have changed: read them again when next wanted.
void refresh();

// Call on every pass of the main loop. Reads only while `wanted`.
void service(bool wanted);

// True until the list matches the card (as far as is known).
bool reading();

// The newest takes, newest first. Only so many are kept (kListed).
constexpr int kListed = 70;
int count();
const Take& at(int index);

// Of all takes on the card, listed or not.
int total();
int waiting();
uint32_t megabytes();

// Goes up each time a reading is finished.
uint32_t version();

}  // namespace takelist
