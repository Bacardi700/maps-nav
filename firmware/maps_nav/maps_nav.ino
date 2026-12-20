// Maps Nav: turn-by-turn directions from an iPhone. Reads Google Maps
// notifications over Bluetooth LE using ANCS (Apple Notification Center
// Service) and shows them as an icon, distance and street name.
// The Maps Nav web page or iPhone app can also send live directions; those take
// priority. With no directions it shows the song that is playing, or else a clock.
//
// Calls, Messages, WhatsApp, Outlook and Teams alerts are shown too (alerts.h).
//
// BOOT button: dismiss an alert, or switch between the clock and the music screen.
// Serial: "next" shows the next example, "boot" acts like the button,
// "nav title|subtitle|message" shows a step, "shot" dumps the screen,
// "alert app.id|category|sender|text" shows an alert, "alertoff" clears it,
// "log" prints the recorded navigation alerts, "clearlog" erases them.
//
// Board: ESP32-C6, core esp32 3.3.x, "USB CDC On Boot: Enabled". Library: Adafruit GFX.
// Text is printed only for navigation apps, never for messages or calls.

#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <host/ble_hs.h>
#include <host/ble_hs_pvcy.h>
#include <host/util/util.h>
#include <services/gap/ble_svc_gap.h>
#include <services/gatt/ble_svc_gatt.h>
#include "display.h"
#include "nav_ui.h"
#include "idle_ui.h"
#include "alerts.h"

extern "C" void ble_store_config_init(void);
extern "C" int ble_hs_pvcy_add_entry(const uint8_t *addr, uint8_t addrType, const uint8_t *irk);

static const char *DEVICE_NAME = "MapsNav";

// UUID bytes are little-endian.
static const ble_uuid128_t ANCS_SVC = BLE_UUID128_INIT(  // 7905F431-B5CE-4E99-A40F-4B1E122D00D0
  0xD0, 0x00, 0x2D, 0x12, 0x1E, 0x4B, 0x0F, 0xA4, 0x99, 0x4E, 0xCE, 0xB5, 0x31, 0xF4, 0x05, 0x79);
static const ble_uuid128_t CHR_NOTIF = BLE_UUID128_INIT(  // 9FBF120D-6301-42D9-8C58-25E699A21DBD
  0xBD, 0x1D, 0xA2, 0x99, 0xE6, 0x25, 0x58, 0x8C, 0xD9, 0x42, 0x01, 0x63, 0x0D, 0x12, 0xBF, 0x9F);
static const ble_uuid128_t CHR_CONTROL = BLE_UUID128_INIT(  // 69D1D8F3-45E1-49A8-9821-9BBDFDAAD9D9
  0xD9, 0xD9, 0xAA, 0xFD, 0xBD, 0x9B, 0x21, 0x98, 0xA8, 0x49, 0xE1, 0x45, 0xF3, 0xD8, 0xD1, 0x69);
static const ble_uuid128_t CHR_DATA = BLE_UUID128_INIT(  // 22EAC6E9-24D6-4BB5-BE44-B36ACE7C7BFB
  0xFB, 0x7B, 0x7C, 0xCE, 0x6A, 0xB3, 0x44, 0xBE, 0xB5, 0x4B, 0xD6, 0x24, 0xE9, 0xC6, 0xEA, 0x22);

// Our own service, written to by the MapsNav iPhone app (BoardLink.swift).
static const ble_uuid128_t APP_SVC = BLE_UUID128_INIT(  // 6E1A0001-5C3B-4D8E-9A57-4D6170734E76
  0x76, 0x4E, 0x73, 0x70, 0x61, 0x4D, 0x57, 0x9A, 0x8E, 0x4D, 0x3B, 0x5C, 0x01, 0x00, 0x1A, 0x6E);
static const ble_uuid128_t APP_CHR = BLE_UUID128_INIT(  // 6E1A0002-5C3B-4D8E-9A57-4D6170734E76
  0x76, 0x4E, 0x73, 0x70, 0x61, 0x4D, 0x57, 0x9A, 0x8E, 0x4D, 0x3B, 0x5C, 0x02, 0x00, 0x1A, 0x6E);

enum { ATTR_APP = 0, ATTR_TITLE = 1, ATTR_SUBTITLE = 2, ATTR_MESSAGE = 3 };
enum { EVT_ADDED = 0, EVT_MODIFIED = 1, EVT_REMOVED = 2 };

