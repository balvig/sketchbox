#include "ui.h"

#include <M5Unified.h>
#include <Preferences.h>

#include "dropsync.h"
#include "takelist.h"

namespace ui {

namespace {

auto& lcd = M5.Display;

using Colour = uint16_t;  // RGB565
constexpr Colour rgb(int r, int g, int b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
// White line drawing on black, with red, green, blue and one accent colour.
constexpr Colour kBlack = 0;
constexpr Colour kInk = rgb(240, 240, 230);
constexpr Colour kDim = rgb(135, 135, 128);
constexpr Colour kFaint = rgb(52, 52, 50);
constexpr Colour kRed = rgb(255, 60, 48);
// The accent, for markers and for things that need doing, is picked on the
// SETUP screen from these and remembered.
constexpr Colour kAccents[] = {
    rgb(255, 90, 170), // pink
    rgb(236, 32, 76),  // a cool red
    rgb(255, 122, 0),  // orange
    rgb(255, 210, 0),  // yellow
    rgb(70, 220, 130), // green
    rgb(70, 160, 255), // blue
};
constexpr int kAccentCount = sizeof(kAccents) / sizeof(kAccents[0]);
// Remembered by name, not by place in the list, so that the list can be
// reordered or added to without changing anyone's colour.
const char* const kAccentNames[kAccentCount] = {"pink", "red", "orange", "yellow", "green", "blue"};
int accentIndex = 0;
Colour accent = kAccents[0];
Preferences memory;  // "sketchbox", shared with the recorder: the key "accent"

void rememberAccent() { memory.putString("accent", kAccentNames[accentIndex]); }
constexpr Colour kGreen = rgb(70, 220, 130);
constexpr Colour kBlue = rgb(70, 160, 255);

// The display is 320 x 240: a bar at the top (to kTopLine), a bar at the
// bottom saying what the buttons do (from kBottomLine), the screen between.
constexpr int kTopLine = 20;
constexpr int kBottomLine = 220;

enum Screen { kTape, kSetup, kFiles, kScreens };
const char* const kNames[kScreens] = {"TAPE", "SETUP", "FILES"};
enum Setting { kWifi, kDropbox, kInputGain, kTrigger, kColour, kSettings };

int screen = kTape;
bool fresh = true;  // the screen has just changed: draw all of it
bool editing = false;  // SETUP: in the settings, where left and right are up and down
int setting = 0;       // SETUP: which item the middle button acts on
int codeFor = -1;           // SETUP: the row (kWifi or kDropbox) whose code was asked for
bool adjusting = false;     // SETUP: one item is picked; left and right change it
int accentBefore = 0;       // SETUP: the colour when the row was picked, for cancelling
bool showCode = false;      // SETUP: the code to scan has the screen, if there is one
bool browsing = false;       // FILES: in the list, where left and right move the mark
int marked = 0;              // FILES: which row is marked; the one after the last file is CLEAR
int firstRow = 0;            // FILES: which row is at the top of the screen
bool confirmClear = false;  // FILES: asking whether to delete the uploaded recordings

void smallText(int size, Colour colour, textdatum_t datum = top_left) {
  lcd.setFont(&fonts::Font0);  // 6 x 8 a letter, times `size`
  lcd.setTextSize(size);
  lcd.setTextColor(colour, kBlack);
  lcd.setTextDatum(datum);
}

// A place for a line of text that changes: drawn again only when it differs
// from what is there, and padded so that it covers what was there.
struct Field {
  int16_t x, y, w;
  uint8_t size;
  bool right;  // aligned to the right edge
  char last[34];
  Colour colour;

  void show(const char* text, Colour now, bool force) {
    char cut[sizeof(last)];
    size_t fits = min((int)sizeof(cut) - 1, w / (6 * size));
    strlcpy(cut, text, fits + 1);
    if (!force && now == colour && strcmp(cut, last) == 0) return;
    strcpy(last, cut);
    colour = now;
    smallText(size, now, right ? top_right : top_left);
    lcd.setTextPadding(w);
    lcd.drawString(cut, right ? x + w : x, y);
    lcd.setTextPadding(0);
  }
};

void upperCase(char* text) {
  for (; *text; ++text) *text = toupper(*text);
}

// ---- Top bar: which screen, Wi-Fi, Dropbox, battery ------------------------

// The name of the screen that is showing.
void drawName() {
  lcd.fillRect(0, 2, 120, 16, kBlack);
  lcd.fillRect(4, 3, strlen(kNames[screen]) * 6 + 8, 14, kInk);
  lcd.setFont(&fonts::Font0);
  lcd.setTextSize(1);
  lcd.setTextDatum(top_left);
  lcd.setTextColor(kBlack, kInk);
  lcd.drawString(kNames[screen], 8, 6);
}

// The three icons sit 8 apart: cloud from 243, Wi-Fi from 267, battery from 290.
void drawWifi(int state) {  // 0 offline (the hotspot too), 1 to 4 bars
  lcd.fillRect(265, 3, 20, 14, kBlack);
  for (int i = 0; i < 4; ++i) {
    int h = 3 + i * 3;
    Colour colour = i < state ? kInk : kFaint;
    lcd.fillRect(267 + i * 4, 16 - h, 3, h, colour);
  }
  if (state == 0) lcd.drawLine(266, 15, 282, 4, kRed);
}

// A cloud 17 wide and 12 high, for Dropbox.
void cloudShape(int x, int y, Colour colour) {
  lcd.fillRoundRect(x, y + 6, 17, 6, 3, colour);
  lcd.fillCircle(x + 5, y + 6, 3, colour);
  lcd.fillCircle(x + 11, y + 5, 4, colour);
}

void drawCloud(bool linked) {
  lcd.fillRect(241, 3, 20, 14, kBlack);
  cloudShape(243, 4, linked ? kInk : kFaint);
  if (!linked) lcd.drawLine(243, 16, 259, 4, kRed);
}

void drawBattery(int quarters, bool charging) {
  Colour colour = charging ? kGreen : quarters <= 1 ? kRed : kInk;
  lcd.fillRect(288, 3, 28, 14, kBlack);
  lcd.drawRect(290, 5, 22, 11, kDim);
  lcd.fillRect(312, 8, 2, 5, kDim);
  for (int i = 0; i < quarters; ++i) lcd.fillRect(292 + i * 5, 7, 3, 7, colour);
}

void drawTop(bool all) {
  static int lastScreen = -1, lastWifi = -1, lastCloud = -1, lastBattery = -1;
  static uint32_t checkedAt = 0, batteryAt = 0;
  static int battery = 0;
  if (all) {
    lcd.fillRect(0, 0, 320, kTopLine, kBlack);
    lcd.drawFastHLine(0, kTopLine, 320, kFaint);
    lastScreen = lastWifi = lastCloud = lastBattery = -1;
  }
  if (screen != lastScreen) {
    lastScreen = screen;
    drawName();
  }
  uint32_t now = millis();
  if (!all && now - checkedAt < 500) return;
  checkedAt = now;

  int signal = dropsync::signal();
  int wifi = !dropsync::online() ? 0
             : signal > -55 ? 4 : signal > -67 ? 3 : signal > -78 ? 2 : 1;
  if (wifi != lastWifi) drawWifi(lastWifi = wifi);

  // (An upload shows as the notice on TAPE, not here.)
  int cloud = dropsync::linked();
  if (cloud != lastCloud) drawCloud(lastCloud = cloud);

  // The power chip only reports the level in quarters, over I2C: not often.
  if (all || now - batteryAt > 5000) {
    batteryAt = now;
    battery = constrain((M5.Power.getBatteryLevel() + 12) / 25, 0, 4) * 2 + (M5.Power.isCharging() ? 1 : 0);
  }
  if (battery != lastBattery) {
    lastBattery = battery;
    drawBattery(battery / 2, battery & 1);
  }
}

// ---- Bottom bar: what the three buttons do ---------------------------------

// `left` and `right` default to the names of the screens on either side.
// The middle label shows how far in you are, that is, how far holding the
// middle button leads back out: plain at a screen's top level (0), in a
// border one level in (1), on a filled box two levels in (2).
// `symbol` puts a tape deck's sign before the middle label: 1 a round dot
// (record), 2 a square (stop), in `symbolColour`.
void drawBottom(const char* action, bool all, const char* left = nullptr, const char* right = nullptr,
                int inside = 0, int symbol = 0, Colour symbolColour = kInk) {
  static char last[48] = "";
  char now[sizeof(last)];
  snprintf(now, sizeof(now), "%s|%s|%s|%d|%d|%d", action, left ? left : "", right ? right : "", inside, symbol,
           (int)symbolColour);
  if (!all && strcmp(now, last) == 0) return;
  strcpy(last, now);
  lcd.fillRect(0, kBottomLine, 320, 240 - kBottomLine, kBlack);
  lcd.drawFastHLine(0, kBottomLine, 320, kFaint);
  char text[12];
  smallText(1, kDim, top_center);
  snprintf(text, sizeof(text), "< %s", kNames[(screen + kScreens - 1) % kScreens]);
  lcd.drawString(left ? left : text, 65, 227);
  snprintf(text, sizeof(text), "%s >", kNames[(screen + 1) % kScreens]);
  lcd.drawString(right ? right : text, 255, 227);
  if (inside == 1) lcd.drawRoundRect(108, 223, 104, 15, 4, kDim);
  if (inside == 2) lcd.fillRoundRect(108, 223, 104, 15, 4, kInk);
  smallText(1, kInk, top_center);
  if (inside == 2) lcd.setTextColor(kBlack, kInk);
  // The symbol and the word are centred together: 7 for the symbol, 5
  // between them if there is a word.
  int width = (int)strlen(action) * 6;
  int before = symbol ? 7 + (width ? 5 : 0) : 0;
  int x = 160 - (width + before) / 2;
  if (symbol == 1) lcd.fillCircle(x + 3, 230, 3, symbolColour);
  if (symbol == 2) lcd.fillRect(x, 227, 7, 7, symbolColour);
  lcd.setTextDatum(top_left);
  lcd.drawString(action, x + before, 227);
}

// ---- TAPE ------------------------------------------------------------------

// The cassette is drawn large and pokes in from the left edge: only its right
// half, with one reel, is on the screen. The rest of the screen is readout.
constexpr int kReelX = 46, kReelY = 114;

void drawTeeth(float angle, Colour colour) {
  for (int i = 0; i < 3; ++i) {
    float a = angle + i * 2.0944f;
    float c = cosf(a), s = sinf(a);
    lcd.drawLine(kReelX + lroundf(c * 5), kReelY + lroundf(s * 5), kReelX + lroundf(c * 10),
                 kReelY + lroundf(s * 10), colour);
  }
}

// Everything about the cassette but the reel's teeth, which turn. Shapes that
// start left of the screen are simply cut off there.
void drawCassette() {
  lcd.drawRoundRect(-150, 45, 300, 150, 10, kInk);
  lcd.drawRoundRect(-136, 55, 272, 100, 5, kDim);  // the label
  lcd.fillRect(0, 75, 135, 3, accent);
  smallText(1, kDim);
  lcd.drawString("44.1", 96, 104);
  lcd.drawString("MONO", 96, 116);
  // The window, with the tape wound on the reel.
  lcd.fillCircle(kReelX, kReelY, 22, kFaint);
  lcd.drawCircle(kReelX, kReelY, 22, kDim);
  lcd.fillCircle(kReelX, kReelY, 13, kBlack);
  lcd.drawCircle(kReelX, kReelY, 13, kInk);
  lcd.drawRoundRect(-80, 87, 160, 54, 6, kInk);
  // The opening for the heads, along the bottom edge.
  lcd.drawFastHLine(0, 167, 78, kInk);
  lcd.drawLine(78, 167, 90, 194, kInk);
  lcd.drawCircle(56, 181, 4, kDim);
  lcd.drawRect(-10, 175, 26, 11, kDim);
  lcd.drawCircle(139, 54, 2, kDim);
  lcd.drawCircle(139, 185, 2, kDim);
}

constexpr int kSegments = 19;
constexpr int kMeterX = 162, kMeterY = 149, kMeterH = 12;
constexpr float kMeterFloorDb = -60.0f;

// How many of the meter's segments a level lights.
int segments(int level) {
  if (level <= 0) return 0;
  float db = 20.0f * log10f(level / 32768.0f);
  return constrain((int)lroundf((db - kMeterFloorDb) / -kMeterFloorDb * kSegments), 0, kSegments);
}

void drawSegment(int i, bool lit, bool clipped) {
  // The accent colour from -12 dB, red from -3 dB.
  Colour colour = !lit ? kFaint : i >= 18 ? kRed : i >= 15 ? accent : kInk;
  if (clipped && i == kSegments - 1) colour = kRed;
  lcd.fillRect(kMeterX + i * 8, kMeterY, 6, kMeterH, colour);
}

void drawMeter(int level, bool clipped, bool all) {
  static int lastLit = 0;
  static bool lastClipped = false;
  int lit = segments(level);
  if (all) {
    for (int i = 0; i < kSegments; ++i) drawSegment(i, i < lit, clipped);
  } else {
    for (int i = min(lit, lastLit); i < max(lit, lastLit); ++i) drawSegment(i, i < lit, clipped);
    if (clipped != lastClipped) drawSegment(kSegments - 1, lit == kSegments, clipped);
  }
  lastLit = lit;
  lastClipped = clipped;
}

// ---- The notice: an icon, a few words, and a bar while a take is sent ----

// Icons are 9 wide and 7 high, the height of a capital letter, and sit on the
// same seven rows as the words beside them.
typedef const char* Icon[7];
const Icon kTick = {"........#", ".......##", "#.....##.", "##...##..", ".##.##...", "..###....", "...#....."};
const Icon kArrowUp = {"....#....", "...###...", "..#####..", ".#######.", "...###...", "...###...", "...###..."};
const Icon kCross = {"##.....##", ".##...##.", "..##.##..", "...###...", "..##.##..", ".##...##.", "##.....##"};
const Icon kHeart = {".##...##.", "####.####", "#########", "#########", ".#######.", "..#####..", "....#...."};
const Icon kWarning = {"....#....", "...###...", "...#.#...", "..##.##..", "..#####..", ".###.###.", "#########"};

// The strip of screen the notice lives in. It has an off-screen copy (3 KB),
// the only one in this file, so that a notice can slide without flickering.
constexpr int kNoticeX = 162, kNoticeY = 170, kNoticeW = 158, kNoticeH = 10;

// Draws a notice with the strip's top left corner at x, y of `to`.
void paintNotice(lgfx::LGFXBase& to, int x, int y, int kind, const char* words, int progress) {
  const Icon* icon = nullptr;
  Colour iconColour = kInk, wordColour = kInk;
  switch (kind) {
    case kSaved: icon = &kTick; iconColour = kGreen; break;
    case kRecovered: icon = &kTick; iconColour = kGreen; break;
    case kCleared: icon = &kTick; iconColour = kGreen; break;
    case kSending: icon = &kArrowUp; break;
    case kSent: icon = &kHeart; iconColour = accent; break;
    case kSkipped: icon = &kCross; iconColour = wordColour = kDim; break;
    case kProblem: icon = &kWarning; iconColour = wordColour = kRed; break;
    default: return;
  }
  for (int row = 0; row < 7; ++row) {
    for (int col = 0; col < 9; ++col) {
      if ((*icon)[row][col] == '#') to.drawPixel(x + col, y + 1 + row, iconColour);
    }
  }
  to.setFont(&fonts::Font0);
  to.setTextSize(1);
  to.setTextDatum(top_left);
  to.setTextColor(wordColour);
  to.drawString(words, x + 14, y + 1);
  // While sending, a bar takes what room the words leave.
  int barX = x + 14 + (int)strlen(words) * 6 + 6;
  int barW = x + 150 - barX;
  if (kind == kSending && barW >= 20) {
    to.drawRect(barX, y + 1, barW, 7, kDim);
    to.fillRect(barX + 2, y + 3, (barW - 4) * constrain(progress, 0, 100) / 100, 3, accent);
  }
}

// A new notice slides up into place. Before that, the one that is there
// slides down and away, after it has had time to be read.
void drawNotice(const Recorder& r, bool all) {
  constexpr uint32_t kStepMs = 20, kReadMs = 1200;
  static const int8_t kDrop[] = {0, 1, 3, 6, kNoticeH};  // how far down, shown to hidden
  constexpr int kHidden = sizeof(kDrop) - 1;
  static M5Canvas strip(&lcd);
  static bool prepared = false;
  if (!prepared) {
    prepared = true;
    strip.setColorDepth(16);
    strip.createSprite(kNoticeW, kNoticeH);  // if there is no memory: no sliding
  }
  static int kind = kQuiet, step = kHidden, moving = 0;  // moving: +1 away, -1 into place
  static char words[23] = "";
  static uint32_t steppedAt = 0, shownAt = 0;
  static int lastProgress = -1;
  static Colour lastAccent = 0;

  char wanted[sizeof(words)];
  strlcpy(wanted, r.noticeKind == kQuiet ? "" : r.notice, sizeof(wanted));
  upperCase(wanted);
  bool differs = r.noticeKind != kind || strcmp(wanted, words) != 0;
  uint32_t now = millis();
  bool paint = all || accent != lastAccent || (kind == kSending && r.progress != lastProgress);

  if (differs && (all || !strip.getBuffer())) {
    // Coming to this screen (or with no memory for sliding): simply there.
    kind = r.noticeKind;
    strcpy(words, wanted);
    step = kind == kQuiet ? kHidden : 0;
    moving = 0;
    shownAt = now - kReadMs;
    paint = true;
  } else if (differs && moving == 0) {
    if (step == kHidden) {
      kind = r.noticeKind;
      strcpy(words, wanted);
      if (kind != kQuiet) moving = -1;
    } else if (now - shownAt >= kReadMs) {
      moving = 1;
    }
  }
  if (moving != 0 && now - steppedAt >= kStepMs) {
    steppedAt = now;
    step += moving;
    if (step == 0) shownAt = now;
    if (step == 0 || step == kHidden) moving = 0;
    paint = true;
  }
  if (!paint) return;
  lastProgress = r.progress;
  lastAccent = accent;
  if (strip.getBuffer()) {
    strip.fillScreen(kBlack);
    if (step < kHidden) paintNotice(strip, 0, kDrop[step], kind, words, r.progress);
    strip.pushSprite(kNoticeX, kNoticeY);
  } else {
    lcd.fillRect(kNoticeX, kNoticeY, kNoticeW, kNoticeH, kBlack);
    paintNotice(lcd, kNoticeX, kNoticeY, kind, words, r.progress);
  }
}

void drawTape(const Recorder& r) {
  static Field takeName = {44, 62, 84, 1, true};
  static Field stateName = {186, 49, 126, 2, false};
  static Field labelLine = {96, 128, 38, 1, false};
  static int lastState = -1, lastDot = -1;
  static uint32_t lastSeconds = ~0u, turnedAt = 0, meterAt = 0;
  static float angle = 0;

  bool recording = r.state == Recorder::kRecording;
  uint32_t seconds = recording ? min(r.seconds, 5999u) : 0;
  uint32_t now = millis();

  if (fresh) {
    drawCassette();
    drawTeeth(angle, kInk);
    // A mark above the meter at the level that starts a take.
    int x = kMeterX + segments(r.threshold) * 8 - 1;
    lcd.fillTriangle(x - 3, kMeterY - 7, x + 3, kMeterY - 7, x, kMeterY - 3, kBlue);
  } else if (recording && now - turnedAt >= 90) {
    turnedAt = now;
    drawTeeth(angle, kBlack);
    angle += 0.3f;
    if (angle > 6.2832f) angle -= 6.2832f;
    drawTeeth(angle, kInk);
  }

  char text[40];
  snprintf(text, sizeof(text), "SKETCH %03d", r.takeNumber);
  takeName.show(text, kInk, fresh);

  // A lamp and a word: red and blinking while recording, green when a sound
  // will start a take, hollow when not armed.
  bool stateChanged = fresh || r.state != lastState;
  Colour stateColour = !r.cardReady ? kRed : recording ? kRed : r.state == Recorder::kReady ? kGreen : kDim;
  const char* word = !r.cardReady ? "NO CARD" : recording ? "REC" : r.state == Recorder::kReady ? "READY" : "OFF";
  stateName.show(word, stateColour, fresh);
  int dot = r.state == Recorder::kOff || !r.cardReady ? 0 : recording && now % 1000 >= 500 ? 1 : 2;
  if (stateChanged || dot != lastDot) {
    lastDot = dot;
    lcd.fillRect(162, 49, 16, 16, kBlack);
    if (dot == 2) {
      lcd.fillCircle(169, 56, 5, stateColour);
    } else if (dot == 0) {
      lcd.drawCircle(169, 56, 5, stateColour);
    }
  }

  if (stateChanged || seconds != lastSeconds) {
    lastSeconds = seconds;
    snprintf(text, sizeof(text), "%02u:%02u", (unsigned)(seconds / 60), (unsigned)(seconds % 60));
    lcd.setFont(&fonts::Font7);  // seven-segment digits, 48 high
    lcd.setTextSize(1);
    lcd.setTextDatum(top_left);
    lcd.setTextColor(recording ? kInk : kDim, kBlack);
    lcd.drawString(text, 160, 77);
  }
  lastState = r.state;

  // The cassette's label carries the input gain as a third line, but only
  // when it is raised.
  text[0] = 0;
  if (r.gainDb) snprintf(text, sizeof(text), "+%d dB", r.gainDb);
  labelLine.show(text, kDim, fresh);
  drawNotice(r, fresh);

  if (fresh || now - meterAt >= 40) {
    meterAt = now;
    drawMeter(r.level, r.clipped, fresh);
  }
  // A tape deck's button, no word: what pressing does. Armed, the stop
  // square; disarmed, the red record dot.
  if (r.state == Recorder::kOff) {
    drawBottom("", fresh, nullptr, nullptr, 0, 1, kRed);
  } else {
    drawBottom("", fresh, nullptr, nullptr, 0, 2, kInk);
  }
}

// ---- SETUP -----------------------------------------------------------------

// Five items, one to a row, name on the left and state on the right: Wi-Fi,
// Dropbox, the input gain, the level that starts a take and the accent
// colour. In the menu (middle button) one row has a bar beside it; the
// middle button picks it, the other rows go dim and left and right change
// its value; holding the middle button instead cancels, and the value goes
// back. Wi-Fi and Dropbox are not changed on the device but on its web page:
// picking either row serves the page and gives the whole screen to a code to
// scan for it, until the middle button puts it away.
//
constexpr int kItemX = 10;
constexpr int kItemY[kSettings] = {30, 68, 106, 144, 182};  // evenly spaced

// What there is to scan just now, empty if nothing: the page's address, or on
// the hotspot the details for joining it (the phone then opens the page).
void scanCode(char* code, size_t size) {
  code[0] = 0;
  const char* address = dropsync::address();
  if (!dropsync::pageShown() || !address[0]) return;
  if (dropsync::setupMode()) {
    snprintf(code, size, "WIFI:T:nopass;S:%s;;", dropsync::networkName());
  } else {
    // The page's front is about Dropbox; the network has a page of its own.
    snprintf(code, size, "http://%s%s", address, codeFor == kWifi ? "/wifi" : "");
  }
}

void drawCode(const char* code, bool all) {
  static char last[80] = "";
  char now[sizeof(last)];
  snprintf(now, sizeof(now), "%s %d", code, dropsync::linked());  // the words depend on it too
  if (!all && strcmp(now, last) == 0) return;
  strcpy(last, now);
  lcd.fillRect(0, kTopLine + 1, 320, kBottomLine - kTopLine - 1, kBlack);
  if (!code[0]) {
    // The hotspot is on its way up: there is nothing to scan yet.
    smallText(2, accent);
    lcd.drawString("ONE MOMENT", 12, 40);
    smallText(1, kDim);
    lcd.drawString("OPENING THE DEVICE'S HOTSPOT.", 12, 68);
    return;
  }
  lcd.qrcode(code, 12, 36, 168);
  const char* title[2];
  const char* lines[5] = {"", "", "", "", ""};
  if (dropsync::setupMode()) {
    title[0] = "SET UP";
    title[1] = "WI-FI";
    lines[0] = "SCAN TO JOIN THE";
    lines[1] = "DEVICE'S HOTSPOT,";
    lines[2] = "THEN ENTER YOUR";
    lines[3] = "NETWORK.";
    lines[4] = dropsync::networkName();
  } else if (codeFor == kWifi) {
    title[0] = "CHANGE";
    title[1] = "WI-FI";
    lines[0] = "SCAN AND ENTER THE";
    lines[1] = "NEW NETWORK.";
    lines[4] = dropsync::address();
  } else if (dropsync::linked()) {
    title[0] = "DROPBOX";
    title[1] = "LINKED";
    lines[0] = "SCAN TO UNLINK.";
    lines[4] = dropsync::address();
  } else {
    title[0] = "LINK";
    title[1] = "DROPBOX";
    lines[0] = "SCAN, ALLOW ACCESS,";
    lines[1] = "AND PASTE IN THE";
    lines[2] = "CODE DROPBOX SHOWS.";
    lines[4] = dropsync::address();
  }
  smallText(2, accent);
  lcd.drawString(title[0], 194, 40);
  lcd.drawString(title[1], 194, 60);
  for (int i = 0; i < 5; ++i) {
    smallText(1, i == 4 ? kInk : kDim);
    lcd.drawString(lines[i], 194, 92 + i * 12 + (i == 4 ? 8 : 0));
  }
}

void drawSetup(const Recorder& r) {
  static Field states[kSettings];
  static const char* const kItemNames[kSettings] = {"WI-FI", "DROPBOX", "INPUT GAIN", "THRESHOLD", "COLOR"};
  static int lastMarked = -2, lastView = -1;  // (the bottom bar redraws itself when its words change)
  if (states[0].w == 0) {
    for (int i = 0; i < kSettings; ++i) {
      states[i] = {140, (int16_t)kItemY[i], 172, 2, true};
    }
  }

  char code[72];
  scanCode(code, sizeof(code));
  // Nothing to scan: the job is done, or the network went away. (Unless the
  // hotspot is being opened: its code comes in a few seconds.)
  if (!code[0] && !dropsync::settingUp()) showCode = false;
  bool all = fresh || lastView != showCode;
  lastView = showCode;
  if (showCode) {
    drawCode(code, all);
    drawBottom("BACK", all, nullptr, nullptr, 1);
    return;
  }
  if (all && !fresh) lcd.fillRect(0, kTopLine + 1, 320, kBottomLine - kTopLine - 1, kBlack);

  bool hotspot = dropsync::setupMode(), online = dropsync::online(), linked = dropsync::linked();

  // Everything about the rows that depends on where in the menu we are.
  int marked = !editing ? -1 : setting + (adjusting ? kSettings : 0);
  bool rows = all || marked != lastMarked;
  lastMarked = marked;
  auto dim = [](int i) { return adjusting && i != setting; };
  auto tint = [&](int i, Colour normal) -> Colour {
    return dim(i) ? kFaint : adjusting ? accent : normal;
  };
  if (rows) {
    for (int i = 0; i < kSettings; ++i) {
      lcd.fillRect(0, kItemY[i] - 2, 3, 20, editing && i == setting ? accent : kBlack);
      smallText(2, dim(i) ? kFaint : editing && i == setting ? kInk : kDim);
      lcd.drawString(kItemNames[i], kItemX, kItemY[i]);
    }
  }

  // States that need something done are in the accent colour.
  char text[40];
  // (On the hotspot, the "network name" is the hotspot's own.)
  bool known = !hotspot && dropsync::networkName()[0];
  if (!known) {
    states[kWifi].show("DISCONNECTED", tint(kWifi, accent), rows);
  } else if (!online) {
    states[kWifi].show("RECONNECTING", tint(kWifi, accent), rows);
  } else {
    states[kWifi].show(dropsync::networkName(), tint(kWifi, kInk), rows);
  }

  // (Uploads show in the top bar and on FILES, not here.)
  if (linked) {
    states[kDropbox].show("LINKED", tint(kDropbox, kInk), rows);
  } else {
    states[kDropbox].show("NOT LINKED", tint(kDropbox, accent), rows);
  }

  snprintf(text, sizeof(text), "%s%d dB", r.gainDb ? "+" : "", r.gainDb);
  states[kInputGain].show(text, tint(kInputGain, kInk), rows);
  // The level that starts a take, in dB below full scale.
  snprintf(text, sizeof(text), "%d dB", (int)lroundf(20.0f * log10f(max(r.threshold, 1) / 32768.0f)));
  states[kTrigger].show(text, tint(kTrigger, kInk), rows);
  // The colours to pick from, as swatches, with a small line under the one
  // in use (a frame round it looked like the menu's own marker). Dimmed,
  // they are outlines.
  if (rows) {
    lcd.fillRect(180, kItemY[kColour], 140, 20, kBlack);
    for (int i = 0; i < kAccentCount; ++i) {
      int x = 312 - (kAccentCount - i) * 22 + 8, y = kItemY[kColour] + 1;
      if (dim(kColour)) {
        lcd.drawRect(x, y, 14, 14, kFaint);
      } else {
        lcd.fillRect(x, y, 14, 14, kAccents[i]);
        if (i == accentIndex) lcd.fillRect(x, y + 17, 14, 2, adjusting ? kInk : kDim);
      }
    }
  }

  // The middle label says where you are; the side ones what they do there.
  if (adjusting) {
    bool amount = setting == kInputGain || setting == kTrigger;
    drawBottom(kItemNames[setting], all, amount ? "-" : "<", amount ? "+" : ">", 2);
  } else if (editing) {
    drawBottom(kItemNames[setting], all, "UP", "DOWN", 1);
  } else {
    drawBottom("SETUP", all);
  }
}

// ---- FILES -----------------------------------------------------------------

constexpr int kRows = 8;

// ---- Clearing the card ----
// A big number, as on the counter, and a few words.

// How many uploaded recordings: drawn again by itself as the card empties.
// Returns how wide it came out.
int drawClearCount(int count, Colour colour) {
  char text[8];
  snprintf(text, sizeof(text), "%d", count);
  lcd.fillRect(16, 40, 140, 52, kBlack);
  lcd.setFont(&fonts::Font7);  // seven-segment digits, 48 high
  lcd.setTextSize(1);
  lcd.setTextDatum(top_left);
  lcd.setTextColor(colour, kBlack);
  lcd.drawString(text, 16, 42);
  return lcd.textWidth(text);
}

// The number with what it counts beside it.
void drawClearHeading(int count, Colour colour) {
  int x = 16 + drawClearCount(count, colour) + 12;
  smallText(2, colour);
  lcd.drawString("UPLOADED", x, 48);
  lcd.drawString(count == 1 ? "SKETCH" : "SKETCHES", x, 68);
}

void drawFiles(const Recorder& r) {
  static uint32_t lastVersion = ~0u;
  static int lastLeft = -1, lastMarked = -1, lastFirst = -1, lastBrowsing = -1;
  static bool wasClearing = false;
  char text[40];

  // Uploaded recordings are being deleted: the number on the card counts
  // down, and the list comes back when it is done.
  if (r.clearing) {
    confirmClear = false;
    drawBottom("FILES", fresh);
    int left = max(0, takelist::total() - takelist::waiting() - r.cleared);
    if (fresh || !wasClearing) {
      lcd.fillRect(0, kTopLine + 1, 320, kBottomLine - kTopLine - 1, kBlack);
      drawClearHeading(left, kInk);
      smallText(2, accent);
      lcd.drawString("CLEARING...", 16, 112);
      lastLeft = left;
    } else if (left != lastLeft) {
      drawClearHeading(left, kInk);
      lastLeft = left;
    }
    wasClearing = true;
    return;
  }
  if (wasClearing) {
    wasClearing = false;
    lastVersion = ~0u;
    fresh = true;
    lcd.fillRect(0, kTopLine + 1, 320, kBottomLine - kTopLine - 1, kBlack);
  }

  // Holding the middle button asks before deleting anything.
  if (confirmClear) {
    int uploaded = takelist::total() - takelist::waiting();
    // Left says no and right says yes; with nothing to delete, any button
    // goes back.
    if (uploaded > 0) {
      drawBottom("", fresh, "NO", "YES");
    } else {
      drawBottom("BACK", fresh, "", "", 1);
    }
    if (!fresh) return;
    lastVersion = ~0u;  // the list is drawn again afterwards
    drawClearHeading(uploaded, uploaded > 0 ? kInk : kDim);
    if (uploaded > 0) {
      smallText(2, accent);
      lcd.drawString("DELETE FROM CARD?", 16, 112);
    } else {
      smallText(2, kDim);
      lcd.drawString("NOTHING TO CLEAR", 16, 112);
    }
    // Those still waiting to go, with their arrow from the list: kept.
    if (takelist::waiting() > 0) {
      lcd.fillTriangle(16, 146, 22, 140, 28, 146, accent);
      lcd.fillRect(20, 146, 5, 6, accent);
      snprintf(text, sizeof(text), "%d NOT YET UPLOADED: KEPT.", takelist::waiting());
      smallText(1, kDim);
      lcd.drawString(text, 36, 142);
    }
    return;
  }

  // The rows: the recordings, newest first, and after them one for clearing
  // the card. Out of the list the screen shows the top of it; in it, the
  // rows scroll to keep the marked one in sight.
  int count = takelist::count();
  int rows = count > 0 ? count + 1 : 0;
  if (rows == 0) browsing = false;
  if (marked >= rows) marked = max(0, rows - 1);
  if (!browsing) marked = firstRow = 0;
  if (marked < firstRow) firstRow = marked;
  if (marked >= firstRow + kRows) firstRow = marked - kRows + 1;
  // (After files have gone, the list may have been scrolled past its end.)
  firstRow = min(firstRow, max(0, rows - kRows));
  bool onClear = browsing && marked == count;

  if (!browsing) {
    drawBottom("FILES", fresh);
  } else {
    if (onClear) {
      strcpy(text, "CLEAR");
    } else {
      snprintf(text, sizeof(text), "SKETCH %03d", takelist::at(marked).number);
    }
    drawBottom(text, fresh, "UP", "DOWN", 1);
  }
  if (!fresh && lastVersion == takelist::version() && lastMarked == marked && lastFirst == firstRow &&
      lastBrowsing == browsing) {
    return;
  }
  lastVersion = takelist::version();
  lastMarked = marked;
  lastFirst = firstRow;
  lastBrowsing = browsing;

  for (int row = 0; row < kRows; ++row) {
    int y = 24 + row * 24;
    int index = firstRow + row;
    lcd.fillRect(0, y, 320, 24, kBlack);
    if (index >= rows) {
      if (index == 0) {
        smallText(1, kDim);
        lcd.drawString(takelist::version() == 0 ? "READING THE CARD..." : "NO SKETCHES ON THE CARD", 8, y + 8);
      }
      continue;
    }
    // In the list, the marked row stands out and the others step back.
    bool here = browsing && index == marked;
    Colour name = !browsing || here ? kInk : kDim;
    if (here) lcd.fillRect(0, y + 2, 3, 20, accent);
    lcd.drawFastHLine(8, y + 23, 304, kFaint);
    if (index == count) {
      // The last row: delete the uploaded recordings, and how many there are.
      int uploaded = takelist::total() - takelist::waiting();
      smallText(2, name);
      lcd.drawString("CLEAR UPLOADED", 8, y + 4);
      snprintf(text, sizeof(text), "%d", uploaded);
      smallText(2, kDim, top_right);
      lcd.drawString(text, 312, y + 4);
      continue;
    }
    const takelist::Take& take = takelist::at(index);
    snprintf(text, sizeof(text), "SKETCH %03d", take.number);
    smallText(2, name);
    lcd.drawString(text, 8, y + 4);
    // 16-bit mono at 44.1 kHz after a 44-byte header.
    uint32_t seconds = (take.bytes - 44) / 88200;
    snprintf(text, sizeof(text), "%u:%02u", (unsigned)(seconds / 60), (unsigned)(seconds % 60));
    smallText(2, kDim, top_right);
    lcd.drawString(text, 270, y + 4);
    // In Dropbox: a cloud. Still waiting to go: an arrow.
    if (take.sent) {
      cloudShape(294, y + 5, kDim);
    } else {
      lcd.fillTriangle(296, y + 11, 302, y + 5, 308, y + 11, accent);
      lcd.fillRect(300, y + 11, 5, 6, accent);
    }
  }
}

}  // namespace

void begin() {
  memory.begin("sketchbox");
  // An unknown or missing name gives the first colour. The key "colour" held
  // a place in the list before 18 Nov 2026 and is no longer read.
  String name = memory.getString("accent", "");
  accentIndex = 0;
  for (int i = 0; i < kAccentCount; ++i) {
    if (name == kAccentNames[i]) accentIndex = i;
  }
  if (memory.isKey("colour")) memory.remove("colour");
  accent = kAccents[accentIndex];
  lcd.fillScreen(kBlack);
  lcd.setTextWrap(false);
  fresh = true;
}

// SETUP, with an item picked: left (-1) or right (+1).
Action adjust(int step) {
  switch (setting) {
    case kInputGain:
      return step < 0 ? kGainDown : kGainUp;
    case kTrigger:
      return step < 0 ? kThresholdDown : kThresholdUp;
    case kColour:
      accentIndex = (accentIndex + kAccentCount + step) % kAccentCount;
      accent = kAccents[accentIndex];
      rememberAccent();
      fresh = true;  // it is all over the screen
      return kNothing;
    default:
      return kNothing;  // Wi-Fi and Dropbox are never "picked": they go to the code
  }
}

Action press(int button, bool held) {
  if (button != 1) {
    if (held) return kNothing;
    int step = button == 0 ? -1 : 1;
    if (screen == kFiles && confirmClear) {  // left: no; right: yes
      confirmClear = false;
      fresh = true;
      return step > 0 && takelist::total() > takelist::waiting() ? kClearUploaded : kNothing;
    }
    if (screen == kFiles && browsing) {  // up and down the list, round at the ends
      int rows = takelist::count() + 1;
      marked = (marked + rows + step) % rows;
      return kNothing;
    }
    if (screen == kSetup && adjusting) return adjust(step);
    if (screen == kSetup && editing) {
      setting = (setting + kSettings + step) % kSettings;
      return kNothing;
    }
    // Leaving the code to scan puts it away, as the middle button does: the
    // hotspot and the page are only there while their code is on the screen.
    if (showCode) {
      if (codeFor == kWifi) dropsync::keepWifi();
      dropsync::showPage(false);
      codeFor = -1;
    }
    screen = (screen + kScreens + step) % kScreens;
    fresh = true;
    showCode = false;  // the code is only shown when its row is picked
    return kNothing;
  }
  switch (screen) {
    case kTape:
      return held ? kNothing : kArm;
    case kSetup:
      // Any press puts the code to scan away and stops serving its page
      // (unless the page is needed anyway: not linked, or on the hotspot).
      if (showCode) {
        // Backing out of changing the network also closes the hotspot.
        if (codeFor == kWifi) dropsync::keepWifi();
        showCode = false;
        codeFor = -1;
        dropsync::showPage(false);
        return kNothing;
      }
      // Holding goes back one level. From a picked item that cancels: its
      // value goes back to what it was. From the menu it leaves the menu.
      if (held) {
        if (!adjusting) {
          editing = false;
          return kNothing;
        }
        adjusting = false;
        if (accentIndex != accentBefore) {
          accentIndex = accentBefore;
          accent = kAccents[accentIndex];
          rememberAccent();
          fresh = true;
        }
        return kRestore;
      }
      if (!editing) {
        editing = true;
        return kNothing;
      }
      if (!adjusting) {
        // Wi-Fi and Dropbox are dealt with on the web page: serve it and show
        // its code. Off the network, asking for Wi-Fi opens the device's
        // hotspot, and there is no page to show for Dropbox.
        if (setting == kWifi || setting == kDropbox) {
          codeFor = setting;
          if (setting == kWifi && !dropsync::setupMode()) {
            dropsync::changeWifi();
          } else {
            dropsync::showPage(true);
          }
          showCode = true;
          return kNothing;
        }
        adjusting = true;
        accentBefore = accentIndex;
        return kRemember;
      }
      // A second press settles it; the value has already taken effect.
      adjusting = false;
      return kNothing;
    default:
      // The question whether to delete is answered with left and right; the
      // middle button only puts it away.
      if (confirmClear) {
        confirmClear = false;
        fresh = true;
        return kNothing;
      }
      // A press goes into the list; in it, holding comes back out, and a
      // press on the last row asks about clearing the card. (A press on a
      // recording does nothing yet.)
      if (!browsing) {
        if (!held && takelist::count() > 0) browsing = true;
      } else if (held) {
        browsing = false;
      } else if (marked == takelist::count()) {
        confirmClear = true;
        fresh = true;
      }
      return kNothing;
  }
}

Action buttons() {
  if (M5.BtnA.wasPressed()) return press(0, false);
  if (M5.BtnC.wasPressed()) return press(2, false);
  // Where holding the middle button means something, a press only counts
  // once the button is let go.
  if (screen == kSetup || screen == kFiles) {
    if (M5.BtnB.wasHold()) return press(1, true);
    return M5.BtnB.wasClicked() ? press(1, false) : kNothing;
  }
  return M5.BtnB.wasPressed() ? press(1, false) : kNothing;
}

void draw(const Recorder& recorder) {
  static bool started = false;
  takelist::service(screen == kFiles);
  if (fresh) lcd.fillRect(0, kTopLine + 1, 320, kBottomLine - kTopLine - 1, kBlack);
  drawTop(!started);
  started = true;
  switch (screen) {
    case kTape:
      drawTape(recorder);
      break;
    case kSetup:
      drawSetup(recorder);
      break;
    default:
      drawFiles(recorder);
  }
  fresh = false;
}

}  // namespace ui
