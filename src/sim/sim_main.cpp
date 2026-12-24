// Desktop simulator: runs the panel's real UI code in a window the size of a panel's screen.
//
//   program                 interactive, made-up states (Left/Right to switch, Q to quit)
//   program --live          interactive, read-only status from a real Bambuddy
//                           (BAMBUDDY_URL and BAMBUDDY_KEY; the printer list chooses which
//                           one, and BAMBUDDY_PRINTER is optional)
//   program --shots <dir>   no window; writes a .bmp of every screen the panel can show, the
//                           same with the touch targets framed (targets/), and checks.txt
//   program --web <dir>     writes the settings web page as the panel would serve it, in each
//                           of its states, as .html files
//   program --demo <dir>    no window; plays a scripted tour of the panel and writes it as raw
//                           video frames (tools/demo.sh makes a GIF and a video of them)
//   --size <W>x<H>          with any of the above: another screen than 320x240, e.g. 480x320
//
// Buttons work with the mouse. Commands change the made-up state and print the request the
// panel would send; nothing is ever sent anywhere, in live mode either.
//
// What is the panel's own code here: ui*.cpp, the parsing, the request building and the polling
// round (poller.cpp). What is stood in for: the display and touch drivers, the background task
// and HTTP (curl, in this thread), the LED, and Bambuddy itself in made-up mode.
#include <SDL2/SDL.h>
#include <lvgl.h>

#include <curl/curl.h>
#include <climits>

#include <chrono>
#include <cctype>
#include <sys/stat.h>
#include <string>
#include <vector>

#include "bambuddy_api.h"
#include "bambuddy_parse.h"
#include "checks.h"
#include "display.h"
#include "icons.h"
#include "fw_check.h"
#include "messages.h"
#include "poller.h"
#include "scenarios.h"
#include "setup_page.h"
#include "spools.h"
#include "ui.h"
#if defined(SCREEN_H) && SCREEN_H == 272
#include "ui/480x272/ui_home.h"
#include "ui_internal.h"
#endif

static Snapshot cur;
#ifdef SCREEN_W
static int screenW = SCREEN_W, screenH = SCREEN_H; // --size
#else
static int screenW = 320, screenH = 240; // --size
#endif
static bool live = false;
static bool ledR, ledG, ledB;
static Poller poller;
// Live mode, mirroring the panel's background task: list printers first, and while the list is
// on screen keep reading the fleet instead of one printer's queue.
static Roster liveRoster;
static bool liveFleet = false;
static bool liveDiscover = true;
static bool livePollSoon = false;
static uint32_t liveNamesAt = 0;
static int savedPrinterId = 0; // BAMBUDDY_PRINTER, when it was set

// ---------------------------------------------------------------- what the panel code calls

// For the picture of a dimmed panel: when set, the clock jumps a minute ahead once that many
// milliseconds have passed without a touch, so the screenshots needn't wait it out.
static int restAfterMs = 0;
static uint32_t skipped = 0, quietSince = 0;
static bool fingerDown = false; // a pretend finger, for screenshots of pressed buttons

// The demo runs on a clock of its own, so it takes the same frames every time and needn't
// wait for its minute to pass.
static bool virtualClock = false;
static uint32_t virtualMs = 0;
static void demo_frames_until_now();

uint32_t millis()
{
  if (virtualClock) return virtualMs;
  using namespace std::chrono;
  static const auto start = steady_clock::now();
  uint32_t real = (uint32_t)duration_cast<milliseconds>(steady_clock::now() - start).count();
  if (fingerDown || !restAfterMs) quietSince = real;
  else if (real - quietSince > (uint32_t)restAfterMs) {
    skipped += 61000;
    quietSince = real;
  }
  return real + skipped;
}

void display_led(bool r, bool g, bool b)
{
  ledR = r;
  ledG = g;
  ledB = b;
}

static int backlight = 100;
void display_brightness(uint8_t percent) { backlight = percent; }

void panel_restart(bool intoSettings)
{
  printf("[sim] the panel would restart%s\n", intoSettings ? " into its settings screen" : "");
}

// The previous printer's job must not flash under the new one's name.
static void reset_live_printer(int id)
{
  uint32_t toastSeq = cur.toastSeq;
  cur = Snapshot();
  cur.toastSeq = toastSeq;
  cur.printerId = id;
  poller.printerId = id;
  poller.tasksStale = poller.settingsStale = poller.assignedStale = true;
  poller.tasksPolledAt = poller.settingsPolledAt = poller.assignedPolledAt = 0;
  poller.misses = 0;
  poller.workedOnId = 0;
  poller.answeredAt = 0;
  poller.refusedArchive = poller.refusedRun = 0;
}

void panel_select_printer(int id)
{
  if (!live) {
    cur.printerId = id; // the screenshot tour checks the tap landed on this printer
    return;
  }
  bool wasFleet = liveFleet;
  liveFleet = false;
  if (id <= 0) return;
  if (id != poller.printerId) {
    reset_live_printer(id);
    livePollSoon = true; // the list stays up until this printer's first status
  } else {
    poller.printerId = id;
    cur.printerId = id;
    if (wasFleet) livePollSoon = true;
  }
}

void panel_show_printers()
{
  if (!live) return;
  liveFleet = true;
  livePollSoon = true;
}

static void toast(const char *text, bool bad)
{
  snprintf(cur.toast, sizeof(cur.toast), "%s", text);
  cur.toastBad = bad;
  cur.toastSeq++;
}

static void start_next()
{
  snprintf(cur.state, sizeof(cur.state), "RUNNING");
  snprintf(cur.job, sizeof(cur.job), "%s", cur.nextName);
  cur.progress = 0;
  cur.layer = 0;
  cur.remainingMin = cur.nextSeconds / 60;
  cur.nextId = 0;
  cur.queued = cur.queued > 0 ? cur.queued - 1 : 0;
}

// ---------------------------------------------------------------- made-up inventory

static SpoolStore inventory;
static int spoolsReadyAfterMs = 700; // how long the pretend Bambuddy takes over the list
static uint32_t spoolsAskedAt = 0;
static bool spoolsFail = false;      // for the picture of a list that didn't come

static void make_inventory()
{
  static const struct {
    const char *material, *brand;
  } kinds[] = {{"PLA", "Bambu Lab"}, {"PLA", "Prusament"}, {"PLA", "eSun"},      {"PETG", "Prusament"},
               {"PETG", "Bambu Lab"}, {"ABS", "Bambu Lab"}, {"TPU", "Polymaker"}, {"PA6-CF", "Polymaker"}};
  static const struct {
    const char *name;
    uint32_t rgb;
  } colours[] = {{"Jade White", 0xF5F5F0}, {"Galaxy Black", 0x101010}, {"Fire Engine Red", 0xC12E1F},
                 {"Azure Blue", 0x2F6FDB}, {"Grass Green", 0x1F8A3B},  {"Signal Yellow with a long name", 0xF2C037}};
  if (!inventory.items) inventory.items = (Spool *)calloc(MAX_SPOOLS, sizeof(Spool));
  inventory.count = 0;
  int id = 1;
  for (const auto &k : kinds)
    for (const auto &c : colours) {
      if ((id * 7) % 5 == 0) { // not every brand has every colour
        id++;
        continue;
      }
      Spool &sp = inventory.items[inventory.count++];
      sp = Spool();
      sp.id = id++;
      snprintf(sp.material, sizeof(sp.material), "%s", k.material);
      spool_name(sp.name, sizeof(sp.name), k.brand, nullptr, c.name);
      sp.rgb = c.rgb;
      sp.remainG = id % 9 == 0 ? -1 : id % 11 == 0 ? 0 : (id * 137) % 1000;
    }
  inventory.total = inventory.count;
}

int bambuddy_spools(const char *material, int offset, Spool *out, int max, int &total, SpoolState &state)
{
  state = inventory.state;
  if (state != SpoolState::Ready) {
    total = 0;
    return 0;
  }
  return spools_page(inventory, material, offset, out, max, total);
}

int bambuddy_spool_materials(char out[][SPOOL_MATERIAL], int max)
{
  return inventory.state == SpoolState::Ready ? spools_materials(inventory, out, max) : 0;
}

bool bambuddy_spool(int id, Spool &out)
{
  return inventory.state == SpoolState::Ready && spools_find(inventory, id, out);
}

