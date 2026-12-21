#include "ui_logic.h"
#include "bambuddy_api.h"

#include <cstdio>
#include <cstring>

static bool is(const Snapshot &s, const char *state) { return strcmp(s.state, state) == 0; }

static bool active(const Snapshot &s)
{
  return is(s, "RUNNING") || is(s, "PREPARE") || is(s, "SLICING") || is(s, "PAUSE");
}

bool preparing(const Snapshot &s) { return is(s, "PREPARE") || is(s, "SLICING"); }

// An answer that says no, or an address that can't work. Asking again changes nothing.
static bool settings_are_wrong(int code)
{
  return code == 401 || code == 403 || code == 404 || code == ERR_HTTPS || code == ERR_BAD_URL;
}

bool link_lost(const Snapshot &s)
{
  return !s.reachable && s.everReachable && !settings_are_wrong(s.httpCode) && s.lostSec < LINK_LOST_GIVE_UP_S;
}

static bool idle_state(const Snapshot &s) { return is(s, "IDLE") || is(s, "FINISH") || is(s, "FAILED"); }

bool next_starts_by_itself(const Snapshot &s) { return s.nextId != 0 && s.nextAssigned && !s.nextManual && !s.nextWhy[0]; }

View pick_view(const Snapshot &s, const ViewOptions &o)
{
  if (!s.reachable) {
    if (settings_are_wrong(s.httpCode)) return View::CheckSettings;
    if (!link_lost(s)) return View::Offline;
    // else: the last status, with a band over it (ui.cpp)
  }
  if (s.connected && is(s, "PAUSE")) return View::Paused;
  if (s.connected && active(s)) return View::Printing;
  if (s.connected && s.sending) return View::Sending;
  // Bambuddy-side questions come next. They don't need the printer: with Auto Power Off it is
  // switched off exactly when the plate wants clearing.
  bool skipped = s.archiveId == o.skippedArchive && s.runId == o.skippedRun;
  if (s.verdictPending && !skipped) return View::Verdict; // before the plate: clearing it can answer for you
  if (s.awaitingPlateClear && s.requirePlateClear) return View::PlateClear;
  if (!s.connected) return View::PrinterOffline;
  if (s.errorCount > 0) return View::Error;
  if (idle_state(s) && s.nextId != 0 && s.nextManual && s.nextAssigned &&
      (!s.awaitingPlateClear || s.settingsKnown)) return View::Ready;
  if (idle_state(s) && s.held > 0) return View::QueueHeld;
  return View::Idle;
}

bool panel_buttons_locked(const Snapshot &s) { return link_lost(s); }

PanelView resolveView(const Snapshot &s, const ViewOptions &o)
{
  if (!s.reachable) {
    if (settings_are_wrong(s.httpCode)) return PanelView::CheckSettings;
    if (!link_lost(s)) return PanelView::Offline;
  }
  if (s.connected && is(s, "PAUSE")) return link_lost(s) ? PanelView::PausedNoAnswer : PanelView::Paused;
  if (s.connected && preparing(s)) return PanelView::Heating;
  if (s.connected && is(s, "RUNNING")) return s.errorCount > 0 ? PanelView::PrintingError : PanelView::Printing;
  if (s.connected && s.sending) return PanelView::Starting;
  bool skipped = s.archiveId == o.skippedArchive && s.runId == o.skippedRun;
  if (s.verdictPending && !skipped) return PanelView::Verdict;
  if (s.awaitingPlateClear && s.requirePlateClear)
    return is(s, "FAILED") ? PanelView::PlateFailed : PanelView::PlateFinished;
  if (!s.connected) return PanelView::PrinterOffline;
  if (s.errorCount > 0) return PanelView::Error;
  if (idle_state(s) && s.nextId != 0 && s.nextManual && s.nextAssigned &&
      (!s.awaitingPlateClear || s.settingsKnown)) return PanelView::Ready;
  if (idle_state(s) && s.held > 0) return PanelView::QueueHeld;
  return PanelView::Idle;
}

