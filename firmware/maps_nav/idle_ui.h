// The screen when there are no directions: music while it plays, the clock only when nothing does.
#pragma once
#include "nav_ui.h"
#include "phone_media.h"
#include <time.h>
#if __has_include("owner.h")
#include "owner.h"  // your name for the welcome screen: #define OWNER "Asha"
#endif
#ifndef OWNER
#define OWNER "there"
#endif

static String songTitle, songArtist, songAlbum, playerName;
static bool playing = false, timeKnown = false;
static const uint32_t SONG_MS = 15000, PICKED_MS = 60000, GAP_MS = 3000;
static uint32_t stoppedAt = 0;  // a short gap between songs does not bring the clock up
static uint32_t songAt = 0;  // when this song started, 0 for none
// BOOT can still pick a screen. After a minute, or with the next song, it is automatic again.
enum class View { AUTO, CLOCK, MUSIC };
static View view = View::AUTO;
static uint32_t pickedAt = 0;

static bool songIsNew() { return playing && songAt && songTitle.length() && millis() - songAt < SONG_MS; }
static void newSong() { songAt = millis() | 1; view = View::AUTO; }
static bool musicOnScreen() {
  if (view != View::AUTO && millis() - pickedAt > PICKED_MS) view = View::AUTO;
  return view == View::MUSIC || (view == View::AUTO && songTitle.length() && (playing || (stoppedAt && millis() - stoppedAt < GAP_MS)));
}
static void switchView() { view = musicOnScreen() ? View::CLOCK : View::MUSIC; pickedAt = millis(); }
static String songLine() { return songArtist.length() ? songTitle + " - " + songArtist : songTitle; }
static time_t timeBase;
static uint32_t timeSetAt;

static time_t phoneTime() { return timeBase + (millis() - timeSetAt) / 1000; }

static const int WEATHER_MAX_S = 3 * 3600;
static time_t weatherAt = 0;        // when it was received, by the phone's clock
static bool weatherUndated = false;  // received before the clock was set
static bool weatherFresh() {
  if (!timeKnown || !weatherTemp.length()) return false;
  if (weatherUndated) { weatherAt = phoneTime(); weatherUndated = false; }
  return weatherAt && phoneTime() - weatherAt < WEATHER_MAX_S;
}

// ---------- Day or night: from today's sunrise and sunset, sent with the weather ----------
static int sunUp = 390, sunDown = 1110;  // minutes after midnight; 6:30 to 6:30 until they are known
enum class Pick { AUTO, DAY, NIGHT };
static Pick lookPick = Pick::AUTO;  // only changed by the "look" test command

static bool isDay() {
  if (lookPick != Pick::AUTO) return lookPick == Pick::DAY;
  if (!timeKnown) return false;
  time_t now = phoneTime();
  struct tm t;
  localtime_r(&now, &t);
  int m = t.tm_hour * 60 + t.tm_min;
  return m >= sunUp && m < sunDown;
}

// "06:36 17:58"
static void setSun(const String &s) {
  int h1, m1, h2, m2;
  if (sscanf(s.c_str(), "%d:%d %d:%d", &h1, &m1, &h2, &m2) != 4) return;
  int up = h1 * 60 + m1, down = h2 * 60 + m2;
  if (up < 0 || up >= down || down >= 1440) return;
  sunUp = up; sunDown = down;
}

static String asciiText(const char *s, size_t n) {
  String out = navAscii(std::string(s, n)).c_str();
  for (size_t i = 0; i < out.length(); i++) if (isalnum((unsigned char)out[i])) return out;
  return n ? "(not in Latin letters)" : "";  // the screen fonts have no other scripts
}

static void handleMedia(const MediaItem &m) {
  if (m.entity == PHONE_TIME) {
    const uint8_t *b = (const uint8_t *)m.text;  // year (2 bytes), month, day, hour, minute, second
    struct tm t = {};
    t.tm_year = (b[0] | b[1] << 8) - 1900;
    t.tm_mon = b[2] - 1;
    t.tm_mday = b[3];
    t.tm_hour = b[4];
    t.tm_min = b[5];
    t.tm_sec = b[6];
    if (t.tm_year < 120) return;
    timeBase = mktime(&t);  // no time zone is set, so this stays the phone's local time
    timeSetAt = millis();
    if (!timeKnown) Serial.println("[time] set from the iPhone");
    timeKnown = true;
  } else if (m.entity == AMS_PLAYER && m.attr == 0) {
    playerName = asciiText(m.text, m.len);
  } else if (m.entity == AMS_PLAYER && m.attr == 1) {
    bool now = m.len && m.text[0] == '1';  // "state,rate,elapsed"
    if (now && !playing) newSong();
    if (!now && playing) stoppedAt = millis() | 1;
    playing = now;
    Serial.printf("[music] %s\n", playing ? "playing" : "not playing");
  } else if (m.entity == AMS_TRACK) {
    String s = asciiText(m.text, m.len);
    if (m.attr == 0) songArtist = s;
    if (m.attr == 1) songAlbum = s;
    if (m.attr == 2 && s != songTitle) { songTitle = s; newSong(); }
  }
}