// Pretends to be Bambuddy: applies the command to the made-up state.
static void apply(const Job &job)
{
  switch (job.cmd) {
  case Command::Pause:  snprintf(cur.state, sizeof(cur.state), "PAUSE"); break;
  case Command::Resume: snprintf(cur.state, sizeof(cur.state), "RUNNING"); break;
  case Command::Stop:
    snprintf(cur.state, sizeof(cur.state), "FAILED");
    cur.awaitingPlateClear = true; // Bambuddy raises the gate after any print that ends
    break;
  case Command::ClearPlate:
    cur.awaitingPlateClear = false;
    if (cur.nextId != 0 && !cur.nextManual) start_next();
    else snprintf(cur.state, sizeof(cur.state), "IDLE");
    break;
  case Command::ClearErrors:   cur.errorCount = 0; break;
  case Command::ResumeQueue:   cur.queued += cur.held; cur.held = 0; break;
  case Command::StartNext:     start_next(); break;
  case Command::VerdictGood:
  case Command::VerdictReject: cur.verdictPending = false; break;
  case Command::AssignSpool:
  case Command::UnassignSpool: {
    int ams = slot_ams(job.arg2), tray = slot_tray(job.arg2), n = 0;
    for (int i = 0; i < cur.assignedCount; i++) // out of this slot, and (a move) out of any other
      if (!(cur.assigned[i].ams == ams && cur.assigned[i].tray == tray) && cur.assigned[i].spoolId != job.arg)
        cur.assigned[n++] = cur.assigned[i];
    cur.assignedCount = n;
    if (job.cmd == Command::AssignSpool && n < MAX_SLOTS) {
      Assignment &a = cur.assigned[cur.assignedCount++];
      a = Assignment();
      a.ams = (uint8_t)ams;
      a.tray = (uint8_t)tray;
      a.spoolId = job.arg;
      for (int i = 0; i < inventory.count; i++)
        if (inventory.items[i].id == job.arg) {
          snprintf(a.name, sizeof(a.name), "%s", inventory.items[i].name);
          a.remainG = inventory.items[i].remainG;
        }
    }
    break;
  }
  case Command::LoadSpools: break; // handled where it is sent
  case Command::PerformTask:
    cur.tasksDue = cur.tasksWarn = 0;
    for (int i = 0; i < cur.taskCount; i++) {
      Task &t = cur.tasks[i];
      if (t.id == job.arg) {
        t.level = 0;
        t.left = t.days ? 30 : 100;
      }
      if (t.level == 2) cur.tasksDue++;
      if (t.level == 1) cur.tasksWarn++;
    }
    break;
  }
}

// A command takes Bambuddy a moment, as it does on the panel: the answer comes after
// `answerAfterMs`, and the made-up state is "read again" a little after that.
static unsigned mockCommands = 0;
static int answerAfterMs = 500;
static const int SETTLE_MS = 400;
static struct {
  bool waiting = false, settling = false;
  Job job;
  uint32_t request;
  uint32_t at = 0;
} sent;

bool bambuddy_send(Command c, int arg, int arg2, CommandTarget, uint32_t request)
{
  if (c == Command::LoadSpools) { // nothing is sent: the list is read again
    inventory.state = SpoolState::Loading;
    spoolsAskedAt = millis();
    return true;
  }
  if (sent.waiting) return false;
  ++mockCommands;
  sent.job = {c, arg, arg2};
  sent.request = request;
  sent.waiting = true;
  sent.at = millis();
  return true;
}

// Call often: answers the command that was sent, when its time has come.
static void bambuddy_tick()
{
  if (inventory.state == SpoolState::Loading && millis() - spoolsAskedAt >= (uint32_t)spoolsReadyAfterMs) {
    if (spoolsFail) inventory.state = SpoolState::Failed;
    else {
      make_inventory();
      inventory.state = SpoolState::Ready;
    }
  }
  if (sent.waiting && millis() - sent.at >= (uint32_t)answerAfterMs) {
    sent.waiting = false;
    cur.answeredRequest = sent.request;
    Request r;
    bool any = command_request(sent.job, live ? poller.printerId : 1, r);
    printf("[sim] would send: %s %s %s\n", any ? r.method : "(nothing)", r.path, r.body);
    if (live) {
      cur.settledRequest = sent.request;
      toast("Simulator: not sent", true);
    } else {
      char text[sizeof(cur.toast)];
      bool ok = command_result(sent.job, any ? 200 : 0, text, sizeof(text));
      toast(text, !ok);
      sent.settling = any;
      sent.at = millis();
    }
  }
  if (sent.settling && millis() - sent.at >= SETTLE_MS) {
    sent.settling = false;
    cur.settledRequest = sent.request;
    apply(sent.job);
    cur.seq++;
  }
}

// ---------------------------------------------------------------- live mode (read-only)

static std::string env(const char *name) { const char *v = getenv(name); return v ? v : ""; }

// Live mode accepts a plain HTTP address and a positive printer id.
static bool safe_url(const std::string &s)
{
  for (char c : s)
    if (!isalnum((unsigned char)c) && !strchr(":/._-[]", c)) return false;
  return s.rfind("http://", 0) == 0;
}

static bool digits(const std::string &s)
{
  if (s.empty()) return false;
  for (char c : s)
    if (!isdigit((unsigned char)c)) return false;
  return true;
}

static size_t receive_body(char *data, size_t size, size_t count, void *ctx)
{
  auto &body = *static_cast<std::string *>(ctx);
  const size_t bytes = size * count;
  if (bytes > 512 * 1024 - body.size()) return 0;
  body.append(data, bytes);
  return bytes;
}

static int fetch(const char *path, JsonDocument &doc, const JsonDocument &filter, void *)
{
  CURL *curl = curl_easy_init();
  if (!curl) return ERR_NO_MEMORY;
  std::string key = "X-API-Key: " + env("BAMBUDDY_KEY");
  curl_slist *headers = curl_slist_append(nullptr, key.c_str());
  if (!headers) { curl_easy_cleanup(curl); return ERR_NO_MEMORY; }
  std::string body, url = env("BAMBUDDY_URL") + path;
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
  curl_easy_setopt(curl, CURLOPT_TIMEOUT, 4L);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive_body);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
  CURLcode result = curl_easy_perform(curl);
  long code = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
  curl_easy_cleanup(curl);
  curl_slist_free_all(headers);
  if (result != CURLE_OK) return result == CURLE_WRITE_ERROR ? ERR_BAD_JSON : -1;
  if (code == 200 && deserializeJson(doc, body, DeserializationOption::Filter(filter))) return ERR_BAD_JSON;
  return static_cast<int>(code);
}

// ---------------------------------------------------------------- screenshots

// As on the panel: LVGL draws a tenth of the screen at a time, and each strip is "sent" to
// the frame, so strip rendering gets exercised too. Both hold 16-bit pixels.
static std::vector<uint16_t> frame, strip;

static void flush_strip(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
  int w = lv_area_get_width(a);
  for (int y = a->y1; y <= a->y2; y++)
    memcpy(&frame[y * screenW + a->x1], px + (y - a->y1) * w * 2, w * 2);
  lv_display_flush_ready(d);
}

static bool write_bmp(const std::string &path)
{
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) return false;
  const uint32_t row = (screenW * 3 + 3) & ~3u, size = 54 + row * screenH; // rows pad to 4 bytes
  uint8_t h[54] = {'B', 'M'};
  auto put = [&](int at, uint32_t v) { memcpy(h + at, &v, 4); };
  put(2, size);
  put(10, 54);
  put(14, 40);
  put(18, screenW);
  put(22, screenH);
  h[26] = 1;
  h[28] = 24;
  put(34, row * screenH);
  fwrite(h, 1, 54, f);

  const uint8_t pad[3] = {0, 0, 0};
  for (int y = screenH - 1; y >= 0; y--) {
    for (int x = 0; x < screenW; x++) {
      uint16_t p = frame[y * screenW + x];
      uint8_t r = (p >> 11) & 31, g = (p >> 5) & 63, b = p & 31;
      uint8_t bgr[3] = {(uint8_t)(b << 3 | b >> 2), (uint8_t)(g << 2 | g >> 4), (uint8_t)(r << 3 | r >> 2)};
      fwrite(bgr, 1, 3, f);
    }
    fwrite(pad, 1, row - screenW * 3, f);
  }
  fclose(f);
  return true;
}

static int fingerX = 0, fingerY = 0; // where the pretend finger is

static const int NOTICE_WAIT_MS = 6200; // a notice is gone after this, a failure's too

static lv_display_t *shotDisplay;

// The screenshot, then the same screen with its touch targets framed (targets/), and the
// checks on what it shows (checks.cpp).
static bool save(const std::string &dir, const char *name)
{
  std::string path = dir + "/" + name + ".bmp";
  if (!write_bmp(path)) {
    fprintf(stderr, "can't write %s\n", path.c_str());
    return false;
  }
  checks_run(name);
  checks_overlay_show();
  lv_refr_now(shotDisplay);
  bool ok = write_bmp(dir + "/targets/" + name + ".bmp");
  checks_overlay_hide();
  lv_refr_now(shotDisplay);
  if (!ok) {
    fprintf(stderr, "can't write into %s/targets\n", dir.c_str());
    return false;
  }
  lv_mem_monitor_t m;
  lv_mem_monitor(&m);
  printf("%s  led=%c%c%c  backlight %d%%  lvgl mem %u now, peak %u of %u\n", path.c_str(), ledR ? 'R' : '-',
         ledG ? 'G' : '-', ledB ? 'B' : '-', backlight, (unsigned)(m.total_size - m.free_size), (unsigned)m.max_used,
         (unsigned)m.total_size);
  fflush(stdout);
  return true;
}

