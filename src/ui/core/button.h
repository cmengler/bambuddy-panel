// One button for the whole UI, so a tap, a hold and "nothing can be pressed right now" look
// and behave the same everywhere.
#pragma once
#include <stdint.h>
#include <lvgl.h>
#include "ui_logic.h"

// A hold button fills from the left while the finger stays, and acts when it is full; letting
// go early empties it. A tap button acts on release. Either calls `fire` once.
struct UiButton {
  lv_obj_t *btn = nullptr, *fill = nullptr, *label = nullptr;
  void (*fire)(UiButton &) = nullptr;
  int tag = 0;          // for the owner: which of its buttons this is
  bool hold = false;
  bool enabled = true;
  Kind kind = Kind::Quiet;
  // What the button stood for when the finger came down, and what it stands for now. They
  // differ when the screen changed under a finger that stayed: then nothing is done.
  uint64_t id = 0, idAtPress = UINT64_MAX;
  uint32_t downAt = 0;
  bool fired = false, swallowed = false;
};

void ui_button_create(UiButton &b, lv_obj_t *parent, void (*fire)(UiButton &), int tag = 0);
// What it says and does. `id` tells one action from another (see UiButton::id).
void ui_button_set(UiButton &b, const char *text, Kind kind, bool hold, Icon icon = Icon::None, uint64_t id = 0);
// A button that can't be pressed right now is grey and takes no touch.
void ui_button_enable(UiButton &b, bool on);
