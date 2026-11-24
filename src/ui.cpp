#include "ui.h"

#include <M5Unified.h>
#include <Preferences.h>

#include "dropsync.h"
#include "file_rows.h"
#include "level_strip.h"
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
enum Setting { kWifi, kDropbox, kInputGain, kTrigger, kMonitor, kVolume, kColour, kSettings };

int screen = kTape;
bool fresh = true;  // the screen has just changed: draw all of it

// A card that cannot be read: the question whether to erase and format it
// comes up by itself, over whatever screen is showing (Jens, 19 Nov 2026).
// Since it may come up just as a button is being pressed for something
// else, and a yes erases the card, presses are ignored for its first second.
bool cardQuestion = false;
int sendingNow = 0;  // the recording being uploaded, 0 if none; and how far, in percent
int sendingProgress = 0;
uint32_t cardQuestionAt = 0;
constexpr uint32_t kQuestionDeafMs = 1000;
bool editing = false;  // SETUP: in the settings, where left and right are up and down
int setting = 0;       // SETUP: which item the middle button acts on
int codeFor = -1;           // SETUP: the row (kWifi or kDropbox) whose code was asked for
bool adjusting = false;     // SETUP: one item is picked; left and right change it
bool showCode = false;      // SETUP: the code to scan has the screen, if there is one
bool browsing = false;       // FILES: in the list, where left and right move the mark
int marked = -1;             // FILES: which row is marked (see file_rows.h)
int firstRow = 0;            // FILES: which row is at the top of the screen
int confirmClear = 0;       // FILES: asking whether to delete: 1 the uploaded recordings, 2 the waiting ones, 3 one recording
takelist::Take one = {};    // FILES: the one recording the page or the question is about
bool sketchOpen = false;    // FILES: that recording's own page is open (delete on the left, play on the right)
int playingNow = 0;         // the recording being played back, 0 if none
bool canPlay = false;
bool recordingNow = false;  // a take is being recorded: nothing is played back meanwhile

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

