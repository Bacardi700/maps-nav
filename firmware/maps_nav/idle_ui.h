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
  if (timeKnown) drawLine(clockText(t), SMOOTH_SMALL, C_GREY, X, W, 26, false);
  drawWeather(SMOOTH_SMALL, C_GREY, X + W, 26);
  canvas.fillCircle(32, 112, 12, C_ICON);  // a music note
  canvas.fillCircle(74, 103, 12, C_ICON);
  canvas.fillRect(38, 60, 7, 52, C_ICON);
  canvas.fillRect(80, 51, 7, 52, C_ICON);
  canvas.fillTriangle(38, 60, 86, 51, 86, 65, C_ICON);
  canvas.fillTriangle(38, 60, 86, 65, 38, 74, C_ICON);
  if (!songTitle.length()) {
    drawLine("No music playing", SMOOTH_MID, C_GREY, X, W, 90, false);
    return;
  }
  drawLine(songTitle, SMOOTH_TEXT, C_TEXT, X, W, 64, false);
  drawLine(songArtist, SMOOTH_MID, 0xFFE0, X, W, 95, false);
  drawLine(songAlbum, SMOOTH_SMALL, C_GREY, X, W, 121, false);
  drawLine(playing ? playerName : String("Paused"), SMOOTH_SMALL, C_ROAD, X, W, 152, false);
}

static void drawClock(const struct tm &t, bool phone) {
  char h[4], m[4], b[24];
  snprintf(h, sizeof(h), "%d", (t.tm_hour + 11) % 12 + 1);
  snprintf(m, sizeof(m), "%02d", t.tm_min);
  setText(SMOOTH_BIG, C_TEXT);
  int wide = textWidth(h), x = (LCD_W - wide - 22 - textWidth(m)) / 2;
  drawText(h, x, 102);
  canvas.fillCircle(x + wide + 10, 50, 7, C_GREY);
  canvas.fillCircle(x + wide + 10, 84, 7, C_GREY);
  setText(SMOOTH_BIG, C_ICON);
  drawText(m, x + wide + 22, 102);
  strftime(b, sizeof(b), "%a %d %b", &t);
  setText(SMOOTH_TEXT, C_GREY);
  String half = t.tm_hour < 12 ? "AM" : "PM";
  int gap = 14, w1 = textWidth(half), w3 = weatherFresh() ? gap + weatherWidth() : 0;
  x = (LCD_W - w1 - gap - textWidth(b) - w3) / 2;
  drawWeather(SMOOTH_TEXT, C_ICON, x + w1 + gap + textWidth(b) + w3, 138);
  setText(SMOOTH_TEXT, C_GREY);
  drawText(half, x, 138);
  setText(SMOOTH_TEXT, 0xFFE0);
  drawText(b, x + w1 + gap, 138);
  if (!phone) drawLine("iPhone not connected", SMOOTH_SMALL, C_ROAD, 4, LCD_W - 8, 161);
  else if (playing && songTitle.length()) {
    canvas.fillCircle(14, 160, 4, C_ICON);  // a small note
    canvas.fillRect(16, 146, 2, 14, C_ICON);
    canvas.fillTriangle(17, 146, 23, 151, 17, 152, C_ICON);
    drawLine(songLine(), SMOOTH_SMALL, C_GREY, 30, LCD_W - 40, 163, false);
  }
}

// During a trip a new song takes the place of the trip summary for a moment.
static bool drawSongRow() {
  if (!songIsNew()) return false;
  drawLine(songLine(), SMOOTH_SMALL, C_ICON, 4, LCD_W - 8, 167);
  return true;
}

// ---------- Welcome ----------
// Weather comes from the Maps Nav page and is kept for the next start. The board cannot tell
// how old it is at start-up, so the time it was taken is always shown with it.
static const uint32_t WELCOME_MS = 6000;
static uint32_t welcomeUntil = 0;

static bool welcoming() { return welcomeUntil && (int32_t)(welcomeUntil - millis()) > 0; }

// "temperature\nsky\nwhen", for example "23\ncloudy\n7:45 PM, 20 Dec".
static bool setWeather(const String &s) {
  int a = s.indexOf('\n'), b = s.indexOf('\n', a + 1);
  if (a < 1 || b < 0) return false;
  weatherTemp = s.substring(0, a);
  weatherSky = asciiText(s.c_str() + a + 1, b - a - 1);
  weatherTaken = asciiText(s.c_str() + b + 1, s.length() - b - 1);
  return true;
}

static void drawWelcome() {
  beginScreen();
  drawSmooth("Hi " OWNER ",", SMOOTH_HUGE, C_TEXT, 46);
  if (weatherTemp.length()) {
    drawSmooth("the weather is", SMOOTH_MID, C_GREY, 78);
    setText(SMOOTH_TEXT, 0xFFE0);
    int sky = textWidth(weatherSky);
    setText(SMOOTH_HUGE, C_ICON);
    int number = textWidth(weatherTemp), temp = number + 14 + textWidth("C") + 14;
    sky = min(sky, LCD_W - 8 - temp);
    int x = (LCD_W - temp - sky) / 2;
    drawText(weatherTemp, x, 124);
    canvas.fillCircle(x + number + 6, 97, 5, C_ICON);  // the degree sign
    canvas.fillCircle(x + number + 6, 97, 2, 0x0000);
    drawText("C", x + number + 14, 124);
    drawLine(weatherSky, SMOOTH_TEXT, 0xFFE0, x + temp, sky, 122, false);
    drawLine("at " + weatherTaken, SMOOTH_SMALL, C_ROAD, 4, LCD_W - 8, 158);
  } else {
    drawSmooth("welcome back", SMOOTH_TEXT, C_ICON, 92);
    drawSmooth("Open Maps Nav in Bluefy for the weather", SMOOTH_SMALL, C_ROAD, 140);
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
    if (from < 0 || from >= LCD_H) { memset(to, 0, LCD_W * 2); return; }
    memmove(to + max(dx, 0), p + from * LCD_W + max(-dx, 0), (LCD_W - abs(dx)) * 2);
    memset(dx >= 0 ? to : to + LCD_W + dx, 0, abs(dx) * 2);
  };
  if (dy > 0) for (int y = LCD_H - 1; y >= 0; y--) row(y);
  else for (int y = 0; y < LCD_H; y++) row(y);
}

// Redraws only when something visible changed.
static void updateIdle(int state, bool force) {
  static String last;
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
    if (state == 0) displayText(0xFFE0, "Waiting", "On your iPhone:\nSettings >\nBluetooth >\nMapsNav");
    if (state == 1) displayText(0xFD20, "Connected", "Accept pairing\nand allow\nnotifications");
    if (state == 2) displayText(0x07E0, "Ready", "Open Maps Nav\nin Bluefy");
    return;
  }
  beginScreen();
  if (music) drawMusic(t); else drawClock(t, state == 2);
  int dx = (t.tm_min % 5 - 2) * 2, dy = (t.tm_min / 5 % 5 - 2) * 2;
  shiftCanvas(dx, dy);
  for (int i = 0; i < laneCount; i++) { lanes[i].x += dx; lanes[i].y += dy; }
  canvas.setTextWrap(true);
  present(music ? "music|" + songTitle : String("clock"), music ? From::RIGHT : From::BOTTOM);
}