CommandTarget command_target(const Job &job, const Snapshot &s)
{
  if (!s.reachable || s.httpCode != 200 || s.printerId <= 0) return {};
  CommandTarget target = {s.printerId, 0, 0, 0, 0};
  switch (job.cmd) {
  case Command::Pause:
  case Command::Resume:
  case Command::Stop:
    if ((!s.runningId && !s.currentArchive && !s.job[0]) || !s.connected || !active(s) || (job.cmd == Command::Pause && is(s, "PAUSE")) ||
        (job.cmd == Command::Resume && !is(s, "PAUSE"))) return {};
    target.item = s.runningId;
    target.related = s.currentArchive;
    target.file = s.fileIdentity;
    break;
  case Command::ClearPlate:
    if (!s.queueKnown || !s.lastPrintKnown || !s.requirePlateClear || !s.awaitingPlateClear || (s.connected && (active(s) || s.sending))) return {};
    target.next = s.nextId;
    target.item = s.archiveId;
    target.related = s.runId;
    target.file = s.fileIdentity;
    break;
  case Command::ClearErrors:
    if (!s.connected || !s.errorCount || active(s)) return {};
    target.item = s.errorCount;
    target.file = s.errorIdentity;
    break;
  case Command::ResumeQueue:
    if (!s.connected || !idle_state(s) || !s.held || s.sending) return {};
    target.file = s.heldIdentity;
    target.item = s.held;
    break;
  case Command::StartNext:
    if (!s.connected || !idle_state(s) || s.sending || !s.nextManual || !s.nextAssigned ||
        job.arg <= 0 || job.arg != s.nextId || s.errorCount || (s.awaitingPlateClear && (!s.settingsKnown || s.requirePlateClear))) return {};
    target.item = job.arg;
    break;
  case Command::VerdictGood:
  case Command::VerdictReject:
    if (!s.verdictPending || job.arg2 <= 0 || job.arg <= 0 || job.arg != s.archiveId || job.arg2 != s.runId) return {};
    break;
  case Command::PerformTask:
    for (int i = 0; s.tasksKnown && i < s.taskCount; ++i)
      if (job.arg > 0 && s.tasks[i].id == job.arg) {
        target.file = s.tasks[i].lastPerformed;
        return target;
      }
    return {};
  case Command::AssignSpool:
  case Command::UnassignSpool:
    for (int i = 0; s.assignedKnown && i < s.slotCount; ++i) {
      const Slot &slot = s.slots[i];
      if (slot_code(slot.ams, slot.tray) != job.arg2) continue;
      target.related = int(slot.rgb) | (slot.empty ? 1 << 24 : 0);
      const Assignment *old = assignment_of(s, slot);
      target.item = old ? old->spoolId : 0;
      if (job.cmd == Command::UnassignSpool ? !old : job.arg <= 0 || job.arg == target.item) return {};
      return target;
    }
    return {};
  case Command::LoadSpools: return {};
  }
  return target;
}

int command_stale(const Job &job, const Snapshot &now, const CommandTarget &expected, uint32_t waitedMs)
{
  if (waitedMs >= COMMAND_MAX_WAIT_MS) return ERR_STALE_LATE;
  // A read that failed says nothing about whether the thing changed: say so, not "changed".
  if (!now.reachable || now.httpCode != 200) return ERR_STALE_UNREAD;
  bool slot = job.cmd == Command::AssignSpool || job.cmd == Command::UnassignSpool;
  if ((slot && !now.assignedKnown) || (job.cmd == Command::PerformTask && !now.tasksKnown)) return ERR_STALE_UNREAD;
  const CommandTarget current = command_target(job, now);
  return current.printer && current == expected ? 0 : ERR_STALE;
}