struct NotifEvent { uint8_t event; uint32_t uid; bool old; uint8_t category; };  // old: already on the phone when we connected
struct DataChunk { uint16_t len; uint8_t bytes[256]; };

static QueueHandle_t notifQ, dataQ, appQ;
static Preferences prefs;
static uint8_t ownAddrType;
static volatile uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
static volatile bool encrypted = false, ready = false, finding = false;
static volatile uint32_t session = 0, findAfter = 0;
static volatile uint32_t liveEvents = 0;  // anything added, changed or cleared since connecting
static uint16_t svcEnd, hNotif, hControl, hData, notifCccd, dataCccd;

// Stops the core from releasing the Bluetooth memory at boot.
extern "C" bool btInUse() { return true; }

static int gapEvent(struct ble_gap_event *ev, void *);

// ---------- Saving the pairing ----------
// This core's NimBLE build keeps bonds in RAM only, so mirror one to flash.
static ble_store_write_fn *ramWrite;

static int storeWrite(int type, const union ble_store_value *val) {
  int rc = ramWrite(type, val);
  if (rc == 0 && type == BLE_STORE_OBJ_TYPE_OUR_SEC) prefs.putBytes("our", &val->sec, sizeof(val->sec));
  if (rc == 0 && type == BLE_STORE_OBJ_TYPE_PEER_SEC) prefs.putBytes("peer", &val->sec, sizeof(val->sec));
  return rc;
}

static void restoreBond() {
  union ble_store_value our = {}, peer = {};
  if (prefs.getBytesLength("our") != sizeof(our.sec) || prefs.getBytesLength("peer") != sizeof(peer.sec)) {
    Serial.println("[ble] no saved pairing");
    return;
  }
  prefs.getBytes("our", &our.sec, sizeof(our.sec));
  prefs.getBytes("peer", &peer.sec, sizeof(peer.sec));
  ramWrite(BLE_STORE_OBJ_TYPE_OUR_SEC, &our);
  ramWrite(BLE_STORE_OBJ_TYPE_PEER_SEC, &peer);
  if (peer.sec.irk_present)  // lets us recognise the iPhone's rotating address
    ble_hs_pvcy_add_entry(peer.sec.peer_addr.val, peer.sec.peer_addr.type, peer.sec.irk);
  Serial.println("[ble] restored saved pairing");
}

