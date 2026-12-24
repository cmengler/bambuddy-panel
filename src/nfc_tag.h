// Printer and spool NFC payloads. No hardware in here: the PN532 reader, the simulator and
// the unit tests share the parser.
#pragma once
#include <stddef.h>
#include <stdint.h>

enum class NfcKind : uint8_t { None, Printer, Spool };

struct NfcScan {
  NfcKind kind = NfcKind::None;
  int id = 0;
  char type[12] = "";
  char brand[24] = "";
  char colorHex[8] = "";
};

// One JSON object from an NDEF MIME record. False when it is not a printer or spool tag
// this panel can use (missing id, unknown protocol).
bool parse_nfc_json(const char *json, NfcScan &out);
// Walks an NDEF message and parses the first application/json record.
bool parse_nfc_ndef(const uint8_t *data, size_t n, NfcScan &out);
