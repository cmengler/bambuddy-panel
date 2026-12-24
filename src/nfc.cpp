// PN532 over I2C on the resistive JC4827W543. Reads NTAG NDEF and posts printer/spool scans.
#include "nfc.h"

#ifdef NFC_PN532

#include <Arduino.h>
#include <Wire.h>
#include <cstring>

static const uint8_t PN532_ADDR = 0x24;
static const uint8_t HOSTTOPN532 = 0xD4;
static QueueHandle_t scans;
static uint8_t lastUid[7];
static uint8_t lastUidLen = 0;
static uint32_t lastUidAt = 0;

static uint8_t dcs_of(const uint8_t *data, int n)
{
  uint8_t sum = 0;
  for (int i = 0; i < n; i++) sum = (uint8_t)(sum + data[i]);
  return (uint8_t)(~sum + 1);
}

static bool write_cmd(const uint8_t *cmd, int n)
{
  uint8_t len = (uint8_t)(n + 1);
  Wire.beginTransmission(PN532_ADDR);
  Wire.write((uint8_t)0x00);
  Wire.write((uint8_t)0x00);
  Wire.write((uint8_t)0xFF);
  Wire.write(len);
  Wire.write((uint8_t)(~len + 1));
  Wire.write(HOSTTOPN532);
  for (int i = 0; i < n; i++) Wire.write(cmd[i]);
  uint8_t body[16];
  body[0] = HOSTTOPN532;
  memcpy(body + 1, cmd, n);
  Wire.write(dcs_of(body, n + 1));
  Wire.write((uint8_t)0x00);
  return Wire.endTransmission() == 0;
}

static bool wait_ready(uint32_t ms)
{
  uint32_t start = millis();
  while (millis() - start < ms) {
    Wire.requestFrom((int)PN532_ADDR, 1);
    if (Wire.available() && Wire.read() == 0x01) return true;
    delay(5);
  }
  return false;
}

static int read_response(uint8_t *out, int max, uint32_t ms)
{
  if (!wait_ready(ms)) return -1;
  // status + ACK (6) + status + response. Read a generous block.
  int want = max + 16;
  if (want > 64) want = 64;
  if (Wire.requestFrom((int)PN532_ADDR, want) < 8) return -1;
  uint8_t buf[64];
  int got = 0;
  while (Wire.available() && got < 64) buf[got++] = Wire.read();
  if (got < 8 || buf[0] != 0x01) return -1;
  // Skip ACK if present.
  int i = 1;
  if (got >= 7 && buf[1] == 0x00 && buf[2] == 0x00 && buf[3] == 0xFF && buf[4] == 0x00 && buf[5] == 0xFF) i = 7;
  if (i < got && buf[i] == 0x01) i++;
  if (i + 6 > got || buf[i] != 0x00 || buf[i + 1] != 0x00 || buf[i + 2] != 0xFF) return -1;
  uint8_t len = buf[i + 3];
  if (len < 2 || i + 6 + len > got) return -1;
  if (buf[i + 5] != 0xD5) return -1;
  int payload = len - 2; // drop TFI and command
  if (payload > max) payload = max;
  memcpy(out, buf + i + 7, payload);
  return payload;
}

static bool command(const uint8_t *cmd, int n, uint8_t *out, int max, int &got, uint32_t ms)
{
  if (!write_cmd(cmd, n)) return false;
  delay(2);
  // First frame is ACK.
  if (!wait_ready(ms)) return false;
  Wire.requestFrom((int)PN532_ADDR, 7);
  while (Wire.available()) Wire.read();
  got = read_response(out, max, ms);
  return got >= 1 && out[0] == cmd[0] + 1;
}

static bool sam_config()
{
  uint8_t cmd[] = {0x14, 0x01, 0x14, 0x01};
  uint8_t rsp[8];
  int n = 0;
  return command(cmd, sizeof(cmd), rsp, sizeof(rsp), n, 100);
}

static bool read_uid(uint8_t *uid, uint8_t &uidLen)
{
  uint8_t cmd[] = {0x4A, 0x01, 0x00};
  uint8_t rsp[24];
  int n = 0;
  if (!command(cmd, sizeof(cmd), rsp, sizeof(rsp), n, 80)) return false;
  // rsp: 4B, NbTg, Tg, SENS, SEL, NFCIDLen, NFCID...
  if (n < 7 || rsp[1] < 1) return false;
  uidLen = rsp[6];
  if (uidLen == 0 || uidLen > 7 || 7 + uidLen > n) return false;
  memcpy(uid, rsp + 7, uidLen);
  return true;
}

static bool ntag_read(uint8_t page, uint8_t *out16)
{
  uint8_t cmd[] = {0x40, 0x01, 0x30, page};
  uint8_t rsp[24];
  int n = 0;
  if (!command(cmd, sizeof(cmd), rsp, sizeof(rsp), n, 80)) return false;
  if (n < 18 || rsp[1] != 0x00) return false;
  memcpy(out16, rsp + 2, 16);
  return true;
}

static bool read_ndef(uint8_t *out, size_t max, size_t &len)
{
  uint8_t page[16];
  if (!ntag_read(4, page)) return false;
  // Skip leading NULs, find NDEF TLV 0x03.
  uint8_t mem[256];
  int have = 0;
  for (uint8_t p = 4; p < 4 + 60 && have + 16 <= (int)sizeof(mem); p = (uint8_t)(p + 4)) {
    if (!ntag_read(p, page)) break;
    memcpy(mem + have, page, 16);
    have += 16;
    bool end = false;
    for (int i = 0; i < 16; i++)
      if (page[i] == 0xFE) end = true;
    if (end) break;
  }
  int i = 0;
  while (i < have && mem[i] == 0x00) i++;
  if (i >= have || mem[i] != 0x03) return false;
  i++;
  if (i >= have) return false;
  int ndefLen = mem[i++];
  if (ndefLen == 0xFF) {
    if (i + 1 >= have) return false;
    ndefLen = (mem[i] << 8) | mem[i + 1];
    i += 2;
  }
  if (ndefLen <= 0 || i + ndefLen > have || (size_t)ndefLen > max) return false;
  memcpy(out, mem + i, ndefLen);
  len = (size_t)ndefLen;
  return true;
}

static void post(const NfcScan &scan)
{
  if (scans) xQueueSend(scans, &scan, 0);
}

static void task(void *)
{
  for (;;) {
    uint8_t uid[7], uidLen = 0;
    if (read_uid(uid, uidLen)) {
      bool same = uidLen == lastUidLen && memcmp(uid, lastUid, uidLen) == 0 && millis() - lastUidAt < 1500;
      lastUidAt = millis();
      if (!same) {
        memcpy(lastUid, uid, uidLen);
        lastUidLen = uidLen;
        uint8_t ndef[256];
        size_t n = 0;
        NfcScan scan;
        if (read_ndef(ndef, sizeof(ndef), n) && parse_nfc_ndef(ndef, n, scan)) post(scan);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(120));
  }
}

void nfc_begin()
{
  scans = xQueueCreate(4, sizeof(NfcScan));
  Wire.begin(NFC_SDA, NFC_SCL, 100000U);
  delay(10);
  sam_config();
  xTaskCreatePinnedToCore(task, "nfc", 4096, nullptr, 1, nullptr, 0);
}

bool nfc_take(NfcScan &out) { return scans && xQueueReceive(scans, &out, 0) == pdTRUE; }

void nfc_inject(const NfcScan &scan) { post(scan); }

#else

void nfc_begin() {}
bool nfc_take(NfcScan &) { return false; }
void nfc_inject(const NfcScan &) {}

#endif
