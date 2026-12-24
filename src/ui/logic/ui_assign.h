// What the Assign spool screen shows, worked out from the scans and the slot pick. No LVGL
// in here, so the unit tests cover it; ui_assign.cpp only draws what this decides.
#pragma once
#include "bambuddy.h"

static const int ASSIGN_PAGE = 4; // slot tiles on one page

enum class AssignHintTone : uint8_t { Dim, Teal, Ok, Fail };
enum class AssignBtnStyle : uint8_t { Disabled, Enabled, Assigned };

struct AssignSlotIn {
  char type[12] = "";
  char color[36] = "";
  uint32_t rgb = 0;
  bool empty = false;
  bool assignedMark = false;
};

struct AssignIn {
  bool printer = false;
  bool spool = false;
  bool slotsReady = false;
  int slotCount = 0;
  int selected = -1; // 0-based slot index, or -1
  int page = 0;
  bool justAssigned = false;
  int assignedSlot = 0; // 1-based, when justAssigned
  bool inFlight = false;
  char error[48] = "";
  AssignSlotIn slots[MAX_SLOTS];
};

struct AssignTile {
  bool shown = false;
  int number = 0; // 1-based
  char type[12] = "";
  char color[36] = "";
  uint32_t rgb = 0;
  bool empty = false;
  bool selected = false;
  bool assigned = false;
};

struct AssignOut {
  char hint[48] = "";
  AssignHintTone hintTone = AssignHintTone::Dim;
  char button[32] = "";
  AssignBtnStyle btn = AssignBtnStyle::Disabled;
  bool btnEnabled = false;
  bool printerFilled = false;
  bool spoolFilled = false;
  char printerKicker[24] = "";
  char slotPlaceholder[40] = "";
  bool showSlots = false;
  char pageLabel[40] = "";
  bool showPageLabel = false;
  bool prevOn = false;
  bool nextOn = false;
  bool tilesLive = false;
  int page = 0;
  int pages = 1;
  AssignTile tiles[ASSIGN_PAGE];
  int tileCount = 0;
};

void resolveAssign(const AssignIn &in, AssignOut &out);