// ---------- Directions from the iPhone app ----------
static int onAppWrite(uint16_t, uint16_t, struct ble_gatt_access_ctxt *ctx, void *) {
  static DataChunk msg;
  uint16_t len = 0;
  if (ctx->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
  if (ble_hs_mbuf_to_flat(ctx->om, msg.bytes, sizeof(msg.bytes), &len) != 0) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
  msg.len = len;
  xQueueOverwrite(appQ, &msg);  // only the newest update matters
  return 0;
}

static const struct ble_gatt_svc_def *appServices() {
  static struct ble_gatt_chr_def chrs[2] = {};
  static struct ble_gatt_svc_def svcs[2] = {};
  chrs[0].uuid = &APP_CHR.u;
  chrs[0].access_cb = onAppWrite;
  chrs[0].flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC;  // paired phones only
  svcs[0].type = BLE_GATT_SVC_TYPE_PRIMARY;
  svcs[0].uuid = &APP_SVC.u;
  svcs[0].characteristics = chrs;
  return svcs;
}

// ---------- Advertising ----------
static void advertise() {
  if (ble_gap_adv_active()) return;
  struct ble_hs_adv_fields f = {};
  f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
  f.sol_uuids128 = &ANCS_SVC;  // makes iOS list us in Settings > Bluetooth
  f.sol_num_uuids128 = 1;
  f.name = (const uint8_t *)DEVICE_NAME;
  f.name_len = strlen(DEVICE_NAME);
  f.name_is_complete = 1;
  int rc = ble_gap_adv_set_fields(&f);
  struct ble_hs_adv_fields more = {};  // lets the app find us
  more.uuids128 = &APP_SVC;
  more.num_uuids128 = 1;
  more.uuids128_is_complete = 1;
  if (rc == 0) rc = ble_gap_adv_rsp_set_fields(&more);
  struct ble_gap_adv_params p = {};
  p.conn_mode = BLE_GAP_CONN_MODE_UND;
  p.disc_mode = BLE_GAP_DISC_MODE_GEN;
  // Slower once the iPhone is linked: constant advertising wastes power as heat.
  bool linked = conn != BLE_HS_CONN_HANDLE_NONE;
  p.itvl_min = linked ? 1600 : 244;  // 1 s or 152.5 ms
  p.itvl_max = linked ? 1636 : 260;
  if (rc == 0) rc = ble_gap_adv_start(ownAddrType, NULL, BLE_HS_FOREVER, &p, gapEvent, NULL);
  Serial.printf("[ble] advertising as \"%s\": %s (rc=%d)\n", DEVICE_NAME, rc ? "FAILED" : "ok", rc);
}

// ---------- Finding and subscribing to ANCS ----------
static void findFailed(const char *step, int rc) {
  Serial.printf("[ancs] %s failed (rc=%d), retrying\n", step, rc);
  finding = false;
  findAfter = millis() + 3000;
}

static int onNotifSubscribed(uint16_t, const struct ble_gatt_error *e, struct ble_gatt_attr *, void *) {
  if (e->status) { findFailed("subscribe notifications", e->status); return 0; }
  finding = false;
  ready = true;
  Serial.println("[ancs] READY");
  return 0;
}

static int onDataSubscribed(uint16_t c, const struct ble_gatt_error *e, struct ble_gatt_attr *, void *) {
  static const uint8_t on[2] = {1, 0};
  int rc = e->status;
  if (rc == 0) rc = ble_gattc_write_flat(c, notifCccd, on, 2, onNotifSubscribed, NULL);
  if (rc) findFailed("subscribe data", rc);
  return 0;
}

static int onDescriptor(uint16_t c, const struct ble_gatt_error *e, uint16_t chrHandle,
                        const struct ble_gatt_dsc *d, void *arg) {
  bool isData = arg != NULL;
  if (e->status == 0) {
    uint16_t &cccd = isData ? dataCccd : notifCccd;
    if (!cccd && ble_uuid_u16(&d->uuid.u) == BLE_GATT_DSC_CLT_CFG_UUID16) cccd = d->handle;
    return 0;
  }
  int rc = e->status;
  if (rc == BLE_HS_EDONE) {
    static const uint8_t on[2] = {1, 0};
    if (!isData) rc = ble_gattc_disc_all_dscs(c, hData, svcEnd, onDescriptor, (void *)1);
    else if (!notifCccd || !dataCccd) rc = BLE_HS_ENOENT;
    else rc = ble_gattc_write_flat(c, dataCccd, on, 2, onDataSubscribed, NULL);
  }
  if (rc) findFailed("descriptors", rc);
  return 0;
}

static int onCharacteristic(uint16_t c, const struct ble_gatt_error *e, const struct ble_gatt_chr *ch, void *) {
  if (e->status == 0) {
    if (!ble_uuid_cmp(&ch->uuid.u, &CHR_NOTIF.u)) hNotif = ch->val_handle;
    if (!ble_uuid_cmp(&ch->uuid.u, &CHR_CONTROL.u)) hControl = ch->val_handle;
    if (!ble_uuid_cmp(&ch->uuid.u, &CHR_DATA.u)) hData = ch->val_handle;
    return 0;
  }
  int rc = e->status;
  if (rc == BLE_HS_EDONE)
    rc = (hNotif && hControl && hData) ? ble_gattc_disc_all_dscs(c, hNotif, svcEnd, onDescriptor, NULL) : BLE_HS_ENOENT;
  if (rc) findFailed("characteristics", rc);
  return 0;
}

static int onService(uint16_t c, const struct ble_gatt_error *e, const struct ble_gatt_svc *s, void *) {
  static uint16_t start;
  if (e->status == 0) { start = s->start_handle; svcEnd = s->end_handle; return 0; }
  int rc = e->status;
  if (rc == BLE_HS_EDONE) {
    rc = svcEnd ? ble_gattc_disc_all_chrs(c, start, svcEnd, onCharacteristic, NULL) : BLE_HS_ENOENT;
  }
  if (rc) findFailed("find service (is Share System Notifications on?)", rc);
  return 0;
}

static void findAncs() {
  finding = true;
  svcEnd = hNotif = hControl = hData = notifCccd = dataCccd = 0;
  int rc = ble_gattc_disc_svc_by_uuid(conn, &ANCS_SVC.u, onService, NULL);
  if (rc) findFailed("start discovery", rc);
}

// ---------- Connection events ----------
static int gapEvent(struct ble_gap_event *ev, void *) {
  switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
      if (ev->connect.status) { advertise(); break; }
      if (conn != BLE_HS_CONN_HANDLE_NONE) { advertise(); break; }  // extra device: may only send directions
      conn = ev->connect.conn_handle;
      advertise();  // stay visible, so a browser can find us while the iPhone is linked
      Serial.println("[ble] connected, requesting pairing");
      ble_gattc_exchange_mtu(conn, NULL, NULL);
      ble_gap_security_initiate(conn);
      break;

    case BLE_GAP_EVENT_DISCONNECT:
      if (ev->disconnect.conn.conn_handle != conn) { advertise(); break; }
      Serial.printf("[ble] disconnected (reason=0x%x)\n", ev->disconnect.reason);
      conn = BLE_HS_CONN_HANDLE_NONE;
      encrypted = false;
      ready = false;
      finding = false;
      mediaReset();
      session = session + 1;
      advertise();
      break;

    case BLE_GAP_EVENT_ENC_CHANGE:
      if (ev->enc_change.conn_handle != conn) break;
      Serial.printf("[ble] encryption %s (status=%d)\n", ev->enc_change.status ? "FAILED" : "on", ev->enc_change.status);
      if (ev->enc_change.status == 0) { findAfter = millis() + 500; encrypted = true; }
      break;

    case BLE_GAP_EVENT_REPEAT_PAIRING: {  // the iPhone forgot us: drop the old bond
      struct ble_gap_conn_desc d;
      if (ble_gap_conn_find(ev->repeat_pairing.conn_handle, &d) == 0) ble_store_util_delete_peer(&d.peer_id_addr);
      return BLE_GAP_REPEAT_PAIRING_RETRY;
    }

    case BLE_GAP_EVENT_NOTIFY_RX: {
      uint16_t len = 0;
      if (ev->notify_rx.attr_handle == hData) {
        static DataChunk chunk;
        if (ble_hs_mbuf_to_flat(ev->notify_rx.om, chunk.bytes, sizeof(chunk.bytes), &len) == 0) {
          chunk.len = len;
          xQueueSend(dataQ, &chunk, 0);
        }
      } else if (hAms && ev->notify_rx.attr_handle == hAms) {
        onMediaNotify(ev->notify_rx.om);
      } else if (ev->notify_rx.attr_handle == hNotif) {
        uint8_t b[8];
        if (ble_hs_mbuf_to_flat(ev->notify_rx.om, b, sizeof(b), &len) == 0 && len == 8) {
          NotifEvent n = {b[0], 0, (b[1] & 4) != 0, b[2]};
          memcpy(&n.uid, b + 4, 4);
          if (!n.old || n.event == EVT_REMOVED) liveEvents = liveEvents + 1;
          if (xQueueSend(notifQ, &n, 0) != pdTRUE) {  // full: drop the oldest
            NotifEvent old;
            xQueueReceive(notifQ, &old, 0);
            xQueueSend(notifQ, &n, 0);
          }
        }
      }
      break;
    }
  }
  return 0;
}