// While charging the outline is green as well as the bars, so that it shows
// on an empty battery too.
void drawBattery(int quarters, bool charging) {
  Colour colour = charging ? kGreen : quarters <= 1 ? kRed : kInk;
  Colour outline = charging ? kGreen : kDim;
  lcd.fillRect(288, 3, 28, 14, kBlack);
  lcd.drawRect(290, 5, 22, 11, outline);
  lcd.fillRect(312, 8, 2, 5, outline);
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
// Which jack is which. Both are on the device's left edge, and by M5Stack's
// size drawings the input is level with row 40 of the screen and the
// headphones with row 196 (see CLAUDE.md): all but where the cassette's top
// and bottom edges are (kShellTop, kShellBottom). So a chevron rides on each
// of those edges, pointing in on the one and out on the other, and the
// outline reads as the way the sound takes. (Chevrons, one pixel thin like
// the cassette's own lines, where there were filled arrowheads: Jens, 20 Nov
// 2026.)
constexpr int kShellTop = 45, kShellBottom = 194;

void jackArrow(int y, bool in) {
  for (int i = 0; i < 4; ++i) {
    int half = in ? 3 - i : i;
    lcd.drawPixel(5 + i, y - half, kInk);
    lcd.drawPixel(5 + i, y + half, kInk);
  }
}

void drawCassette(const Recorder& r) {
  lcd.drawRoundRect(-150, kShellTop, 300, kShellBottom - kShellTop + 1, 10, kInk);
  jackArrow(kShellTop, true);
  jackArrow(kShellBottom, false);
  lcd.drawRoundRect(-136, 55, 272, 100, 5, kDim);  // the label
  lcd.fillRect(0, 75, 135, 3, accent);
  smallText(1, kDim);
  // Rate and bits as "48/24" ("44/16" for 44.1 kHz: the label is narrow).
  char quality[12];
  snprintf(quality, sizeof(quality), "%u/%d", (unsigned)(r.sampleRate / 1000), r.bits);
  lcd.drawString(quality, 96, 104);
  lcd.drawString(r.stereo ? "STEREO" : "MONO", 96, 116);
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

// One row of segments, and what it last showed.
struct Bar {
  int y, h;
  int lit;
  bool clipped;

  void segment(int i, bool on, bool clip) {
    // The accent colour from -12 dB, red from -3 dB.
    Colour colour = !on ? kFaint : i >= 18 ? kRed : i >= 15 ? accent : kInk;
    if (clip && i == kSegments - 1) colour = kRed;
    lcd.fillRect(kMeterX + i * 8, y, 6, h, colour);
  }

  void show(int level, bool clip, bool all) {
    int now = segments(level);
    if (all) {
      for (int i = 0; i < kSegments; ++i) segment(i, i < now, clip);
    } else {
      for (int i = min(now, lit); i < max(now, lit); ++i) segment(i, i < now, clip);
      if (clip != clipped) segment(kSegments - 1, now == kSegments, clip);
    }
    lit = now;
    clipped = clip;
  }
};

// One bar in mono. In stereo two of the same height, the left channel above
// the right, and the notice moves down to make room (kNoticeStereoY).
constexpr int kPairGap = 2;

void drawMeter(const Recorder& r, bool all) {
  static Bar whole = {kMeterY, kMeterH, 0, false};
  static Bar left = {kMeterY, kMeterH, 0, false}, right = {kMeterY + kMeterH + kPairGap, kMeterH, 0, false};
  if (r.stereo) {
    left.show(r.level, r.clipped, all);
    right.show(r.levelRight, r.clippedRight, all);
  } else {
    whole.show(r.level, r.clipped, all);
  }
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
// In stereo it sits lower, under the second bar of the meter, and its last
// row is then the cassette's last row.
constexpr int kNoticeX = 162, kNoticeMonoY = 170, kNoticeStereoY = 184, kNoticeW = 158, kNoticeH = 10;
int noticeY = kNoticeMonoY;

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

// A problem is said on whatever screen is showing (Jens, 20 Nov 2026): on
// TAPE in the notice line, with everything else that happens; on the other
// screens here, in the top bar between the screen's name and the icons, for
// as long as the notice lasts.
constexpr int kTroubleX = 52, kTroubleW = 184;

void drawTrouble(const Recorder& r, bool all) {
  static char last[32] = "";
  static int lastScreen = -1;
  char now[sizeof(last)] = "";
  if (screen != kTape && r.noticeKind == kProblem && r.notice) {
    snprintf(now, sizeof(now), "%s", r.notice);
    for (char* at = now; *at; ++at) *at = toupper(*at);
  }
  // (The screen's name is drawn over this place when the screen changes.)
  if (!all && screen == lastScreen && strcmp(now, last) == 0) return;
  bool wasThere = last[0] != 0;
  lastScreen = screen;
  strcpy(last, now);
  if (wasThere || all) lcd.fillRect(kTroubleX, 2, kTroubleW, 16, kBlack);
  if (now[0]) {
    lcd.fillRect(kTroubleX, 2, kTroubleW, 16, kBlack);
    paintNotice(lcd, kTroubleX + 2, 5, kProblem, now, 0);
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
    strip.pushSprite(kNoticeX, noticeY);
  } else {
    lcd.fillRect(kNoticeX, noticeY, kNoticeW, kNoticeH, kBlack);
    paintNotice(lcd, kNoticeX, noticeY, kind, words, r.progress);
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
    drawCassette(r);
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
  const char* word = !r.cardReady ? (r.cardUnreadable ? "UNREADABLE" : "NO CARD")
                     : recording ? "REC" : r.state == Recorder::kReady ? "READY" : "OFF";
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
  noticeY = r.stereo ? kNoticeStereoY : kNoticeMonoY;
  drawNotice(r, fresh);

  if (fresh || now - meterAt >= 40) {
    meterAt = now;
    drawMeter(r, fresh);
  }
  // A tape deck's button, no word: what pressing does. Armed, the stop
  // square; disarmed, the record dot. Both white (Jens: not a red dot).
  if (r.state == Recorder::kOff) {
    drawBottom("", fresh, nullptr, nullptr, 0, 1, kInk);
  } else {
    drawBottom("", fresh, nullptr, nullptr, 0, 2, kInk);
  }
}

// ---- SETUP -----------------------------------------------------------------

// Seven items, one to a row, name on the left and state on the right: Wi-Fi,
// Dropbox, the input gain, the level that starts a take, whether the live
// input is heard (monitoring), how loud the headphones are (or the built-in
// speaker, while nothing is plugged in) and the accent colour. In the menu (middle button) one row has a bar beside it; the
// middle button picks it, the other rows go dim and left and right change
// its value, which takes effect at once; a press or a hold of the middle
// button goes back to the menu and the value stays. Wi-Fi and Dropbox are not changed on the device but on its web page:
// picking either row serves the page and gives the whole screen to a code to
// scan for it, until the middle button puts it away.
//
constexpr int kItemX = 10;
constexpr int kItemY[kSettings] = {28, 55, 82, 109, 136, 163, 190};  // evenly spaced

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
  static const char* const kItemNames[kSettings] = {"WI-FI",   "DROPBOX", "INPUT GAIN", "THRESHOLD",
                                                    "MONITORING", "VOLUME", "COLOR"};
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
  states[kMonitor].show(r.monitorOn ? "ON" : "OFF", tint(kMonitor, kInk), rows);
  // How loud the headphones (or the speaker) are, in dB below the loudest.
  snprintf(text, sizeof(text), "%d dB", r.volumeDb);
  states[kVolume].show(text, tint(kVolume, kInk), rows);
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
    bool amount = setting == kInputGain || setting == kTrigger || setting == kVolume;
    drawBottom(kItemNames[setting], all, amount ? "-" : "<", amount ? "+" : ">", 2);
  } else if (editing) {
    drawBottom(kItemNames[setting], all, "UP", "DOWN", 1);
  } else {
    drawBottom("SETUP", all);
  }
}

// ---- FILES -----------------------------------------------------------------

constexpr int kRows = 8;

// ---- FILES: the list ----

// The recordings in their two groups (lib/recorder/file_rows.h, which has
// tests), and where each group's are in the take list.
file_rows::Groups groups = {0, 0, 0};
uint8_t waitingAt[takelist::kListed], uploadedAt[takelist::kListed];

void regroup() {
  groups = {0, 0, 0};
  for (int i = 0; i < takelist::count(); ++i) {
    if (takelist::at(i).sent) {
      uploadedAt[groups.uploaded++] = i;
    } else {
      waitingAt[groups.waiting++] = i;
    }
  }
  groups.older = takelist::total() - takelist::count();
}

const takelist::Take& takeOn(const file_rows::Row& row) {
  return takelist::at(row.uploaded ? uploadedAt[row.index] : waitingAt[row.index]);
}

// What pressing the middle button does to the marked row, at the right end
// of that row: a word on a light box, as the screen's name is in the top
// bar. `right`, `y`: where the word ends and where its top is.
void tag(int right, int y, const char* words) {
  int width = (int)strlen(words) * 6;
  lcd.fillRect(right - width - 8, y - 3, width + 8, 14, kInk);
  smallText(1, kDim);
  lcd.setTextColor(kBlack, kInk);
  lcd.drawString(words, right - width - 4, y);
}



// The recording on its way to Dropbox has a bar at the right end of its row,
// as the notice on TAPE has, in place of its length. Drawn over itself as
// the upload gets on.
constexpr int kRowBarW = 64;

void drawRowBar(int line, int progress) {
  int x = 312 - kRowBarW, y = 24 + line * 24 + 7;
  int full = kRowBarW - 4, done = full * constrain(progress, 0, 100) / 100;
  lcd.drawRect(x, y, kRowBarW, 9, kDim);
  lcd.fillRect(x + 2, y + 2, done, 5, accent);
  lcd.fillRect(x + 2 + done, y + 2, full - done, 5, kBlack);
}

bool beingSent(const file_rows::Row& row) {
  return sendingNow && row.kind == file_rows::kSketch && !row.uploaded && takeOn(row).number == sendingNow;
}

// One line of the list: `line` on the screen, `index` among the rows.
void drawFileRow(int line, int index) {
  int y = 24 + line * 24;
  char text[32];
  lcd.fillRect(0, y, 320, 24, kBlack);
  file_rows::Row row = file_rows::at(groups, index);
  bool here = browsing && index == marked;
  // With the mark on a heading, the recordings under it are meant too: they
  // are as bright as a marked row, without its bar.
  bool lit = browsing && file_rows::lit(groups, marked, index);
  if (here) lcd.fillRect(0, y + 2, 3, 20, accent);
  switch (row.kind) {
    // A heading says what can be done with its group: deleting acts on all
    // of them.
    // (Shown on the marked row only.)
    case file_rows::kWaitingHeading:
      lcd.drawFastHLine(8, y + 23, 304, kDim);
      snprintf(text, sizeof(text), "NOT UPLOADED  %d", takelist::waiting());
      smallText(1, here ? kInk : kDim);
      lcd.drawString(text, 8, y + 10);
      if (here) tag(312, y + 10, "DELETE?");
      break;
    case file_rows::kUploadedHeading:
      lcd.drawFastHLine(8, y + 23, 304, kDim);
      snprintf(text, sizeof(text), "UPLOADED  %d", takelist::total() - takelist::waiting());
      smallText(1, here ? kInk : kDim);
      lcd.drawString(text, 8, y + 10);
      if (here) tag(312, y + 10, "DELETE?");
      break;
    case file_rows::kSketch: {
      const takelist::Take& take = takeOn(row);
      lcd.drawFastHLine(8, y + 23, 304, kFaint);
      snprintf(text, sizeof(text), "SKETCH %03d", take.number);
      // White is for what the mark is on, or means: every other row is
      // grey, in the list and before going into it (Jens, 20 Nov 2026).
      smallText(2, here || lit ? kInk : kDim);
      lcd.drawString(text, 8, y + 4);
      // Its length. While it is being uploaded, how far that has got: it
      // is left alone then. (Pressing opens the recording's own page, so
      // there is no word here for what pressing does.)
      if (beingSent(row)) {
        drawRowBar(line, sendingProgress);
      } else {
        snprintf(text, sizeof(text), "%u:%02u", (unsigned)(take.seconds / 60), (unsigned)(take.seconds % 60));
        smallText(2, here || lit ? kInk : kDim, top_right);
        lcd.drawString(text, 312, y + 4);
      }
      break;
    }
    case file_rows::kOlder:
      snprintf(text, sizeof(text), "+ %d OLDER, NOT LISTED", groups.older);
      smallText(1, kDim);
      lcd.drawString(text, 8, y + 8);
      break;
    default:
      break;
  }
}

// A line drawn in dashes, or whole. `phase` counts the pixels along a shape
// made of several lines, so that the dashes carry on round its corners.
constexpr int kDashOn = 4, kDashOff = 3;

void dashTo(int x0, int y0, int x1, int y1, Colour colour, bool dashed, int& phase) {
  int steps = max(abs(x1 - x0), abs(y1 - y0));
  for (int i = 0; i < steps; ++i) {  // (the last point belongs to the next line)
    int x = x0 + (x1 - x0) * i / steps, y = y0 + (y1 - y0) * i / steps;
    if (!dashed || phase % (kDashOn + kDashOff) < kDashOn) lcd.drawPixel(x, y, colour);
    ++phase;
  }
}

// A closed or open shape through these points.
void dashShape(const int16_t points[][2], int count, Colour colour, bool dashed) {
  int phase = 0;
  for (int i = 0; i + 1 < count; ++i) {
    dashTo(points[i][0], points[i][1], points[i + 1][0], points[i + 1][1], colour, dashed, phase);
  }
  if (!dashed) lcd.drawPixel(points[count - 1][0], points[count - 1][1], colour);
}

void dashCircle(int cx, int cy, int r, Colour colour, bool dashed) {
  int phase = 0, lastX = cx + r, lastY = cy;
  for (int i = 1; i <= 64; ++i) {
    float angle = i * 6.2832f / 64;
    int x = cx + (int)lroundf(r * cosf(angle)), y = cy + (int)lroundf(r * sinf(angle));
    if (x == lastX && y == lastY) continue;
    if (!dashed || phase % (kDashOn + kDashOff) < kDashOn) lcd.drawPixel(lastX, lastY, colour);
    ++phase;
    lastX = x;
    lastY = y;
  }
}

// A small cassette in outline: the body and the window, with their corners
// cut; the opening for the heads; the two reels.
void cassetteOutline(Colour colour, bool dashed) {
  static const int16_t kBody[][2] = {{118, 70},  {201, 70},  {207, 76},  {207, 125}, {201, 131},
                                     {118, 131}, {112, 125}, {112, 76},  {118, 70}};
  static const int16_t kWindow[][2] = {{127, 80},  {192, 80},  {195, 83},  {195, 104}, {192, 107},
                                       {127, 107}, {124, 104}, {124, 83},  {127, 80}};
  static const int16_t kOpening[][2] = {{128, 131}, {134, 118}, {186, 118}, {192, 131}};
  dashShape(kBody, 9, colour, dashed);
  dashShape(kWindow, 9, colour, dashed);
  dashShape(kOpening, 4, colour, dashed);
  dashCircle(143, 94, 7, colour, dashed);
  dashCircle(177, 94, 7, colour, dashed);
}

// Nothing to list: the cassette drawn in dashes, a place where something
// will be, over a few words. While the card is still being read for the
// first time, the cassette in a whole line. `replacing`: the other of the
// two is on the screen, and is changed into this one without clearing the
// screen in between, which would flash.
void drawNoFiles(bool reading, bool replacing) {
  lcd.startWrite();
  if (replacing) cassetteOutline(kBlack, false);
  cassetteOutline(kDim, !reading);
  lcd.endWrite();
  smallText(2, kDim, top_center);  // quiet, like the cassette
  lcd.setTextPadding(15 * 12);     // covers the other words
  lcd.drawString(reading ? "READING..." : "NO SKETCHES YET", 160, 152);
  lcd.setTextPadding(0);
}

// ---- Clearing the card ----
// A big number, as on the counter, and a few words.

// A question with a heading in words (one recording, a card that cannot be
// read) starts on the same row as the big number does, and has the same 23
// empty rows between its heading and the line in the accent colour (the
// number is 46 rows high, the words 21).
constexpr int kQuestionTop = 43;
constexpr int kQuestionAsks = 87;

// The number of recordings, in the counter's digits, with what it counts
// beside it. `most` is the number the layout is made for: during a
// countdown the one it started at, so that the words stay where they are
// while the number in front of them gets shorter. Everything is drawn over
// what was there, without clearing first: `all` false draws only what a new
// number changes.
void drawClearHeading(int count, int most, Colour colour, bool ofWaiting, bool all) {
  char text[8];
  lcd.setFont(&fonts::Font7);  // seven-segment digits, 48 high
  lcd.setTextSize(1);
  snprintf(text, sizeof(text), "%d", most);
  int width = lcd.textWidth(text);
  // The number ends where the words begin, and covers the room of `most`.
  snprintf(text, sizeof(text), "%d", count);
  lcd.setTextDatum(top_right);
  lcd.setTextColor(colour, kBlack);
  lcd.setTextPadding(width);
  lcd.drawString(text, 16 + width, 42);
  int x = 16 + width + 12;
  smallText(2, colour);
  if (all) {
    lcd.setTextPadding(0);
    lcd.drawString(ofWaiting ? "NOT UPLOADED" : "UPLOADED", x, 48);
  }
  lcd.setTextPadding(8 * 12);  // "SKETCHES" becomes "SKETCH" at one
  lcd.drawString(count == 1 ? "SKETCH" : "SKETCHES", x, 68);
  lcd.setTextPadding(0);
}

// One recording's own page: its name, how far the playing has got out of
// its length, and a strip of bars for how loud it has just been. Delete is
// on the left button and play on the right, which says STOP while it plays;
// the middle button goes back. A bar on this page means uploading, as on the
// list: an arrow and a bar at the right end of the name's row while the
// recording is on its way to Dropbox. (Until 21 Nov 2026 a bar under the
// time was the playhead; Jens wanted that gone, so that the two are not
// mixed up.)
constexpr int kStripX = 16, kStripMid = 152, kStripPitch = 4, kStripBarW = 2;
constexpr uint32_t kStripMs = 80;  // one bar's stretch of time: the strip is 5.8 s long
constexpr int kPageUploadX = 234, kPageUploadY = 51;

// What is on the screen of the strip, bar by bar (-2: not known), so that
// only what differs is drawn: where a bar grew, its new ends; where it
// shrank, black over the old ones.
void drawStrip(const LevelStrip& strip, int8_t* shown) {
  lcd.startWrite();
  for (int i = 0; i < LevelStrip::kBars; ++i) {
    int now = strip.bars[i], was = shown[i];
    if (now == was) continue;
    int x = kStripX + i * kStripPitch;
    if (was < 0 || now < 0) {
      // From or to "nothing yet", a faint dot: the whole column again.
      lcd.fillRect(x, kStripMid - LevelStrip::kTallest, kStripBarW, 2 * LevelStrip::kTallest + 1, kBlack);
      if (now < 0) {
        lcd.drawFastHLine(x, kStripMid, kStripBarW, kFaint);
      } else {
        lcd.fillRect(x, kStripMid - now, kStripBarW, 2 * now + 1, kInk);
      }
    } else if (now > was) {
      lcd.fillRect(x, kStripMid - now, kStripBarW, now - was, kInk);
      lcd.fillRect(x, kStripMid + was + 1, kStripBarW, now - was, kInk);
    } else {
      lcd.fillRect(x, kStripMid - was, kStripBarW, was - now, kBlack);
      lcd.fillRect(x, kStripMid + now + 1, kStripBarW, was - now, kBlack);
    }
    shown[i] = now;
  }
  lcd.endWrite();
}

void drawSketch(const Recorder& r) {
  static uint32_t lastSeconds = ~0u;
  static LevelStrip strip;
  static int8_t shown[LevelStrip::kBars];
  static bool wasPlaying = false;
  static uint32_t pushedAt = 0;
  static int loudest = 0, lastUpload = -1;
  bool playingThis = r.playing == one.number;
  // While it is on its way to Dropbox it can be played but not deleted. Once
  // it is there the card is read again: it is then one of the uploaded ones.
  bool uploadingThis = r.sending == one.number;
  static uint32_t listSeen = 0;
  if (listSeen != takelist::version()) {
    listSeen = takelist::version();
    for (int i = 0; i < takelist::count(); ++i) {
      if (takelist::at(i).number == one.number) one = takelist::at(i);
    }
  }
  // (During a take nothing is played: recording comes first.)
  // Two levels in from FILES, so the middle label is the recording's name on
  // a filled box, as a picked row's is on SETUP.
  char text[40];
  snprintf(text, sizeof(text), "SKETCH %03d", one.number);
  drawBottom(text, fresh, uploadingThis ? "" : "DELETE", !canPlay ? "" : playingThis ? "STOP" : recordingNow ? "RECORDING" : "PLAY", 2);
  if (fresh) {
    lcd.setFont(&fonts::Font0);
    lcd.setTextSize(3);
    lcd.setTextDatum(top_left);
    lcd.setTextColor(kInk, kBlack);
    lcd.drawString(text, 16, kQuestionTop);
    memset(shown, -2, sizeof(shown));
    lastUpload = -1;
  }
  uint32_t at = playingThis ? min(r.playSeconds, (uint32_t)one.seconds) : 0;
  if (fresh || at != lastSeconds) {
    lastSeconds = at;
    snprintf(text, sizeof(text), "%u:%02u / %u:%02u", (unsigned)(at / 60), (unsigned)(at % 60),
             (unsigned)(one.seconds / 60), (unsigned)(one.seconds % 60));
    smallText(2, accent);
    lcd.drawString(text, 16, kQuestionAsks);
  }

  // The strip: empty until it plays, then a bar more every kStripMs, as loud
  // as the loudest moment in that time.
  uint32_t now = millis();
  if (playingThis != wasPlaying) {
    wasPlaying = playingThis;
    strip.clear();
    pushedAt = now;
    loudest = 0;
  }
  if (playingThis) {
    loudest = max(loudest, r.playLevel);
    if (now - pushedAt > 10 * kStripMs) pushedAt = now - kStripMs;  // (held up: do not make up for it)
    while (now - pushedAt >= kStripMs) {
      strip.push(loudest);
      loudest = 0;
      pushedAt += kStripMs;
    }
  }
  drawStrip(strip, shown);

  // The upload, if this is the recording on its way.
  int upload = uploadingThis ? constrain(sendingProgress, 0, 100) : -1;
  if (upload != lastUpload) {
    if (upload < 0) {
      lcd.fillRect(kPageUploadX, kPageUploadY, 78, 9, kBlack);
    } else {
      if (lastUpload < 0) {
        for (int row = 0; row < 7; ++row) {
          for (int col = 0; col < 9; ++col) {
            if (kArrowUp[row][col] == '#') lcd.drawPixel(kPageUploadX + col, kPageUploadY + 1 + row, kInk);
          }
        }
        lcd.drawRect(kPageUploadX + 14, kPageUploadY, 64, 9, kDim);
      }
      int done = 60 * upload / 100;
      lcd.fillRect(kPageUploadX + 16, kPageUploadY + 2, done, 5, accent);
      lcd.fillRect(kPageUploadX + 16 + done, kPageUploadY + 2, 60 - done, 5, kBlack);
    }
    lastUpload = upload;
  }
}

void drawFiles(const Recorder& r) {
  static uint32_t lastVersion = ~0u;
  static int lastLeft = -1, lastMarked = -1, lastFirst = -1, lastBrowsing = -1;
  static uint32_t groupedVersion = ~0u;
  static bool wasClearing = false;
  char text[40];

  // Recordings are being deleted: the number counts down, and the list
  // comes back when it is done.
  // (Also until the card has been read again afterwards, so that the list
  // does not show for a moment what has just gone.)
  if (r.clearing || (wasClearing && takelist::reading())) {
    confirmClear = 0;
    sketchOpen = false;
    drawBottom("FILES", fresh);
    int group = r.clearingWaiting ? takelist::waiting() : takelist::total() - takelist::waiting();
    int left = max(0, group - r.cleared);
    if (fresh || !wasClearing) {
      lcd.fillRect(0, kTopLine + 1, 320, kBottomLine - kTopLine - 1, kBlack);
      drawClearHeading(left, group, kInk, r.clearingWaiting, true);
      smallText(2, accent);
      lcd.drawString("DELETING...", 16, 112);
      lastLeft = left;
    } else if (left != lastLeft) {
      drawClearHeading(left, group, kInk, r.clearingWaiting, false);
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

  // Asked before anything is deleted: the uploaded recordings, or those
  // still waiting, which are then gone for good.
  if (confirmClear == 3) {  // one recording
    snprintf(text, sizeof(text), "SKETCH %03d", one.number);
    drawBottom(text, fresh, "NO", "YES", 2);
    if (!fresh) return;
    lastVersion = ~0u;  // the list is drawn again afterwards
    lcd.setFont(&fonts::Font0);
    lcd.setTextSize(3);
    lcd.setTextDatum(top_left);
    lcd.setTextColor(kInk, kBlack);
    lcd.drawString(text, 16, kQuestionTop);
    smallText(2, accent);
    lcd.drawString("DELETE FROM CARD?", 16, kQuestionAsks);
    return;
  }
  if (confirmClear) {
    bool ofWaiting = confirmClear == 2;
    int uploaded = takelist::total() - takelist::waiting();
    int count = ofWaiting ? takelist::waiting() : uploaded;
    // Left says no and right says yes; with nothing to delete, any button
    // goes back. The middle label is the group's name, on a filled box: two
    // levels in.
    const char* group = ofWaiting ? "NOT UPLOADED" : "UPLOADED";
    if (count > 0) {
      drawBottom(group, fresh, "NO", "YES", 2);
    } else {
      drawBottom(group, fresh, "", "", 2);
    }
    if (!fresh) return;
    lastVersion = ~0u;  // the list is drawn again afterwards
    drawClearHeading(count, count, count > 0 ? kInk : kDim, ofWaiting, true);
    if (count > 0) {
      smallText(2, accent);
      lcd.drawString("DELETE FROM CARD?", 16, 112);
    } else {
      smallText(2, kDim);
      lcd.drawString("NOTHING TO DELETE", 16, 112);
    }
    return;
  }
  if (sketchOpen) {
    lastVersion = ~0u;  // the list is drawn again afterwards
    drawSketch(r);
    return;
  }

  // The rows are grouped afresh whenever the card has been read again. Out
  // of the list the screen shows the top of it; in it, the rows scroll to
  // keep the marked one in sight.
  if (groupedVersion != takelist::version()) {
    groupedVersion = takelist::version();
    regroup();
  }
  if (browsing) {
    marked = file_rows::settle(groups, marked);
    if (marked < 0) browsing = false;
  }
  if (browsing) {
    firstRow = file_rows::scroll(groups, firstRow, marked, kRows);
  } else {
    marked = -1;
    firstRow = 0;
  }

  // An empty card has a picture of its own, not rows.
  if (file_rows::count(groups) == 0) {
    static int showing = 0;     // 0 nothing yet, 1 the card is being read, 2 no recordings
    static uint32_t since = 0;  // when this began
    drawBottom("FILES", fresh);
    bool rowsWereShowing = lastFirst != -2;
    if (rowsWereShowing && !fresh) lcd.fillRect(0, kTopLine + 1, 320, kBottomLine - kTopLine - 1, kBlack);
    if (rowsWereShowing || fresh) {
      showing = 0;
      since = millis();
    }
    lastVersion = takelist::version();
    lastFirst = -2;  // (so that the rows are all drawn when there are some again)
    // The card is usually read in a moment, and "reading" is said at once
    // all the same (Jens tried it with a wait of 400 ms and without, and
    // kept it without, 19 Nov 2026). Above 0, it is only said if the reading
    // takes longer than that.
    constexpr uint32_t kReadingAfterMs = 0;
    int wanted = takelist::version() > 0 ? 2 : millis() - since >= kReadingAfterMs ? 1 : 0;
    if (wanted != showing) {
      drawNoFiles(wanted == 1, showing != 0);
      showing = wanted;
    }
    return;
  }

  file_rows::Row on = file_rows::at(groups, marked);
  if (!browsing) {
    drawBottom("FILES", fresh);
  } else {
    // One level in: the middle label is the marked row's name, in a border,
    // as in the menu on SETUP. (What pressing does: on a heading the row
    // itself says DELETE?; a recording opens. Nothing, for the recording
    // that is being uploaded.)
    snprintf(text, sizeof(text), "FILES");
    if (on.kind == file_rows::kSketch) snprintf(text, sizeof(text), "SKETCH %03d", takeOn(on).number);
    if (on.kind == file_rows::kWaitingHeading) snprintf(text, sizeof(text), "NOT UPLOADED");
    if (on.kind == file_rows::kUploadedHeading) snprintf(text, sizeof(text), "UPLOADED");
    drawBottom(text, fresh, "UP", "DOWN", 1);
  }

  // When only the mark has moved, only the two rows it left and reached are
  // drawn again, and those of a group whose heading it left or reached.
  static int lastSending = 0, lastProgress = -1;
  bool everything = fresh || lastVersion != takelist::version() || lastFirst != firstRow ||
                    lastBrowsing != browsing || lastSending != sendingNow;
  // Only the upload has got further: only its bar is drawn again.
  if (!everything && sendingNow && lastProgress != sendingProgress) {
    for (int line = 0; line < kRows; ++line) {
      if (beingSent(file_rows::at(groups, firstRow + line))) drawRowBar(line, sendingProgress);
    }
  }
  lastSending = sendingNow;
  lastProgress = sendingProgress;
  if (!everything && lastMarked == marked) return;
  int was = lastMarked;
  lastVersion = takelist::version();
  lastMarked = marked;
  lastFirst = firstRow;
  lastBrowsing = browsing;
  for (int line = 0; line < kRows; ++line) {
    int index = firstRow + line;
    bool relit = file_rows::lit(groups, marked, index) != file_rows::lit(groups, was, index);
    if (everything || index == marked || index == was || relit) drawFileRow(line, index);
  }
}

}  // namespace

Chosen chosen() { return {one.number, one.sent != 0}; }

void begin() {
  memory.begin("sketchbox");
  // An unknown or missing name gives the first colour.
  // (Asked for only if it is there: reading a missing name logs an error.)
  String name = memory.isKey("accent") ? memory.getString("accent", "") : String();
  accentIndex = 0;
  for (int i = 0; i < kAccentCount; ++i) {
    if (name == kAccentNames[i]) accentIndex = i;
  }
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
    case kVolume:
      return step < 0 ? kVolumeDown : kVolumeUp;
    case kMonitor:
      return kMonitorSwitch;  // two choices: either button goes to the other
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
  // The question about a card that cannot be read: left says no, right says
  // yes, the middle button puts it away.
  if (cardQuestion) {
    if (millis() - cardQuestionAt < kQuestionDeafMs) return kNothing;
    cardQuestion = false;
    return button == 2 ? kFormatCard : kNothing;
  }
  if (button != 1) {
    if (held) return kNothing;
    int step = button == 0 ? -1 : 1;
    if (screen == kFiles && confirmClear) {  // left: no; right: yes
      int which = confirmClear;
      bool ofWaiting = which == 2;
      confirmClear = 0;
      fresh = true;
      if (step < 0) return kNothing;  // (from one recording's question, back to its page)
      if (which == 3) {
        sketchOpen = false;
        return kDeleteOne;
      }
      if (ofWaiting) return takelist::waiting() > 0 ? kClearWaiting : kNothing;
      return takelist::total() > takelist::waiting() ? kClearUploaded : kNothing;
    }
    if (screen == kFiles && sketchOpen) {  // one recording's page: left deletes (after asking), right plays or stops
      if (step < 0) {
        if (sendingNow == one.number) return kNothing;  // on its way to Dropbox: not now
        confirmClear = 3;
        fresh = true;
        return kStopPlaying;
      }
      if (!canPlay) return kNothing;
      if (playingNow == one.number) return kStopPlaying;
      return recordingNow ? kNothing : kPlay;
    }
    if (screen == kFiles && browsing) {  // up and down the list, round at the ends
      marked = file_rows::step(groups, marked, step);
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
      // Holding goes back one level: from a picked item to the menu, its
      // value staying as it was set (until 24 Nov 2026 that cancelled the
      // change; Jens changed his mind), and from the menu out of it.
      if (held) {
        if (adjusting) {
          adjusting = false;
        } else {
          editing = false;
        }
        return kNothing;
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
        return kNothing;
      }
      // A second press settles it; the value has already taken effect.
      adjusting = false;
      return kNothing;
    default:
      // The question whether to delete is answered with left and right; the
      // middle button only puts it away.
      if (confirmClear) {
        confirmClear = 0;
        fresh = true;
        return kNothing;
      }
      // From one recording's page the middle button goes back to the list,
      // and that ends the playing.
      if (sketchOpen) {
        sketchOpen = false;
        fresh = true;
        return kStopPlaying;
      }
      // A press goes into the list, onto its first recording; in it, holding comes
      // back out, and a press acts on what is marked: on a heading it asks
      // about deleting its whole group, on a recording it opens that
      // recording's page. (Not while the card is being read again: the list
      // may be about to change.)
      if (!browsing) {
        if (!held && file_rows::firstMark(groups) >= 0) {
          browsing = true;
          marked = file_rows::firstMark(groups);
        }
      } else if (held) {
        browsing = false;
      } else if (!takelist::reading()) {
        file_rows::Row row = file_rows::at(groups, marked);
        if (row.kind == file_rows::kUploadedHeading) confirmClear = 1;
        if (row.kind == file_rows::kWaitingHeading) confirmClear = 2;
        // (Also the one being uploaded: it can be played, not deleted.)
        if (row.kind == file_rows::kSketch) {
          one = takeOn(row);
          sketchOpen = true;
        }
        if (confirmClear || sketchOpen) fresh = true;
      }
      return kNothing;
  }
}

Action buttons() {
  // The side buttons. In the FILES list one held down keeps stepping, after
  // a moment, so that a long list does not take a press per row.
  static uint32_t repeatAt = 0;
  for (int side = 0; side < 2; ++side) {
    auto& button = side == 0 ? M5.BtnA : M5.BtnC;
    int number = side == 0 ? 0 : 2;
    if (button.wasPressed()) {
      repeatAt = millis() + 400;
      return press(number, false);
    }
    if (screen == kFiles && browsing && !confirmClear && !sketchOpen && !cardQuestion && button.isPressed() &&
        (int32_t)(millis() - repeatAt) >= 0) {
      repeatAt = millis() + 70;
      return press(number, false);
    }
  }
  // Where holding the middle button means something, a press only counts
  // once the button is let go.
  if (screen == kSetup || screen == kFiles) {
    if (M5.BtnB.wasHold()) return press(1, true);
    return M5.BtnB.wasClicked() ? press(1, false) : kNothing;
  }
  return M5.BtnB.wasPressed() ? press(1, false) : kNothing;
}

// ---- A card that cannot be read ----
// The question whether to erase and format it, laid out like the questions
// about deleting; and, after a yes, the same screen saying that it is being
// done. Formatting takes some seconds (8 on the first card tried) and
// nothing on the screen moves meanwhile (the card and the display share
// their wires), so it says so.
void drawCardQuestion(bool formatting) {
  static bool lastFormatting = false;
  if (formatting) {
    drawBottom("", fresh, "", "");
  } else {
    drawBottom("", fresh, "NO", "YES");
  }
  if (!fresh && formatting == lastFormatting) return;
  lastFormatting = formatting;
  lcd.setFont(&fonts::Font0);
  lcd.setTextSize(3);
  lcd.setTextDatum(top_left);
  lcd.setTextColor(kInk, kBlack);
  lcd.setTextPadding(15 * 18);  // covers the other words when one becomes the other
  lcd.drawString(formatting ? "CARD" : "CARD UNREADABLE", 16, kQuestionTop);
  smallText(2, accent);
  lcd.setTextPadding(17 * 12);
  lcd.drawString(formatting ? "FORMATTING..." : "ERASE AND FORMAT?", 16, kQuestionAsks);
  lcd.setTextPadding(0);
}

void draw(const Recorder& recorder) {
  static bool started = false;
  static int lastAsked = 0;
  static bool wasOver = false;
  if (recorder.cardAsked != lastAsked) {
    lastAsked = recorder.cardAsked;
    if (recorder.cardUnreadable && !cardQuestion) {
      cardQuestion = true;
      cardQuestionAt = millis();
    }
  }
  if (!recorder.cardUnreadable) cardQuestion = false;  // taken out, or read after all
  sendingNow = recorder.sending;
  sendingProgress = recorder.progress;
  playingNow = recorder.playing;
  recordingNow = recorder.state == Recorder::kRecording;
  canPlay = recorder.canPlay;
  bool over = cardQuestion || recorder.formatting;
  if (over != wasOver) fresh = true;  // the screen under it is drawn again when it goes
  wasOver = over;
  takelist::service(screen == kFiles);
  if (fresh) lcd.fillRect(0, kTopLine + 1, 320, kBottomLine - kTopLine - 1, kBlack);
  drawTop(!started);
  drawTrouble(recorder, !started);
  started = true;
  if (over) {
    drawCardQuestion(recorder.formatting);
    fresh = false;
    return;
  }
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
