#include "nfc_tag.h"

#include <ArduinoJson.h>
#include <cstdio>
#include <cstring>

static void copy_field(char *dst, size_t n, const char *src)
{
  snprintf(dst, n, "%s", src ? src : "");
}

bool parse_nfc_json(const char *json, NfcScan &out)
{
  out = NfcScan();
  if (!json || !*json) return false;
  JsonDocument doc;
  if (deserializeJson(doc, json)) return false;

  const char *protocol = doc["protocol"] | "";
  if (strcmp(protocol, "bambuddy") == 0) {
    const char *kind = doc["kind"] | "";
    int id = doc["printer_id"] | 0;
    if (strcmp(kind, "printer") != 0 || id <= 0) return false;
    out.kind = NfcKind::Printer;
    out.id = id;
    return true;
  }
  if (strcmp(protocol, "openspool") == 0) {
    int id = doc["spool_id"] | 0;
    if (id <= 0) return false;
    out.kind = NfcKind::Spool;
    out.id = id;
    copy_field(out.type, sizeof(out.type), doc["type"] | "");
    copy_field(out.brand, sizeof(out.brand), doc["brand"] | "");
    const char *hex = doc["color_hex"] | "";
    if (*hex == '#') hex++;
    copy_field(out.colorHex, sizeof(out.colorHex), hex);
    return true;
  }
  return false;
}

// NDEF short or long record. Returns the next record, or nullptr when the message is done
// or malformed. `payload` / `payloadLen` / `type` describe this record.
static const uint8_t *next_record(const uint8_t *p, const uint8_t *end, const uint8_t *&type, uint8_t &typeLen,
                                  const uint8_t *&payload, uint32_t &payloadLen, bool &last)
{
  if (p >= end) return nullptr;
  uint8_t hdr = *p++;
  last = hdr & 0x40;
  bool sr = hdr & 0x10;
  bool il = hdr & 0x08;
  if (p >= end) return nullptr;
  typeLen = *p++;
  if (sr) {
    if (p >= end) return nullptr;
    payloadLen = *p++;
  } else {
    if (p + 4 > end) return nullptr;
    payloadLen = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
    p += 4;
  }
  uint8_t idLen = 0;
  if (il) {
    if (p >= end) return nullptr;
    idLen = *p++;
  }
  if (p + typeLen + idLen + payloadLen > end) return nullptr;
  type = p;
  p += typeLen + idLen;
  payload = p;
  return p + payloadLen;
}

bool parse_nfc_ndef(const uint8_t *data, size_t n, NfcScan &out)
{
  out = NfcScan();
  if (!data || n == 0) return false;
  const uint8_t *p = data;
  const uint8_t *end = data + n;
  while (p < end) {
    const uint8_t *type = nullptr, *payload = nullptr;
    uint8_t typeLen = 0;
    uint32_t payloadLen = 0;
    bool last = false;
    const uint8_t *next = next_record(p, end, type, typeLen, payload, payloadLen, last);
    if (!next) return false;
    bool mime = typeLen == 16 && memcmp(type, "application/json", 16) == 0;
    if (mime && payloadLen > 0 && payloadLen < 512) {
      char json[512];
      memcpy(json, payload, payloadLen);
      json[payloadLen] = 0;
      if (parse_nfc_json(json, out)) return true;
    }
    p = next;
    if (last) break;
  }
  return false;
}