// ---------- Reading notification text ----------
static bool busy = false, wantText = false;
static NotifEvent current;
static uint32_t requestedAt;
static String app;
static uint8_t buf[900];
static size_t bufLen;
static uint32_t otherApps = 0, newAlerts = 0, mapsAlerts = 0;
static String lastApp = "none yet";  // app name only, never its text
static int shown = -1;                // which status screen is up, -1 = redraw

static void request(bool text) {
  uint8_t r[16];
  size_t n = 0;
  r[n++] = 0;  // Get Notification Attributes
  memcpy(r + n, &current.uid, 4);
  n += 4;
  if (text) {
    for (uint8_t a : {ATTR_TITLE, ATTR_SUBTITLE, ATTR_MESSAGE}) { r[n++] = a; r[n++] = 200; r[n++] = 0; }
  } else {
    r[n++] = ATTR_APP;
  }
  wantText = text;
  bufLen = 0;
  requestedAt = millis();
  busy = ble_gattc_write_flat(conn, hControl, r, n, NULL, NULL) == 0;
}

static bool isNavApp(const String &id) { return id == "com.google.Maps" || id == "com.apple.Maps"; }

// Returns true once every requested attribute has fully arrived.
static bool parse(String out[4]) {
  if (bufLen < 5) return false;
  size_t p = 5;
  for (int want = wantText ? 3 : 1; want > 0; want--) {
    if (p + 3 > bufLen) return false;
    uint8_t id = buf[p];
    uint16_t len = buf[p + 1] | (buf[p + 2] << 8);
    p += 3;
    if (p + len > bufLen) return false;
    if (id < 4) out[id] = String((const char *)buf + p, len);
    p += len;
  }
  return true;
}