static void spin(int ms)
{
  for (uint32_t t = millis(); millis() - t < (uint32_t)ms;) {
    bambuddy_tick();
    ui_update(cur);
    lv_timer_handler();
    if (virtualClock) {
      virtualMs += 5;
      demo_frames_until_now();
    } else SDL_Delay(5);
  }
}

// Holds the finger at a point for a while, as LVGL would see a real press.
static void press(lv_display_t *disp, int x, int y, int ms)
{
  fingerX = x;
  fingerY = y;
  fingerDown = true;
  spin(ms);
  lv_refr_now(disp);
}

static void release()
{
  fingerDown = false;
  spin(400); // let the release animation finish
}

// A quick tap, then a redraw as the panel's loop would do it.
static void tap(lv_display_t *disp, lv_point_t at)
{
  press(disp, at.x, at.y, 120);
  fingerDown = false;
  spin(400); // until the button has faded back, so the picture doesn't depend on timing
  ui_update(cur);
  lv_refr_now(disp);
}

// The first button on show under `o` whose label has `text` in it; with no text, the first
// that holds an icon. Buttons are looked up by what they say, not where they are, so the
// screenshots work on a screen of any size.
static lv_obj_t *find_button(lv_obj_t *o, const char *text)
{
  if (lv_obj_check_type(o, &lv_button_class) && lv_obj_is_visible(o)) {
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
      lv_obj_t *c = lv_obj_get_child(o, i);
      if (text ? lv_obj_check_type(c, &lv_label_class) && strstr(lv_label_get_text(c), text) != nullptr
               : lv_obj_check_type(c, &lv_image_class))
        return o;
    }
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
    if (lv_obj_t *found = find_button(lv_obj_get_child(o, i), text)) return found;
  return nullptr;
}

// The `nth` button on show under `o` that holds an icon, counting from 0, in the order they
// were made: in the status screen's header the spool, then the wrench.
static lv_obj_t *find_icon_button(lv_obj_t *o, int &nth)
{
  if (lv_obj_check_type(o, &lv_button_class) && lv_obj_is_visible(o))
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
      if (lv_obj_check_type(lv_obj_get_child(o, i), &lv_image_class) && nth-- == 0) return o;
  for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
    if (lv_obj_t *found = find_icon_button(lv_obj_get_child(o, i), nth)) return found;
  return nullptr;
}

static lv_point_t icon_button(int nth, const char *what)
{
  lv_obj_update_layout(lv_screen_active());
  lv_obj_t *b = find_icon_button(lv_screen_active(), nth);
  if (!b) {
    fprintf(stderr, "no %s on the screen\n", what);
    exit(1);
  }
  lv_area_t a;
  lv_obj_get_coords(b, &a);
  return {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2};
}

