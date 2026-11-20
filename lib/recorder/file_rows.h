// The rows of the FILES screen, and how the mark moves over them. Plain C++,
// so it is tested on a computer.
//
// The recordings come in two groups, each under a heading: those still
// waiting to be uploaded, then those uploaded. A group with nothing in it has
// no heading either. If the card holds more recordings than are listed, a
// last row says how many more.
//
// The mark can sit on a recording and on a heading: acting on a heading acts
// on its group (it deletes them from the card), so with the mark on a
// heading the recordings of its group are lit too. Only the row for those
// not listed is passed over.
#pragma once

namespace file_rows {

enum Kind { kNothing, kWaitingHeading, kUploadedHeading, kSketch, kOlder };

struct Groups {
  int waiting;   // listed recordings not yet uploaded
  int uploaded;  // listed recordings that are uploaded
  int older;     // recordings on the card that are not listed
};

struct Row {
  Kind kind;
  bool uploaded;  // of a recording: which group it is in
  int index;      // of a recording: which one of its group, 0 the newest
};

inline int count(const Groups& g) {
  return (g.waiting > 0 ? g.waiting + 1 : 0) + (g.uploaded > 0 ? g.uploaded + 1 : 0) + (g.older > 0 ? 1 : 0);
}

inline Row at(const Groups& g, int row) {
  if (row < 0) return {kNothing, false, 0};
  if (g.waiting > 0) {
    if (row == 0) return {kWaitingHeading, false, 0};
    if (row <= g.waiting) return {kSketch, false, row - 1};
    row -= g.waiting + 1;
  }
  if (g.uploaded > 0) {
    if (row == 0) return {kUploadedHeading, true, 0};
    if (row <= g.uploaded) return {kSketch, true, row - 1};
    row -= g.uploaded + 1;
  }
  if (g.older > 0 && row == 0) return {kOlder, true, 0};
  return {kNothing, false, 0};
}

inline bool canMark(Kind kind) { return kind == kSketch || kind == kWaitingHeading || kind == kUploadedHeading; }

// Where the mark starts on going into the list: the first recording, under
// the top heading. -1 if there is none.
inline int firstMark(const Groups& g) {
  int rows = count(g);
  for (int row = 0; row < rows; ++row) {
    if (at(g, row).kind == kSketch) return row;
  }
  return -1;
}

// With the mark on a heading its whole group is meant: is `row` a recording
// of the group whose heading is marked?
inline bool lit(const Groups& g, int marked, int row) {
  Row heading = at(g, marked), other = at(g, row);
  if (other.kind != kSketch) return false;
  if (heading.kind == kWaitingHeading) return !other.uploaded;
  if (heading.kind == kUploadedHeading) return other.uploaded;
  return false;
}

// The next row the mark can sit on, up (-1) or down (+1), round at the ends.
inline int step(const Groups& g, int marked, int direction) {
  int rows = count(g);
  int row = marked;
  for (int tries = 0; tries < rows; ++tries) {
    row = (row + rows + direction) % rows;
    if (canMark(at(g, row).kind)) return row;
  }
  return marked;
}

// After the list has changed under the mark: the same row if the mark can
// still sit there, otherwise the nearest above, otherwise the nearest below.
// -1 if there is nowhere.
inline int settle(const Groups& g, int marked) {
  int rows = count(g);
  if (rows == 0) return -1;
  if (marked > rows - 1) marked = rows - 1;
  if (marked < 0) marked = 0;
  for (int row = marked; row >= 0; --row) {
    if (canMark(at(g, row).kind)) return row;
  }
  for (int row = marked; row < rows; ++row) {
    if (canMark(at(g, row).kind)) return row;
  }
  return -1;
}

// Which row goes at the top of the screen so that the marked one is in
// sight, with the row above and the row below it where there is one (a
// heading above the first recording, say). `top` is where it was.
inline int scroll(const Groups& g, int top, int marked, int visible) {
  int rows = count(g);
  if (marked - 1 < top) top = marked - 1;
  if (marked + 1 > top + visible - 1) top = marked + 2 - visible;
  if (top > rows - visible) top = rows - visible;
  if (top < 0) top = 0;
  return top;
}

}  // namespace file_rows