static String clockText(const struct tm &t) {
  char b[12];
  snprintf(b, sizeof(b), "%d:%02d %s", (t.tm_hour + 11) % 12 + 1, t.tm_min, t.tm_hour < 12 ? "AM" : "PM");
  return b;
}

static void drawMusic(const struct tm &t) {
  const int X = 108, W = 204;  // the space right of the note
  if (timeKnown) drawLine(clockText(t), SMOOTH_SMALL, look.grey, X, W, 26, false);
  drawWeather(SMOOTH_SMALL, look.grey, X + W, 26);
  canvas.fillCircle(32, 112, 12, look.icon);  // a music note
  canvas.fillCircle(74, 103, 12, look.icon);
  canvas.fillRect(38, 60, 7, 52, look.icon);
  canvas.fillRect(80, 51, 7, 52, look.icon);
  canvas.fillTriangle(38, 60, 86, 51, 86, 65, look.icon);
  canvas.fillTriangle(38, 60, 86, 65, 38, 74, look.icon);
  if (!songTitle.length()) {
    drawLine("No music playing", SMOOTH_MID, look.grey, X, W, 90, false);
    return;
  }
  drawLine(songTitle, SMOOTH_TEXT, look.text, X, W, 64, false);
  drawLine(songArtist, SMOOTH_MID, look.name, X, W, 95, false);
  drawLine(songAlbum, SMOOTH_SMALL, look.grey, X, W, 121, false);
  drawLine(playing ? playerName : String("Paused"), SMOOTH_SMALL, look.dim, X, W, 152, false);
}

// ---------- Clock: the digits roll up when the minute changes, and the colon pulses ----------
static const int CLOCK_Y = 102;           // where the digits stand
static int colonX = 0, shiftX = 0, shiftY = 0;
struct Digits { char c[4]; int x[4], colon; };  // two for the hour, two for the minute

static Digits layOut(const struct tm &t) {
  Digits d;
  int hour = (t.tm_hour + 11) % 12 + 1;
  d.c[0] = hour > 9 ? '1' : ' ';
  d.c[1] = '0' + hour % 10;
  d.c[2] = '0' + t.tm_min / 10;
  d.c[3] = '0' + t.tm_min % 10;
  setText(SMOOTH_BIG, look.text);
  int w[4], total = 22;
  for (int i = 0; i < 4; i++) total += w[i] = textWidth(String(d.c[i]));
  int x = (LCD_W - total) / 2;
  for (int i = 0; i < 4; i++) {
    if (i == 2) { d.colon = x + 10; x += 22; }
    d.x[i] = x;
    x += w[i];
  }
  return d;
}

// A soft-edged dot, in a square that covers every size it can have.
static void drawDot(int cx, int cy, float r) {
  for (int y = -9; y <= 9; y++) for (int x = -9; x <= 9; x++) {
    float a = constrain(r + .5f - sqrtf(x * x + y * y), 0.f, 1.f);
    auto mix = [&](int shift, int mask) { return uint16_t((look.grey >> shift & mask) * a + (look.bg >> shift & mask) * (1 - a) + .5f) << shift; };
    canvas.drawPixel(cx + x, cy + y, mix(11, 31) | mix(5, 63) | mix(0, 31));
  }
}
static float colonSize() { return 5 + 2.5f * fabsf(cosf((millis() % 2000) * PI / 1000)); }
static void drawColon(int x, int dy) {
  for (int y : {50, 84}) drawDot(x, y + dy, colonSize());
}