// The spool and the wrench, by their pictures. Counting icon buttons would tap the wrong one.
static lv_obj_t *find_icon_src(lv_obj_t *o, const lv_image_dsc_t *a, const lv_image_dsc_t *b)
{
  if (lv_obj_check_type(o, &lv_image_class) && lv_obj_is_visible(o)) {
    const void *src = lv_image_get_src(o);
    if (src == a || src == b) {
      for (lv_obj_t *p = o; p; p = lv_obj_get_parent(p))
        if (lv_obj_check_type(p, &lv_button_class)) return p;
      return o;
    }
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
    if (lv_obj_t *found = find_icon_src(lv_obj_get_child(o, i), a, b)) return found;
  return nullptr;
}

static lv_point_t icon_src(const lv_image_dsc_t *a, const lv_image_dsc_t *b, const char *what)
{
  lv_obj_update_layout(lv_screen_active());
  lv_obj_t *o = find_icon_src(lv_screen_active(), a, b);
  if (!o) {
    fprintf(stderr, "no %s on the screen\n", what);
    exit(1);
  }
  lv_area_t area;
  lv_obj_get_coords(o, &area);
  return {(area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2};
}
#define SPOOL icon_src(&icon_spool, &icon_spool_x133, "spool")
#define WRENCH icon_src(&icon_wrench, &icon_wrench_x133, "wrench")

// The middle of that button. Stops the run when the screen has no such button: the
// screenshots would be of something else than their names say.
// The clickable ancestor of a label, so a printer row can be tapped by the name it shows.
static lv_obj_t *find_label_text(lv_obj_t *o, const char *text)
{
  if (lv_obj_check_type(o, &lv_label_class) && lv_obj_is_visible(o) &&
      strcmp(lv_label_get_text(o), text) == 0)
    return o;
  for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++)
    if (lv_obj_t *found = find_label_text(lv_obj_get_child(o, i), text)) return found;
  return nullptr;
}

static lv_point_t label_target(const char *text)
{
  lv_obj_update_layout(lv_screen_active());
  lv_obj_t *label = find_label_text(lv_screen_active(), text);
  lv_obj_t *hit = label;
  while (hit && !lv_obj_has_flag(hit, LV_OBJ_FLAG_CLICKABLE)) hit = lv_obj_get_parent(hit);
  if (!hit) {
    fprintf(stderr, "no row \"%s\" on the screen\n", text);
    exit(1);
  }
  lv_area_t a;
  lv_obj_get_coords(hit, &a);
  return {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2};
}

static lv_point_t button(const char *text)
{
  lv_obj_update_layout(lv_screen_active());
  lv_obj_t *b = find_button(lv_screen_active(), text);
  if (!b) {
    fprintf(stderr, "no button \"%s\" on the screen\n", text ? text : "(icon)");
    exit(1);
  }
  lv_area_t a;
  lv_obj_get_coords(b, &a);
  return {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2};
}

static uint32_t nextSeq()
{
  // Above anything the scenario loop used, and in steps: a command counts the made-up state's
  // number up by one, which must not land on the next number handed out here.
  static uint32_t seq = 100000;
  return seq += 100;
}

static Snapshot scenario_named(const char *name)
{
  for (int i = 0; i < scenarioCount; i++)
    if (!strcmp(scenarios[i].name, name)) return scenarios[i].make();
  fprintf(stderr, "no scenario \"%s\"\n", name);
  exit(1);
}

// A file name from a notice's words: "WiFi is down" -> "wifi-is-down".
static std::string slug(const std::string &text)
{
  std::string s;
  for (char c : text) {
    if (isalnum((unsigned char)c)) s += (char)tolower((unsigned char)c);
    else if (!s.empty() && s.back() != '-') s += '-';
  }
  while (!s.empty() && s.back() == '-') s.pop_back();
  return s;
}

static int run_shots(const std::string &dir)
{
  virtualClock = true;
  virtualMs = 1000;
  frame.resize(screenW * screenH);
  strip.resize(screenW * (screenH / 10));
  lv_display_t *disp = shotDisplay = lv_display_create(screenW, screenH);
  mkdir((dir + "/targets").c_str(), 0755);
  checks_begin(screenW, screenH);
  lv_display_set_flush_cb(disp, flush_strip);
  lv_display_set_buffers(disp, strip.data(), nullptr, strip.size() * 2, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_indev_t *indev = lv_indev_create(); // the UI asks whether a finger is down
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, [](lv_indev_t *, lv_indev_data_t *d) {
    d->point.x = fingerX;
    d->point.y = fingerY;
    d->state = fingerDown ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  });

  ui_begin();
  // The model under the name on the wide printing layout. Not an "attempted" list, so the
  // printer list still opens later when the six-printer roster arrives.
  Roster one;
  one.known = true;
  one.seq = 1;
  one.count = one.connected = one.printing = 1;
  one.printers[0].id = 1;
  snprintf(one.printers[0].name, sizeof(one.printers[0].name), "X1C");
  snprintf(one.printers[0].model, sizeof(one.printers[0].model), "Bambu Lab X1 Carbon");
  ui_set_roster(one);
#if defined(SCREEN_H) && SCREEN_H == 272
  // Home is the first screen on this UI. Capture it, then leave it so the status tour
  // still photographs the printer page.
  Roster homeRoster;
  homeRoster.attempted = homeRoster.known = true;
  homeRoster.seq = 2;
  homeRoster.count = 8;
  homeRoster.connected = 8;
  homeRoster.printing = 2;
  for (int i = 0; i < homeRoster.count; i++) {
    homeRoster.printers[i].id = i + 1;
    snprintf(homeRoster.printers[i].name, sizeof(homeRoster.printers[i].name), "Printer %d", i + 1);
    homeRoster.printers[i].pill = i < 2 ? PrinterPill::Printing : PrinterPill::Idle;
  }
  ui_set_roster(homeRoster);
  cur = scenarios[0].make();
  cur.seq = 1;
  spin(20); // millis | 1 can sit one tick ahead of the shot clock and dim the panel at once
  ui_update(cur);
  lv_timer_handler();
  lv_refr_now(disp);
  if (!save(dir, "home")) return 1;
  tap(disp, label_target("Printers"));
  if (!save(dir, "home-printers")) return 1;
  tap(disp, button(LV_SYMBOL_LEFT));
  if (!save(dir, "home-again")) return 1;

  // Assign spool: nothing, printer, spool, both, a picked slot, assigned, then page 2.
  Roster assignRoster = homeRoster;
  snprintf(assignRoster.printers[0].name, sizeof(assignRoster.printers[0].name), "X1C");
  snprintf(assignRoster.printers[0].model, sizeof(assignRoster.printers[0].model), "Bambu Lab X1 Carbon");
  assignRoster.seq++;
  ui_set_roster(assignRoster);
  cur.printerId = 1;
  cur.reachable = cur.everReachable = cur.connected = true;
  cur.httpCode = 200;
  cur.assignedKnown = true;
  cur.slotCount = 6;
  const char *slotType[] = {"PLA", "PLA", "", "PETG", "ABS", "TPU"};
  uint32_t slotRgb[] = {0xF5F5F0, 0x202020, 0, 0xC12E1F, 0x2F6FDB, 0x1F8A3B};
  for (int i = 0; i < 6; i++) {
    cur.slots[i] = Slot();
    cur.slots[i].ams = 0;
    cur.slots[i].tray = (uint8_t)i;
    snprintf(cur.slots[i].type, sizeof(cur.slots[i].type), "%s", slotType[i]);
    cur.slots[i].rgb = slotRgb[i];
    cur.slots[i].empty = !slotType[i][0];
  }
  const char *slotName[] = {"White", "Black", "", "Red", "Blue", "Green"};
  cur.assignedCount = 0;
  for (int i = 0; i < 6; i++) {
    if (!slotName[i][0]) continue;
    Assignment &a = cur.assigned[cur.assignedCount++];
    a = Assignment();
    a.ams = 0;
    a.tray = (uint8_t)i;
    a.spoolId = 10 + i;
    snprintf(a.name, sizeof(a.name), "%s", slotName[i]);
  }
  cur.seq++;
  ui_redraw_soon();
  tap(disp, label_target("Assign"));
  spin(800); // the inventory list the spool lookup waits for
  if (!save(dir, "assign-nothing")) return 1;
  tap(disp, label_target("Scan printer"));
  if (!save(dir, "assign-printer")) return 1;
  tap(disp, label_target("X1C")); // clear the printer, then scan the spool first
  tap(disp, label_target("Scan spool"));
  if (!save(dir, "assign-spool")) return 1;
  tap(disp, label_target("Scan printer"));
  if (!save(dir, "assign-both")) return 1;
  tap(disp, label_target("SLOT 3"));
  if (!save(dir, "assign-slot")) return 1;
  tap(disp, label_target("Assign to slot 3"));
  spin(1200);
  if (!save(dir, "assign-assigned")) return 1;
  tap(disp, label_target(LV_SYMBOL_RIGHT));
  if (!save(dir, "assign-page-2")) return 1;
  tap(disp, button(LV_SYMBOL_LEFT));
  home_close();
  printers_close();
  panel_select_printer(1);
  ui_set_roster(one);
  ui_redraw_soon();
#endif
  for (int i = 0; i < scenarioCount; i++) {
    cur = scenarios[i].make();
    cur.seq = i + 1;
    ui_update(cur);
    lv_timer_handler(); // as the panel's loop does: a screen that was taken away is freed here
    lv_refr_now(disp);
    if (!save(dir, scenarios[i].name)) return 1;
  }

  // Let the last scenario's notice time out so it isn't in the pictures below.
  spin(NOTICE_WAIT_MS);

  // Maintenance: open it with the wrench, turn the page, go back.
  cur = scenarios[0].make();
  cur.seq = nextSeq();
  ui_update(cur);
  tap(disp, WRENCH);
  if (!save(dir, "maintenance")) return 1;
  lv_point_t gear = button("Hold for");
  press(disp, gear.x, gear.y, 750);
  if (!save(dir, "settings-hold")) return 1;
  release(); // a short hold stays on the maintenance screen
  tap(disp, button(LV_SYMBOL_RIGHT));
  if (!save(dir, "maintenance-page-2")) return 1;
  tap(disp, button("Back"));
  if (!save(dir, "maintenance-closed")) return 1;

  // "Mark done" held part of the way, all the way (Bambuddy has it), and answered.
  answerAfterMs = 1200;
  tap(disp, WRENCH);
  lv_point_t at = button("Mark done");
  press(disp, at.x, at.y, 800);
  if (!save(dir, "maintenance-hold")) return 1;
  release();
  press(disp, at.x, at.y, 1700);
  if (!save(dir, "maintenance-hold-fired")) return 1;
  release();
  spin(1000);
  lv_refr_now(disp);
  if (!save(dir, "maintenance-marked-done")) return 1;
  tap(disp, button("Back"));
  spin(NOTICE_WAIT_MS);

  // The other lists: every page of each. (With the tasks not read yet there is no wrench.)
  for (const char *name : {"tasks-none", "tasks-one", "tasks-full"}) {
    cur = scenario_named(name);
    cur.seq = nextSeq();
    ui_update(cur);
    tap(disp, WRENCH);
    for (int page = 1, pages = (cur.taskCount + 3) / 4; page <= (pages ? pages : 1); page++) {
      char file[48];
      snprintf(file, sizeof(file), "maintenance-%s-%d", name, page);
      if (!save(dir, file)) return 1;
      if (page < pages) tap(disp, button(LV_SYMBOL_RIGHT));
    }
    tap(disp, button("Back"));
  }

  // Filament: the slots, the spool list for one (as it is read, then read), the materials and
  // another one chosen, a spool held and assigned, and the slot's own spool taken out.
  cur = scenarios[0].make();
  cur.seq = nextSeq();
  spin(50);
  tap(disp, SPOOL);
  if (!save(dir, "filament-slots")) return 1;
  tap(disp, button("Change"));
  if (!save(dir, "filament-reading")) return 1;
  spin(1000);
  lv_refr_now(disp);
  if (!save(dir, "filament-spools")) return 1;
  tap(disp, button(LV_SYMBOL_RIGHT));
  if (!save(dir, "filament-spools-page-2")) return 1;
  tap(disp, button("PETG")); // the material shown: opens the grid of materials
  if (!save(dir, "filament-materials")) return 1;
  tap(disp, button("ABS"));
  if (!save(dir, "filament-spools-next-material")) return 1;
  answerAfterMs = 1200;
  at = button("Assign");
  press(disp, at.x, at.y, 800);
  if (!save(dir, "filament-assign-hold")) return 1;
  release();
  press(disp, at.x, at.y, 1700);
  if (!save(dir, "filament-assign-fired")) return 1;
  release();
  spin(2200);
  lv_refr_now(disp);
  if (!save(dir, "filament-assigned")) return 1;
  answerAfterMs = 500;
  tap(disp, button("Assign")); // the first slot without a spool
  spin(1000);
  lv_refr_now(disp);
  if (!save(dir, "filament-spools-other-slot")) return 1;
  tap(disp, button(LV_SYMBOL_LEFT " A3"));
  spoolsFail = true;
  tap(disp, button("Change"));
  spin(1000);
  lv_refr_now(disp);
  if (!save(dir, "filament-spools-failed")) return 1;
  spoolsFail = false;
  tap(disp, button(LV_SYMBOL_LEFT " A1"));
  tap(disp, button("Back"));

  cur = scenario_named("slots-many");
  cur.seq = nextSeq();
  spin(50);
  tap(disp, SPOOL);
  if (!save(dir, "filament-slots-many")) return 1;
  tap(disp, button(LV_SYMBOL_RIGHT));
  tap(disp, button(LV_SYMBOL_RIGHT));
  if (!save(dir, "filament-slots-many-3")) return 1;
  tap(disp, button("Back"));

  // Pressed buttons: a tap, and a hold part of the way, all the way, and answered.
  cur = scenarios[0].make();
  cur.seq = nextSeq();
  ui_update(cur);
  lv_refr_now(disp);
  at = button("Pause");
  press(disp, at.x, at.y, 300);
  if (!save(dir, "pressed-tap")) return 1;
  release(); // the tap is sent now; Bambuddy has it for a moment
  lv_refr_now(disp);
  if (!save(dir, "pressed-tap-under-way")) return 1;
  spin(2000 + NOTICE_WAIT_MS);
  cur = scenarios[0].make(); // the tap paused the made-up print; start over
  cur.seq = nextSeq();
  spin(50);
  at = button("Stop");
  press(disp, at.x, at.y, 800);
  if (!save(dir, "pressed-hold")) return 1;
  release();
  lv_refr_now(disp);
  if (!save(dir, "pressed-hold-let-go")) return 1;
  press(disp, at.x, at.y, 1700);
  if (!save(dir, "pressed-hold-fired")) return 1;
  release();
  spin(1000);
  lv_refr_now(disp);
  if (!save(dir, "pressed-hold-answered")) return 1;
  spin(NOTICE_WAIT_MS);
  answerAfterMs = 500;

  // Several errors: a tap on the box shows the next.
  cur = scenario_named("error-many");
  cur.seq = nextSeq();
  spin(50);
  lv_obj_update_layout(lv_screen_active());
  tap(disp, {screenW / 2, screenH * 100 / 240});
  if (!save(dir, "error-many-second")) return 1;

  // "Skip" on the outcome question: the plate-clear screen comes up for that print.
  cur = scenario_named("verdict");
  cur.seq = nextSeq();
  spin(50);
  tap(disp, button("Skip"));
  spin(50);
  lv_refr_now(disp);
  if (!save(dir, "verdict-skipped")) return 1;

  // A dimmed panel: a minute untouched while nothing wants anyone, and the touch that wakes it.
  cur = scenarios[0].make();
  cur.seq = nextSeq();
  spin(50);
  restAfterMs = 300;
  spin(600);
  lv_refr_now(disp);
  if (!save(dir, "dimmed")) return 1;
  at = button("Pause");
  tap(disp, at); // only brightens: nothing is sent
  if (!save(dir, "dimmed-woken")) return 1;
  restAfterMs = 0;

  // Every notice the panel can show: each command with each kind of answer, each wording once.
  struct Notice {
    std::string text;
    bool bad;
  };
  std::vector<Notice> notices = {{"Busy, try again", true}}; // ui.cpp's own, when the queue is full
  for (Command c : {Command::Pause, Command::Resume, Command::Stop, Command::ClearPlate, Command::ClearErrors,
                    Command::ResumeQueue, Command::StartNext, Command::VerdictGood, Command::VerdictReject,
                    Command::PerformTask})
    for (int code : {200, 0, 401, 403, 404, 409, 400, 503, ERR_NO_WIFI, -1, 418}) {
      char text[sizeof(cur.toast)];
      bool ok = command_result({c, 1, 0}, code, text, sizeof(text));
      bool seen = false;
      for (const Notice &n : notices) seen = seen || n.text == text;
      if (!seen) notices.push_back({text, !ok});
    }
  cur = scenario_named("paused");
  for (size_t i = 0; i < notices.size(); i++) {
    snprintf(cur.toast, sizeof(cur.toast), "%s", notices[i].text.c_str());
    cur.toastBad = notices[i].bad;
    cur.toastSeq = 5000 + i;
    cur.seq = nextSeq();
    ui_update(cur);
    lv_refr_now(disp);
    if (!save(dir, ("notice-" + slug(notices[i].text)).c_str())) return 1;
  }
  spin(NOTICE_WAIT_MS);

  // The start-up and setup screens, in the order a new panel shows them, with the panel's own
  // words (messages.h) and made-up values where it fills some in.
  char wifiQr[96], webQr[96], calNone[120], calGiveUp[120];
  snprintf(wifiQr, sizeof(wifiQr), MSG_WIFI_QR, "BambuddyPanel-Setup", "k3mw-9xbq-7hfe");
  snprintf(webQr, sizeof(webQr), MSG_WEB_QR, "192.168.178.123", "abcd-efgh");
  snprintf(calNone, sizeof(calNone), MSG_CAL_NO_TOUCH, MSG_CAL_KEEP_STANDARD);
  snprintf(calGiveUp, sizeof(calGiveUp), MSG_CAL_GIVING_UP, MSG_CAL_KEEP_SAVED);
  CodeScreen wifi, web;
  wifi.title = MSG_WIFI_SETUP_TITLE;
  wifi.qr = wifiQr;
  wifi.label1 = MSG_WIFI_LABEL_NAME;
  wifi.value1 = "BambuddyPanel-Setup";
  wifi.label2 = MSG_WIFI_LABEL_PASSWORD;
  wifi.value2 = "k3mw-9xbq-7hfe";
  wifi.note = MSG_WIFI_NOTE;
  web.title = MSG_WEB_FIRST_TITLE;
  web.qr = webQr;
  web.label1 = MSG_WEB_LABEL_ADDRESS;
  web.value1 = "192.168.178.123";
  web.label2 = MSG_WEB_LABEL_CODE;
  web.value2 = "abcd-efgh";

  ui_message(MSG_STARTING_TITLE, MSG_STARTING_BODY);
  if (!save(dir, "msg-01-starting")) return 1;
  ui_message(MSG_SETUP_TITLE, MSG_SETUP_HOLD_BODY);
  if (!save(dir, "msg-02-setup-hold")) return 1;
  ui_code(wifi);
  if (!save(dir, "msg-03-wifi-setup")) return 1;
  ui_message(MSG_CONNECTING_TITLE, MSG_CONNECTING_WIFI, true);
  if (!save(dir, "msg-04-joining-wifi")) return 1;
  ui_code(web); // a new panel: nothing to cancel back to
  if (!save(dir, "msg-05-web-first")) return 1;
  web.title = MSG_WEB_LATER_TITLE;
  ui_code(web);
  ui_message_buttons(MSG_WEB_CANCEL, MSG_WEB_CALIBRATE);
  if (!save(dir, "msg-06-web-later")) return 1;
  ui_message_buttons(MSG_WEB_CANCEL); // a panel with capacitive touch has nothing to calibrate
  if (!save(dir, "msg-06-web-later-capacitive")) return 1;
  ui_message(MSG_CONNECTING_TITLE, MSG_CONNECTING_BAMBUDDY, true);
  if (!save(dir, "msg-07-asking-bambuddy")) return 1;
  const struct {
    const char *file, *title, *body;
  } messages[] = {
      {"msg-08-no-wifi-saved", MSG_SETUP_TITLE, MSG_SETUP_NO_WIFI_SAVED},
      {"msg-09-not-on-wifi", MSG_SETUP_TITLE, MSG_SETUP_NOT_ON_WIFI},
      {"msg-10-wifi-forgotten", MSG_SETUP_TITLE, MSG_SETUP_WIFI_FORGOTTEN},
      {"msg-11-updating", MSG_UPDATING_TITLE, MSG_UPDATING_BODY},
      {"msg-12-cal-saved", MSG_CAL_TITLE, MSG_CAL_SAVED},
      {"msg-13-cal-retry", MSG_CAL_TITLE, MSG_CAL_RETRY},
      {"msg-14-cal-no-touch", MSG_CAL_TITLE, calNone},
      {"msg-15-cal-giving-up", MSG_CAL_TITLE, calGiveUp},
  };
  for (const auto &m : messages) {
    ui_message(m.title, m.body);
    if (!save(dir, m.file)) return 1;
  }

  // Bambuddy saying no, and Bambuddy silent for too long, with every reason the panel gives.
  for (int code : {401, 403, 404, ERR_HTTPS, ERR_BAD_URL, ERR_NO_WIFI, ERR_BAD_JSON, -11, -1, -5, 502, 302}) {
    char file[32];
    snprintf(file, sizeof(file), code < 0 ? "offline-err%d" : "offline-http-%d", code < 0 ? -code : code);
    cur = Snapshot();
    cur.printerId = 12;
    cur.httpCode = code;
    cur.seq = nextSeq();
    ui_update(cur);
    lv_timer_handler();
    lv_refr_now(disp);
    if (!save(dir, file)) return 1;
  }

  // Touch calibration: the four crosses, placed as calibrate.cpp places them.
  const int inset = screenH / 12;
  const int cross[4][2] = {{inset, inset}, {screenW - 1 - inset, inset}, {screenW - 1 - inset, screenH - 1 - inset},
                           {inset, screenH - 1 - inset}};
  for (int i = 0; i < 4; i++) {
    ui_calibrate(i + 1, 4, cross[i][0], cross[i][1]);
    char file[24];
    snprintf(file, sizeof(file), i == 1 ? "calibrate" : "calibrate-%d", i + 1); // "calibrate" is in the README
    if (!save(dir, file)) return 1;
  }

  // A finger held through the acknowledgement must still send just one command.
  cur = scenarios[0].make();
  cur.seq = nextSeq();
  ui_update(cur);
  tap(disp, WRENCH);
  at = button("Mark done");
  unsigned before = mockCommands;
  press(disp, at.x, at.y, 6000);
  release();
  if (mockCommands != before + 1) { fprintf(stderr, "Expected one command from a sustained hold\n"); return 1; }
  at = button("Mark done");
  press(disp, at.x, at.y, 500);
  cur.httpCode = -11;
  cur.seq++;
  spin(2000);
  release();
  if (mockCommands != before + 1) { fprintf(stderr, "Command sent after status became stale\n"); return 1; }

  // The printer list, with the six stand-in printers. A one-printer roster never reaches this
  // screen, so the status shots above are unchanged.
  cur = scenarios[0].make();
  cur.seq = nextSeq();
  ui_update(cur);
  Roster printers;
  printers.attempted = printers.known = true;
  printers.seq = 1;
  auto card = [&](int id, const char *name, const char *model, float progress, int minutes, PrinterPill pill) {
    PrinterCard &c = printers.printers[printers.count++];
    c.id = id;
    snprintf(c.name, sizeof(c.name), "%s", name);
    snprintf(c.model, sizeof(c.model), "%s", model);
    c.progress = progress;
    c.remainingMin = minutes;
    c.pill = pill;
    if (pill != PrinterPill::Offline) printers.connected++;
    if (pill == PrinterPill::Printing) printers.printing++;
    if (pill == PrinterPill::Error) printers.errors++;
  };
  card(1, "X1C", "Bambu Lab X1 Carbon", 42, 83, PrinterPill::Printing);
  card(2, "P1S", "Bambu Lab P1S", 87, 12, PrinterPill::Printing);
  card(3, "A1 Mini", "Bambu Lab A1 mini", 0, 0, PrinterPill::Idle);
  card(4, "Ender 3", "Creality Ender-3 V2", 64, 0, PrinterPill::Paused);
  card(5, "P1P", "Bambu Lab P1P", 0, 0, PrinterPill::Error);
  card(6, "A1", "Bambu Lab A1", 0, 0, PrinterPill::Idle);
  ui_set_roster(printers);
#if defined(SCREEN_H) && SCREEN_H == 272
  printers_open();
#endif
  ui_update(cur);
  lv_timer_handler();
  lv_refr_now(disp);
  if (!save(dir, "printers")) return 1;
  tap(disp, button(LV_SYMBOL_DOWN));
  if (!save(dir, "printers-page-2")) return 1;
  tap(disp, button(LV_SYMBOL_UP));
  tap(disp, label_target("X1C"));
  if (cur.printerId != 1) {
    fprintf(stderr, "tapping X1C managed printer %d\n", cur.printerId);
    return 1;
  }
  if (!save(dir, "printers-opened")) return 1;

  if (!checks_write(dir + "/checks.txt")) return 1;
  printf("%d problems found by the checks, see %s/checks.txt\n", checks_problems(), dir.c_str());
  return 0;
}

// ---------------------------------------------------------------- the demo

// A tour of the panel, as a film: the screen, a finger where it touches, the LED on the back
// and a line saying what is going on. Written as raw RGB frames; tools/demo.sh has the rest.
static const int DEMO_FPS = 20;
static const int DEMO_MARGIN = 12; // around the screen, so its edge shows
static const int DEMO_CAPTION_H = 52; // three lines of the caption

static lv_display_t *captionDisplay;
static std::vector<uint16_t> captionFrame;
static lv_obj_t *captionLabel, *ledDot;
static FILE *demoOut;
static int demoFrames = 0;
static uint32_t demoNextFrame = 0, fingerUpAt = 0;
static bool fingerWasDown = false;
static std::vector<uint8_t> canvas;
static int canvasW, canvasH;

static void put(int x, int y, uint16_t p)
{
  uint8_t r = (p >> 11) & 31, g = (p >> 5) & 63, b = p & 31;
  uint8_t *o = &canvas[(y * canvasW + x) * 3];
  o[0] = (uint8_t)(r << 3 | r >> 2);
  o[1] = (uint8_t)(g << 2 | g >> 4);
  o[2] = (uint8_t)(b << 3 | b >> 2);
}

// The finger: a light disc with a ring, for as long as it is down and a moment after, so a
// tap shows in more than two frames.
static void draw_finger(int alpha)
{
  const int cx = DEMO_MARGIN + fingerX, cy = DEMO_MARGIN + fingerY, R = 11;
  for (int y = cy - R; y <= cy + R; y++)
    for (int x = cx - R; x <= cx + R; x++) {
      if (x < 0 || y < 0 || x >= canvasW || y >= canvasH) continue;
      int d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
      if (d2 > R * R) continue;
      int a = d2 >= (R - 2) * (R - 2) ? alpha : alpha * 2 / 5; // the ring, then the disc
      uint8_t *o = &canvas[(y * canvasW + x) * 3];
      for (int c = 0; c < 3; c++) o[c] = (uint8_t)(o[c] + (255 - o[c]) * a / 255);
    }
}

static void demo_write_frame()
{
  lv_obj_set_style_bg_color(ledDot, lv_color_make(ledR ? 255 : 40, ledG ? 220 : 44, ledB ? 255 : 50), 0);
  lv_refr_now(shotDisplay);
  lv_refr_now(captionDisplay);
  for (int y = 0; y < screenH; y++)
    for (int x = 0; x < screenW; x++) put(DEMO_MARGIN + x, DEMO_MARGIN + y, frame[y * screenW + x]);
  for (int y = 0; y < DEMO_CAPTION_H; y++)
    for (int x = 0; x < canvasW; x++) put(x, DEMO_MARGIN + screenH + y, captionFrame[y * canvasW + x]);
  if (fingerDown) draw_finger(210);
  else if (virtualMs - fingerUpAt < 250 && demoFrames > 0) draw_finger(210 - (int)(virtualMs - fingerUpAt) * 210 / 250);
  fwrite(canvas.data(), 1, canvas.size(), demoOut);
  demoFrames++;
}

static void demo_frames_until_now()
{
  if (!demoOut) return;
  if (fingerWasDown && !fingerDown) fingerUpAt = virtualMs;
  fingerWasDown = fingerDown;
  while (virtualMs >= demoNextFrame) {
    demo_write_frame();
    demoNextFrame += 1000 / DEMO_FPS;
  }
}

// The middle of the `nth` button on show that says `text`, counting from 0 in the order they
// were made: the rows of a list from the top.
static void collect_buttons(lv_obj_t *o, const char *text, std::vector<lv_obj_t *> &out)
{
  if (lv_obj_check_type(o, &lv_button_class) && lv_obj_is_visible(o))
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
      lv_obj_t *c = lv_obj_get_child(o, i);
      if (lv_obj_check_type(c, &lv_label_class) && strstr(lv_label_get_text(c), text)) out.push_back(o);
    }
  for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) collect_buttons(lv_obj_get_child(o, i), text, out);
}

