// Remaining 480x272 status screens. Printing itself stays in ui.cpp.
#pragma once
#include <lvgl.h>
#include "bambuddy.h"
#include "ui_logic.h"

void panel_create(lv_obj_t *mainBox);
void panel_hide();
bool panel_showing();
void panel_set_options(ViewOptions *o);
void panel_draw(PanelView v, const Snapshot &s);
void panel_error_cycle();

#ifdef PANEL_STATUS_CYCLE
const Snapshot &panel_cycle_snapshot();
void panel_cycle_tap();
bool panel_cycle_active();
#endif
