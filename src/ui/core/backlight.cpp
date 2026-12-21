#include "backlight.h"
#include "session.h"
#include "display.h"

static const uint8_t BRIGHT = 100, DIM = 35; // backlight, percent

void ui_set_dimmed(bool on)
{
  if (on == ui_session.dimmed) return;
  ui_session.dimmed = on;
  display_brightness(on ? DIM : BRIGHT);
}

void ui_touched() { ui_session.activeAt = millis() | 1; }

bool ui_touch_wakes()
{
  ui_touched();
  if (!ui_session.dimmed) return false;
  ui_set_dimmed(false);
  return true;
}