static lv_point_t button_nth(const char *text, size_t nth)
{
  lv_obj_update_layout(lv_screen_active());
  std::vector<lv_obj_t *> found;
  collect_buttons(lv_screen_active(), text, found);
  if (nth >= found.size()) {
    fprintf(stderr, "no button \"%s\" number %d on the screen\n", text, (int)nth + 1);
    exit(1);
  }
  lv_area_t a;
  lv_obj_get_coords(found[nth], &a);
  return {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2};
}

static void caption(const char *text) { lv_label_set_text(captionLabel, text); }

// Another made-up state, keeping what counts on from one state to the next.
static void become(Snapshot s)
{
  s.seq = cur.seq + 1;
  s.toastSeq = cur.toastSeq;
  snprintf(s.toast, sizeof(s.toast), "%s", cur.toast);
  s.toastBad = cur.toastBad;
  cur = s;
}

static void demo_tap(lv_point_t at)
{
  press(shotDisplay, at.x, at.y, 250);
  fingerDown = false;
  spin(500);
}

static void demo_hold(lv_point_t at)
{
  press(shotDisplay, at.x, at.y, 1750);
  fingerDown = false;
  spin(500);
}

// The print moving on: progress, layer and time left, read again twice a second.
static void demo_print(int ms, float from, float to, int totalMin)
{
  for (int t = 0; t <= ms; t += 500) {
    cur.progress = from + (to - from) * t / ms;
    cur.layer = (int)(cur.totalLayers * cur.progress / 100);
    cur.remainingMin = (int)(totalMin * (100 - cur.progress) / 100);
    cur.seq++;
    spin(500);
  }
}