void pick_face(View v, const Snapshot &s, Face &f)
{
  f = Face();
  char dur[16];
  switch (v) {
  case View::Printing:
    f.chipTone = Tone::Neutral;
    if (!preparing(s)) {
      f.chip = "Printing"; // the headline is the progress, which ui.cpp draws
      break;
    }
    f.chip = "Preparing";
    snprintf(f.headline, sizeof(f.headline), "%s", s.stage[0] ? s.stage : "Getting ready");
    if (s.remainingMin > 0) {
      format_duration(dur, sizeof(dur), s.remainingMin);
      snprintf(f.sub, sizeof(f.sub), "About %s once it starts", dur);
    }
    break;
  case View::Sending:
    f.chip = "Starting";
    f.chipTone = Tone::Neutral;
    snprintf(f.headline, sizeof(f.headline), "%s", s.runningName[0] ? s.runningName : "A print");
    f.headlineIsName = true;
    snprintf(f.sub, sizeof(f.sub), "Sent to the printer. Waiting for it to begin.");
    break;
  case View::Paused:
    f.chip = "Paused";
    f.chipTone = Tone::Caution;
    snprintf(f.headline, sizeof(f.headline), "Paused at %d%%", progress_percent(s));
    break;
  case View::Verdict:
    f.chip = "Finished";
    f.chipTone = Tone::Go;
    snprintf(f.headline, sizeof(f.headline), "How did it print?");
    break;
  case View::PlateClear: {
    bool failed = is(s, "FAILED");
    f.chip = failed ? "Failed" : "Finished";
    f.chipTone = failed ? Tone::Danger : Tone::Go;
    f.headlineTone = f.chipTone;
    if (failed) snprintf(f.headline, sizeof(f.headline), "Failed at %d%%", progress_percent(s));
    else snprintf(f.headline, sizeof(f.headline), "Print finished");
    if (!s.connected && s.nextId == 0) snprintf(f.sub, sizeof(f.sub), "Printer is switched off");
    else if (s.nextId == 0) snprintf(f.sub, sizeof(f.sub), "Nothing else queued");
    else if (next_starts_by_itself(s)) snprintf(f.sub, sizeof(f.sub), "Waiting for the plate:");
    else snprintf(f.sub, sizeof(f.sub), "Next in the queue:");
    break;
  }
  case View::Error:
    f.chip = "Error"; // the error's own text is the headline, in its box
    f.chipTone = Tone::Danger;
    break;
  case View::Ready:
    f.chip = "Ready";
    f.chipTone = Tone::Go;
    snprintf(f.headline, sizeof(f.headline), "%s", s.nextName);
    f.headlineIsName = true;
    format_duration(dur, sizeof(dur), s.nextSeconds / 60);
    if (s.nextBy[0]) snprintf(f.sub, sizeof(f.sub), "%s, queued by %s", dur, s.nextBy);
    else snprintf(f.sub, sizeof(f.sub), "%s", dur);
    break;
  case View::QueueHeld:
    f.chip = "Queue held";
    f.chipTone = Tone::Caution;
    f.headlineTone = Tone::Caution;
    snprintf(f.headline, sizeof(f.headline), "%d job%s held", s.held, s.held == 1 ? "" : "s");
    if (is(s, "FAILED") && s.job[0]) snprintf(f.sub, sizeof(f.sub), "after %s failed", s.job);
    else snprintf(f.sub, sizeof(f.sub), "after a failed print");
    break;
  case View::PrinterOffline:
    f.chip = "Offline";
    f.headlineTone = Tone::Dim;
    snprintf(f.headline, sizeof(f.headline), "Printer offline");
    snprintf(f.sub, sizeof(f.sub), "Bambuddy can't reach it. Switched off?");
    break;
  case View::Idle:
    f.chip = "Idle";
    f.headlineTone = Tone::Dim;
    if (s.nextId == 0) {
      snprintf(f.headline, sizeof(f.headline), "Nothing queued");
    } else if (s.nextWhy[0]) {
      snprintf(f.headline, sizeof(f.headline), "Waiting");
      snprintf(f.sub, sizeof(f.sub), "%s", s.nextWhy);
      f.subTone = Tone::Caution;
    } else if (!s.nextAssigned) {
      // A job for "any X1C": Bambuddy decides which printer runs it.
      snprintf(f.headline, sizeof(f.headline), "Waiting");
      snprintf(f.sub, sizeof(f.sub), "For any printer of this model: Bambuddy picks one");
    } else {
      snprintf(f.headline, sizeof(f.headline), "Starting soon");
    }
    break;
  default: // Offline and CheckSettings are message screens with words of their own
    break;
  }
}

