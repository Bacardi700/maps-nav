// 320x172 screen (landscape, USB cable on the left) on the Waveshare ESP32-C6 1.47" boards. Two versions exist:
//   ESP32-C6-LCD-1.47        ST7789, 4 MB flash
//   ESP32-C6-Touch-LCD-1.47  JD9853, 8 MB flash, touch + motion sensor on I2C
// They use different pins, so the I2C chips decide which one we are on.
#pragma once
#include <Adafruit_GFX.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold9pt7b.h>
#include <SPI.h>
#include <Wire.h>

struct LcdPins { int8_t sck, mosi, cs, dc, rst, bl; };
static const LcdPins PINS_PLAIN = {7, 6, 14, 15, 21, 22};
static const LcdPins PINS_TOUCH = {1, 2, 14, 15, 22, 23};
static const uint16_t LCD_W = 320, LCD_H = 172, LCD_Y_OFFSET = 34;

static GFXcanvas16 canvas(LCD_W, LCD_H);
static LcdPins lcd;
static bool isTouchBoard = false;
static bool clockUp = false;  // the clock is on screen, see idle_ui.h
static int laneCount = 0;  // moving lines of text on screen, see nav_ui.h

// Two looks: cyan and white on black, and dark letters on a light screen for daytime.
// Set LIGHT_BY_DAY to true to use the light one from sunrise to sunset.
static const bool LIGHT_BY_DAY = false;
// ROAD is for shapes, DIM for small text, NAME for street names and dates.
struct Look { uint16_t bg, text, icon, road, dim, grey, name, green, red; };
static const Look NIGHT = {0x0000, 0xFFFF, 0x07FF, 0x632C, 0x632C, 0xAD55, 0xFFE0, 0x07E0, 0xFBAE};
static const Look DAY = {0xF7BD, 0x1082, 0x02B7, 0xB5B6, 0x6B4D, 0x5AEB, 0xB1C0, 0x03A5, 0xC000};
static const uint16_t WHITE = 0xFFFF;  // on coloured badges, in both looks
static Look look = NIGHT;
static bool dayLook = false;  // daytime: a brighter backlight, and the light look if it is on
static void useDay(bool day) { dayLook = day; look = day && LIGHT_BY_DAY ? DAY : NIGHT; }

// Backlight levels, 0-255, by night and by day. It is a large part of the board's heat.
static uint8_t lightTrip() { return dayLook ? 230 : 150; }
static uint8_t lightIdle() { return dayLook ? 110 : 60; }
static uint8_t lightRest() { return dayLook ? 40 : 20; }
static const float HOT_C = 62, COOL_C = 56;  // the light is held at 80 from HOT_C until it is back at COOL_C

// Called on every pass of the loop, so the light fades instead of jumping.
static void setLight(uint8_t level, bool jump = false) {
  static int now = 0;
  int next = jump ? level : now + constrain(level - now, -5, 5);
  if (next != now) ledcWrite(lcd.bl, next);
  now = next;
}

// Each entry: command, number of data bytes, data. From Waveshare's JD9853 setup.
static const uint8_t JD9853_INIT[] = {
  0xDF, 2, 0x98, 0x53,
  0xB2, 1, 0x23,
  0xB7, 4, 0x00, 0x47, 0x00, 0x6F,
  0xBB, 6, 0x1C, 0x1A, 0x55, 0x73, 0x63, 0xF0,
  0xC0, 2, 0x44, 0xA4,
  0xC1, 1, 0x16,
  0xC3, 8, 0x7D, 0x07, 0x14, 0x06, 0xCF, 0x71, 0x72, 0x77,
  0xC4, 12, 0x00, 0x00, 0xA0, 0x79, 0x0B, 0x0A, 0x16, 0x79, 0x0B, 0x0A, 0x16, 0x82,
  0xC8, 32,
  0x3F, 0x32, 0x29, 0x29, 0x27, 0x2B, 0x27, 0x28, 0x28, 0x26, 0x25, 0x17, 0x12, 0x0D, 0x04, 0x00,
  0x3F, 0x32, 0x29, 0x29, 0x27, 0x2B, 0x27, 0x28, 0x28, 0x26, 0x25, 0x17, 0x12, 0x0D, 0x04, 0x00,
  0xD0, 5, 0x04, 0x06, 0x6B, 0x0F, 0x00,
  0xD7, 2, 0x00, 0x30,
  0xE6, 1, 0x14,
  0xDE, 1, 0x01,
  0xB7, 5, 0x03, 0x13, 0xEF, 0x35, 0x35,
  0xC1, 3, 0x14, 0x15, 0xC0,
  0xC2, 2, 0x06, 0x3A,
  0xC4, 2, 0x72, 0x12,
  0xBE, 1, 0x00,
  0xDE, 1, 0x02,
  0xE5, 3, 0x00, 0x02, 0x00,
  0xE5, 3, 0x01, 0x02, 0x00,
  0xDE, 1, 0x00,
};

static void lcdCmd(uint8_t cmd, const uint8_t *data = nullptr, size_t n = 0) {
  digitalWrite(lcd.cs, LOW);
  digitalWrite(lcd.dc, LOW);
  SPI.write(cmd);
  digitalWrite(lcd.dc, HIGH);
  if (n) SPI.writeBytes(data, n);
  digitalWrite(lcd.cs, HIGH);
}

