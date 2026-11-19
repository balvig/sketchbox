// The takes on the card, for the files screen: those waiting in the top
// folder and those already sent (/sent), newest first.
//
// Reading the card's folders takes time, and on a core without PSRAM a take
// being recorded cannot wait long for the card. So the list is read one file
// per call of service(). Main loop only, like everything that uses the card.
//
// While the card is being read again, everything here still gives the last
// complete reading: the new one takes its place all at once when it is done.
#pragma once
#include <stdint.h>

namespace takelist {

struct Take {
  uint16_t number;        // the NNN of sketchNNN.wav
  uint16_t seconds : 15;  // its length (9 hours at most)
  uint16_t sent : 1;      // uploaded, and so in /sent
};

// The card's contents have changed: read them again when next wanted.
void refresh();

// The card has been taken out: gives up a reading in progress. Call before
// the card is unmounted, then refresh() as usual.
void forget();

// Call on every pass of the main loop. Reads only while `wanted`.
void service(bool wanted);

// True until the list matches the card (as far as is known).
bool reading();

// The newest takes, newest first. Only so many are kept: the card may hold
// any number, and the rest are counted (total) but not listed. Each costs 8
// bytes of memory here (two lists of 4), which is what limits it without PSRAM.
constexpr int kListed = 200;
int count();
const Take& at(int index);

// Of all takes on the card, listed or not.
int total();
int waiting();
uint32_t megabytes();

// Goes up each time a reading is finished.
uint32_t version();

}  // namespace takelist
