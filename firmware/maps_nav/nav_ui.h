// Draws a navigation step: icon, distance, plain label, street name, trip summary.
#pragma once
#include "display.h"
#include "clock_font.h"
#include "nav_parse.h"
#include <Fonts/FreeSansBold24pt7b.h>
#include <math.h>

static const uint16_t C_ICON = 0x07FF, C_ROAD = 0x632C, C_TEXT = 0xFFFF, C_GREEN = 0x07E0, C_GREY = 0xAD55;
static const int PEN = 9;  // half the line thickness

// Text with soft edges, so it looks crisp. setText() picks the font for the calls below.
static const SmoothFont *font = &SMOOTH_MID;
static uint16_t ink = C_TEXT;
static void setText(const SmoothFont &f, uint16_t color) { font = &f; ink = color; }

static int textWidth(const String &s) {
  int w = 0;
  for (char c : s) if (c >= font->first && c < font->first + font->count) w += font->glyphs[c - font->first].advance;
  return w;
}

static int clipL = 0, clipR = LCD_W;  // text is drawn only between these

static void drawText(const String &s, int x, int y) {
  for (char c : s) {
    if (c < font->first || c >= font->first + font->count) continue;
    const SmoothGlyph &g = font->glyphs[c - font->first];
    if (x + g.x >= clipR) return;
    if (x + g.x + g.w > clipL) for (int i = 0; i < g.w * g.h; i++) {
      uint8_t pair = font->data[g.offset + i / 2], a = i % 2 ? pair & 15 : pair >> 4;
      if (!a) continue;
      int px = x + g.x + i % g.w, py = y + g.y + i / g.w;
      if (px < clipL || px >= clipR) continue;
      uint16_t under = a < 15 ? canvas.getPixel(px, py) : 0;
      auto mix = [&](int shift, int mask) { return ((ink >> shift & mask) * a + (under >> shift & mask) * (15 - a)) / 15 << shift; };
      canvas.drawPixel(px, py, mix(11, 31) | mix(5, 63) | mix(0, 31));
    }
    x += g.advance;
  }
}

static void drawSmooth(const String &s, const SmoothFont &f, uint16_t color, int y) {
  setText(f, color);
  drawText(s, (LCD_W - textWidth(s)) / 2, y);
}

// ---------- Moving text: a line too long for its space rests, then slides past ----------
static const int SLIDE_SPEED = 70, SLIDE_GAP = 50;  // pixels per second, pixels
static const uint32_t SLIDE_REST = 2000;
struct Lane { String text; const SmoothFont *font; uint16_t color, back; int x, y, w, width, offset; uint32_t start; };
static Lane lanes[5];

static int ascent(const SmoothFont *f) { return f == &SMOOTH_SMALL ? 14 : f == &SMOOTH_MID ? 19 : 21; }

static void beginScreen() {
  laneCount = 0;
  canvas.setTextWrap(false);
  canvas.fillScreen(0x0000);
}

static int laneOffset(const Lane &l) {
  uint32_t slide = (l.width + SLIDE_GAP) * 1000 / SLIDE_SPEED, t = (millis() - l.start) % (SLIDE_REST + slide);
  return t < SLIDE_REST ? 0 : (t - SLIDE_REST) * SLIDE_SPEED / 1000;
}

static void paintLane(Lane &l) {
  l.offset = laneOffset(l);
  canvas.fillRect(l.x, l.y - ascent(l.font), l.w, ascent(l.font) + 5, l.back);
  clipL = max(l.x, 0); clipR = min(l.x + l.w, (int)LCD_W);
  setText(*l.font, l.color);
  drawText(l.text, l.x - l.offset, l.y);
  drawText(l.text, l.x - l.offset + l.width + SLIDE_GAP, l.y);
  clipL = 0; clipR = LCD_W;
}