// Keeps navigation alerts in flash so a trip can be checked afterwards.
// Stays on the board; recording stops at 200 KB.
static void record(const char *event, const String &title, const String &subtitle, const String &message) {
  File f = LittleFS.open("/nav.log", "a");
  if (!f) { Serial.println("[log] cannot write"); return; }
  if (f.size() < 200000)
    f.printf("t=%lus %s [%s] [%s] [%s]\n", millis() / 1000, event, title.c_str(), subtitle.c_str(), message.c_str());
  f.close();
}

static void printLog() {
  File f = LittleFS.open("/nav.log", "r");
  Serial.println("LOG");
  while (f && f.available()) Serial.println(f.readStringUntil('\n'));
  Serial.println("ENDLOG");
}

static uint32_t navUid = 0, navRemovedAt = 0;  // the notification on screen

static NavStep lastStep;
static bool appActive = false;
static uint32_t arrivedAt = 0;  // 0 until the trip is over
static const uint32_t ARRIVED_MS = 20000;
static bool arrivedDone() { return arrivedAt && millis() - arrivedAt > ARRIVED_MS; }
static bool onTrip() { return (appActive || navUid) && !arrivedDone(); }

static void showStep(const String &title, const String &subtitle, const String &message) {
  NavStep s = navParse(title.c_str(), subtitle.c_str(), message.c_str());
  Serial.printf("  -> turn=%d exit=%d distance='%s' road='%s' eta='%s'\n", (int)s.turn, s.exitNumber,
                s.distance.c_str(), s.road.c_str(), s.eta.c_str());
  lastStep = s;
  if (s.turn != Turn::ARRIVE) arrivedAt = 0;
  else if (!arrivedAt) arrivedAt = millis() | 1;
  if (arrivedDone()) return;  // seen for long enough, the clock is back
  if (s.turn != Turn::UNKNOWN) drawNav(s);
  else displayText(look.green, "Maps", String(navAscii((title + "\n" + subtitle + "\n" + message).c_str()).c_str()));
}

// Message: "distance\ninstruction\ntrip summary", or empty to clear the screen.
static uint32_t appLast = 0;

static void handleApp(const DataChunk &m) {
  String t((const char *)m.bytes, m.len);
  if (t.startsWith("weather\n")) {
    static bool greeted = false;
    t.remove(0, 8);
    if (!setWeather(t)) return;
    weatherUndated = !timeKnown;
    if (timeKnown) weatherAt = phoneTime();
    if (prefs.getString("weather", "") != t) { prefs.putString("weather", t); prefs.putLong("weatherAt", weatherAt); }
    Serial.println("[weather] updated");
    if (!greeted && !onTrip() && !alert.on) drawWelcome();  // once per start, now that it is fresh
    greeted = true;
    return;
  }
  navUid = navRemovedAt = 0;
  appActive = m.len > 0;
  appLast = millis();
  if (!appActive) { arrivedAt = 0; shown = -1; return; }
  int a = t.indexOf('\n'), b = t.indexOf('\n', a + 1);
  if (a < 0 || b < 0) return;
  showStep(t.substring(0, a), t.substring(b + 1), t.substring(a + 1, b));
}

static void nextExample() {
  static const char *EX[][2] = {
    {"200 m", "Turn left onto MG Road"}, {"350 m", "Turn right onto Brigade Road"},
    {"1.2 km", "Slight left onto Hosur Road"}, {"600 m", "Keep right onto Residency Road"},
    {"80 m", "Sharp left onto Infantry Road"}, {"90 m", "Sharp right onto Church Street"},
    {"150 m", "Make a U-turn"}, {"400 m", "At the roundabout, take the 2nd exit onto Outer Ring Road"},
    {"2.5 km", "Continue straight on Old Airport Road"}, {"700 m", "Merge onto NH 44"},
    {"500 m", "Take the exit on the left onto Electronic City Flyover"}, {"You have arrived", "Destination is on the left"}};
  static size_t i = 0;
  showStep(EX[i][0], "Trip left: 4.5 km, 12 min", EX[i][1]);
  i = (i + 1) % (sizeof(EX) / sizeof(EX[0]));
}

