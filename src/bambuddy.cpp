#include "bambuddy.h"
#include "bambuddy_api.h"
#include "poller.h"
#include "settings.h"
#include "http_json.h"
#include "ui_logic.h"
#include "version.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>

static const uint32_t POLL_MS = 4000;
static const uint32_t HEALTH_LOG_MS = 60000;
static const uint32_t SETTLE_MS = 400; // give the printer a moment after a command before re-reading

static Snapshot shared;
static SemaphoreHandle_t lock;
static QueueHandle_t commands;
static Poller poller;
static Snapshot local; // worked on by the background task, then published in one go
struct QueuedCommand {
  Job job;
  CommandTarget expected;
  uint32_t request, queuedAt;
};
// The spool list: the task's own, and the copy the screen reads rows from (under `lock`).
static SpoolStore taskSpools, sharedSpools;

static void publish_spools()
{
  xSemaphoreTake(lock, portMAX_DELAY);
  if (!spools_copy(taskSpools, sharedSpools)) {
    sharedSpools.state = SpoolState::Failed;
    sharedSpools.code = ERR_NO_MEMORY;
  }
  xSemaphoreGive(lock);
}

static bool begin_request(HTTPClient &http, WiFiClient &client, const char *path)
{
  String url = settings.url + path;
  if (!http.begin(client, url)) return false;
  http.useHTTP10(true); // no chunked encoding, so the body can be parsed straight off the socket
  http.setConnectTimeout(3000);
  http.setTimeout(5000);
  http.setUserAgent(FW_USER_AGENT); // so Bambuddy's log says which firmware asked
  http.addHeader("X-API-Key", settings.key);
  http.addHeader("Accept", "application/json");
  return true;
}

static int precheck()
{
  if (WiFi.status() != WL_CONNECTED) return ERR_NO_WIFI;
  if (settings.url.startsWith("https://")) return ERR_HTTPS;
  return 0;
}

static void publish_toast()
{
  xSemaphoreTake(lock, portMAX_DELAY);
  memcpy(shared.toast, local.toast, sizeof(shared.toast));
  shared.toastBad = local.toastBad;
  shared.toastSeq = local.toastSeq;
  shared.answeredRequest = local.answeredRequest;
  xSemaphoreGive(lock);
}

static int send_request(const Job &job, const Request &r, CommandReply &reply)
{
  if (int err = precheck()) return err;
  ResponseClient client;
  HTTPClient http;
  if (!begin_request(http, client, r.path)) return ERR_BAD_URL;
  if (r.body[0]) http.addHeader("Content-Type", "application/json");
  int code = http.sendRequest(r.method, (uint8_t *)r.body, strlen(r.body));
  if (client.exceeded()) code = ERR_BAD_JSON;
  if ((code == 409 && job.cmd == Command::StartNext) ||
      (code == 200 && (job.cmd == Command::AssignSpool || job.cmd == Command::ResumeQueue)) ||
      (code == 201 && job.cmd == Command::AssignSpool)) {
    JsonDocument filter;
    filter["detail"]["code"] = true;
    for (const char *key : {"pending_config", "restored", "acknowledged"}) filter[key] = true;
    ResponseDocument doc;
    if (read_json(http, doc, filter) == 200) {
      snprintf(reply.conflict, sizeof(reply.conflict), "%s", doc["detail"]["code"] | "");
      reply.configurationPending = doc["pending_config"] | false;
      reply.noQueueChanges = (doc["restored"] | -1) == 0 && (doc["acknowledged"] | -1) == 0;
    }
  }
  http.end();
  return code;
}

static int fetch(const char *path, JsonDocument &doc, const JsonDocument &filter, void *)
{
  if (int err = precheck()) return err;
  ResponseClient client;
  HTTPClient http;
  if (!begin_request(http, client, path)) return ERR_BAD_URL;
  int code = http.GET();
  if (client.exceeded()) code = ERR_BAD_JSON;
  if (code == 200) code = read_json(http, doc, filter);
  http.end();
  return code;
}