// One line of text inside x to x + w: still if it fits, moving if not.
static void drawLine(String text, const SmoothFont &f, uint16_t color, int x, int w, int y, bool centre = true, uint16_t back = 0) {
  text.trim();
  setText(f, color);
  int width = textWidth(text);
  if (width <= w) { drawText(text, centre ? x + (w - width) / 2 : x, y); return; }
  if (laneCount == sizeof(lanes) / sizeof(lanes[0])) return;
  Lane &l = lanes[laneCount++];
  uint32_t start = l.text == text ? l.start : millis();  // a redraw does not restart it
  l = {text, &f, color, back, x, y, w, width, 0, start};
  paintLane(l);
}

// Moves the long lines along. Sends only their rows, to keep the board cool.
static void slideText() {
  static uint32_t last = 0;
  if (!laneCount || millis() - last < 30) return;
  last = millis();
  for (int i = 0; i < laneCount; i++) {
    Lane &l = lanes[i];
    if (laneOffset(l) == l.offset) continue;
    paintLane(l);
    lcdShow(l.y - ascent(l.font), l.y + 5);
  }
}

// Icons are drawn for "left"; mirror flips them for "right".
static const int ICON_W = 172;
static bool mirror = false;
static int mx(int x) { return mirror ? ICON_W - 1 - x : x; }

static void stroke(int x0, int y0, int x1, int y1, uint16_t c) {
  x0 = mx(x0); x1 = mx(x1);
  float dx = x1 - x0, dy = y1 - y0, n = sqrtf(dx * dx + dy * dy);
  if (n < 1) return;
  int ox = lroundf(-dy / n * PEN), oy = lroundf(dx / n * PEN);
  canvas.fillTriangle(x0 + ox, y0 + oy, x0 - ox, y0 - oy, x1 + ox, y1 + oy, c);
  canvas.fillTriangle(x0 - ox, y0 - oy, x1 + ox, y1 + oy, x1 - ox, y1 - oy, c);
  canvas.fillCircle(x0, y0, PEN, c);
  canvas.fillCircle(x1, y1, PEN, c);
}

// A line ending in an arrowhead; (x1, y1) is the tip.
static void arrow(int x0, int y0, int x1, int y1, uint16_t c) {
  float dx = x1 - x0, dy = y1 - y0, n = sqrtf(dx * dx + dy * dy);
  dx /= n; dy /= n;
  float bx = x1 - dx * 34, by = y1 - dy * 34;
  stroke(x0, y0, lroundf(bx), lroundf(by), c);
  canvas.fillTriangle(mx(x1), y1, mx(lroundf(bx - dy * 27)), lroundf(by + dx * 27),
                      mx(lroundf(bx + dy * 27)), lroundf(by - dx * 27), c);
}