static void handleSerial() {
  static String line;
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch != '\n') { if (line.length() < 400) line += ch; continue; }
    if (line == "next") nextExample();
    if (line == "boot" && alert.on) alert.on = false;
    else if (line == "boot" && !onTrip()) switchView();
    if (line == "log") printLog();
    if (line == "alertoff") alert.at = millis() - CALL_MS;
    if (line.startsWith("alert ")) {
      int a = line.indexOf('|'), b = line.indexOf('|', a + 1), d = line.indexOf('|', b + 1);
      String id = line.substring(6, a);
      uint8_t category = line.substring(a + 1, b).toInt();
      if (a > 0 && b > 0 && d > 0 && wantsAlert(id, category)) setAlert(0, category, id, line.substring(b + 1, d), "", line.substring(d + 1));
    }
    if (line.startsWith("music ")) {  // "music title|artist|album" for testing
      int a = line.indexOf('|'), b = line.indexOf('|', a + 1);
      songTitle = line.substring(6, a);
      songArtist = line.substring(a + 1, b);
      songAlbum = line.substring(b + 1);
      playerName = "YouTube Music";
      playing = true;
      newSong();
    }
    if (line.startsWith("roll") && clockUp) {  // "roll" plays the minute change, "roll 50" stops half way
      time_t now = phoneTime(), then = now - 60;
      struct tm a, b;
      localtime_r(&then, &a);
      localtime_r(&now, &b);
      if (line.length() > 5) { drawDigits(layOut(a), layOut(b), line.substring(5).toInt() / 100.f, shiftX, shiftY); lcdShow(); }
      else rollClock(a, b);
    }
    if (line.startsWith("look ")) lookPick = line == "look day" ? Pick::DAY : line == "look night" ? Pick::NIGHT : Pick::AUTO;  // or "look auto"
    if (line == "sun") Serial.printf("[look] sunrise %d:%02d, sunset %d:%02d\n", sunUp / 60, sunUp % 60, sunDown / 60, sunDown % 60);
    if (line == "musicoff") { playing = false; stoppedAt = millis() | 1; }
    if (line == "clearlog") Serial.println(LittleFS.remove("/nav.log") ? "[log] erased" : "[log] already empty");
    if (line == "testlog") record("test", "200 m", "", "Turn left onto MG Road");
    if (line == "shot") {
      Serial.println("SHOT");
      const uint8_t *p = (const uint8_t *)canvas.getBuffer();
      for (int y = 0; y < LCD_H; y++, p += LCD_W * 2) {  // row by row, top to bottom
        for (int x = 0; x < LCD_W * 2; x++) Serial.printf("%02x", p[x]);
        Serial.println();
      }
      Serial.println("ENDSHOT");
    }
    if (line.startsWith("app")) {  // "app 120 m|Turn left|12 min" acts like the iPhone app
      DataChunk m;
      line.replace('|', '\n');
      m.len = line.length() > 4 ? line.length() - 4 : 0;
      memcpy(m.bytes, line.c_str() + 4, min((size_t)m.len, sizeof(m.bytes)));
      if (m.len <= sizeof(m.bytes)) xQueueOverwrite(appQ, &m);
    }
    if (line.startsWith("nav ")) {
      int a = line.indexOf('|'), b = line.indexOf('|', a + 1);
      if (a > 0 && b > 0) showStep(line.substring(4, a), line.substring(a + 1, b), line.substring(b + 1));
    }
    line = "";
  }
}

static void handleData(const DataChunk &c) {
  if (!busy || bufLen + c.len > sizeof(buf)) return;
  memcpy(buf + bufLen, c.bytes, c.len);
  bufLen += c.len;
  if (bufLen >= 5 && memcmp(buf + 1, &current.uid, 4) != 0) { bufLen = 0; return; }  // stale reply
  String a[4];
  if (!parse(a)) return;
  busy = false;
  if (!wantText) {
    app = a[ATTR_APP];
    if (isNavApp(app)) { mapsAlerts++; request(true); }
    else {
      otherApps++;
      if (!current.old && current.event == EVT_ADDED && wantsAlert(app, current.category)) request(true);
    }
    if (!current.old) {
      newAlerts++;
      lastApp = app;
      Serial.printf("[alert] new from %s\n", app.c_str());
    }
    return;
  }
  if (!isNavApp(app)) {
    setAlert(current.uid, current.category, app, a[ATTR_TITLE], a[ATTR_SUBTITLE], a[ATTR_MESSAGE]);
    return;
  }
  Serial.printf("\n[nav] %s %s t=%lus\n  title:    %s\n  subtitle: %s\n  message:  %s\n", app.c_str(),
                current.event == EVT_ADDED ? "added" : "updated", millis() / 1000,
                a[ATTR_TITLE].c_str(), a[ATTR_SUBTITLE].c_str(), a[ATTR_MESSAGE].c_str());
  record(current.event == EVT_ADDED ? "added" : "updated", a[ATTR_TITLE], a[ATTR_SUBTITLE], a[ATTR_MESSAGE]);
  if (appActive) return;
  navUid = current.uid;
  navRemovedAt = 0;
  showStep(a[ATTR_TITLE], a[ATTR_SUBTITLE], a[ATTR_MESSAGE]);
}

