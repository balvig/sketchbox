// Stand-in for M5Unified in the simulator: the real display library drawing
// into a window, and buttons and a battery that do nothing by themselves.
#pragma once
#include <M5GFX.h>

#include "Arduino.h"

namespace sim {

// The simulator presses buttons by calling ui::press() itself.
struct Button {
  bool wasPressed() { return false; }
  bool isPressed() { return false; }
  bool wasClicked() { return false; }
  bool wasHold() { return false; }
};

struct Power {
  int level = 100;
  bool charging = false;
  int getBatteryLevel() { return level; }
  bool isCharging() { return charging; }
};

struct Device {
  M5GFX Display;
  Button BtnA, BtnB, BtnC;
  sim::Power Power;
};

}  // namespace sim

extern sim::Device M5;
