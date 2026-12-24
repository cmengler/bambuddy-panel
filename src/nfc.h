// NFC reader: a PN532 on the resistive JC4827, or injected scans in the simulator.
// The reader task posts scans; the UI loop takes them.
#pragma once
#include "nfc_tag.h"

void nfc_begin();
// True once per scan waiting for the UI. The UI owns Assign state after this.
bool nfc_take(NfcScan &out);
// Simulator and the debug cycler: queue a scan as if a tag had been read.
void nfc_inject(const NfcScan &scan);