// ---------- Startup ----------
static void onSync() {
  ble_hs_util_ensure_addr(0);
  ble_hs_id_infer_auto(0, &ownAddrType);
  restoreBond();
  advertise();
}

static void hostTask(void *) {
  nimble_port_run();
  nimble_port_freertos_deinit();
}

void setup() {
  setCpuFrequencyMhz(80);  // half speed is plenty, and runs cooler
  Serial.begin(115200);
  delay(1500);
  Serial.println("\nMaps Nav - display and iPhone notification test");
  pinMode(9, INPUT_PULLUP);
  displayBegin();
  prefs.begin("mapsnav");
  if (prefs.isKey("weather")) { setWeather(prefs.getString("weather")); weatherAt = prefs.getLong("weatherAt", 0); }
  drawWelcome();
  setLight(lightIdle(), true);
  notifQ = xQueueCreate(32, sizeof(NotifEvent));
  dataQ = xQueueCreate(8, sizeof(DataChunk));
  appQ = xQueueCreate(1, sizeof(DataChunk));
  mediaQ = xQueueCreate(12, sizeof(MediaItem));
  if (!LittleFS.begin(true)) Serial.println("[log] storage FAILED");
  else record("started", "", "", "");

  esp_err_t err = nimble_port_init();
  if (err != ESP_OK) { Serial.printf("[ble] init FAILED: %s\n", esp_err_to_name(err)); return; }
  ble_hs_cfg.sync_cb = onSync;
  ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
  ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
  ble_hs_cfg.sm_bonding = 1;
  ble_hs_cfg.sm_mitm = 0;
  ble_hs_cfg.sm_sc = 1;
  ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
  ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
  ble_svc_gap_init();
  ble_svc_gatt_init();
  int rc = ble_gatts_count_cfg(appServices());
  if (rc == 0) rc = ble_gatts_add_svcs(appServices());
  Serial.printf("[app] service %s (rc=%d)\n", rc ? "FAILED" : "ok", rc);
  ble_svc_gap_device_name_set(DEVICE_NAME);
  ble_store_config_init();
  ramWrite = ble_hs_cfg.store_write_cb;
  ble_hs_cfg.store_write_cb = storeWrite;
  nimble_port_freertos_init(hostTask);
}

