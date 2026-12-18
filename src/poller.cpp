#include "poller.h"
#include "response_json.h"
#include "bambuddy_api.h"
#include "bambuddy_parse.h"

#include <cstdio>
#include <cstring>

static bool is(const Snapshot &s, const char *state) { return strcmp(s.state, state) == 0; }

static bool due(bool stale, uint32_t at, uint32_t every) { return stale || millis() - at >= every; }

void poll_once(Poller &p, Snapshot &s, FetchFn fetch, void *ctx)
{
  char path[96];
  s.printerId = p.printerId;
  {
    JsonDocument filter;
    ResponseDocument doc;
    status_filter(filter);
    snprintf(path, sizeof(path), "/api/v1/printers/%d/status", p.printerId);
    s.httpCode = fetch(path, doc, filter, ctx);
    if (s.httpCode == 200 && !doc["connected"].is<bool>()) s.httpCode = ERR_BAD_JSON;
    if (s.httpCode == 200) {
      p.misses = 0;
      p.answeredAt = millis();
      s.reachable = s.everReachable = true;
      s.lostSec = 0;
      parse_status(doc, s);
    } else {
      // No answer at all (a timeout, WiFi gone for a moment) is forgiven once while the last
      // status is still on screen. An answer that says no, or an address that can't work, is
      // shown at once: waiting won't change it.
      bool noAnswer = s.httpCode < 0 && s.httpCode != ERR_HTTPS && s.httpCode != ERR_BAD_URL;
      if (!(noAnswer && s.reachable && ++p.misses < OFFLINE_AFTER)) s.reachable = false;
      if (s.everReachable) s.lostSec = (int)((millis() - p.answeredAt) / 1000);
      if (p.spoolsWanted && p.spools) {
        p.spoolsWanted = false;
        p.spools->state = SpoolState::Failed;
        p.spools->code = s.httpCode;
      }
      s.seq++;
      return;
    }
  }

  {
    // Pending items (the printer's own and "any <model>" ones; Bambuddy adds those itself), and
    // the ones it skipped after a failed print, which "resume queue" would put back.
    JsonDocument filter;
    ResponseDocument doc;
    queue_filter(filter);
    snprintf(path, sizeof(path), "/api/v1/queue/?status=pending,skipped,printing&printer_id=%d", p.printerId);
    if (fetch(path, doc, filter, ctx) != 200 || !doc.is<JsonArray>()) doc.clear();
    parse_queue(doc, p.printerId, s);
  }

  // Between Bambuddy sending a job and the printer taking it up, the printer still reports
  // whatever it was doing before (idle, or the last print finished) and the queue no longer
  // lists the job as waiting. Bambuddy's queue says "printing" for it all the same.
  bool atWork = is(s, "RUNNING") || is(s, "PAUSE") || is(s, "PREPARE") || is(s, "SLICING");
  if (atWork && s.runningId != 0) p.workedOnId = s.runningId;
  s.sending = s.connected && !atWork && s.runningId != 0 && s.runningId != p.workedOnId;

  // The outcome question belongs to a finished print; while one is under way there is none.
  if (is(s, "RUNNING") || is(s, "PAUSE") || is(s, "PREPARE") || is(s, "SLICING")) {
    s.verdictPending = false;
  } else {
    JsonDocument filter;
    ResponseDocument doc;
    last_print_filter(filter);
    s.verdictPending = false;
    s.lastPrintKnown = false;
    s.archiveId = s.runId = 0;
    // The newest finished run of this printer alone, not every printer's last archive.
    snprintf(path, sizeof(path), "/api/v1/print-log/?printer_id=%d&limit=1", p.printerId);
    if (fetch(path, doc, filter, ctx) == 200) {
      parse_last_print(doc, p.printerId, s);
      if (s.verdictPending && s.archiveId == p.refusedArchive && s.runId == p.refusedRun) s.verdictPending = false;
    }
  }

  if (due(p.tasksStale, p.tasksPolledAt, TASKS_POLL_MS)) {
    JsonDocument filter;
    ResponseDocument doc;
    tasks_filter(filter);
    snprintf(path, sizeof(path), "/api/v1/maintenance/printers/%d", p.printerId);
    s.tasksKnown = false;
    s.taskCount = s.tasksDue = s.tasksWarn = 0;
    if (fetch(path, doc, filter, ctx) == 200) parse_tasks(doc, s);
    // Also after a failure: try again in a minute, not on every poll.
    p.tasksStale = false;
    p.tasksPolledAt = millis();
  }

  if (due(p.settingsStale, p.settingsPolledAt, SETTINGS_POLL_MS)) {
    JsonDocument filter;
    ResponseDocument doc;
    settings_filter(filter);
    s.settingsKnown = s.requirePlateClear = false;
    if (fetch("/api/v1/settings/", doc, filter, ctx) == 200) parse_settings(doc, s);
    p.settingsStale = false;
    p.settingsPolledAt = millis();
  }

  // Only for a printer that has somewhere to put a spool.
  if (s.slotCount > 0 && due(p.assignedStale, p.assignedPolledAt, ASSIGNED_POLL_MS)) {
    JsonDocument filter;
    ResponseDocument doc;
    assignments_filter(filter);
    snprintf(path, sizeof(path), "/api/v1/inventory/assignments?printer_id=%d", p.printerId);
    s.assignedKnown = false;
    s.assignedCount = 0;
    if (fetch(path, doc, filter, ctx) == 200 && doc.is<JsonArray>()) parse_assignments(doc, p.printerId, s);
    p.assignedStale = false;
    p.assignedPolledAt = millis();
  }

  if (p.spoolsWanted && p.spools) {
    p.spoolsWanted = false;
    JsonDocument filter;
    ResponseDocument doc;
    spools_filter(filter);
    int code = fetch("/api/v1/inventory/spools", doc, filter, ctx);
    if (code == 200 && !doc.is<JsonArray>()) code = ERR_BAD_JSON;
    if (code != 200 || !parse_spools(doc, *p.spools)) {
      p.spools->state = SpoolState::Failed;
      p.spools->code = code == 200 ? ERR_NO_MEMORY : code;
    }
  }

  s.seq++;
}

