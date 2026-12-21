// State the screens and the shared command, notice and backlight code all touch.
#pragma once
#include <stdint.h>
#include <lvgl.h>
#include "bambuddy.h"

// A command Bambuddy has and hasn't answered, or has answered and hasn't been read again.
struct UiPending {
  bool active = false;
  Command cmd = Command::Pause;
  int arg = 0;
  uint32_t since = 0;
  bool answered = false;
  uint32_t request = 0;
  bool delayed = false;
};

struct UiSession {
  UiPending pend;
  Snapshot rendered;                 // exactly the state used to label the visible controls
  const Snapshot *latest = nullptr;
  uint32_t nextRequest = 0;
  uint32_t shownSeq = UINT32_MAX;    // UINT32_MAX: redraw on the next ui_update
  lv_obj_t *noticeBox = nullptr;
  lv_obj_t *lblNotice = nullptr;
  uint32_t noticeUntil = 0;          // 0: none; a command's result otherwise
  bool lostShown = false;            // the band is saying Bambuddy doesn't answer
  bool dimmed = false;
  uint32_t activeAt = 0;
};

extern UiSession ui_session;
