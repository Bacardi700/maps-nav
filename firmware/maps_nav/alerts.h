// Calls and messages from the iPhone. Full screen normally; during a trip only a
// strip at the bottom with the app and sender, so directions stay visible.
// The text is shown, never saved or printed.
#pragma once
#include "nav_ui.h"

static const bool SHOW_MESSAGE_TEXT = true;  // false: show only the app and sender
static const uint32_t MESSAGE_MS = 15000, CALL_MS = 60000, READ_MAX_MS = 45000;
enum { CAT_INCOMING_CALL = 1, CAT_MISSED_CALL = 2 };  // categories set by the iPhone
enum class Icon { CHAT, MAIL, TEAMS, CALL, MISSED };

struct AlertApp { const char *id, *name; Icon icon; uint16_t color; };
static const AlertApp ALERT_APPS[] = {
  {"com.apple.MobileSMS", "Messages", Icon::CHAT, 0x3D0A},
  {"net.whatsapp.WhatsApp", "WhatsApp", Icon::CHAT, 0x03E8},
  {"net.whatsapp.WhatsAppSMB", "WhatsApp", Icon::CHAT, 0x03E8},
  {"com.microsoft.Office.Outlook", "Outlook", Icon::MAIL, 0x0B77},
  {"com.microsoft.skype.teams", "Teams", Icon::TEAMS, 0x5AF8},
  {"com.apple.mobilephone", "Phone", Icon::CALL, 0x0480},
  {"com.apple.facetime", "FaceTime", Icon::CALL, 0x0480}};

static struct {
  bool on = false, drawn = false;
  uint32_t uid = 0, at = 0, readMs = 0;  // readMs: long enough for all the text to pass
  Icon icon;
  uint16_t color;
  String app, who, text;
} alert;

static const AlertApp *alertApp(const String &id) {
  for (const AlertApp &a : ALERT_APPS) if (id == a.id) return &a;
  return nullptr;
}
static bool isCall(uint8_t category) { return category == CAT_INCOMING_CALL || category == CAT_MISSED_CALL; }
static bool wantsAlert(const String &id, uint8_t category) { return isCall(category) || alertApp(id); }

// The screen fonts are Latin only: straighten quotes, fold accents, drop emoji and other scripts.
static String alertText(const String &in) {
  std::string keep;
  bool dropped = false;
  for (size_t i = 0; i < in.length();) {
    unsigned char c = in[i];
    size_t n = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
    std::string ch(in.c_str() + i, min(n, (size_t)in.length() - i));
    i += n;
    if (ch == "\n" || ch == "\r") keep += ' ';
    else if (ch == "\xE2\x80\x9C" || ch == "\xE2\x80\x9D") keep += '"';
    else if (ch == "\xE2\x80\x98") keep += '\'';
    else if (ch == "\xE2\x80\xA6") keep += "...";
    else if (n == 1 || c == 0xC3 || navAscii(ch) != "?") keep += navAscii(ch);
    else dropped = true;
  }
  String out = keep.c_str();
  while (out.indexOf("  ") >= 0) out.replace("  ", " ");
  out.trim();
  return !out.length() && dropped ? String("(see your iPhone)") : out;
}

static void setAlert(uint32_t uid, uint8_t category, const String &id, const String &title, const String &subtitle, const String &message) {
  const AlertApp *a = alertApp(id);
  if (alert.on && alert.icon == Icon::CALL && category != CAT_INCOMING_CALL && alert.uid != uid) return;  // ringing comes first
  alert.on = true;
  alert.drawn = false;
  alert.uid = uid;
  alert.at = millis();
  alert.app = a ? a->name : "Call";
  alert.who = alertText(title);
  if (alert.who == "(see your iPhone)") alert.who = isCall(category) ? "See your iPhone" : "New message";
  alert.text = SHOW_MESSAGE_TEXT ? alertText(subtitle.length() ? subtitle + ": " + message : message) : String("");
  alert.icon = category == CAT_INCOMING_CALL ? Icon::CALL : category == CAT_MISSED_CALL || (a && a->icon == Icon::CALL) ? Icon::MISSED : a->icon;
  alert.color = alert.icon == Icon::MISSED ? 0xC000 : a ? a->color : 0x0480;
  if (alert.icon == Icon::CALL) alert.text = "Incoming call";
  if (alert.icon == Icon::MISSED && category == CAT_MISSED_CALL) alert.text = "Missed call";
  setText(SMOOTH_TEXT, look.text);
  int width = textWidth(alert.text);
  alert.readMs = width <= LCD_W - 8 ? MESSAGE_MS : constrain(SLIDE_REST + (uint32_t)width * 1000 / SLIDE_SPEED + 2000, MESSAGE_MS, READ_MAX_MS);
}

static void drawAlert() {
  beginScreen();
  static const char *const SHAPES[] = {"B", "C", "D", "E", "F"};  // same order as Icon
  for (auto &layer : {std::make_pair("A", alert.color), std::make_pair(SHAPES[(int)alert.icon], WHITE)}) {
    setText(SMOOTH_ICONS, layer.second);
    drawText(layer.first, 54, 58);
  }
  bool call = alert.icon == Icon::CALL || alert.icon == Icon::MISSED;
  drawWeather(SMOOTH_SMALL, look.grey, LCD_W - 6, 18);
  drawLine(alert.app, SMOOTH_SMALL, look.grey, 108, 208, 40, false);
  drawLine(alert.who, SMOOTH_TEXT, look.text, 108, 208, 74, false);
  drawLine(alert.text, SMOOTH_TEXT, call ? alert.icon == Icon::CALL ? look.green : look.red : look.name, 4, LCD_W - 8, 142);
  canvas.setTextWrap(true);
  present("alert|" + String(alert.at), From::TOP);
}

// During a trip the alert takes the place of the trip summary on the bottom row.
static bool drawAlertStrip() {
  if (!alert.on) return false;
  canvas.fillRect(0, 151, LCD_W, LCD_H - 151, alert.color);
  String head = alert.icon == Icon::CALL ? String("Incoming call") : alert.icon == Icon::MISSED ? String("Missed call") : alert.app;
  drawLine(head + ": " + alert.who, SMOOTH_SMALL, WHITE, 4, LCD_W - 8, 167, true, alert.color);
  return true;
}