static void tally(Roster &r)
{
  r.connected = r.printing = r.errors = 0;
  for (int i = 0; i < r.count; i++) {
    PrinterPill pill = r.printers[i].pill;
    if (pill != PrinterPill::Offline) r.connected++;
    if (pill == PrinterPill::Printing) r.printing++;
    if (pill == PrinterPill::Error) r.errors++;
  }
}

// The card already on `r` for this id, so a name-only refresh keeps the progress it had.
static const PrinterCard *previous(const Roster &r, int id)
{
  for (int i = 0; i < r.count; i++)
    if (r.printers[i].id == id) return &r.printers[i];
  return nullptr;
}

bool poll_roster(Roster &r, FetchFn fetch, void *ctx, bool withStatus)
{
  JsonDocument listFilter;
  ResponseDocument list;
  listFilter[0]["id"] = true;
  listFilter[0]["name"] = true;
  listFilter[0]["model"] = true;
  if (fetch("/api/v1/printers/", list, listFilter, ctx) != 200 || !list.is<JsonArray>()) return false;

  // The rows and the roster being built are static, not on the stack. Sixteen cards are
  // several kilobytes, and this runs on the background task while an HTTP reply is parsed.
  // Sitting on that task's stack rebooted the panel at "Asking Bambuddy...".
  struct Row {
    int id;
    char name[24];
    char model[51];
  };
  static Row rows[MAX_PRINTERS];
  int n = 0;
  for (JsonObjectConst p : list.as<JsonArray>()) {
    if (n >= MAX_PRINTERS) break;
    int id = p["id"] | 0;
    if (id <= 0) continue;
    Row &row = rows[n++];
    row = Row();
    row.id = id;
    copy_ascii(row.name, sizeof(row.name), p["name"] | "Printer");
    copy_ascii(row.model, sizeof(row.model), p["model"] | "");
  }

  static Roster next;
  next = Roster();
  next.seq = r.seq;
  next.attempted = r.attempted;
  JsonDocument filter;
  if (withStatus) card_filter(filter);
  for (int i = 0; i < n; i++) {
    PrinterCard &card = next.printers[next.count++];
    card.id = rows[i].id;
    memcpy(card.name, rows[i].name, sizeof(card.name));
    // A name-only refresh keeps the job it already had. `r` is still that roster here.
    if (!withStatus)
      if (const PrinterCard *old = previous(r, rows[i].id)) {
        memcpy(card.job, old->job, sizeof(card.job));
        card.progress = old->progress;
        card.remainingMin = old->remainingMin;
        card.pill = old->pill;
      }
    // The model lives on the printer record, so a name-only refresh still updates it.
    copy_ascii(card.model, sizeof(card.model), rows[i].model);
    if (!withStatus) continue;
    char path[48];
    snprintf(path, sizeof(path), "/api/v1/printers/%d/status", card.id);
    ResponseDocument doc;
    char name[sizeof(card.name)];
    memcpy(name, card.name, sizeof(name));
    if (fetch(path, doc, filter, ctx) == 200) parse_printer_card(doc, card);
    else card.pill = PrinterPill::Offline;
    if (!card.name[0]) memcpy(card.name, name, sizeof(card.name));
  }

  next.known = true;
  tally(next);
  r = next;
  return true;
}

void poller_after_command(Poller &p, const Job &job, int code)
{
  if (job.cmd == Command::PerformTask) p.tasksStale = true;
  if (job.cmd == Command::AssignSpool || job.cmd == Command::UnassignSpool) p.assignedStale = true;
  if (job.cmd == Command::LoadSpools) {
    p.spoolsWanted = true;
    if (p.spools) p.spools->state = SpoolState::Loading;
  }
  bool answer = job.cmd == Command::VerdictGood || job.cmd == Command::VerdictReject;
  if (answer && (code == 401 || code == 403)) {
    p.refusedArchive = job.arg;
    p.refusedRun = job.arg2;
  }
}