static void process_command(const QueuedCommand &command)
{
  const Job &job = command.job;
  // Read the relevant records again before acting. Only this task owns the HTTP client.
  if (job.cmd == Command::PerformTask) poller.tasksStale = true;
  if (job.cmd == Command::AssignSpool || job.cmd == Command::UnassignSpool) poller.assignedStale = true;
  if (job.cmd == Command::ClearPlate || job.cmd == Command::StartNext) poller.settingsStale = true;
  poll_once(poller, local, fetch, nullptr);
  Request r;
  CommandReply reply;
  int code = command_stale(job, local, command.expected, millis() - command.queuedAt);
  // The printer the button was pressed for, not whichever one is selected by the time this runs.
  if (!code && !command_request(job, command.expected.printer, r)) code = ERR_STALE;
  if (!code) {
    code = send_request(job, r, reply);
    Serial.printf("[bambuddy] %s %s -> %d\n", r.method, r.path, code);
  } else {
    Serial.printf("[bambuddy] command %d not sent: %d\n", int(job.cmd), code);
  }
  local.toastBad = !command_result(job, code, local.toast, sizeof(local.toast), reply);
  local.answeredRequest = command.request;
  ++local.toastSeq;
  publish_toast();
  poller_after_command(poller, job, code);
  vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
}

// What the screen asked for between polls. The task is the only one that changes `poller`.
static TaskHandle_t worker = nullptr;
static Roster localRoster, sharedRoster;
struct Wish {
  uint32_t seq = 0;
  bool fleet = false;
  int printerId = 0;
};
static Wish wish, applied;
static bool discover = true;
static bool fleet = false;
static uint32_t namesAt = 0;

static void wish_for(bool toFleet, int printerId)
{
  if (!lock) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  wish.fleet = toFleet;
  wish.printerId = printerId;
  wish.seq++;
  xSemaphoreGive(lock);
  if (worker) xTaskNotifyGive(worker);
}

// The previous printer's job must not flash under the new one's name.
static void reset_printer(int id)
{
  uint32_t toastSeq = local.toastSeq;
  local = Snapshot();
  local.toastSeq = toastSeq;
  local.printerId = id;
  local.seq = 0;
  poller.printerId = id;
  poller.tasksStale = poller.settingsStale = poller.assignedStale = true;
  poller.tasksPolledAt = poller.settingsPolledAt = poller.assignedPolledAt = 0;
  poller.misses = 0;
  poller.workedOnId = 0;
  poller.answeredAt = 0;
  poller.refusedArchive = poller.refusedRun = 0;
}

static void apply_wish()
{
  Wish w;
  xSemaphoreTake(lock, portMAX_DELAY);
  w = wish;
  xSemaphoreGive(lock);
  if (w.seq == applied.seq) return;
  applied = w;
  discover = false;
  fleet = w.fleet;
  if (w.fleet || w.printerId <= 0) return;
  if (w.printerId != poller.printerId) reset_printer(w.printerId);
  else poller.printerId = w.printerId;
}

// A command queued for the printer we just left is not sent on to the next one.
static void reject_queued(const QueuedCommand &command)
{
  snprintf(local.toast, sizeof(local.toast), "Status changed. Check the screen.");
  local.toastBad = true;
  local.answeredRequest = command.request;
  local.settledRequest = command.request;
  local.toastSeq++;
}

static void read_roster(bool withStatus)
{
  bool first = !localRoster.attempted;
  bool ok = poll_roster(localRoster, fetch, nullptr, withStatus);
  if (ok || first) {
    localRoster.attempted = true;
    localRoster.seq++;
  }
  // A failed refresh waits out the minute too, or a silent server would be asked on every pass.
  if (ok || !withStatus) namesAt = millis();
}

