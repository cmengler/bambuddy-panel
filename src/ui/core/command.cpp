#include "command.h"
#include "notice.h"
#include "session.h"
#include "ui.h"
#include "bambuddy_api.h"
#include "ui_logic.h"

#include <Arduino.h>

void ui_cancel_pending() { ui_session.pend.active = false; }

void ui_send(Command c, int arg, int arg2)
{
  if (ui_session.pend.active) return;
  Job job = {c, arg, arg2};
  CommandTarget target = command_target(job, ui_session.rendered);
  if (!target.printer || !ui_session.latest || !(target == command_target(job, *ui_session.latest))) {
    ui_notice("Status changed. Check the screen.", true);
    return;
  }
  if (++ui_session.nextRequest == 0) ++ui_session.nextRequest;
  if (!bambuddy_send(c, arg, arg2, target, ui_session.nextRequest)) {
    ui_notice("Busy, try again", true);
    return;
  }
  ui_session.pend.active = true;
  ui_session.pend.request = ui_session.nextRequest;
  ui_session.pend.delayed = false;
  ui_session.pend.cmd = c;
  ui_session.pend.arg = arg;
  ui_session.pend.since = millis();
  ui_session.pend.answered = false;
}

bool ui_can_write()
{
  return ui_session.latest && ui_session.latest->reachable && ui_session.latest->httpCode == 200 && !ui_session.pend.active;
}
bool ui_busy() { return ui_session.pend.active; }
bool ui_pending(Command c, int arg)
{
  return ui_session.pend.active && ui_session.pend.cmd == c && ui_session.pend.arg == arg;
}
bool ui_answered() { return ui_session.pend.active && ui_session.pend.answered; }

void ui_redraw_soon() { ui_session.shownSeq = UINT32_MAX; }

void ui_open_settings()
{
  ui_message("Opening settings", "Restarting...");
  panel_restart(true);
}