void loop() {
  static uint32_t seenSession = 0, lastStatus = 0;
  static DataChunk c;
  if (seenSession != session) {  // connection dropped: forget work in progress
    seenSession = session;
    busy = false;
    appActive = playing = false;
    navUid = navRemovedAt = 0;
    alert.on = false;
    shown = -1;
    xQueueReset(notifQ);
    xQueueReset(dataQ);
  }
  if (encrypted && !ready && !finding && (int32_t)(millis() - findAfter) >= 0) findAncs();

  static uint32_t seenEvents = 0;
  if (seenEvents != liveEvents) {
    seenEvents = liveEvents;
    Serial.printf("[ancs] activity: %lu\n", (unsigned long)seenEvents);
  }
  int state = ready ? 2 : conn != BLE_HS_CONN_HANDLE_NONE ? 1 : 0;
  if (xQueueReceive(appQ, &c, 0) == pdTRUE) handleApp(c);
  if (appActive && millis() - appLast > 15000) {  // never leave an old direction up
    appActive = false;
    shown = -1;
  }
  static MediaItem item;
  while (xQueueReceive(mediaQ, &item, 0) == pdTRUE) handleMedia(item);
  static uint32_t timeAsked = 0;
  if (ready && !mediaBusy && !mediaReady && (int32_t)(millis() - mediaRetryAt) >= 0) findMedia(conn);
  if (ready && !mediaBusy && (!timeAsked || millis() - timeAsked > (timeKnown ? 1800000 : 10000))) {
    timeAsked = millis() | 1;
    readTime(conn);
  }
  bool trip = onTrip();
  if (isDay() != dayLook && (trip || !welcoming())) {  // everything is drawn again in the other look
    useDay(!dayLook);
    Serial.printf("[look] %s\n", dayLook ? "day" : "night");
    alert.drawn = false;
    shown = -1;
    if (trip && !alert.on && lastStep.turn != Turn::UNKNOWN) drawNav(lastStep);
  }
  static bool wasTrip = false;
  if (trip != wasTrip) { alert.drawn = false; shown = -1; }
  static bool wasSong = false;  // the song row comes and goes by itself
  bool song = trip && songIsNew();
  if (song != wasSong && trip && !alert.on && lastStep.turn != Turn::UNKNOWN) drawNav(lastStep);
  wasSong = song;
  wasTrip = trip;
  if (alert.on && millis() - alert.at >= (alert.icon == Icon::CALL ? CALL_MS : trip ? MESSAGE_MS : alert.readMs)) alert.on = alert.drawn = false;
  static bool wasAlert = false;
  if (alert.on != wasAlert && !alert.on) {  // put back what was there before
    shown = -1;
    if (trip && lastStep.turn != Turn::UNKNOWN) drawNav(lastStep);
  }
  wasAlert = alert.on;
  if (alert.on && !alert.drawn) {
    if (!trip) drawAlert();
    else if (lastStep.turn != Turn::UNKNOWN) drawNav(lastStep);  // adds the strip
    alert.drawn = true;
  }
  if (trip || alert.on) welcomeUntil = 0;
  if (!trip && (alert.on || welcoming())) shown = -1;
  else if (!trip) {
    updateIdle(state, shown == -1);
    shown = state;
  }
  // Bright for directions, dim otherwise, dimmer still after 5 quiet minutes.
  static uint32_t lastBusy = 0;
  static bool wasPlaying = false;
  if (trip || alert.on || playing != wasPlaying) lastBusy = millis();
  wasPlaying = playing;
  static bool hot = false;
  static uint32_t felt = 0;
  if (millis() - felt > 5000) {
    felt = millis();
    float c = temperatureRead();
    if (c > HOT_C && !hot) Serial.println("[lcd] hot, dimming the light");
    hot = c > (hot ? COOL_C : HOT_C);
  }
  uint8_t light = trip || alert.on ? lightTrip() : millis() - lastBusy < 300000 ? lightIdle() : lightRest();
  setLight(hot ? min(light, (uint8_t)80) : light);

  while (xQueueReceive(dataQ, &c, 0) == pdTRUE) handleData(c);
  if (busy && millis() - requestedAt > 2000) busy = false;  // dismissed before we could read it
  if (ready && !busy && xQueueReceive(notifQ, &current, 0) == pdTRUE) {
    if (current.event != EVT_REMOVED) request(false);
    else if (alert.on && current.uid == alert.uid) alert.on = false;  // answered, read or cleared on the phone
    else if (navUid && current.uid == navUid) {
      navRemovedAt = millis() | 1;
      record("removed", "", "", "");
    }
  }
  // Maps may swap one notification for the next, so wait before clearing the
  // step, but never leave an old direction on screen.
  if (navRemovedAt && millis() - navRemovedAt > 10000) {
    navRemovedAt = navUid = 0;
    shown = -1;
  }

  slideText();
  pulseColon();
  handleSerial();
  static bool wasPressed = false;
  bool pressed = digitalRead(9) == LOW;  // BOOT button
  if (pressed && !wasPressed) {
    lastBusy = millis();  // wakes the screen
    if (alert.on) alert.on = false;
    else if (!onTrip()) switchView();  // directions stay on screen during a trip
    delay(30);
  }
  wasPressed = pressed;

  if (millis() - lastStatus > 10000) {
    lastStatus = millis();
    Serial.printf("[status] %.0f C, %s, other apps: %lu, Maps: %lu, new since connecting: %lu\n",
                  temperatureRead(), ready ? "reading notifications" : conn != BLE_HS_CONN_HANDLE_NONE ? "connected, not ready" : "waiting for iPhone",
                  (unsigned long)otherApps, (unsigned long)mapsAlerts, (unsigned long)newAlerts);
  }
  delay(20);
}
