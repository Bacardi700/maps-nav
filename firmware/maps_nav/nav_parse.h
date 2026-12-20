// Turns the text of a navigation notification into a manoeuvre, a distance and
// a street name. Plain C++, so it can be tested on a computer. English only.
// If no manoeuvre is recognised the type stays UNKNOWN: never guess an arrow.
#pragma once
#include <ctype.h>
#include <string>
#include <vector>

enum class Turn { UNKNOWN, STRAIGHT, LEFT, RIGHT, SLIGHT_LEFT, SLIGHT_RIGHT, SHARP_LEFT, SHARP_RIGHT,
                  UTURN_LEFT, UTURN_RIGHT, ROUNDABOUT, MERGE, EXIT, ARRIVE };

struct NavStep {
  Turn turn = Turn::UNKNOWN;
  int exitNumber = 0;       // roundabouts only, 0 = not given
  std::string distance;     // "200 m"
  std::string road;         // "MG Road"
  std::string eta;          // "12 min - 4.5 km - 10:32"
  std::string instruction;  // the line the turn came from
};

// The screen fonts are ASCII only.
static std::string navAscii(const std::string &in) {
  std::string out;
  for (size_t i = 0; i < in.size();) {
    unsigned char c = in[i];
    if (c < 0x80) { out += char(c); i++; continue; }
    size_t n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
    std::string ch = in.substr(i, n);
    i += n;
    if (c == 0xC3 && ch.size() == 2) {  // accented Latin letters
      out += "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"[(unsigned char)ch[1] & 0x3F];
      continue;
    }
    if (ch == "\xC2\xA0" || ch == "\xE2\x80\xAF" || ch == "\xE2\x80\x89") out += ' ';
    else if (ch == "\xC2\xB7" || ch == "\xE2\x80\xA2" || ch == "\xE2\x80\x93" || ch == "\xE2\x80\x94") out += '-';
    else if (ch == "\xE2\x80\x99") out += '\'';
    else if (ch == "\xE2\x80\x8E" || ch == "\xE2\x80\x8F") {}  // direction marks
    else out += '?';
  }
  return out;
}

static std::string navLower(std::string s) {
  for (char &c : s) c = tolower((unsigned char)c);
  return s;
}