static void task(void *)
{
  worker = xTaskGetCurrentTaskHandle();
  uint32_t healthAt = 0;
  for (;;) {
    uint32_t wait = (local.seq || localRoster.attempted) ? POLL_MS : 0;
    ulTaskNotifyTake(pdTRUE, wait ? pdMS_TO_TICKS(wait) : 0);

    QueuedCommand command;
    bool received = xQueueReceive(commands, &command, 0) == pdTRUE;
    bool loadSpools = received && command.job.cmd == Command::LoadSpools;

    // The first pass lists printers before any wish, so a wake at startup cannot skip it.
    bool listed = false;
    if (discover) {
      read_roster(true);
      listed = true;
      discover = false;
      int count = localRoster.known ? localRoster.count : 0;
#if defined(SCREEN_H) && SCREEN_H == 272
      // The 480x272 panel starts on Home, which keeps reading the fleet until a printer is opened.
      fleet = true;
      (void)count;
#else
      if (count > 1) {
        fleet = true;
      } else {
        fleet = false;
        int id = count == 1 ? localRoster.printers[0].id : settings.printerId;
        if (id > 0 && id != poller.printerId) reset_printer(id);
        else if (id > 0) poller.printerId = id;
        namesAt = millis();
      }
#endif
    } else {
      apply_wish();
    }

    if (fleet) {
      if (received) reject_queued(command);
      if (!listed) read_roster(true);
    } else {
      if (loadSpools) {
        poller_after_command(poller, command.job, 0);
        publish_spools();
      } else if (received) {
        process_command(command);
      }
      poll_once(poller, local, fetch, nullptr);
      if (loadSpools) publish_spools();
      else if (received) local.settledRequest = command.request;
      if (millis() - namesAt >= ROSTER_NAMES_MS) read_roster(false);
    }

    xSemaphoreTake(lock, portMAX_DELAY);
    shared = local;
    sharedRoster = localRoster;
    xSemaphoreGive(lock);

    if (millis() - healthAt >= HEALTH_LOG_MS) {
      healthAt = millis();
      Serial.printf("[health] fw %s, stack left %u B, heap free %u B, lowest %u B, biggest block %u B\n",
                    FW_VERSION, (unsigned)uxTaskGetStackHighWaterMark(nullptr), (unsigned)ESP.getFreeHeap(),
                    (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
    }
  }
}

bool bambuddy_begin()
{
  poller.printerId = settings.printerId;
  local.printerId = settings.printerId; // so the list can outline it before a status has arrived
  poller.spools = &taskSpools;
  lock = xSemaphoreCreateMutex();
  commands = xQueueCreate(4, sizeof(QueuedCommand));
  // 12 KB: the HTTP client and the JSON reader sit on this stack. The roster itself does not.
  if (lock && commands && xTaskCreatePinnedToCore(task, "bambuddy", 12288, nullptr, 1, nullptr, 0) == pdPASS)
    return true;
  if (commands) vQueueDelete(commands);
  if (lock) vSemaphoreDelete(lock);
  commands = nullptr;
  lock = nullptr;
  return false;
}

bool bambuddy_send(Command c, int arg, int arg2, CommandTarget target, uint32_t request)
{
  QueuedCommand queued = {{c, arg, arg2}, target, request, millis()};
  if (!commands || xQueueSend(commands, &queued, 0) != pdTRUE) return false;
  if (worker) xTaskNotifyGive(worker); // the task waits on a notification, not on the queue
  return true;
}

void bambuddy_roster(Roster &out)
{
  if (!lock) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  out = sharedRoster;
  xSemaphoreGive(lock);
}

void bambuddy_watch_fleet() { wish_for(true, 0); }

void bambuddy_select(int printerId) { wish_for(false, printerId); }

int bambuddy_spools(const char *material, int offset, Spool *out, int max, int &total, SpoolState &state)
{
  total = 0;
  state = SpoolState::None;
  if (!lock) return 0;
  xSemaphoreTake(lock, portMAX_DELAY);
  state = sharedSpools.state;
  int n = spools_page(sharedSpools, material, offset, out, max, total);
  xSemaphoreGive(lock);
  return n;
}

int bambuddy_spool_materials(char out[][SPOOL_MATERIAL], int max)
{
  if (!lock) return 0;
  xSemaphoreTake(lock, portMAX_DELAY);
  int n = spools_materials(sharedSpools, out, max);
  xSemaphoreGive(lock);
  return n;
}

bool bambuddy_spool(int id, Spool &out)
{
  if (!lock) return false;
  xSemaphoreTake(lock, portMAX_DELAY);
  bool found = sharedSpools.state == SpoolState::Ready && spools_find(sharedSpools, id, out);
  xSemaphoreGive(lock);
  return found;
}

void bambuddy_snapshot(Snapshot &out)
{
  if (!lock) return;
  xSemaphoreTake(lock, portMAX_DELAY);
  out = shared;
  xSemaphoreGive(lock);
}
