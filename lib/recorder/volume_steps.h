// How loud the headphones are: the choices offered on the SETUP screen. Step
// 10 is the codec's loudest, and each step below it is 3 dB quieter, down to
// 30 dB below. Plain C++, so it is tested on a computer.
#pragma once

namespace volume_steps {

constexpr int kTop = 10;

// A value that may be anything (as remembered, say), made one of the steps.
inline int valid(int step) { return step < 0 ? 0 : step > kTop ? kTop : step; }

// One step up (+1) or down (-1), stopping at the ends.
inline int step(int from, int direction) { return valid(valid(from) + direction); }

// As the screen shows it: dB below the loudest.
inline int db(int step) { return (valid(step) - kTop) * 3; }

// The codec's own output setting: 0 to 33, 1.5 dB apart, 33 the loudest.
inline int setting(int step) { return 33 - (kTop - valid(step)) * 2; }

// The same as the module's library wants it, 0 to 100. The library turns
// that into the setting as (percent * 33 + 50) / 100.
inline int percent(int step) { return (setting(step) * 100 + 16) / 33; }

}  // namespace volume_steps
