// Shared between the screens. Not for use outside the UI.
#pragma once
#include <lvgl.h>
#include "bambuddy.h"
#include "ui_logic.h"
#include "ui/core/theme.h"
#include "ui/core/session.h"
#include "ui/core/widgets.h"
#include "ui/core/button.h"
#include "ui/core/command.h"
#include "ui/core/notice.h"
#include "ui/core/backlight.h"

static const int TARGET = 46;         // the least height of anything to press: 7 mm on a 2.4" panel
// The icons in the status screen's header (spool, wrench): small to look at, and taking
// touches from REACH around them, which makes them TARGET tall. HEADER_GAP keeps the reach
// of two neighbours from overlapping.
static const int HEADER_ICON_W = 40, HEADER_ICON_H = 34, HEADER_ICON_REACH = 6, HEADER_GAP = 13;

// ---- sizes (ui_layout.cpp)
//
// The screens are laid out in units, not pixels. A 320x240 panel has one pixel per unit; any
// other screen gets as many pixels per unit as fit, and is then at least 320 units wide and
// 240 tall. So a position is written as on the 320x240 panel, measured from whichever edge the
// thing belongs to (ui.uw - 10 for "10 from the right"), and px() turns it into pixels.
// Landscape screens are what this is drawn for; a portrait one works but wastes its height.
struct UiMetrics {
  int w, h;   // the screen in pixels
  int uw, uh; // the screen in units: 320 x 240 or more
  int scale;  // pixels per unit, times 256
  // Text of 12, 14, 20 and 28 units: the nearest size that is built in (see [lvgl] in platformio.ini).
  const lv_font_t *tiny, *small, *medium, *large;
};
extern UiMetrics ui;

void ui_layout_begin(int w, int h); // once, before anything is drawn
int px(int units);
int print_px(int mockPx); // 480x272 mockup pixels, scaled by this screen's height

// ---- filament screens (ui_filament.cpp)
void filament_create(lv_obj_t *header); // the spool in `header`; the screens are made when opened
bool filament_showing();
void filament_close(); // and takes the screen away
void filament_drop();  // the same, at once: safe from ui_update, not from one of its buttons
bool filament_tick();  // call often; true when the screen should be drawn again
void filament_draw(const Snapshot &s);
void filament_draw_badge(const Snapshot &s);
void filament_print_chrome(bool on); // the wide printing header: 40px outlined spool

// ---- printer list (ui_printers.cpp)
void printers_create(lv_obj_t *header); // the back arrow in the status header
void printers_note(int printerId);      // the printer on screen, outlined when the list returns
void printers_set_back(bool on);        // the status header's arrow, when there is a list to return to
void printers_print_chrome(bool on);    // the wide printing header: 44x40 outlined back
void printers_set(const Roster &r);
void printers_open();
void printers_close();
bool printers_showing();
// A tap chose a printer. True once, and the list should close. `printerId` is that printer.
bool printers_claim(int &printerId);
void printers_draw();

// ---- maintenance screen (ui_tasks.cpp)
void tasks_create(lv_obj_t *screen, lv_obj_t *header); // the wrench in `header`; the screen is made when opened
bool tasks_showing();
void tasks_close(); // and takes the screen away
void tasks_drop();  // the same, at once: safe from ui_update, not from one of its buttons
bool tasks_idle_timeout(); // closes the screen after a while untouched; true when it did
void tasks_draw(const Snapshot &s);
void tasks_draw_badge(const Snapshot &s);
void tasks_print_chrome(bool on); // the wide printing header: 40px amber wrench and count