int pick_actions(View v, const Snapshot &s, Action out[MAX_ACTIONS])
{
  int n = 0;
  auto add = [&](Action a) {
    if (n < MAX_ACTIONS) out[n++] = a;
  };
  const Action stop = {"Hold to stop", "Stopping...", Command::Stop, true, Kind::Stop, Icon::Stop, 0, 0};
  // Resuming the queue can start a print, so it is held like Start. Beside another button it
  // is the quiet one.
  auto resumeQueue = [&](bool main) {
    return Action{main ? "Hold to resume queue" : "Hold to\nresume queue", "Resuming...", Command::ResumeQueue,
                  true, main ? Kind::Neutral : Kind::Quiet, main ? Icon::Play : Icon::None, 0, 0};
  };

  switch (v) {
  case View::Printing:
    add({"Pause", "Pausing...", Command::Pause, false, Kind::Neutral, Icon::Pause, 0, 0});
    add(stop);
    break;
  case View::Paused:
    add({"Resume", "Resuming...", Command::Resume, false, Kind::Go, Icon::Play, 0, 0});
    add(stop);
    break;
  case View::PlateClear:
    // Says what holding it does: with a job waiting to start by itself, it starts that job.
    add({next_starts_by_itself(s) ? "Hold: plate is clear,\nrelease the queue" : "Hold when plate is clear",
         "Clearing...", Command::ClearPlate, true, Kind::Go, Icon::Check, 0, 0});
    break;
  case View::Error:
    add({"Clear error", "Clearing...", Command::ClearErrors, false, Kind::Neutral, Icon::None, 0, 0});
    if (s.held > 0) add(resumeQueue(false));
    break;
  case View::Ready:
    add({"Hold to start", "Starting...", Command::StartNext, true, Kind::Go, Icon::Play, s.nextId, 0});
    if (s.held > 0) add(resumeQueue(false));
    break;
  case View::QueueHeld:
    add(resumeQueue(true));
    break;
  default: // nothing to do here: Idle, the offline views, Verdict (which has its own buttons)
    break;
  }
  return n;
}

int pick_panel_actions(PanelView v, const Snapshot &s, Action out[MAX_ACTIONS])
{
  int n = 0;
  auto add = [&](Action a) {
    if (n < MAX_ACTIONS) out[n++] = a;
  };
  const Action stop = {"Stop", "Stopping...", Command::Stop, true, Kind::Stop, Icon::Stop, 0, 0};
  auto resumeQueue = [&](bool main) {
    return Action{"Resume queue", "Resuming...", Command::ResumeQueue, true,
                  main ? Kind::Neutral : Kind::Quiet, Icon::None, 0, 0};
  };

  switch (v) {
  case PanelView::Heating:
  case PanelView::Printing:
  case PanelView::PrintingError:
    add({"Pause", "Pausing...", Command::Pause, false, Kind::Neutral, Icon::Pause, 0, 0});
    add(stop);
    break;
  case PanelView::Paused:
  case PanelView::PausedNoAnswer:
    add({"Resume", "Resuming...", Command::Resume, false, Kind::Go, Icon::Play, 0, 0});
    add(stop);
    break;
  case PanelView::PlateFinished:
  case PanelView::PlateFailed:
    add({"Clear plate", "Clearing...", Command::ClearPlate, true, Kind::Neutral, Icon::None, 0, 0});
    break;
  case PanelView::Error:
    add({"Clear error", "Clearing...", Command::ClearErrors, false, Kind::Neutral, Icon::None, 0, 0});
    if (s.held > 0) add(resumeQueue(false));
    break;
  case PanelView::Ready:
    add({"Start", "Starting...", Command::StartNext, true, Kind::Neutral, Icon::None, s.nextId, 0});
    if (s.held > 0) add(resumeQueue(false));
    break;
  case PanelView::QueueHeld:
    add(resumeQueue(true));
    break;
  default:
    break;
  }
  return n;
}

void format_estimated(char *out, size_t size, const Snapshot &s)
{
  if (s.remainingMin <= 0) {
    out[0] = 0;
    return;
  }
  char dur[16];
  format_duration(dur, sizeof(dur), s.remainingMin);
  snprintf(out, size, "%s estimated", dur);
}

void describe_panel_offline(int code, int printerId, char *out, size_t size)
{
  if (code == 401) {
    snprintf(out, size, "Bambuddy refused the API key. Check it in settings.");
    return;
  }
  if (code == -11) {
    snprintf(out, size, "Can't connect to Bambuddy (timed out). Retrying...");
    return;
  }
  if (code == -1) {
    snprintf(out, size, "Can't connect to Bambuddy (timed out). Retrying...");
    return;
  }
  describe_offline(code, printerId, out, size);
}

