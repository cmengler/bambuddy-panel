// Compile-time cycler: tap the status screen to walk every mockup state without a printer.
#include "ui_panel.h"

#ifdef PANEL_STATUS_CYCLE
#include <cstdio>
#include <cstring>

static void set(char *dst, size_t n, const char *src) { snprintf(dst, n, "%s", src); }

static Snapshot base()
{
  Snapshot s;
  s.seq = 1;
  s.printerId = 1;
  s.reachable = s.everReachable = s.connected = true;
  s.httpCode = 200;
  s.settingsKnown = s.queueKnown = s.lastPrintKnown = s.requirePlateClear = true;
  s.tasksKnown = true;
  s.tasksDue = 2;
  set(s.name, sizeof(s.name), "X1C");
  set(s.state, sizeof(s.state), "IDLE");
  s.nozzle = 220;
  s.bed = 60;
  s.chamber = 38;
  s.slotCount = 1;
  return s;
}

static void queue2(Snapshot &s)
{
  s.nextId = 42;
  s.queued = 2;
  s.nextAssigned = true;
  s.nextSeconds = 3 * 3600 + 12 * 60;
  set(s.nextName, sizeof(s.nextName), "Articulated_dragon_plate_1");
  s.moreCount = 1;
  set(s.more[0].name, sizeof(s.more[0].name), "Phone_stand_v3");
  s.more[0].seconds = 48 * 60;
}

static Snapshot heating()
{
  Snapshot s = base();
  set(s.state, sizeof(s.state), "PREPARE");
  set(s.job, sizeof(s.job), "Fidget_gears_plate_2");
  s.remainingMin = 100;
  return s;
}

static Snapshot printing_error()
{
  Snapshot s = base();
  set(s.state, sizeof(s.state), "RUNNING");
  set(s.job, sizeof(s.job), "Fidget_gears_plate_2");
  s.progress = 42;
  s.remainingMin = 83;
  s.layer = 86;
  s.totalLayers = 203;
  s.errorCount = 1;
  set(s.errors[0], sizeof(s.errors[0]), "Filament runout. AMS slot 2 is empty. Load filament, then clear the error.");
  return s;
}

static Snapshot starting()
{
  Snapshot s = heating();
  set(s.state, sizeof(s.state), "IDLE");
  s.sending = true;
  set(s.runningName, sizeof(s.runningName), "Fidget_gears_plate_2");
  return s;
}

static Snapshot paused()
{
  Snapshot s = base();
  set(s.state, sizeof(s.state), "PAUSE");
  set(s.job, sizeof(s.job), "Cable_clip_x12");
  s.progress = 64;
  s.remainingMin = 12;
  s.layer = 78;
  s.totalLayers = 120;
  return s;
}

static Snapshot paused_lost()
{
  Snapshot s = paused();
  s.reachable = false;
  s.lostSec = 42;
  s.httpCode = -11;
  return s;
}

static Snapshot verdict()
{
  Snapshot s = base();
  set(s.state, sizeof(s.state), "FINISH");
  set(s.job, sizeof(s.job), "Fidget_gears_plate_2");
  s.verdictPending = true;
  s.archiveId = 15;
  s.runId = 26;
  s.nozzle = 28;
  s.bed = 26;
  s.chamber = 27;
  return s;
}

static Snapshot finished()
{
  Snapshot s = base();
  set(s.state, sizeof(s.state), "FINISH");
  set(s.job, sizeof(s.job), "Fidget_gears_plate_2");
  s.awaitingPlateClear = true;
  queue2(s);
  return s;
}

static Snapshot failed()
{
  Snapshot s = base();
  set(s.state, sizeof(s.state), "FAILED");
  set(s.job, sizeof(s.job), "Fidget_gears_plate_2");
  s.progress = 37;
  s.awaitingPlateClear = true;
  queue2(s);
  s.queued = 1;
  s.moreCount = 0;
  return s;
}

static Snapshot printer_offline()
{
  Snapshot s = base();
  s.connected = false;
  s.state[0] = 0;
  return s;
}

static Snapshot error()
{
  Snapshot s = base();
  set(s.state, sizeof(s.state), "FAILED");
  set(s.job, sizeof(s.job), "Fidget_gears_plate_2");
  s.errorCount = 3;
  set(s.errors[0], sizeof(s.errors[0]), "Filament runout. AMS slot 2 is empty. Load filament, then clear the error.");
  set(s.errors[1], sizeof(s.errors[1]), "The nozzle is clogged. Please check the hotend and extruder.");
  set(s.errors[2], sizeof(s.errors[2]), "The heatbed temperature is abnormal.");
  s.held = 1;
  return s;
}

static Snapshot ready()
{
  Snapshot s = base();
  queue2(s);
  s.nextManual = true;
  return s;
}

static Snapshot held()
{
  Snapshot s = base();
  set(s.state, sizeof(s.state), "FAILED");
  set(s.job, sizeof(s.job), "Fidget_gears_plate_2");
  s.held = 2;
  queue2(s);
  return s;
}

static Snapshot idle()
{
  Snapshot s = base();
  queue2(s);
  s.queued = 3;
  s.nextAssigned = false;
  s.moreCount = 2;
  set(s.more[1].name, sizeof(s.more[1].name), "Cable_clip_x12");
  s.more[1].seconds = 65 * 60;
  s.nozzle = 28;
  s.bed = 26;
  s.chamber = 27;
  return s;
}

static Snapshot offline()
{
  Snapshot s;
  s.seq = 1;
  s.printerId = 1;
  s.httpCode = -11;
  return s;
}

static Snapshot check_settings()
{
  Snapshot s;
  s.seq = 1;
  s.printerId = 1;
  s.everReachable = true;
  s.httpCode = 401;
  return s;
}

static Snapshot printing()
{
  Snapshot s = printing_error();
  s.errorCount = 0;
  s.errors[0][0] = 0;
  return s;
}

static Snapshot (*const makers[])() = {
    heating, printing, printing_error, starting, paused, paused_lost, verdict, finished, failed,
    printer_offline, error, ready, held, idle, offline, check_settings,
};
static const int makerCount = sizeof(makers) / sizeof(makers[0]);
static int cycleAt = 0;
static Snapshot cycleSnap;
static uint32_t cycleSeq = 1;

const Snapshot &panel_cycle_snapshot()
{
  cycleSnap = makers[cycleAt]();
  cycleSnap.seq = cycleSeq;
  return cycleSnap;
}

void panel_cycle_tap()
{
  cycleAt = (cycleAt + 1) % makerCount;
  cycleSeq++;
}

bool panel_cycle_active() { return true; }
#endif
