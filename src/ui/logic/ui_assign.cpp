#include "ui_assign.h"

#include <cstdio>
#include <cstring>

static void copy(char *dst, size_t n, const char *src) { snprintf(dst, n, "%s", src ? src : ""); }

void resolveAssign(const AssignIn &in, AssignOut &out)
{
  out = AssignOut();
  out.printerFilled = in.printer;
  out.spoolFilled = in.spool && !in.justAssigned;

  int slots = in.slotCount;
  if (slots < 0) slots = 0;
  if (slots > MAX_SLOTS) slots = MAX_SLOTS;
  out.pages = slots > 0 ? (slots + ASSIGN_PAGE - 1) / ASSIGN_PAGE : 1;
  out.page = in.page;
  if (out.page < 0) out.page = 0;
  if (out.page >= out.pages) out.page = out.pages - 1;

  out.showSlots = in.printer && in.slotsReady && slots > 0;
  out.showPageLabel = in.printer && in.slotsReady && slots > 0;
  if (out.showPageLabel) {
    int first = out.page * ASSIGN_PAGE + 1;
    int last = first + ASSIGN_PAGE - 1;
    if (last > slots) last = slots;
    snprintf(out.pageLabel, sizeof(out.pageLabel), "Slots %d-%d of %d", first, last, slots);
  }
  if (in.printer) snprintf(out.printerKicker, sizeof(out.printerKicker), "PRINTER - %d SLOTS", in.slotsReady ? slots : 0);

  if (!in.printer) {
    copy(out.slotPlaceholder, sizeof(out.slotPlaceholder),
         in.spool ? "Scan a printer to see its slots" : "Slots appear once a printer is scanned");
  } else if (!in.slotsReady) {
    copy(out.slotPlaceholder, sizeof(out.slotPlaceholder), "Reading slots...");
  } else if (slots == 0) {
    copy(out.slotPlaceholder, sizeof(out.slotPlaceholder), "This printer reports no filament slots");
  }

  out.prevOn = out.showSlots && out.page > 0;
  out.nextOn = out.showSlots && out.page + 1 < out.pages;
  out.tilesLive = in.printer && in.spool && !in.justAssigned && !in.inFlight && out.showSlots;

  if (out.showSlots) {
    int first = out.page * ASSIGN_PAGE;
    for (int i = 0; i < ASSIGN_PAGE; i++) {
      int at = first + i;
      if (at >= slots) break;
      AssignTile &t = out.tiles[out.tileCount++];
      const AssignSlotIn &s = in.slots[at];
      t.shown = true;
      t.number = at + 1;
      copy(t.type, sizeof(t.type), s.empty || !s.type[0] ? "Empty" : s.type);
      copy(t.color, sizeof(t.color), s.assignedMark ? "Assigned" : s.color);
      t.rgb = s.rgb;
      t.empty = s.empty || !s.type[0];
      t.selected = in.selected == at && !in.justAssigned;
      t.assigned = s.assignedMark;
    }
  }

  const bool both = in.printer && in.spool && !in.justAssigned;
  const bool picked = both && in.selected >= 0 && in.selected < slots;

  if (in.error[0]) {
    copy(out.hint, sizeof(out.hint), in.error);
    out.hintTone = AssignHintTone::Fail;
  } else if (in.justAssigned) {
    snprintf(out.hint, sizeof(out.hint), "Spool assigned to slot %d", in.assignedSlot);
    out.hintTone = AssignHintTone::Ok;
  } else if (both) {
    copy(out.hint, sizeof(out.hint), "Pick a slot, then assign");
    out.hintTone = AssignHintTone::Teal;
  } else if (in.printer) {
    copy(out.hint, sizeof(out.hint), "Scan a spool to assign");
  } else if (in.spool) {
    copy(out.hint, sizeof(out.hint), "Scan a printer to pick a slot");
  } else {
    copy(out.hint, sizeof(out.hint), "Scan a printer and a spool");
  }

  if (in.justAssigned) {
    snprintf(out.button, sizeof(out.button), "Assigned to slot %d", in.assignedSlot);
    out.btn = AssignBtnStyle::Assigned;
    out.btnEnabled = false;
  } else if (picked && !in.inFlight && !in.error[0]) {
    snprintf(out.button, sizeof(out.button), "Assign to slot %d", in.selected + 1);
    out.btn = AssignBtnStyle::Enabled;
    out.btnEnabled = true;
  } else if (picked && in.inFlight) {
    snprintf(out.button, sizeof(out.button), "Assign to slot %d", in.selected + 1);
    out.btn = AssignBtnStyle::Disabled;
    out.btnEnabled = false;
  } else if (both) {
    copy(out.button, sizeof(out.button), "Pick a slot");
    out.btn = AssignBtnStyle::Disabled;
  } else if (in.printer) {
    copy(out.button, sizeof(out.button), "Scan a spool to assign");
    out.btn = AssignBtnStyle::Disabled;
  } else if (in.spool) {
    copy(out.button, sizeof(out.button), "Scan a printer to pick a slot");
    out.btn = AssignBtnStyle::Disabled;
  } else {
    copy(out.button, sizeof(out.button), "Scan a printer and a spool");
    out.btn = AssignBtnStyle::Disabled;
  }
}
