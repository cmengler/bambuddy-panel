// Dim the backlight when nobody is using the panel, and wake it on the next touch.
#pragma once

void ui_touched(); // someone is using the panel: stay bright
// A touch on a dimmed screen only brightens it. True when this press is that touch.
bool ui_touch_wakes();
void ui_set_dimmed(bool on);
