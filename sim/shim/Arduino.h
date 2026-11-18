// Stand-in for the few Arduino things the screens use, for the simulator on
// a computer (see sim/sim_main.cpp). Never built for the device.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <string>

using std::max;
using std::min;
typedef std::string String;

#define constrain(value, low, high) ((value) < (low) ? (low) : (value) > (high) ? (high) : (value))

// The simulator's clock: it only moves when the simulator moves it, so that
// the same steps always give the same picture.
namespace sim {
extern uint32_t clockMs;
}
inline uint32_t millis() { return sim::clockMs; }
