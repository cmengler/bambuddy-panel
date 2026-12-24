// 480x272 Assign spool: scan a printer and a spool, pick a slot, assign.
#pragma once
#include "bambuddy.h"
#include "ui/logic/ui_assign.h"

void assign_open();
void assign_close();
bool assign_showing();
void assign_set_roster(const Roster &r);
void assign_tick(const Snapshot &s); // NFC scans, spool lookup, assign result
void assign_draw(const Snapshot &s);
void assign_on_result(bool ok, const char *toast);
