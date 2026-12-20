// Reads the time (Current Time Service) and the playing song (Apple Media
// Service) from the paired iPhone. Results go through a queue to loop().
#pragma once
#include <host/ble_hs.h>

static const ble_uuid128_t AMS_SVC = BLE_UUID128_INIT(  // 89D3502B-0F36-433A-8EF4-C502AD55F8DC
  0xDC, 0xF8, 0x55, 0xAD, 0x02, 0xC5, 0xF4, 0x8E, 0x3A, 0x43, 0x36, 0x0F, 0x2B, 0x50, 0xD3, 0x89);
static const ble_uuid128_t AMS_UPDATE = BLE_UUID128_INIT(  // 2F7CABCE-808D-411F-9A0C-BB92BA96C102
  0x02, 0xC1, 0x96, 0xBA, 0x92, 0xBB, 0x0C, 0x9A, 0x1F, 0x41, 0x8D, 0x80, 0xCE, 0xAB, 0x7C, 0x2F);
static const ble_uuid16_t TIME_CHR = BLE_UUID16_INIT(0x2A2B);

enum : uint8_t { AMS_PLAYER = 0, AMS_TRACK = 2, PHONE_TIME = 0xFF };
struct MediaItem { uint8_t entity, attr, len; char text[120]; };

static QueueHandle_t mediaQ;
static uint16_t amsEnd, hAms, amsCccd;
static volatile bool mediaBusy = false, mediaReady = false;
static volatile uint32_t mediaRetryAt = 0;

static void mediaReset() {
  mediaBusy = false;
  mediaReady = false;
  mediaRetryAt = 0;
  hAms = 0;
}

static void mediaFailed(const char *step, int rc) {
  Serial.printf("[music] %s failed (rc=%d), retrying later\n", step, rc);
  mediaBusy = false;
  mediaRetryAt = millis() + 30000;
}

static int onAmsTrack(uint16_t, const struct ble_gatt_error *e, struct ble_gatt_attr *, void *) {
  if (e->status) { mediaFailed("track request", e->status); return 0; }
  mediaBusy = false;
  mediaReady = true;
  Serial.println("[music] ready");
  return 0;
}

static int onAmsPlayer(uint16_t c, const struct ble_gatt_error *e, struct ble_gatt_attr *, void *) {
  static const uint8_t track[] = {AMS_TRACK, 0, 1, 2};  // artist, album, title
  int rc = e->status ? e->status : ble_gattc_write_flat(c, hAms, track, sizeof(track), onAmsTrack, NULL);
  if (rc) mediaFailed("player request", rc);
  return 0;
}

static int onAmsSubscribed(uint16_t c, const struct ble_gatt_error *e, struct ble_gatt_attr *, void *) {
  static const uint8_t player[] = {AMS_PLAYER, 0, 1};  // app name, playback state
  int rc = e->status ? e->status : ble_gattc_write_flat(c, hAms, player, sizeof(player), onAmsPlayer, NULL);
  if (rc) mediaFailed("subscribe", rc);
  return 0;
}

static int onAmsDescriptor(uint16_t c, const struct ble_gatt_error *e, uint16_t, const struct ble_gatt_dsc *d, void *) {
  if (e->status == 0) {
    if (!amsCccd && ble_uuid_u16(&d->uuid.u) == BLE_GATT_DSC_CLT_CFG_UUID16) amsCccd = d->handle;
    return 0;
  }
  static const uint8_t on[2] = {1, 0};
  int rc = e->status;
  if (rc == BLE_HS_EDONE) rc = amsCccd ? ble_gattc_write_flat(c, amsCccd, on, 2, onAmsSubscribed, NULL) : BLE_HS_ENOENT;
  if (rc) mediaFailed("descriptors", rc);
  return 0;
}

static int onAmsCharacteristic(uint16_t c, const struct ble_gatt_error *e, const struct ble_gatt_chr *ch, void *) {
  if (e->status == 0) {
    if (!ble_uuid_cmp(&ch->uuid.u, &AMS_UPDATE.u)) hAms = ch->val_handle;
    return 0;
  }
  int rc = e->status;
  if (rc == BLE_HS_EDONE) rc = hAms ? ble_gattc_disc_all_dscs(c, hAms, amsEnd, onAmsDescriptor, NULL) : BLE_HS_ENOENT;
  if (rc) mediaFailed("characteristics", rc);
  return 0;
}

static int onAmsService(uint16_t c, const struct ble_gatt_error *e, const struct ble_gatt_svc *s, void *) {
  static uint16_t start;
  if (e->status == 0) { start = s->start_handle; amsEnd = s->end_handle; return 0; }
  int rc = e->status;
  if (rc == BLE_HS_EDONE) rc = amsEnd ? ble_gattc_disc_all_chrs(c, start, amsEnd, onAmsCharacteristic, NULL) : BLE_HS_ENOENT;
  if (rc) mediaFailed("find service", rc);
  return 0;
}

static void findMedia(uint16_t c) {
  mediaBusy = true;
  amsEnd = hAms = amsCccd = 0;
  int rc = ble_gattc_disc_svc_by_uuid(c, &AMS_SVC.u, onAmsService, NULL);
  if (rc) mediaFailed("start", rc);
}

static int onTime(uint16_t, const struct ble_gatt_error *e, struct ble_gatt_attr *attr, void *) {
  if (e->status == 0 && attr) {
    MediaItem m = {PHONE_TIME, 0, 0, {}};
    uint16_t len = 0;
    if (ble_hs_mbuf_to_flat(attr->om, m.text, sizeof(m.text), &len) == 0 && len >= 7) {
      m.len = len;
      xQueueSend(mediaQ, &m, 0);
    }
  } else if (e->status != BLE_HS_EDONE) {
    Serial.printf("[time] read failed (rc=%d)\n", e->status);
  }
  return 0;
}

static void readTime(uint16_t c) { ble_gattc_read_by_uuid(c, 1, 0xFFFF, &TIME_CHR.u, onTime, NULL); }

// A song update: entity, attribute, flags, text.
static void onMediaNotify(struct os_mbuf *om) {
  uint8_t b[sizeof(MediaItem::text) + 3];
  uint16_t len = min((uint16_t)OS_MBUF_PKTLEN(om), (uint16_t)sizeof(b));
  if (len < 3 || os_mbuf_copydata(om, 0, len, b) != 0) return;
  MediaItem m = {b[0], b[1], uint8_t(len - 3), {}};
  memcpy(m.text, b + 3, len - 3);
  xQueueSend(mediaQ, &m, 0);
}