// The digits part way from one time to the next: p = 0 is the old time, 1 the new one.
static void drawDigits(const Digits &from, const Digits &to, float p, int dx, int dy) {
  const int top = CLOCK_Y - 84 + dy, bottom = CLOCK_Y + 2 + dy, travel = lroundf((1 - p) * 92);
  canvas.fillRect(0, top, LCD_W, bottom - top, look.bg);
  clipT = top; clipB = bottom;
  for (int i = 0; i < 4; i++) {
    setText(SMOOTH_BIG, i < 2 ? look.text : look.icon);
    int y = CLOCK_Y + dy;
    if (from.c[i] == to.c[i]) { drawText(String(to.c[i]), to.x[i] + dx + lroundf((from.x[i] - to.x[i]) * (1 - p)), y); continue; }
    drawText(String(from.c[i]), from.x[i] + dx, y + travel - 92);
    drawText(String(to.c[i]), to.x[i] + dx, y + travel);
  }
  clipT = 0; clipB = LCD_H;
  drawColon(to.colon + dx + lroundf((from.colon - to.colon) * (1 - p)), dy);
}

static void rollClock(const struct tm &before, const struct tm &now) {
  const uint32_t ROLL_MS = 600, start = millis();
  const Digits a = layOut(before), b = layOut(now);
  int frames = 0;
  lcdShow(CLOCK_Y + 2 + shiftY, LCD_H);  // the date row
  for (uint32_t t = 0; t < ROLL_MS; t = millis() - start, frames++) {
    float left = 1 - (float)t / ROLL_MS;
    drawDigits(a, b, 1 - left * left * left, shiftX, shiftY);
    lcdShow(CLOCK_Y - 84 + shiftY, CLOCK_Y + 2 + shiftY);
  }
  drawDigits(a, b, 1, shiftX, shiftY);
  lcdShow();
  Serial.printf("[clock] rolled, %d frames in %lu ms\n", frames, (unsigned long)(millis() - start));
}

// Sends only the two dots.
static void pulseColon() {
  static uint32_t last = 0;
  if (!clockUp || millis() - last < 50) return;
  last = millis();
  drawColon(colonX, shiftY);
  for (int y : {50, 84}) sendBlock(colonX - 9, y + shiftY - 9, 19, 19, colonX - 9, y + shiftY - 9);
}

static void drawClock(const struct tm &t, bool phone) {
  char b[24];
  const Digits d = layOut(t);
  drawDigits(d, d, 1, 0, 0);
  colonX = d.colon;
  strftime(b, sizeof(b), "%a %d %b", &t);
  setText(SMOOTH_TEXT, look.grey);
  String half = t.tm_hour < 12 ? "AM" : "PM";
  int gap = 14, w1 = textWidth(half), w3 = weatherFresh() ? gap + weatherWidth() : 0;
  int x = (LCD_W - w1 - gap - textWidth(b) - w3) / 2;
  drawWeather(SMOOTH_TEXT, look.icon, x + w1 + gap + textWidth(b) + w3, 138);
  setText(SMOOTH_TEXT, look.grey);
  drawText(half, x, 138);
  setText(SMOOTH_TEXT, look.name);
  drawText(b, x + w1 + gap, 138);
  if (!phone) drawLine("iPhone not connected", SMOOTH_SMALL, look.dim, 4, LCD_W - 8, 161);
  else if (playing && songTitle.length()) {
    canvas.fillCircle(14, 160, 4, look.icon);  // a small note
    canvas.fillRect(16, 146, 2, 14, look.icon);
    canvas.fillTriangle(17, 146, 23, 151, 17, 152, look.icon);
    drawLine(songLine(), SMOOTH_SMALL, look.grey, 30, LCD_W - 40, 163, false);
  }
}

// During a trip a new song takes the place of the trip summary for a moment.
static bool drawSongRow() {
  if (!songIsNew()) return false;
  drawLine(songLine(), SMOOTH_SMALL, look.icon, 4, LCD_W - 8, 167);
  return true;
}

// ---------- Welcome ----------
// Weather comes from the Maps Nav page and is kept for the next start. The board cannot tell
// how old it is at start-up, so the time it was taken is always shown with it.
static const uint32_t WELCOME_MS = 6000;
static uint32_t welcomeUntil = 0;

static bool welcoming() { return welcomeUntil && (int32_t)(welcomeUntil - millis()) > 0; }

// "temperature\nsky\nwhen\nsunrise sunset", for example "23\ncloudy\n7:45 PM, 20 Dec\n06:36 17:58". The last line may be missing.
static bool setWeather(const String &s) {
  int a = s.indexOf('\n'), b = s.indexOf('\n', a + 1);
  if (a < 1 || b < 0) return false;
  weatherTemp = s.substring(0, a);
  weatherSky = asciiText(s.c_str() + a + 1, b - a - 1);
  int c = s.indexOf('\n', b + 1), end = c < 0 ? s.length() : c;
  weatherTaken = asciiText(s.c_str() + b + 1, end - b - 1);
  if (c > 0) setSun(s.substring(c + 1));
  return true;
}