// Sends a w by h block of the canvas, from its corner (sx, sy), to (x, y) on the screen.
static void sendBlock(int x, int y, int w, int h, int sx, int sy) {
  const uint16_t x1 = x + w - 1, from = LCD_Y_OFFSET + y, to = LCD_Y_OFFSET + y + h - 1;
  const uint8_t cols[4] = {uint8_t(x >> 8), uint8_t(x), uint8_t(x1 >> 8), uint8_t(x1)};
  const uint8_t rows[4] = {uint8_t(from >> 8), uint8_t(from), uint8_t(to >> 8), uint8_t(to)};
  lcdCmd(0x2A, cols, 4);
  lcdCmd(0x2B, rows, 4);
  digitalWrite(lcd.cs, LOW);
  digitalWrite(lcd.dc, LOW);
  SPI.write(0x2C);
  digitalWrite(lcd.dc, HIGH);
  const uint16_t *p = canvas.getBuffer() + sy * LCD_W + sx;
  if (w == LCD_W) SPI.writePixels(p, (uint32_t)w * h * 2);
  else for (int i = 0; i < h; i++, p += LCD_W) SPI.writePixels(p, w * 2);
  digitalWrite(lcd.cs, HIGH);
}

// Sends rows y0 to y1 - 1 to the screen.
static void lcdShow(int y0 = 0, int y1 = LCD_H) {
  y0 = max(y0, 0); y1 = min(y1, (int)LCD_H);
  if (y0 < y1) sendBlock(0, y0, LCD_W, y1 - y0, 0, y0);
}

// Shows the canvas. If it is a different screen from the last one, it slides in over it:
// the panel keeps the old picture by itself, so no second frame is needed in memory.
enum class From { RIGHT, TOP, BOTTOM };
static const uint32_t SLIDE_IN_MS = 280;
static void present(const String &screen, From from) {
  static String last;
  if (screen != last && last.length()) {
    const int full = from == From::RIGHT ? LCD_W : LCD_H;
    const uint32_t start = millis();
    int shown = 0, frames = 0;
    for (uint32_t t = 0; t < SLIDE_IN_MS; t = millis() - start) {
      float left = 1 - (float)t / SLIDE_IN_MS;
      int k = full * (1 - left * left * left);  // fast, then settles gently
      if (k <= shown) { delay(1); continue; }
      shown = k;
      frames++;
      if (from == From::RIGHT) sendBlock(LCD_W - k, 0, k, LCD_H, 0, 0);
      if (from == From::TOP) sendBlock(0, 0, LCD_W, k, 0, LCD_H - k);
      if (from == From::BOTTOM) sendBlock(0, LCD_H - k, LCD_W, k, 0, 0);
    }
    Serial.printf("[lcd] %s: %d frames in %lu ms\n", screen.substring(0, screen.indexOf('|')).c_str(), frames, (unsigned long)(millis() - start));
  }
  last = screen;
  lcdShow();
}

static bool i2cAnswers(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

static void detectBoard() {
  Wire.begin(18, 19);
  bool imu = i2cAnswers(0x6B) || i2cAnswers(0x6A), touch = i2cAnswers(0x63);
  Wire.end();
  isTouchBoard = imu || touch;
  Serial.printf("[lcd] motion sensor: %s, touch chip: %s -> %s\n", imu ? "found" : "none", touch ? "found" : "none",
                isTouchBoard ? "ESP32-C6-Touch-LCD-1.47 (JD9853)" : "ESP32-C6-LCD-1.47 (ST7789)");
}

static void displayBegin() {
  detectBoard();
  lcd = isTouchBoard ? PINS_TOUCH : PINS_PLAIN;
  for (int8_t p : {lcd.cs, lcd.dc, lcd.rst}) pinMode(p, OUTPUT);
  digitalWrite(lcd.cs, HIGH);
  if (!ledcAttach(lcd.bl, 5000, 8)) Serial.println("[lcd] backlight control FAILED");
  SPI.begin(lcd.sck, -1, lcd.mosi, -1);
  SPI.beginTransaction(SPISettings(40000000, MSBFIRST, SPI_MODE0));

  digitalWrite(lcd.rst, HIGH); delay(10);
  digitalWrite(lcd.rst, LOW);  delay(20);
  digitalWrite(lcd.rst, HIGH); delay(120);
  lcdCmd(0x11);  // wake up
  delay(120);
  if (isTouchBoard)
    for (size_t i = 0; i < sizeof(JD9853_INIT); i += 2 + JD9853_INIT[i + 1])
      lcdCmd(JD9853_INIT[i], &JD9853_INIT[i + 2], JD9853_INIT[i + 1]);
  const uint8_t rgb565 = isTouchBoard ? 0x05 : 0x55;
  const uint8_t turn = 0xA0;  // cable on the left; 0x60 puts it on the right
  lcdCmd(0x3A, &rgb565, 1);
  lcdCmd(0x36, &turn, 1);
  lcdCmd(0x21);  // these panels need inverted colours
  lcdCmd(0x29);  // display on
  Serial.printf("[lcd] started, frame buffer %s\n", canvas.getBuffer() ? "ok" : "FAILED");
}

static void displayText(uint16_t color, const char *heading, const String &body) {
  laneCount = 0;
  clockUp = false;
  canvas.fillScreen(look.bg);
  canvas.fillRect(0, 0, LCD_W, 8, color);
  canvas.setTextColor(color);
  canvas.setFont(&FreeSansBold12pt7b);
  canvas.setCursor(0, 40);
  canvas.println(heading);
  canvas.setTextColor(look.text);
  canvas.setFont(&FreeSansBold9pt7b);
  canvas.println(body);
  present(heading, From::BOTTOM);
}