void pick_panel_face(PanelView v, const Snapshot &s, Face &f)
{
  f = Face();
  switch (v) {
  case PanelView::Heating:
    snprintf(f.headline, sizeof(f.headline), "Heating bed");
    f.headlineTone = Tone::Go;
    if (s.job[0]) snprintf(f.sub, sizeof(f.sub), "%s", s.job);
    break;
  case PanelView::Starting:
    snprintf(f.headline, sizeof(f.headline), "Starting");
    f.headlineTone = Tone::Go;
    if (s.runningName[0]) snprintf(f.sub, sizeof(f.sub), "%s", s.runningName);
    else if (s.job[0]) snprintf(f.sub, sizeof(f.sub), "%s", s.job);
    break;
  case PanelView::Paused:
  case PanelView::PausedNoAnswer:
    snprintf(f.headline, sizeof(f.headline), "Paused");
    f.headlineTone = Tone::Caution;
    break;
  case PanelView::Verdict:
    snprintf(f.headline, sizeof(f.headline), "How did it print?");
    f.headlineTone = Tone::Go;
    if (s.job[0]) snprintf(f.sub, sizeof(f.sub), "%s", s.job);
    break;
  case PanelView::PlateFinished:
    snprintf(f.headline, sizeof(f.headline), "Print finished");
    f.headlineTone = Tone::Go;
    if (!s.connected && s.nextId == 0) snprintf(f.sub, sizeof(f.sub), "Printer is switched off");
    else if (s.nextId == 0) snprintf(f.sub, sizeof(f.sub), "Nothing else queued");
    else if (next_starts_by_itself(s)) snprintf(f.sub, sizeof(f.sub), "Waiting for the plate:");
    else snprintf(f.sub, sizeof(f.sub), "Next in the queue:");
    break;
  case PanelView::PlateFailed:
    snprintf(f.headline, sizeof(f.headline), "Failed at %d%%", progress_percent(s));
    f.headlineTone = Tone::Danger;
    if (!s.connected && s.nextId == 0) snprintf(f.sub, sizeof(f.sub), "Printer is switched off");
    else if (s.nextId == 0) snprintf(f.sub, sizeof(f.sub), "Nothing else queued");
    else snprintf(f.sub, sizeof(f.sub), "Waiting for the plate:");
    break;
  case PanelView::Ready:
    snprintf(f.headline, sizeof(f.headline), "Ready");
    f.headlineTone = Tone::Go;
    if (s.nextWhy[0]) snprintf(f.sub, sizeof(f.sub), "%s", s.nextWhy);
    break;
  case PanelView::QueueHeld:
    snprintf(f.headline, sizeof(f.headline), "%d job%s held", s.held, s.held == 1 ? "" : "s");
    f.headlineTone = Tone::Caution;
    if (is(s, "FAILED") && s.job[0]) snprintf(f.sub, sizeof(f.sub), "after %s failed", s.job);
    else snprintf(f.sub, sizeof(f.sub), "after a failed print");
    break;
  case PanelView::PrinterOffline:
    snprintf(f.headline, sizeof(f.headline), "Printer offline");
    f.headlineTone = Tone::Dim;
    snprintf(f.sub, sizeof(f.sub), "Bambuddy can't reach it. Switched off?");
    break;
  case PanelView::Idle:
    f.headlineTone = Tone::Dim;
    if (s.nextId == 0) {
      snprintf(f.headline, sizeof(f.headline), "Nothing queued");
    } else {
      snprintf(f.headline, sizeof(f.headline), "Waiting");
      if (s.nextWhy[0]) snprintf(f.sub, sizeof(f.sub), "%s", s.nextWhy);
      else if (!s.nextAssigned)
        snprintf(f.sub, sizeof(f.sub), "For any printer of this model: Bambuddy picks one");
    }
    break;
  case PanelView::Offline:
    snprintf(f.headline, sizeof(f.headline), "Offline");
    describe_panel_offline(s.httpCode, s.printerId, f.sub, sizeof(f.sub));
    break;
  case PanelView::CheckSettings:
    snprintf(f.headline, sizeof(f.headline), "Check settings");
    describe_panel_offline(s.httpCode, s.printerId, f.sub, sizeof(f.sub));
    break;
  default:
    break;
  }
}

void format_duration(char *out, size_t size, int minutes)
{
  if (minutes < 0) minutes = 0;
  if (minutes >= 60) snprintf(out, size, "%dh %02dm", minutes / 60, minutes % 60);
  else snprintf(out, size, "%dm", minutes);
}

int progress_percent(const Snapshot &s)
{
  int p = (int)s.progress; // rounded down
  return p < 0 ? 0 : p > 100 ? 100 : p;
}