static void drawWelcome() {
  useDay(isDay());
  beginScreen();
  drawSmooth("Hi " OWNER ",", SMOOTH_HUGE, look.text, 46);
  if (weatherTemp.length()) {
    drawSmooth("the weather is", SMOOTH_MID, look.grey, 78);
    setText(SMOOTH_TEXT, look.name);
    int sky = textWidth(weatherSky);
    setText(SMOOTH_HUGE, look.icon);
    int number = textWidth(weatherTemp), temp = number + 14 + textWidth("C") + 14;
    sky = min(sky, LCD_W - 8 - temp);
    int x = (LCD_W - temp - sky) / 2;
    drawText(weatherTemp, x, 124);
    canvas.fillCircle(x + number + 6, 97, 5, look.icon);  // the degree sign
    canvas.fillCircle(x + number + 6, 97, 2, look.bg);
    drawText("C", x + number + 14, 124);
    drawLine(weatherSky, SMOOTH_TEXT, look.name, x + temp, sky, 122, false);
    drawLine("at " + weatherTaken, SMOOTH_SMALL, look.dim, 4, LCD_W - 8, 158);
  } else {
    drawSmooth("welcome back", SMOOTH_TEXT, look.icon, 92);
    drawSmooth("Open Maps Nav in Bluefy for the weather", SMOOTH_SMALL, look.dim, 140);
  }
  canvas.setTextWrap(true);
  present("welcome", From::BOTTOM);
  welcomeUntil = (millis() + WELCOME_MS) | 1;
}

// Moves the picture a few pixels every minute so nothing stays in one place.
static void shiftCanvas(int dx, int dy) {
  uint16_t *p = canvas.getBuffer();
  auto row = [&](int y) {
    int from = y - dy;
    uint16_t *to = p + y * LCD_W;
    if (from < 0 || from >= LCD_H) { std::fill_n(to, LCD_W, look.bg); return; }
    memmove(to + max(dx, 0), p + from * LCD_W + max(-dx, 0), (LCD_W - abs(dx)) * 2);
    std::fill_n(dx >= 0 ? to : to + LCD_W + dx, abs(dx), look.bg);
  };
  if (dy > 0) for (int y = LCD_H - 1; y >= 0; y--) row(y);
  else for (int y = 0; y < LCD_H; y++) row(y);
}

// Redraws only when something visible changed.
static void updateIdle(int state, bool force) {
  static String last;
  static struct tm shownTime = {};
  bool music = musicOnScreen();
  struct tm t = {};
  if (timeKnown) { time_t now = phoneTime(); localtime_r(&now, &t); }
  String key = String(state) + "|" + (timeKnown ? String(t.tm_yday * 1440 + t.tm_hour * 60 + t.tm_min) : String("-"));
  key += music ? "|music" : "|clock";
  if (music || playing) key += String("|") + playing + "|" + songTitle + "|" + songArtist + "|" + songAlbum + "|" + playerName;
  key += weatherFresh() ? "|" + weatherTemp + weatherSky : String("");
  if (!force && key == last) return;
  last = key;
  if (!music && !timeKnown) {
    if (state == 0) displayText(look.name, "Waiting", "On your iPhone:\nSettings >\nBluetooth >\nMapsNav");
    if (state == 1) displayText(0xFD20, "Connected", "Accept pairing\nand allow\nnotifications");
    if (state == 2) displayText(0x07E0, "Ready", "Open Maps Nav\nin Bluefy");
    return;
  }
  bool roll = clockUp && !music && !force && (t.tm_min != shownTime.tm_min || t.tm_hour != shownTime.tm_hour);
  beginScreen();
  if (music) drawMusic(t); else drawClock(t, state == 2);
  int dx = (t.tm_min % 5 - 2) * 2, dy = (t.tm_min / 5 % 5 - 2) * 2;
  shiftCanvas(dx, dy);
  for (int i = 0; i < laneCount; i++) { lanes[i].x += dx; lanes[i].y += dy; }
  canvas.setTextWrap(true);
  if (!music) {
    colonX += dx; shiftX = dx; shiftY = dy;
    clockUp = true;
  }
  if (roll) rollClock(shownTime, t);
  else present(music ? "music|" + songTitle : String("clock"), music ? From::RIGHT : From::BOTTOM);
  shownTime = t;
}
