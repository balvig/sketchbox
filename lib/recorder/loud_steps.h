// How loud counts as sound: the choices offered on the SETUP screen, in
// percent of full scale (about -34 to -18 dB). Plain C++, so it is tested on a
// computer.
#pragma once

namespace loud_steps {

constexpr int kSteps[] = {2, 3, 4, 6, 8, 12};
constexpr int kCount = sizeof(kSteps) / sizeof(kSteps[0]);

// The same as a sample value, 0 to 32767.
inline int level(int percent) { return 32768 * percent / 100; }

// Where a value sits among the steps: the first step that is not below it,
// or the last one.
inline int place(int percent) {
  int at = 0;
  while (at < kCount - 1 && kSteps[at] < percent) ++at;
  return at;
}

// A value that may be anything (as remembered by an older firmware, say),
// made one of the steps.
inline int valid(int percent) { return kSteps[place(percent)]; }

// One step up (+1) or down (-1) from a value, stopping at the ends.
inline int step(int percent, int direction) {
  int at = place(percent) + direction;
  if (at < 0) at = 0;
  if (at > kCount - 1) at = kCount - 1;
  return kSteps[at];
}

// What counts as silence once a take is being recorded: its own level, apart
// from the one that starts a take, but never above that one.
inline int quiet(int startLevel, int quietLevel) { return quietLevel < startLevel ? quietLevel : startLevel; }

}  // namespace loud_steps