static int run_demo(const std::string &dir)
{
  virtualClock = true;
  virtualMs = 1000; // not 0: a time of 0 means "never" in places
  canvasW = screenW + 2 * DEMO_MARGIN;
  canvasH = DEMO_MARGIN + screenH + DEMO_CAPTION_H;
  canvas.assign(canvasW * canvasH * 3, 0);
  const lv_color_t surround = lv_color_hex(0x23272e);
  for (int y = 0; y < canvasH; y++)
    for (int x = 0; x < canvasW; x++) put(x, y, lv_color_to_u16(surround));

  frame.resize(screenW * screenH);
  strip.resize(screenW * (screenH / 10));
  lv_display_t *disp = shotDisplay = lv_display_create(screenW, screenH);
  lv_display_set_flush_cb(disp, flush_strip);
  lv_display_set_buffers(disp, strip.data(), nullptr, strip.size() * 2, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_indev_t *indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, [](lv_indev_t *, lv_indev_data_t *d) {
    d->point.x = fingerX;
    d->point.y = fingerY;
    d->state = fingerDown ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  });

  // The line under the screen is a display of its own, so the panel's code never sees it.
  static std::vector<uint16_t> captionBuf;
  captionFrame.resize(canvasW * DEMO_CAPTION_H);
  captionBuf.resize(canvasW * DEMO_CAPTION_H);
  captionDisplay = lv_display_create(canvasW, DEMO_CAPTION_H);
  lv_display_set_flush_cb(captionDisplay, [](lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++)
      memcpy(&captionFrame[y * canvasW + a->x1], px + (y - a->y1) * w * 2, w * 2);
    lv_display_flush_ready(d);
  });
  lv_display_set_buffers(captionDisplay, captionBuf.data(), nullptr, captionBuf.size() * 2,
                         LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_default(disp);
  lv_obj_t *strip2 = lv_display_get_screen_active(captionDisplay);
  lv_obj_set_style_bg_color(strip2, surround, 0);
  lv_obj_set_style_bg_opa(strip2, LV_OPA_COVER, 0);
  lv_obj_remove_flag(strip2, LV_OBJ_FLAG_SCROLLABLE);
  captionLabel = lv_label_create(strip2);
  lv_obj_set_style_text_font(captionLabel, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(captionLabel, lv_color_hex(0xe8eaed), 0);
  lv_obj_set_style_text_line_space(captionLabel, 2, 0);
  lv_label_set_long_mode(captionLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(captionLabel, canvasW - 2 * DEMO_MARGIN - 50);
  lv_obj_align(captionLabel, LV_ALIGN_LEFT_MID, DEMO_MARGIN, 0);
  lv_label_set_text(captionLabel, "");
  ledDot = lv_obj_create(strip2);
  lv_obj_remove_style_all(ledDot);
  lv_obj_set_size(ledDot, 12, 12);
  lv_obj_set_style_radius(ledDot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(ledDot, LV_OPA_COVER, 0);
  lv_obj_align(ledDot, LV_ALIGN_RIGHT_MID, -DEMO_MARGIN, 7);
  lv_obj_t *ledLabel = lv_label_create(strip2);
  lv_obj_set_style_text_font(ledLabel, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(ledLabel, lv_color_hex(0x8b929c), 0);
  lv_label_set_text(ledLabel, "LED");
  lv_obj_align(ledLabel, LV_ALIGN_RIGHT_MID, -DEMO_MARGIN + 6, -9);

  std::string path = dir + "/frames.rgb";
  demoOut = fopen(path.c_str(), "wb");
  if (!demoOut) {
    fprintf(stderr, "can't write %s\n", path.c_str());
    return 1;
  }
  demoNextFrame = virtualMs;
  answerAfterMs = 700;
  const char *first = "Articulated_dragon_plate_1", *second = "Fidget_gears_plate_2";

  ui_begin();

  // A job waits for its start.
  cur = scenario_named("ready");
  cur.seq = 1;
  cur.queued = 2;
  cur.moreCount = 1;
  snprintf(cur.more[0].name, sizeof(cur.more[0].name), "%s", second);
  cur.more[0].seconds = 2 * 3600 + 5 * 60;
  caption("One panel per printer. A job waits in Bambuddy's queue.");
  spin(2400);
  caption("Hold to start it. A stray touch can't start or stop a print.");
  spin(900);
  demo_hold(button("Hold to start"));
  spin(1200);

  // The printer takes it up; then the print, in fast motion.
  Snapshot s = scenario_named("preparing");
  snprintf(s.job, sizeof(s.job), "%s", first);
  s.remainingMin = 192;
  s.queued = 1;
  s.nextId = 43;
  s.nextAssigned = true;
  snprintf(s.nextName, sizeof(s.nextName), "%s", second);
  s.nextSeconds = 2 * 3600 + 5 * 60;
  become(s);
  caption("The screen follows the printer: what it is doing...");
  spin(2200);
  s = scenario_named("printing");
  snprintf(s.job, sizeof(s.job), "%s", first);
  s.queued = 1;
  s.moreCount = 0;
  s.nextId = 43;
  snprintf(s.nextName, sizeof(s.nextName), "%s", second);
  s.nextSeconds = 2 * 3600 + 5 * 60;
  s.progress = 1;
  become(s);
  caption("...progress, time left, layer, temperatures, what is next.");
  demo_print(3500, 1, 38, 192);

  caption("Pause and resume are one tap.");
  spin(800);
  demo_tap(button("Pause"));
  spin(1800);
  demo_tap(button("Resume"));
  spin(1200);
  caption("(some hours later)");
  demo_print(2500, 38, 100, 192);

  // Finished: the outcome question, then the plate.
  s = scenario_named("verdict");
  snprintf(s.job, sizeof(s.job), "%s", first);
  s.queued = 1;
  s.moreCount = 0;
  s.nextId = 43;
  snprintf(s.nextName, sizeof(s.nextName), "%s", second);
  s.nextSeconds = 2 * 3600 + 5 * 60;
  become(s);
  caption("Done. Bambuddy's \"Ask for outcome\", answered at the printer.");
  spin(2500);
  demo_tap(icon_button(2, "thumbs up"));
  spin(1200);
  caption("Hold after removing the print. Bambuddy can then schedule another job.");
  spin(1800);
  demo_hold(button("plate is clear"));
  spin(1000);
  cur.totalLayers = 203;
  cur.nozzle = 220;
  cur.bed = 60;
  cur.chamber = 36;
  demo_print(1500, 1, 6, 125);

  // Filament. (The made-up spools already in slots get numbers the made-up inventory doesn't
  // use, or assigning its spool 3 would count as moving it out of the slot it was "in".)
  for (int i = 0; i < cur.assignedCount; i++) cur.assigned[i].spoolId += 9000;
  cur.seq++;
  caption("The spool: each slot, and Bambuddy's inventory spool in it.");
  spin(600);
  demo_tap(SPOOL);
  spin(2200);
  caption("Assign a spool: pick it from the inventory and hold.");
  demo_tap(button("Assign"));
  spin(2000);
  demo_hold(button_nth("Assign", 2)); // the red one, for the slot with red in it
  spin(2000);
  demo_tap(button("Back"));

  // Maintenance.
  caption("The wrench is amber when maintenance is due.");
  spin(800);
  demo_tap(WRENCH);
  spin(2200);
  caption("Hold to mark a task done in Bambuddy.");
  demo_hold(button("Mark done"));
  spin(1800);
  demo_tap(button("Back"));

  // Something is wrong.
  cur.progress = 31; // some time on
  cur.layer = 63;
  cur.remainingMin = 86;
  snprintf(cur.state, sizeof(cur.state), "PAUSE");
  cur.errorCount = 1;
  snprintf(cur.errors[0], sizeof(cur.errors[0]), "AMS1 slot 2 filament has run out. Please insert a new filament.");
  cur.seq++;
  caption("A problem: the error in words. The LED on the back blinks.");
  spin(3800);
  caption("After replacing the filament, tap Resume.");
  cur.errorCount = 0;
  cur.seq++;
  spin(1500);
  demo_tap(button("Resume"));
  spin(1200);

  // Bambuddy doesn't answer.
  Snapshot before = cur;
  cur.reachable = false;
  cur.httpCode = -11;
  cur.lostSec = 12;
  cur.seq++;
  caption("Bambuddy is unreachable. Printer controls are disabled.");
  for (int i = 0; i < 3; i++) {
    spin(1000);
    cur.lostSec += 4;
    cur.seq++;
  }
  before.seq = cur.seq + 1;
  before.toastSeq = cur.toastSeq;
  cur = before;
  caption("Talks only to your Bambuddy. No cloud, no link to the printer.");
  demo_print(3000, 31, 34, 125);

  fclose(demoOut);
  demoOut = nullptr;
  printf("%d frames %dx%d at %d fps in %s\n", demoFrames, canvasW, canvasH, DEMO_FPS, path.c_str());
  return 0;
}

// ---------------------------------------------------------------- the settings web page

struct StdPage : PageText {
  std::string s;
  using PageText::operator+=;
  PageText &operator+=(const char *text) override
  {
    s += text;
    return *this;
  }
};

// The page in each state setup_web.cpp serves it in. The messages are that file's own words,
// copied: it needs the panel's web server, so it can't be built in here.
static int run_web(const std::string &dir)
{
  static const PageChoice printers[] = {{1, "X1C"}, {2, "Workshop H2D left bench"}, {7, "A1 mini <kitchen>"}};
  struct {
    const char *file;
    PageData d;
  } pages[6];
  pages[0].file = "1-first-run";
  pages[1].file = "2-wrong-code";
  pages[1].d.msg = "That code doesn't match the one on the panel's screen.";
  pages[1].d.locked = true;
  pages[2].file = "3-server-unreachable";
  pages[2].d.msg = "Nothing answered at that address. Your previous settings are still saved.";
  pages[2].d.ticket = 42;
  pages[2].d.kind = "e";
  pages[2].d.typedCode = "abcd-efgh";
  pages[2].d.url = "http://192.168.1.50:3700";
  pages[2].d.keySaved = true;
  pages[2].d.printerId = 2;
  pages[2].d.finishAnyway = true;
  pages[3].file = "4-saved";
  pages[3].d.msg = "Saved, and Bambuddy answered. The panel is starting; you can close this page.";
  pages[3].d.kind = "ok";
  pages[3].d.done = true;
  pages[4].file = "5-settings-later";
  // A firmware file for another board, refused: fw_check.cpp's own words.
  static char refused[320];
  FwCheck other;
  snprintf(other.board, sizeof(other.board), "cyd-ili9341");
  fw_refusal(refused, sizeof(refused), FwVerdict::OtherBoard, other, "cyd-st7789");
  snprintf(refused + strlen(refused), sizeof(refused) - strlen(refused), " The panel keeps running the firmware it had.");
  pages[5].file = "6-update-refused";
  pages[5].d.msg = refused;
  pages[5].d.kind = "e";
  pages[5].d.typedCode = "abcd-efgh";
  for (int i : {4, 5}) {
    pages[i].d.version = "0.1.0";
    pages[i].d.board = "cyd-st7789";
  }
  for (int i : {3, 4, 5}) {
    pages[i].d.url = "http://192.168.1.50:3700";
    pages[i].d.keySaved = true;
    pages[i].d.printerId = 2;
    pages[i].d.choices = printers;
    pages[i].d.choiceCount = 3;
    pages[i].d.printerName = printers[1].name;
  }
  for (const auto &page : pages) {
    StdPage out;
    setup_page(out, page.d);
    std::string path = dir + "/" + page.file + ".html";
    FILE *f = fopen(path.c_str(), "w");
    if (!f || fwrite(out.s.data(), 1, out.s.size(), f) != out.s.size()) {
      fprintf(stderr, "can't write %s\n", path.c_str());
      return 1;
    }
    fclose(f);
    printf("%s  %u bytes\n", path.c_str(), (unsigned)out.s.size());
  }
  return 0;
}

// ---------------------------------------------------------------- interactive window

static int scenario = 0;

static void load_scenario(int i)
{
  scenario = (i + scenarioCount) % scenarioCount;
  uint32_t seq = cur.seq, toasts = cur.toastSeq;
  cur = scenarios[scenario].make();
  cur.seq = seq + 1;
  if (cur.toastSeq == 0) cur.toastSeq = toasts; // no new toast
  else cur.toastSeq = toasts + 1;
}

static bool pressed(SDL_Scancode key)
{
  static bool was[SDL_NUM_SCANCODES];
  bool now = SDL_GetKeyboardState(nullptr)[key];
  bool edge = now && !was[key];
  was[key] = now;
  return edge;
}

static void update_title(lv_display_t *disp)
{
  static std::string shown;
  std::string led = ledG && ledB ? "cyan" : ledR && ledG ? "yellow" : ledR && ledB ? "purple" : ledR ? "red" : ledG ? "green" : ledB ? "blue" : "off";
  std::string title = std::string("Bambuddy Panel - ") + (live ? "live" : scenarios[scenario].name) + " - LED " + led;
  if (title == shown) return;
  shown = title;
  lv_sdl_window_set_title(disp, title.c_str());
}

// A roster attempt. A failed first list is not shown: the screen would treat it as "no
// printers" and never open the list when the next attempt works.
static void live_read_roster(bool withStatus)
{
  bool first = !liveRoster.attempted;
  bool ok = poll_roster(liveRoster, fetch, nullptr, withStatus);
  if (ok || first) {
    liveRoster.attempted = true;
    liveRoster.seq++;
  }
  if (ok || !withStatus) liveNamesAt = millis();
  if (ok) ui_set_roster(liveRoster);
}

static void live_poll()
{
  bool listed = false;
  if (liveDiscover) {
    live_read_roster(true);
    if (!liveRoster.known && savedPrinterId <= 0) return; // ask again on the next poll
    listed = liveRoster.known;
    liveDiscover = false;
    int count = liveRoster.known ? liveRoster.count : 0;
#if defined(SCREEN_H) && SCREEN_H == 272
    liveFleet = true; // Home keeps the fleet counts until a printer is opened
    (void)count;
#else
    if (count > 1) {
      liveFleet = true; // the screen opens the list once it sees this roster
    } else {
      liveFleet = false;
      int id = count == 1 ? liveRoster.printers[0].id : savedPrinterId;
      if (id > 0 && id != poller.printerId) reset_live_printer(id);
      else if (id > 0) {
        poller.printerId = id;
        cur.printerId = id;
      }
      liveNamesAt = millis();
    }
#endif
  }

  if (liveFleet) {
    if (!listed) live_read_roster(true);
  } else if (poller.printerId > 0) {
    poll_once(poller, cur, fetch, nullptr);
    if (millis() - liveNamesAt >= ROSTER_NAMES_MS) live_read_roster(false);
  }
}

static int run_window()
{
  lv_display_t *disp = lv_sdl_window_create(screenW, screenH);
  lv_sdl_window_set_zoom(disp, screenW <= 480 ? 2 : 1); // small panels are shown at 2x
  lv_sdl_mouse_create();
  ui_begin();

  if (live) ui_message("Connecting", "Asking Bambuddy...");
  else load_scenario(0);
#if defined(SCREEN_H) && SCREEN_H == 272
  if (!live) {
    Roster home;
    home.attempted = home.known = true;
    home.seq = 1;
    home.count = 8;
    home.connected = 8;
    home.printing = 2;
    for (int i = 0; i < home.count; i++) {
      home.printers[i].id = i + 1;
      snprintf(home.printers[i].name, sizeof(home.printers[i].name), "Printer %d", i + 1);
      home.printers[i].pill = i < 2 ? PrinterPill::Printing : PrinterPill::Idle;
    }
    ui_set_roster(home);
  }
#endif

  uint32_t lastPoll = 0;
  for (;;) {
    if (!live) {
      if (pressed(SDL_SCANCODE_RIGHT)) load_scenario(scenario + 1);
      if (pressed(SDL_SCANCODE_LEFT)) load_scenario(scenario - 1);
    }
    if (pressed(SDL_SCANCODE_Q)) return 0;

    // Input before the poll. A live poll blocks, and a tap that starts and ends during it
    // would otherwise never reach the screen.
    bambuddy_tick();
    lv_timer_handler();
    ui_update(cur);
    if (live && (lastPoll == 0 || livePollSoon || millis() - lastPoll >= 4000)) {
      livePollSoon = false;
      live_poll(); // blocks the window for a moment; the panel polls in the background
      lastPoll = millis() | 1;
      ui_update(cur); // the printer asked for has been read: leave "Opening"
    }
    update_title(disp);
    SDL_Delay(5);
  }
}

int main(int argc, char **argv)
{
  std::string shots, web, demo;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a == "--live") live = true;
    else if (a == "--shots" && i + 1 < argc) shots = argv[++i];
    else if (a == "--web" && i + 1 < argc) web = argv[++i];
    else if (a == "--demo" && i + 1 < argc) demo = argv[++i];
    else if (a == "--size" && i + 1 < argc && sscanf(argv[i + 1], "%dx%d", &screenW, &screenH) == 2 &&
             screenW >= 160 && screenW <= 1920 && screenH >= 120 && screenH <= 1080) i++;
    else {
      fprintf(stderr, "usage: %s [--live | --shots <dir> | --web <dir> | --demo <dir>] [--size <W>x<H>]\n", argv[0]);
      return 2;
    }
  }
  if (live) {
    if (env("BAMBUDDY_URL").empty() || env("BAMBUDDY_KEY").empty()) {
      fprintf(stderr, "--live needs BAMBUDDY_URL and BAMBUDDY_KEY in the environment\n");
      return 2;
    }
    char url[256];
    if (env("BAMBUDDY_URL").size() + 7 >= sizeof(url)) return 2;
    snprintf(url, sizeof(url), "%s", env("BAMBUDDY_URL").c_str());
    normalize_url(url, sizeof(url));
    setenv("BAMBUDDY_URL", url, 1);
    if (!safe_url(url)) {
      fprintf(stderr, "BAMBUDDY_URL must be an http:// address\n");
      return 2;
    }
    if (env("BAMBUDDY_KEY").find_first_of("\r\n") != std::string::npos) {
      fprintf(stderr, "can't pass the API key to curl\n");
      return 2;
    }
    if (!env("BAMBUDDY_PRINTER").empty()) {
      if (!digits(env("BAMBUDDY_PRINTER"))) {
        fprintf(stderr, "BAMBUDDY_PRINTER must be a number\n");
        return 2;
      }
      errno = 0;
      long id = strtol(env("BAMBUDDY_PRINTER").c_str(), nullptr, 10);
      if (errno || id <= 0 || id > INT_MAX) return 2;
      savedPrinterId = (int)id;
      poller.printerId = savedPrinterId;
      cur.printerId = savedPrinterId; // outlined on the list before its status has arrived
    }
  }

  if (!web.empty()) return run_web(web);

  lv_init();
  lv_tick_set_cb(millis);
  if (!demo.empty()) return run_demo(demo);
  return shots.empty() ? run_window() : run_shots(shots);
}