PrinterWindow printer_window(int total, int page)
{
  PrinterWindow w;
  if (total < 0) total = 0;
  w.pages = total > 0 ? (total + PRINTER_PAGE - 1) / PRINTER_PAGE : 1;
  if (page < 0) page = 0;
  if (page >= w.pages) page = w.pages - 1;
  w.page = page;
  w.first = page * PRINTER_PAGE;
  int rest = total - w.first;
  w.count = rest > PRINTER_PAGE ? PRINTER_PAGE : rest < 0 ? 0 : rest;
  w.up = page > 0;
  w.down = page + 1 < w.pages;
  return w;
}

void format_left(char *out, size_t size, const Snapshot &s)
{
  char dur[16];
  format_duration(dur, sizeof(dur), s.remainingMin);
  snprintf(out, size, "%s left", dur); // always "left": a bare time could be time spent
}

void format_due(char *out, size_t size, const Task &t)
{
  if (!t.timed) {
    snprintf(out, size, "%s", t.level == 2 ? "Due now" : t.level == 1 ? "Due soon" : "Not due");
    return;
  }
  // Print hours and calendar days are different clocks; say which.
  float a = t.left < 0 ? -t.left : t.left;
  int n = (int)(a + 0.5f);
  const char *unit = t.days ? (n == 1 ? "day" : "days") : (n == 1 ? "print hour" : "print hours");
  if (a < 1 || n == 0) snprintf(out, size, "%s", t.level > 0 || t.left <= 0 ? "Due now" : t.days ? "Due today" : "Due within the hour");
  else if (t.left < 0) snprintf(out, size, "Overdue by %d %s", n, unit);
  else snprintf(out, size, "Due in %d %s", n, unit);
}

static int rounded(float f) { return (int)(f < 0 ? f - 0.5f : f + 0.5f); }

void format_temps(char *out, size_t size, const Snapshot &s)
{
  if (!s.connected) {
    out[0] = 0;
    return;
  }
  // Printers without a chamber sensor report 0; leave the chamber out for them.
  if (rounded(s.chamber) > 0)
    snprintf(out, size, "Nozzle %d\xC2\xB0   Bed %d\xC2\xB0   Chamber %d\xC2\xB0", rounded(s.nozzle), rounded(s.bed),
             rounded(s.chamber));
  else
    snprintf(out, size, "Nozzle %d\xC2\xB0   Bed %d\xC2\xB0", rounded(s.nozzle), rounded(s.bed));
}

// The count goes first, where it can't be cut off by a long name.
void format_next(char *out, size_t size, const Snapshot &s)
{
  if (s.nextId == 0) {
    out[0] = 0;
    return;
  }
  char dur[16];
  format_duration(dur, sizeof(dur), s.nextSeconds / 60);
  if (s.queued > 1) snprintf(out, size, "Next of %d (%s): %s", s.queued, dur, s.nextName);
  else snprintf(out, size, "Next (%s): %s", dur, s.nextName);
}

void format_lost(char *out, size_t size, const Snapshot &s)
{
  if (s.lostSec < 90) snprintf(out, size, "No answer from Bambuddy for %d s", s.lostSec);
  else snprintf(out, size, "No answer from Bambuddy for %d min", s.lostSec / 60);
}

// As Bambuddy and the printer's own screen name them: AMS A to D with trays 1 to 4, an AMS HT
// by its letter, and the external holder or holders.
void format_slot(char *out, size_t size, const Slot &slot)
{
  if (slot.ams == EXTERNAL_AMS) snprintf(out, size, slot.tray == 0 ? "Ext" : "Ext %d", slot.tray + 1);
  else if (slot.ams >= 128) snprintf(out, size, "HT-%c", 'A' + (slot.ams - 128) % 26);
  else snprintf(out, size, "%c%d", 'A' + slot.ams % 26, slot.tray + 1);
}

void format_remaining(char *out, size_t size, int grams)
{
  if (grams < 0) out[0] = 0;
  else if (grams == 0) snprintf(out, size, "Empty");
  else snprintf(out, size, "%d g left", grams);
}

const Assignment *assignment_of(const Snapshot &s, const Slot &slot)
{
  for (int i = 0; i < s.assignedCount; i++)
    if (s.assigned[i].ams == slot.ams && s.assigned[i].tray == slot.tray) return &s.assigned[i];
  return nullptr;
}