static std::string navTrim(const std::string &s) {
  size_t a = s.find_first_not_of(" ,.-\t\r"), b = s.find_last_not_of(" ,.-\t\r");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// Position of a whole word or phrase, or npos.
static size_t navFind(const std::string &s, const std::string &w, size_t from = 0) {
  for (size_t p = s.find(w, from); p != std::string::npos; p = s.find(w, p + 1)) {
    bool l = p == 0 || !isalnum((unsigned char)s[p - 1]);
    bool r = p + w.size() >= s.size() || !isalnum((unsigned char)s[p + w.size()]);
    if (l && r) return p;
  }
  return std::string::npos;
}

static bool navHas(const std::string &s, const char *w) { return navFind(s, w) != std::string::npos; }

// Finds the first "200 m", "1.2 km", "500 ft", "0.3 miles"...
static std::string navDistance(const std::string &line) {
  static const struct { const char *word, *unit; } UNITS[] = {
    {"kilometers", "km"}, {"kilometres", "km"}, {"kilometer", "km"}, {"kilometre", "km"}, {"km", "km"},
    {"meters", "m"}, {"metres", "m"}, {"miles", "mi"}, {"mile", "mi"}, {"mi", "mi"},
    {"feet", "ft"}, {"ft", "ft"}, {"yards", "yd"}, {"yd", "yd"}, {"m", "m"}};
  std::string s = navLower(line);
  for (size_t i = 0; i < s.size(); i++) {
    if (!isdigit((unsigned char)s[i]) || (i && (isalnum((unsigned char)s[i - 1]) || s[i - 1] == '.'))) continue;
    size_t e = i;
    while (e < s.size() && (isdigit((unsigned char)s[e]) || ((s[e] == '.' || s[e] == ',') && e + 1 < s.size() && isdigit((unsigned char)s[e + 1])))) e++;
    size_t u = e;
    while (u < s.size() && s[u] == ' ') u++;
    for (auto &k : UNITS)
      if (navFind(s.substr(u), k.word) == 0) return s.substr(i, e - i) + " " + k.unit;
    i = e;
  }
  return "";
}

// Trip summary such as "12 min - 4.5 km - 10:32 ETA", not an instruction.
static bool navIsEta(const std::string &low) {
  for (const char *w : {"min", "mins", "hr", "hrs", "eta"}) if (navHas(low, w)) return true;
  for (size_t i = 1; i + 2 < low.size(); i++)
    if (low[i] == ':' && isdigit((unsigned char)low[i - 1]) && isdigit((unsigned char)low[i + 1]) && isdigit((unsigned char)low[i + 2])) return true;
  return false;
}

static Turn navTurn(const std::string &low, size_t end) {
  std::string s = low.substr(0, end);
  if (navHas(s, "roundabout") || navHas(s, "traffic circle") || navHas(s, "rotary")) return Turn::ROUNDABOUT;
  static const struct { const char *phrase; Turn turn; } RULES[] = {
    {"sharp left", Turn::SHARP_LEFT}, {"sharp right", Turn::SHARP_RIGHT},
    {"slight left", Turn::SLIGHT_LEFT}, {"slight right", Turn::SLIGHT_RIGHT},
    {"slightly left", Turn::SLIGHT_LEFT}, {"slightly right", Turn::SLIGHT_RIGHT},
    {"keep left", Turn::SLIGHT_LEFT}, {"keep right", Turn::SLIGHT_RIGHT},
    {"bear left", Turn::SLIGHT_LEFT}, {"bear right", Turn::SLIGHT_RIGHT},
    {"stay left", Turn::SLIGHT_LEFT}, {"stay right", Turn::SLIGHT_RIGHT},
    {"turn left", Turn::LEFT}, {"turn right", Turn::RIGHT},
    {"left turn", Turn::LEFT}, {"right turn", Turn::RIGHT},
    {"u-turn", Turn::UTURN_RIGHT}, {"u turn", Turn::UTURN_RIGHT}, {"uturn", Turn::UTURN_RIGHT},
    {"merge", Turn::MERGE}, {"take the ramp", Turn::EXIT}, {"take the exit", Turn::EXIT},
    {"take exit", Turn::EXIT}, {"exit", Turn::EXIT},
    {"arrived", Turn::ARRIVE}, {"destination", Turn::ARRIVE},
    {"go straight", Turn::STRAIGHT}, {"continue", Turn::STRAIGHT}, {"straight", Turn::STRAIGHT}, {"head", Turn::STRAIGHT}};
  size_t best = std::string::npos;
  Turn t = Turn::UNKNOWN;
  for (auto &r : RULES) {  // the earliest instruction is the next one
    size_t p = navFind(s, r.phrase);
    if (p < best) { best = p; t = r.turn; }
  }
  bool left = navHas(s, "left"), right = navHas(s, "right");
  // Left-hand traffic (India, UK) makes U-turns to the right.
  if (t == Turn::UTURN_RIGHT && left && !right) t = Turn::UTURN_LEFT;
  if (t == Turn::EXIT && left != right) t = left ? Turn::SLIGHT_LEFT : Turn::SLIGHT_RIGHT;
  if (t == Turn::UNKNOWN && left != right && s.size() < 16) t = left ? Turn::LEFT : Turn::RIGHT;
  return t;
}

static int navExitNumber(const std::string &low) {
  static const char *WORDS[] = {"first", "second", "third", "fourth", "fifth", "sixth"};
  for (int i = 0; i < 6; i++) if (navHas(low, WORDS[i])) return i + 1;
  for (size_t i = 0; i + 2 < low.size(); i++) {
    std::string suf = low.substr(i + 1, 2);
    if (isdigit((unsigned char)low[i]) && (i == 0 || !isalnum((unsigned char)low[i - 1])) &&
        (suf == "st" || suf == "nd" || suf == "rd" || suf == "th")) return low[i] - '0';
  }
  return 0;
}

static NavStep navParse(const std::string &title, const std::string &subtitle, const std::string &message) {
  NavStep step;
  std::vector<std::string> other;
  std::string all = navAscii(title + "\n" + subtitle + "\n" + message) + "\n";
  for (size_t a = 0, b; (b = all.find('\n', a)) != std::string::npos; a = b + 1) {
    std::string line = navTrim(all.substr(a, b - a)), low = navLower(line);
    if (line.empty()) continue;

    // Everything after "onto", "on" or "toward" is a name, never a direction.
    size_t cut = std::string::npos, nameAt = 0;
    for (const char *w : {"onto", "on", "towards", "toward"}) {
      size_t p = navFind(low, w);
      if (p < cut && low.compare(p, 6, "on the") != 0) { cut = p; nameAt = p + std::string(w).size(); }
    }
    Turn t = navIsEta(low) && !navHas(low, "turn") ? Turn::UNKNOWN : navTurn(low, cut);
    if (t != Turn::UNKNOWN && step.turn == Turn::UNKNOWN) {
      step.turn = t;
      step.instruction = line;
      if (t == Turn::ROUNDABOUT) step.exitNumber = navExitNumber(low.substr(0, cut));
      if (cut != std::string::npos) {
        size_t stop = low.size();
        for (const char *w : {", then", " then ", " and then ", ". "}) stop = std::min(stop, low.find(w, nameAt));
        for (size_t p = low.find(" for ", nameAt); p != std::string::npos; p = low.find(" for ", p + 1))
          if (isdigit((unsigned char)low[p + 5])) { stop = std::min(stop, p); break; }
        step.road = navTrim(line.substr(nameAt, stop - nameAt));
        if (step.distance.empty() && stop < line.size()) step.distance = navDistance(line.substr(stop));
      }
      if (step.distance.empty()) step.distance = navDistance(line.substr(0, cut));
    } else if (navIsEta(low)) {
      if (step.eta.empty()) step.eta = line;
    } else {
      std::string d = navDistance(line);
      if (!d.empty() && step.distance.empty()) step.distance = d;
      if (d.empty()) other.push_back(line);
    }
  }
  if (step.road.empty() && step.turn != Turn::UNKNOWN)
    for (auto &o : other) if (navLower(o).find("maps") == std::string::npos) {
      step.road = navLower(o).compare(0, 3, "at ") == 0 ? o.substr(3) : o;
      break;
    }
  return step;
}

// A short plain label for the icon.
static std::string navLabel(const NavStep &s) {
  std::string low = navLower(s.instruction);
  bool leaving = navHas(low, "exit") || navHas(low, "ramp"), keep = navHas(low, "keep") || navHas(low, "fork");
  switch (s.turn) {
    case Turn::LEFT: return "Turn left";
    case Turn::RIGHT: return "Turn right";
    case Turn::SLIGHT_LEFT: return leaving ? "Exit left" : keep ? "Keep left" : "Slight left";
    case Turn::SLIGHT_RIGHT: return leaving ? "Exit right" : keep ? "Keep right" : "Slight right";
    case Turn::SHARP_LEFT: return "Sharp left";
    case Turn::SHARP_RIGHT: return "Sharp right";
    case Turn::UTURN_LEFT: case Turn::UTURN_RIGHT: return "U-turn";
    case Turn::ROUNDABOUT: {
      static const char *SUF[] = {"th", "st", "nd", "rd"};
      return s.exitNumber ? "Take " + std::to_string(s.exitNumber) + SUF[s.exitNumber < 4 ? s.exitNumber : 0] + " exit" : "Roundabout";
    }
    case Turn::MERGE: return "Merge";
    case Turn::EXIT: return "Take exit";
    case Turn::STRAIGHT: return "Go straight";
    case Turn::ARRIVE: return s.distance.empty() ? "Arrived" : "Destination";
    case Turn::UNKNOWN: break;
  }
  return "";
}