// Bright blue is your path. Grey is the road you are not taking.
static void drawIcon(const NavStep &s) {
  Turn t = s.turn;
  mirror = t == Turn::RIGHT || t == Turn::SLIGHT_RIGHT || t == Turn::SHARP_RIGHT || t == Turn::UTURN_RIGHT;
  switch (t) {
    case Turn::LEFT: case Turn::RIGHT:
      stroke(104, 66, 104, 14, C_ROAD);
      stroke(104, 120, 104, 66, C_ICON);
      arrow(104, 66, 18, 66, C_ICON);
      break;
    case Turn::SLIGHT_LEFT: case Turn::SLIGHT_RIGHT:
      stroke(100, 82, 100, 14, C_ROAD);
      stroke(100, 120, 100, 82, C_ICON);
      arrow(100, 82, 38, 14, C_ICON);
      break;
    case Turn::SHARP_LEFT: case Turn::SHARP_RIGHT:
      stroke(112, 40, 112, 14, C_ROAD);
      stroke(112, 120, 112, 40, C_ICON);
      arrow(112, 40, 34, 98, C_ICON);
      break;
    case Turn::UTURN_LEFT: case Turn::UTURN_RIGHT:
      stroke(122, 120, 122, 52, C_ICON);
      for (int a = 0; a < 180; a += 15)
        stroke(88 + lroundf(34 * cosf(a * DEG_TO_RAD)), 52 - lroundf(34 * sinf(a * DEG_TO_RAD)),
               88 + lroundf(34 * cosf((a + 15) * DEG_TO_RAD)), 52 - lroundf(34 * sinf((a + 15) * DEG_TO_RAD)), C_ICON);
      arrow(54, 52, 54, 112, C_ICON);
      break;
    case Turn::ROUNDABOUT:
      // Shows the exit number, not a direction: the text does not give the angle.
      stroke(86, 62, 24, 62, C_ROAD);
      stroke(86, 62, 148, 62, C_ROAD);
      stroke(86, 62, 86, 10, C_ROAD);
      stroke(86, 120, 86, 100, C_ICON);
      canvas.fillCircle(86, 62, 42, C_ICON);
      canvas.fillCircle(86, 62, 28, 0x0000);
      if (s.exitNumber) {
        setText(SMOOTH_HUGE, C_TEXT);
        drawText(String(s.exitNumber), 86 - textWidth(String(s.exitNumber)) / 2, 79);
      }
      break;
    case Turn::MERGE:
      stroke(104, 120, 104, 62, C_ROAD);
      stroke(44, 120, 104, 62, C_ICON);
      arrow(104, 62, 104, 8, C_ICON);
      break;
    case Turn::EXIT:  // both ways, because the text did not say which side
      stroke(86, 84, 86, 14, C_ROAD);
      arrow(86, 84, 34, 28, C_ICON);
      arrow(86, 84, 138, 28, C_ICON);
      stroke(86, 120, 86, 84, C_ICON);
      break;
    case Turn::ARRIVE:
      canvas.fillCircle(86, 46, 34, C_GREEN);
      canvas.fillTriangle(55, 61, 117, 61, 86, 122, C_GREEN);
      canvas.fillCircle(86, 46, 13, 0x0000);
      break;
    case Turn::STRAIGHT:
      arrow(86, 120, 86, 8, C_ICON);
      break;
    case Turn::UNKNOWN: break;
  }
  mirror = false;
}

// The weather on every screen: a small reading ending at x = right. Hidden once it is old.
static String weatherTemp, weatherSky, weatherTaken;
static bool weatherFresh();    // idle_ui.h

static int weatherWidth() { return textWidth(weatherTemp) + 8 + textWidth("C"); }

static void drawWeather(const SmoothFont &f, uint16_t color, int right, int y) {
  if (!weatherFresh()) return;
  setText(f, color);
  int x = right - weatherWidth(), top = y - (&f == &SMOOTH_SMALL ? 10 : 14);
  drawText(weatherTemp, x, y);
  x += textWidth(weatherTemp);
  canvas.drawCircle(x + 4, top, 2, color);  // the degree sign
  canvas.drawCircle(x + 4, top, 1, color);
  canvas.drawPixel(x + 4, top, 0x0000);
  drawText("C", x + 8, y);
}

static bool drawAlertStrip();  // alerts.h
static bool drawSongRow();     // idle_ui.h

static void drawNav(const NavStep &s) {
  const int X = 160, W = 158;  // the space right of the icon
  beginScreen();
  drawIcon(s);
  drawWeather(SMOOTH_SMALL, C_GREY, LCD_W - 6, 15);
  String dist = s.distance.c_str();
  if (dist.length()) {
    setText(SMOOTH_HUGE, C_TEXT);
    if (textWidth(dist) > W) setText(SMOOTH_TEXT, C_TEXT);
    drawText(dist, X + (W - textWidth(dist)) / 2, 60);
  }
  drawLine(navLabel(s).c_str(), SMOOTH_MID, s.turn == Turn::ARRIVE ? C_GREEN : C_ICON, X, W, dist.length() ? 94 : 74);
  drawLine(s.road.c_str(), SMOOTH_MID, 0xFFE0, 4, LCD_W - 8, 146);
  if (!drawAlertStrip() && !drawSongRow()) drawLine(s.eta.c_str(), SMOOTH_SMALL, C_GREY, 4, LCD_W - 8, 167);
  canvas.setTextWrap(true);
  present("directions|" + String((int)s.turn) + "|" + s.exitNumber + "|" + s.road.c_str(), From::RIGHT);  // slides for each new turn
}
