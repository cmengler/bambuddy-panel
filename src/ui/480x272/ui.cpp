// 480x272 copy of the default UI. Shared behaviour stays in ui/core and ui/logic.
// Pixel layout for this screen replaces the unit grid here, without changing the other UI.
// The status screen, the message screens and the calibration screen. What to show is decided
// in ui/logic; buttons, notices and the backlight live in ui/core. The design is described in
// docs/ux-design.md.
#include "ui.h"
#include "bambuddy_api.h"
#include "display.h"
#include "fonts.h"
#include "icons.h"
#include "ui_internal.h"
#include "ui_logic.h"
#include "ui_assign.h"
#include "ui_home.h"
#include "ui_panel.h"

#include <initializer_list>

static const uint32_t PRESS_FREEZE_MS = 5000; // a finger this long is not mid-hold any more
static const uint32_t PENDING_NOTICE_MS = 12000; // longer than any request can take
static const uint32_t DIM_AFTER_MS = 60000;
static const int HEADER_H = 40, BUTTON_H = 56, QUEUE_ROWS = 1 + MAX_MORE;

static lv_obj_t *mainBox, *msgBox, *calBox;
// status screen
static lv_obj_t *header, *nameCol, *lblName, *lblModel, *lblChip, *body;
static lv_obj_t *jobRow, *lblJob, *lblBy, *bar, *progRow, *lblPct, *lblLeft, *lblLayers;
// Wide printing (screens wider than 320x240): a progress card and a row of temperature tiles.
static lv_obj_t *printStack, *cardsRow, *progressCard, *wideBar, *wideFoot, *topRow, *pctRow;
static lv_obj_t *lblStatus, *lblWideJob, *lblPctNum, *lblPctSign, *lblWideLeft, *lblWideLayers;
static lv_obj_t *tempRow, *tempCard[3], *lblTempName[3], *lblTempVal[3];
static bool printChrome = false;
static lv_obj_t *lblHeadline, *lblSub, *lblWhy, *errBox, *lblErr, *lblErrCount, *queueBox, *lblTemps, *lblNext;
static lv_obj_t *queueRow[QUEUE_ROWS], *lblQueueName[QUEUE_ROWS], *lblQueueTime[QUEUE_ROWS];
static lv_obj_t *btnRow, *verdictRow;
static UiButton btn[MAX_ACTIONS], btnGood, btnBad, btnSkip;
// message and code screens
static lv_obj_t *lblMsgTitle, *msgMid, *spinner, *lblMsgBody, *codeBox, *qrFrame, *qr, *lblCode[5], *msgBtnRow;
static UiButton btnMsg[2];
static int msgPressed = 0;
static bool msgOffersSettings = false; // the first button is "Hold to open settings"
// calibration
static lv_obj_t *lblCal, *crossH, *crossV;
static Action actions[MAX_ACTIONS];
static int actionCount = 0;
static uint32_t shownToast = 0, pressedSince = 0;
static View view = View::Offline;
static PanelView panelView = PanelView::Offline;
static ViewOptions options;
static Roster latestRoster;
static bool bootDecided = false;
static uint32_t shownRoster = UINT32_MAX;
static int waitPrinter = 0; // the list has closed and this printer's first status has not arrived
static int shownArchive = 0, shownRun = 0; // the print the outcome question is about
static int errorShown = 0;                 // which of the errors is on screen

// ---------------------------------------------------------------- shared helpers

static int line_height(const lv_font_t *f) { return lv_font_get_line_height(f); }

static lv_obj_t *row_of(lv_obj_t *parent, int gap)
{
  lv_obj_t *r = ui_plain(parent);
  lv_obj_set_width(r, lv_pct(100));
  lv_obj_set_height(r, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(r, px(gap), 0);
  return r;
}

// ---------------------------------------------------------------- status screen buttons

static uint64_t action_id(const Action &a) { return (uint64_t(a.cmd) << 32) | uint32_t(a.arg); }

static void draw_buttons()
{
  for (int i = 0; i < MAX_ACTIONS; i++) {
    ui_show(btn[i].btn, i < actionCount);
    if (i >= actionCount) continue;
    const Action &a = actions[i];
    // Beside a main button a quiet one is narrower; two of equal weight share the row.
    lv_obj_set_flex_grow(btn[i].btn, a.kind == Kind::Quiet && actionCount > 1 ? 2 : 3);
  }
  lv_obj_update_layout(btnRow);
  for (int i = 0; i < actionCount; i++) {
    const Action &a = actions[i];
    bool under_way = ui_pending(a.cmd, a.arg);
    ui_button_set(btn[i], under_way ? a.pending : a.text, a.kind, a.hold, under_way ? Icon::None : a.icon, action_id(a));
    // Nothing can be pressed while a command is under way, or while Bambuddy isn't answering.
    ui_button_enable(btn[i], ui_can_write() && command_target({a.cmd, a.arg, a.arg2}, ui_session.rendered).printer);
  }
}

static void action_fire(UiButton &b)
{
  if (b.tag >= actionCount) return;
  const Action a = actions[b.tag];
  ui_send(a.cmd, a.arg, a.arg2);
  draw_buttons(); // at once: the finger may still be down, which holds back the full redraw
}

// ---------------------------------------------------------------- outcome question

enum Answer { GOOD = 1, BAD = 2, SKIP = 3 };

static void draw_verdict_buttons()
{
  for (UiButton *b : {&btnGood, &btnBad, &btnSkip}) ui_button_enable(*b, ui_can_write());
}

static void verdict_fire(UiButton &b)
{
  if (b.tag == SKIP) {
    // Skipped for this print; the plate-clear screen (or whatever is next) comes up.
    options.skippedArchive = shownArchive;
    options.skippedRun = shownRun;
    ui_redraw_soon();
    return;
  }
  ui_send(b.tag == GOOD ? Command::VerdictGood : Command::VerdictReject, shownArchive, shownRun);
  draw_verdict_buttons(); // one answer per tap: nothing more is taken until Bambuddy has it
}

static void verdict_button(UiButton &b, const lv_image_dsc_t *icon, const char *text, Kind kind, int grow, Answer answer)
{
  ui_button_create(b, verdictRow, verdict_fire, answer);
  lv_obj_set_height(b.btn, lv_pct(100));
  lv_obj_set_flex_grow(b.btn, grow);
  ui_button_set(b, text, kind, false);
  if (icon) lv_obj_center(ui_icon(b.btn, icon, C_TEXT));
}

// ---------------------------------------------------------------- building the screens

// The calibration cross: odd sizes in pixels, so it has a centre pixel.
#define CROSS_LEN (px(33) | 1)
#define CROSS_THICK (px(3) | 1)

// A row of buttons side by side, sharing the width.
static lv_obj_t *button_row(lv_obj_t *parent, int x, int y, int w, int h)
{
  lv_obj_t *row = ui_plain(parent);
  lv_obj_set_pos(row, px(x), px(y));
  lv_obj_set_size(row, px(w), px(h));
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(row, px(8), 0);
  return row;
}

static void error_next(lv_event_t *)
{
  if (ui_touch_wakes()) return;
  errorShown++; // wraps when drawn
  ui_redraw_soon();
}

static void message_fire(UiButton &b)
{
  if (b.tag == 1 && msgOffersSettings) ui_open_settings();
  else msgPressed = b.tag;
}

static void paint_print_card(lv_obj_t *o, int radius)
{
  lv_obj_set_style_bg_color(o, lv_color_hex(C_PRINT_CARD), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, print_px(radius), 0);
  lv_obj_set_style_border_width(o, print_px(2), 0);
  lv_obj_set_style_border_color(o, lv_color_hex(C_PRINT_LINE), 0);
}

static void build_wide_printing(lv_obj_t *parent)
{
  printStack = ui_plain(parent);
  lv_obj_set_width(printStack, lv_pct(100));
  lv_obj_set_flex_grow(printStack, 1);
  lv_obj_set_flex_flow(printStack, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(printStack, print_px(6), 0);
  ui_show(printStack, false);

  cardsRow = ui_plain(printStack);
  lv_obj_set_width(cardsRow, lv_pct(100));
  lv_obj_set_flex_grow(cardsRow, 1);
  lv_obj_set_flex_flow(cardsRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(cardsRow, print_px(6), 0);

  progressCard = ui_plain(cardsRow);
  lv_obj_set_flex_grow(progressCard, 1);
  lv_obj_set_style_min_width(progressCard, 0, 0);
  lv_obj_set_height(progressCard, lv_pct(100));
  lv_obj_set_flex_flow(progressCard, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(progressCard, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_hor(progressCard, print_px(12), 0);
  lv_obj_set_style_pad_ver(progressCard, print_px(10), 0);
  paint_print_card(progressCard, 12);

  topRow = ui_plain(progressCard);
  lv_obj_set_width(topRow, lv_pct(100));
  lv_obj_set_height(topRow, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(topRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(topRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lblStatus = ui_label(topRow, sora_font(700, 22), C_PRINT_BLUE, 0, 0, 0);
  lv_obj_set_width(lblStatus, LV_SIZE_CONTENT);
  pctRow = ui_plain(topRow);
  lv_obj_set_size(pctRow, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(pctRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(pctRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lblPctNum = ui_label(pctRow, sora_font(700, 22), C_TEXT, 0, 0, 0);
  lv_obj_set_width(lblPctNum, LV_SIZE_CONTENT);
  lv_label_set_long_mode(lblPctNum, LV_LABEL_LONG_CLIP);
  lblPctSign = ui_label(pctRow, sora_font(600, 11), C_PRINT_DIM, 0, 0, 0);
  lv_obj_set_width(lblPctSign, LV_SIZE_CONTENT);
  lv_label_set_text(lblPctSign, "%");
  // Flex lines up the label boxes; the glyphs sit on different baselines inside those boxes.
  lv_obj_set_style_translate_y(lblPctSign,
                               sora_font(600, 11)->base_line - sora_font(700, 22)->base_line, 0);

  lblWideJob = ui_label(progressCard, sora_font(400, 11), C_PRINT_DIM, 0, 0, 0);
  lv_obj_set_width(lblWideJob, lv_pct(100));

  wideBar = lv_bar_create(progressCard);
  lv_obj_set_width(wideBar, lv_pct(100));
  lv_obj_set_height(wideBar, print_px(7));
  lv_bar_set_range(wideBar, 0, 100);
  lv_obj_set_style_bg_color(wideBar, lv_color_hex(C_PRINT_TRACK), LV_PART_MAIN);
  lv_obj_set_style_bg_color(wideBar, lv_color_hex(C_PRINT_BLUE), LV_PART_INDICATOR);
  lv_obj_set_style_radius(wideBar, print_px(4), LV_PART_MAIN);
  lv_obj_set_style_radius(wideBar, print_px(4), LV_PART_INDICATOR);
  lv_obj_remove_flag(wideBar, LV_OBJ_FLAG_CLICKABLE);

  wideFoot = ui_plain(progressCard);
  lv_obj_set_width(wideFoot, lv_pct(100));
  lv_obj_set_height(wideFoot, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(wideFoot, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(wideFoot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lblWideLeft = ui_label(wideFoot, sora_font(600, 14), C_TEXT, 0, 0, 0);
  lv_obj_set_width(lblWideLeft, LV_SIZE_CONTENT);
  lv_label_set_long_mode(lblWideLeft, LV_LABEL_LONG_CLIP);
  lblWideLayers = ui_label(wideFoot, sora_font(400, 11), C_PRINT_DIM, 0, 0, 0);
  lv_obj_set_width(lblWideLayers, LV_SIZE_CONTENT);
  lv_obj_set_style_text_align(lblWideLayers, LV_TEXT_ALIGN_RIGHT, 0);

  tempRow = ui_plain(printStack);
  lv_obj_set_width(tempRow, lv_pct(100));
  lv_obj_set_height(tempRow, print_px(36));
  lv_obj_set_flex_flow(tempRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(tempRow, print_px(6), 0);
  const char *names[3] = {"Nozzle", "Bed", "Chamber"};
  for (int i = 0; i < 3; i++) {
    tempCard[i] = ui_plain(tempRow);
    lv_obj_set_flex_grow(tempCard[i], 1);
    lv_obj_set_height(tempCard[i], lv_pct(100));
    lv_obj_set_flex_flow(tempCard[i], LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tempCard[i], LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(tempCard[i], print_px(10), 0);
    paint_print_card(tempCard[i], 10);
    lblTempName[i] = ui_label(tempCard[i], sora_font(400, 11), C_PRINT_DIM, 0, 0, 0);
    lv_obj_set_width(lblTempName[i], LV_SIZE_CONTENT);
    lv_label_set_text(lblTempName[i], names[i]);
    lblTempVal[i] = ui_label(tempCard[i], sora_font(700, 14), C_TEXT, 0, 0, 0);
    lv_obj_set_width(lblTempVal[i], LV_SIZE_CONTENT);
    lv_label_set_long_mode(lblTempVal[i], LV_LABEL_LONG_CLIP);
  }
  lv_obj_move_to_index(printStack, 0);
}

static void build_status(lv_obj_t *scr)
{
  const int W = ui.uw, H = ui.uh;
  mainBox = ui_box(scr);

  // Header: the printer's name takes what the wrench (ui_tasks.cpp) and the chip leave.
  // The wide printing layout adds the model under the name and hides the chip.
  header = row_of(mainBox, HEADER_GAP);
  lv_obj_set_size(header, ui.w, px(HEADER_H));
  lv_obj_set_style_pad_hor(header, px(10), 0);
  lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  printers_create(header); // the back arrow; hidden until more than one printer is known
  nameCol = ui_plain(header);
  lv_obj_set_height(nameCol, LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(nameCol, 1);
  lv_obj_set_style_min_width(nameCol, 0, 0);
  lv_obj_set_flex_flow(nameCol, LV_FLEX_FLOW_COLUMN);
  lblName = ui_label(nameCol, ui.medium, C_TEXT, 0, 0, 0);
  lv_obj_set_width(lblName, lv_pct(100));
  lblModel = ui_label(nameCol, ui.small, C_DIM, 0, 0, 0);
  lv_obj_set_width(lblModel, lv_pct(100));
  ui_show(lblModel, false);
  filament_create(header);
  tasks_create(scr, header);
  lblChip = lv_label_create(header);
  lv_obj_set_style_text_font(lblChip, ui.small, 0);
  lv_obj_set_style_text_color(lblChip, lv_color_hex(C_TEXT), 0);
  lv_obj_set_style_bg_opa(lblChip, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(lblChip, px(6), 0);
  lv_obj_set_style_pad_hor(lblChip, px(10), 0);
  lv_obj_set_style_pad_ver(lblChip, px(4), 0);
  lv_label_set_text(lblChip, "");

  // Body: a column; each view shows the parts it needs and the rest take no room.
  body = ui_plain(mainBox);
  lv_obj_set_pos(body, px(10), px(HEADER_H));
  lv_obj_set_width(body, px(W - 20));
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(body, px(6), 0);

  jobRow = row_of(body, 8);
  lblJob = ui_label(jobRow, ui.small, C_TEXT, 0, 0, 0);
  lv_obj_set_flex_grow(lblJob, 1);
  lblBy = ui_label(jobRow, ui.small, C_DIM, 0, 0, 0);
  lv_obj_set_width(lblBy, LV_SIZE_CONTENT);
  lv_label_set_long_mode(lblBy, LV_LABEL_LONG_CLIP);

  bar = lv_bar_create(body);
  lv_obj_set_size(bar, lv_pct(100), px(12));
  lv_bar_set_range(bar, 0, 100);

  progRow = row_of(body, 10);
  lv_obj_set_flex_align(progRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lblPct = ui_label(progRow, ui.large, C_TEXT, 0, 0, 0);
  lblLeft = ui_label(progRow, ui.medium, C_TEXT, 0, 0, 0);
  for (lv_obj_t *l : {lblPct, lblLeft}) {
    lv_obj_set_width(l, LV_SIZE_CONTENT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
  }
  lblLayers = ui_label(progRow, ui.small, C_DIM, 0, 0, 0);
  lv_obj_set_flex_grow(lblLayers, 1);
  lv_obj_set_style_text_align(lblLayers, LV_TEXT_ALIGN_RIGHT, 0);

  lblHeadline = ui_label(body, ui.large, C_TEXT, 0, 0, 0);
  lblSub = ui_label(body, ui.small, C_DIM, 0, 0, 0);
  lblWhy = ui_label(body, ui.small, C_WARN_TEXT, 0, 0, 0);
  for (lv_obj_t *l : {lblHeadline, lblSub, lblWhy}) lv_obj_set_width(l, lv_pct(100));

  // The error: a box, not just red words, with a count when there are more. A tap shows the next.
  errBox = row_of(body, 8);
  lv_obj_set_style_bg_color(errBox, lv_color_hex(C_ROW), 0);
  lv_obj_set_style_bg_opa(errBox, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(errBox, px(6), 0);
  lv_obj_set_style_border_side(errBox, LV_BORDER_SIDE_LEFT, 0);
  lv_obj_set_style_border_width(errBox, px(4), 0);
  lv_obj_set_style_border_color(errBox, lv_color_hex(C_RED), 0);
  lv_obj_set_style_pad_hor(errBox, px(8), 0);
  lv_obj_set_style_pad_ver(errBox, px(6), 0);
  lv_obj_set_style_min_height(errBox, px(TARGET), 0);
  lv_obj_set_flex_align(errBox, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_t *warn = ui_label(errBox, ui.small, C_BAD_TEXT, 0, 0, 0);
  lv_obj_set_width(warn, LV_SIZE_CONTENT);
  lv_label_set_text(warn, LV_SYMBOL_WARNING);
  lblErr = ui_label(errBox, ui.small, C_BAD_TEXT, 0, 0, 0);
  lv_obj_set_flex_grow(lblErr, 1);
  lv_obj_set_style_min_width(lblErr, 0, 0); // the wide printing column is narrow: the words give way
  lblErrCount = ui_label(errBox, ui.small, C_DIM, 0, 0, 0);
  lv_obj_set_width(lblErrCount, LV_SIZE_CONTENT);
  lv_label_set_long_mode(lblErrCount, LV_LABEL_LONG_CLIP);
  lv_obj_add_event_cb(errBox, error_next, LV_EVENT_CLICKED, nullptr);

  // What is queued: a name and how long it takes, one job to a line.
  queueBox = ui_plain(body);
  lv_obj_set_width(queueBox, lv_pct(100));
  lv_obj_set_height(queueBox, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(queueBox, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(queueBox, px(4), 0);
  for (int i = 0; i < QUEUE_ROWS; i++) {
    queueRow[i] = row_of(queueBox, 8);
    lblQueueName[i] = ui_label(queueRow[i], ui.small, i == 0 ? C_TEXT : C_DIM, 0, 0, 0);
    lv_obj_set_flex_grow(lblQueueName[i], 1);
    lblQueueTime[i] = ui_label(queueRow[i], ui.small, C_DIM, 0, 0, 0);
    lv_obj_set_width(lblQueueTime[i], LV_SIZE_CONTENT);
    lv_label_set_long_mode(lblQueueTime[i], LV_LABEL_LONG_CLIP);
  }

  lblTemps = ui_label(body, ui.small, C_DIM, 0, 0, 0);
  lblNext = ui_label(body, ui.small, C_DIM, 0, 0, 0);
  for (lv_obj_t *l : {lblTemps, lblNext}) lv_obj_set_width(l, lv_pct(100));
  // The wide printing cards are made when that layout is shown, and removed again when it is
  // not: the filament and maintenance screens need the memory, and both stay up with this one.

  // The buttons, along the bottom edge, in the same place in every view.
  btnRow = button_row(mainBox, 8, H - BUTTON_H - 6, W - 16, BUTTON_H);
  for (int i = 0; i < MAX_ACTIONS; i++) {
    ui_button_create(btn[i], btnRow, action_fire, i);
    lv_obj_set_height(btn[i].btn, lv_pct(100));
    lv_obj_set_flex_grow(btn[i].btn, 1);
    ui_show(btn[i].btn, false);
  }

  // Outcome question: two big buttons and a small "Skip" in place of the lower half.
  verdictRow = button_row(mainBox, 8, H - 110, W - 16, 104);
  verdict_button(btnGood, ICON(icon_thumb_up), "", Kind::Go, 5, GOOD);
  verdict_button(btnBad, ICON(icon_thumb_down), "", Kind::Stop, 5, BAD);
  verdict_button(btnSkip, nullptr, "Skip", Kind::Quiet, 3, SKIP);
  ui_show(verdictRow, false);
}

// The message and code screens, and the calibration screen below, are made when they are shown
// and taken away when the status screen comes back: LVGL's memory is small, and only one of
// them and the status screen is ever needed at a time.
static void build_message()
{
  if (msgBox) return;
  const int W = ui.uw, H = ui.uh;
  msgBox = ui_box(lv_screen_active());
  for (UiButton &b : btnMsg) b = UiButton();
  lblMsgTitle = ui_label(msgBox, ui.medium, C_TEXT, 10, 9, W - 20);

  // A plain message: its words in the middle, under a spinner when the panel is waiting.
  msgMid = ui_plain(msgBox);
  lv_obj_set_pos(msgMid, px(10), px(HEADER_H));
  lv_obj_set_width(msgMid, px(W - 20));
  lv_obj_set_flex_flow(msgMid, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(msgMid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(msgMid, px(12), 0);
#if LV_USE_SPINNER
  spinner = lv_spinner_create(msgMid);
  lv_spinner_set_anim_params(spinner, 1200, 240);
  lv_obj_set_size(spinner, px(34), px(34));
  lv_obj_set_style_arc_width(spinner, px(4), LV_PART_MAIN);
  lv_obj_set_style_arc_width(spinner, px(4), LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(spinner, lv_color_hex(C_CHIP), LV_PART_MAIN);
  lv_obj_set_style_arc_color(spinner, lv_color_hex(C_BAR), LV_PART_INDICATOR);
  lv_obj_remove_flag(spinner, LV_OBJ_FLAG_CLICKABLE);
#else
  spinner = ui_plain(msgMid);
#endif
  lblMsgBody = lv_label_create(msgMid);
  lv_obj_set_width(lblMsgBody, lv_pct(100));
  lv_obj_set_style_text_color(lblMsgBody, lv_color_hex(C_TEXT), 0);
  lv_obj_set_style_text_align(lblMsgBody, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(lblMsgBody, LV_LABEL_LONG_WRAP);

  // Something to join or open: a QR code, and beside it the same as text, large enough to type from.
  codeBox = ui_plain(msgBox);
  lv_obj_set_pos(codeBox, px(10), px(HEADER_H + 4));
  lv_obj_set_size(codeBox, px(W - 20), px(H - HEADER_H - 4));
  const int QR = 92, COL = QR + 12 + 8;
  qrFrame = ui_plain(codeBox); // the white margin a QR code needs around it
  lv_obj_set_size(qrFrame, px(QR + 12), px(QR + 12));
  lv_obj_set_style_bg_color(qrFrame, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(qrFrame, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(qrFrame, px(4), 0);
#if LV_USE_QRCODE
  qr = lv_qrcode_create(qrFrame);
  lv_qrcode_set_size(qr, px(QR));
  lv_qrcode_set_dark_color(qr, lv_color_black());
  lv_qrcode_set_light_color(qr, lv_color_white());
  lv_obj_center(qr);
#endif
  const int y[5] = {0, 16, 44, 60, 94};
  for (int i = 0; i < 5; i++) lblCode[i] = ui_label(codeBox, ui.small, i == 1 || i == 3 ? C_TEXT : C_DIM, COL, y[i], W - 20 - COL);

  msgBtnRow = button_row(msgBox, 8, H - BUTTON_H - 6, W - 16, BUTTON_H);
  for (int i = 0; i < 2; i++) {
    ui_button_create(btnMsg[i], msgBtnRow, message_fire, i + 1);
    lv_obj_set_height(btnMsg[i].btn, lv_pct(100));
    lv_obj_set_flex_grow(btnMsg[i].btn, 1);
  }
  ui_show(msgBtnRow, false);
}

static void drop_message()
{
  if (!msgBox) return;
  lv_obj_delete(msgBox); // never reached from one of its own buttons, so it can go at once
  msgBox = nullptr;
  msgPressed = 0;
  msgOffersSettings = false;
}

static void build_calibration()
{
  if (calBox) return;
  const int W = ui.uw, H = ui.uh;
  const int wide = W - 20;       // the full width, inside a margin of 10
  const int mid = (H - 240) / 2; // moves the centred text down on a taller screen
  calBox = ui_box(lv_screen_active());
  lv_obj_t *calTitle = ui_label(calBox, ui.medium, C_TEXT, 10, mid + 84, wide);
  lv_obj_set_style_text_align(calTitle, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(calTitle, "Touch calibration");
  lblCal = lv_label_create(calBox);
  lv_obj_set_style_text_font(lblCal, ui.small, 0);
  lv_obj_set_style_text_color(lblCal, lv_color_hex(C_DIM), 0);
  lv_obj_set_pos(lblCal, px(10), px(mid + 114));
  lv_obj_set_width(lblCal, px(wide));
  lv_label_set_long_mode(lblCal, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(lblCal, LV_TEXT_ALIGN_CENTER, 0);
  for (lv_obj_t **line : {&crossH, &crossV}) {
    *line = ui_plain(calBox);
    lv_obj_set_style_bg_color(*line, lv_color_hex(C_LIT), 0);
    lv_obj_set_style_bg_opa(*line, LV_OPA_COVER, 0);
  }
  lv_obj_set_size(crossH, CROSS_LEN, CROSS_THICK);
  lv_obj_set_size(crossV, CROSS_THICK, CROSS_LEN);
}

static void drop_calibration()
{
  if (!calBox) return;
  lv_obj_delete(calBox);
  calBox = nullptr;
}

void ui_begin()
{
  lv_obj_t *scr = lv_screen_active();
  ui_layout_begin(lv_display_get_horizontal_resolution(nullptr), lv_display_get_vertical_resolution(nullptr));
  lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  build_status(scr); // and, through tasks_create, the wrench that opens the maintenance screen
  panel_create(mainBox);
  panel_set_options(&options);

  // The notice: a band over the whole header, above everything. It covers the header on
  // purpose and entirely, the part of the screen that can best be missed for a moment.
  ui_notice_build(px(HEADER_H), px(TARGET - HEADER_H));

  ui_show(mainBox, false);
#ifndef PANEL_STATUS_CYCLE
  home_open();
  panel_show_printers();
#endif
  ui_session.activeAt = millis() | 1;
}

// ---------------------------------------------------------------- message screens

static void show_message_screen(const char *title, bool code)
{
  build_message();
  drop_calibration();
  lv_label_set_text(lblMsgTitle, title);
  ui_show(msgMid, !code);
  ui_show(codeBox, code);
  ui_show(msgBtnRow, false);
  msgPressed = 0;
  msgOffersSettings = false;
  ui_show(mainBox, false);
  panel_hide();
  tasks_close();
  filament_close();
  ui_session.shownSeq = UINT32_MAX; // the status screen redraws when it comes back
}

// The middle of a plain message: as tall as the room above the buttons, when there are any.
static void size_message(bool buttons)
{
  lv_obj_set_height(msgMid, px(ui.uh - HEADER_H - (buttons ? BUTTON_H + 12 : 10)));
}

void ui_message(const char *title, const char *body, bool waiting)
{
  show_message_screen(title, false);
  ui_show(spinner, waiting);
  // A short message is worth reading from a step away; a long one has to fit.
  lv_obj_set_style_text_font(lblMsgBody, ui_fit_font(body, px(ui.uw - 20), 3, ui.medium), 0);
  lv_label_set_text(lblMsgBody, body);
  size_message(false);
  lv_refr_now(nullptr);
}

void ui_code(const CodeScreen &c)
{
  show_message_screen(c.title, true);
#if LV_USE_QRCODE
  lv_qrcode_update(qr, c.qr, strlen(c.qr));
#endif
  const char *text[5] = {c.label1, c.value1, c.label2, c.value2, c.note};
  lv_obj_update_layout(codeBox);
  for (int i = 0; i < 5; i++) {
    // The two values are what gets typed: as large as fits beside the code.
    if (i == 1 || i == 3) {
      const lv_font_t *f = ui_fit_font(text[i], lv_obj_get_width(lblCode[i]), 1, i == 3 ? ui.large : ui.medium);
      lv_obj_set_style_text_font(lblCode[i], f, 0);
      lv_obj_set_height(lblCode[i], line_height(f));
    }
    lv_label_set_text(lblCode[i], text[i]);
  }
  lv_refr_now(nullptr);
}

void ui_message_buttons(const char *a, const char *b)
{
  if (!msgBox) return; // no message screen is showing
  const char *text[2] = {a, b};
  ui_show(msgBtnRow, a || b);
  for (int i = 0; i < 2; i++) ui_show(btnMsg[i].btn, text[i] != nullptr);
  lv_obj_update_layout(msgBtnRow);
  for (int i = 0; i < 2; i++)
    if (text[i]) ui_button_set(btnMsg[i], text[i], Kind::Quiet, false);
  size_message(a || b);
  msgPressed = 0;
  msgOffersSettings = false;
  lv_refr_now(nullptr);
}

int ui_message_pressed()
{
  int p = msgPressed;
  msgPressed = 0;
  return p;
}

// x and y are in pixels: the calibration works on the panel's own grid.
void ui_calibrate(int step, int total, int x, int y)
{
  char buf[80];
  snprintf(buf, sizeof(buf), "Tap the centre of the cross (%d of %d).\nA fingernail or stylus works best.", step, total);
  build_calibration();
  drop_message();
  tasks_close();
  filament_close();
  panel_hide();
  lv_label_set_text(lblCal, buf);
  lv_obj_set_pos(crossH, x - CROSS_LEN / 2, y - CROSS_THICK / 2);
  lv_obj_set_pos(crossV, x - CROSS_THICK / 2, y - CROSS_LEN / 2);
  ui_show(mainBox, false);
  ui_notice_hide(); // nothing may cover the cross or the text
  ui_session.shownSeq = UINT32_MAX;
  lv_refr_now(nullptr);
}

// ---------------------------------------------------------------- drawing the status screen

static void draw_error(const Snapshot &s, bool large, int lines = 0)
{
  int kept = s.errorCount < MAX_ERRORS ? s.errorCount : MAX_ERRORS;
  if (errorShown >= kept) errorShown = 0;
  char buf[32] = "";
  if (s.errorCount > 1) snprintf(buf, sizeof(buf), "%d of %d", errorShown + 1, s.errorCount);
  lv_label_set_text(lblErrCount, buf);
  ui_show(lblErrCount, buf[0] != 0);
  lv_obj_set_style_text_font(lblErr, large ? ui.medium : ui.small, 0);
  // With more than one, a tap shows the next; with one there is nothing to tap for.
  if (s.errorCount > 1) lv_obj_add_flag(errBox, LV_OBJ_FLAG_CLICKABLE);
  else lv_obj_remove_flag(errBox, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_update_layout(errBox);
  ui_set_text(lblErr, s.errors[errorShown], lines > 0 ? lines : large ? 4 : 2);
}

static int rounded_deg(float f) { return (int)(f < 0 ? f - 0.5f : f + 0.5f); }

static const char *model_of(const Snapshot &s)
{
  if (!latestRoster.known) return "";
  for (int i = 0; i < latestRoster.count; i++)
    if (latestRoster.printers[i].id == s.printerId) return latestRoster.printers[i].model;
  return "";
}

// The warning box lives in the body column. The wide printing layout borrows it beside the
// card, and puts it back.
static void park_error()
{
  if (lv_obj_get_parent(errBox) == body) return;
  lv_obj_set_parent(errBox, body);
  lv_obj_move_to_index(errBox, lv_obj_get_index(queueBox));
  lv_obj_set_flex_grow(errBox, 0);
  lv_obj_set_width(errBox, lv_pct(100));
  lv_obj_set_height(errBox, LV_SIZE_CONTENT);
}

static void apply_print_chrome(bool on)
{
  if (printChrome == on) return;
  printChrome = on;
  printers_print_chrome(on);
  filament_print_chrome(on);
  tasks_print_chrome(on);
  if (on) {
    lv_obj_set_style_bg_color(mainBox, lv_color_hex(C_PRINT_BG), 0);
    lv_obj_set_style_pad_hor(header, print_px(8), 0);
    lv_obj_set_style_pad_column(header, print_px(8), 0);
    lv_obj_set_style_text_font(lblName, sora_font(700, 17), 0);
    lv_obj_set_style_text_font(lblModel, sora_font(400, 11), 0);
    lv_obj_set_style_text_color(lblModel, lv_color_hex(C_PRINT_DIM), 0);
  } else {
    lv_obj_set_style_bg_color(mainBox, lv_color_hex(C_BG), 0);
    lv_obj_set_style_pad_hor(header, px(10), 0);
    lv_obj_set_style_pad_column(header, px(HEADER_GAP), 0);
    lv_obj_set_style_text_font(lblName, ui.medium, 0);
    lv_obj_set_style_text_font(lblModel, ui.small, 0);
    lv_obj_set_style_text_color(lblModel, lv_color_hex(C_DIM), 0);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(C_BG), 0);
  }
}

static lv_obj_t *btnSym[MAX_ACTIONS];
static lv_obj_t *btnHold[MAX_ACTIONS];

static void style_print_buttons()
{
  for (int i = 0; i < actionCount; i++) {
    UiButton &b = btn[i];
    const Action &a = actions[i];
    bool under_way = ui_pending(a.cmd, a.arg);
    lv_obj_set_style_radius(b.btn, print_px(10), 0);
    if (b.fill) lv_obj_set_style_radius(b.fill, print_px(10), 0);
    // Sora has no pause/play glyphs, so those stay in Montserrat. Stop uses the mockup hold hand.
    if (!btnSym[i]) {
      btnSym[i] = lv_label_create(b.btn);
      lv_obj_set_style_text_font(btnSym[i], ui.medium, 0);
    }
    if (!btnHold[i]) {
      btnHold[i] = ui_icon(b.btn, &icon_hold, C_PRINT_STOP_TEXT);
      lv_obj_add_flag(btnHold[i], LV_OBJ_FLAG_IGNORE_LAYOUT);
    }
    const char *symbol = under_way ? ""
                         : a.icon == Icon::Pause ? LV_SYMBOL_PAUSE
                         : a.icon == Icon::Play  ? LV_SYMBOL_PLAY
                                                 : "";
    bool holdIcon = !under_way && a.kind == Kind::Stop;
    lv_label_set_text(btnSym[i], symbol);
    lv_label_set_text(b.label, under_way ? a.pending : a.text);
    lv_obj_set_style_text_font(btnSym[i], ui.small, 0);
    if (b.kind == Kind::Stop) {
      lv_obj_set_style_bg_opa(b.btn, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(b.btn, print_px(2), 0);
      lv_obj_set_style_border_color(b.btn, lv_color_hex(b.enabled ? C_PRINT_STOP : C_GREY), 0);
      lv_obj_set_style_text_color(b.label, lv_color_hex(b.enabled ? C_PRINT_STOP_TEXT : C_DIM), 0);
      lv_obj_set_style_text_color(btnSym[i], lv_color_hex(b.enabled ? C_PRINT_STOP_TEXT : C_DIM), 0);
      lv_obj_set_style_image_recolor(btnHold[i], lv_color_hex(b.enabled ? C_PRINT_STOP_TEXT : C_DIM), 0);
      lv_obj_set_style_text_font(b.label, sora_font(600, 15), 0);
    } else {
      lv_obj_set_style_bg_opa(b.btn, LV_OPA_COVER, 0);
      lv_obj_set_style_bg_color(b.btn, lv_color_hex(b.enabled ? C_PRINT_PAUSE : C_GREY), 0);
      lv_obj_set_style_border_width(b.btn, print_px(2), 0);
      lv_obj_set_style_border_color(b.btn, lv_color_hex(b.enabled ? C_PRINT_PAUSE : C_GREY), 0);
      lv_obj_set_style_text_color(b.label, lv_color_hex(C_TEXT), 0);
      lv_obj_set_style_text_color(btnSym[i], lv_color_hex(C_TEXT), 0);
      lv_obj_set_style_text_font(b.label, sora_font(600, 17), 0);
    }
    lv_obj_update_layout(b.btn);
    int gap = print_px(8);
    lv_obj_t *mark = holdIcon ? btnHold[i] : btnSym[i];
    bool marked = holdIcon || *symbol;
    int markW = marked ? lv_obj_get_width(mark) : 0;
    int total = markW + (marked ? gap : 0) + lv_obj_get_width(b.label);
    int x = (lv_obj_get_width(b.btn) - total) / 2;
    lv_obj_align(mark, LV_ALIGN_LEFT_MID, x, 0);
    lv_obj_align(b.label, LV_ALIGN_LEFT_MID, x + markW + (marked ? gap : 0), 0);
    ui_show(btnSym[i], !holdIcon && *symbol != 0);
    ui_show(btnHold[i], holdIcon);
  }
}

// Taken away whenever this layout is not on screen. Kept only while it is shown: the filament
// and maintenance screens are built on top of the status screen and need the memory back.
static void drop_wide_printing()
{
  if (!printStack) return;
  park_error();
  lv_obj_delete(printStack);
  printStack = cardsRow = progressCard = wideBar = wideFoot = topRow = pctRow = nullptr;
  lblStatus = lblWideJob = lblPctNum = lblPctSign = lblWideLeft = lblWideLayers = tempRow = nullptr;
  for (int i = 0; i < 3; i++) tempCard[i] = lblTempName[i] = lblTempVal[i] = nullptr;
}

// Running or paused print on a screen wider than 320x240: progress card and temperature tiles.
static void draw_wide_print(const Snapshot &s, bool paused, bool error)
{
  char buf[160];
  if (!printStack) build_wide_printing(body);
  ui_show(printStack, true);
  ui_show(jobRow, false);
  ui_show(bar, false);
  ui_show(progRow, false);
  ui_show(lblHeadline, false);
  ui_show(lblSub, false);
  ui_show(lblWhy, false);
  ui_show(queueBox, false);
  ui_show(lblTemps, false);
  ui_show(lblNext, false);

  uint32_t tone = paused ? C_PRINT_AMBER : C_PRINT_BLUE;
  lv_label_set_text(lblStatus, paused ? "Paused" : "Printing");
  lv_obj_set_style_text_color(lblStatus, lv_color_hex(tone), 0);
  lv_obj_set_style_text_font(lblStatus, sora_font(700, 22), 0);
  lv_obj_set_height(lblStatus, line_height(sora_font(700, 22)));

  ui_show(lblWideJob, s.job[0] != 0);
  if (s.job[0]) ui_set_text(lblWideJob, s.job);
  snprintf(buf, sizeof(buf), "%d", progress_percent(s));
  // The chip is hidden here; a missed answer greys the percent instead.
  lv_obj_set_style_text_color(lblPctNum, lv_color_hex(s.httpCode == 200 ? C_TEXT : C_GREY), 0);
  lv_label_set_text(lblPctNum, buf);
  lv_obj_set_style_text_font(lblPctNum, sora_font(700, 22), 0);
  lv_obj_set_style_text_font(lblPctSign, sora_font(600, 11), 0);
  lv_obj_set_height(lblPctNum, line_height(sora_font(700, 22)));
  lv_obj_set_height(lblPctSign, line_height(sora_font(600, 11)));
  lv_obj_set_style_translate_y(lblPctSign,
                               sora_font(600, 11)->base_line - sora_font(700, 22)->base_line, 0);
  lv_obj_set_style_bg_color(wideBar, lv_color_hex(tone), LV_PART_INDICATOR);
  lv_bar_set_value(wideBar, progress_percent(s), LV_ANIM_OFF);

  format_left(buf, sizeof(buf), s);
  lv_label_set_text(lblWideLeft, buf);
  lv_obj_set_height(lblWideLeft, line_height(sora_font(600, 14)));

  const float vals[3] = {s.nozzle, s.bed, s.chamber};
  for (int i = 0; i < 3; i++) {
    snprintf(buf, sizeof(buf), "%d\xC2\xB0", rounded_deg(vals[i]));
    lv_label_set_text(lblTempVal[i], buf);
  }

  buf[0] = 0;
  if (s.totalLayers > 0) snprintf(buf, sizeof(buf), "Layer %d/%d", s.layer, s.totalLayers);
  lv_label_set_text(lblWideLayers, buf);
  ui_show(lblWideLayers, buf[0] != 0);

  if (error) {
    lv_obj_set_parent(errBox, cardsRow);
    lv_obj_set_flex_grow(errBox, 0);
    lv_obj_set_width(errBox, print_px(168));
    lv_obj_set_height(errBox, lv_pct(100));
    ui_show(errBox, true);
    draw_error(s, false, 4);
  } else {
    park_error();
    ui_show(errBox, false);
  }
}

static View view_of(PanelView v)
{
  switch (v) {
  case PanelView::Offline: return View::Offline;
  case PanelView::CheckSettings: return View::CheckSettings;
  case PanelView::PrinterOffline: return View::PrinterOffline;
  case PanelView::Heating:
  case PanelView::Printing:
  case PanelView::PrintingError: return View::Printing;
  case PanelView::Starting: return View::Sending;
  case PanelView::Paused:
  case PanelView::PausedNoAnswer: return View::Paused;
  case PanelView::Verdict: return View::Verdict;
  case PanelView::PlateFinished:
  case PanelView::PlateFailed: return View::PlateClear;
  case PanelView::Error: return View::Error;
  case PanelView::Ready: return View::Ready;
  case PanelView::QueueHeld: return View::QueueHeld;
  default: return View::Idle;
  }
}

static void hide_legacy_status()
{
  drop_wide_printing();
  park_error();
  ui_show(body, false);
  ui_show(btnRow, false);
  ui_show(verdictRow, false);
  for (lv_obj_t *sym : btnSym) if (sym) ui_show(sym, false);
  for (lv_obj_t *hold : btnHold) if (hold) ui_show(hold, false);
}

static void draw(const Snapshot &s)
{
  if (panelView == PanelView::Offline || panelView == PanelView::CheckSettings) {
    drop_wide_printing();
    apply_print_chrome(false);
    ui_notice_hide();
    drop_message();
    drop_calibration();
    tasks_close();
    filament_close();
    ui_show(mainBox, false);
    panel_draw(panelView, s);
    return;
  }
  drop_message();
  drop_calibration();
  if (tasks_showing()) {
    drop_wide_printing();
    panel_hide();
    apply_print_chrome(false);
    filament_close();
    ui_show(mainBox, false);
    tasks_draw(s);
    return;
  }
  tasks_close();
  if (filament_showing()) {
    drop_wide_printing();
    panel_hide();
    apply_print_chrome(false);
    ui_show(mainBox, false);
    filament_draw(s);
    return;
  }
  filament_close();
  ui_show(mainBox, true);
  ui_show(body, true);

  const bool printing = panelView == PanelView::Printing;
  apply_print_chrome(true);
  tasks_draw_badge(s);
  filament_draw_badge(s);

  int headerH = print_px(40);
  int pad = print_px(8);
  lv_obj_set_size(header, ui.w, headerH);
  lv_obj_set_y(header, print_px(8));
  lv_obj_set_pos(body, pad, print_px(8) + headerH + print_px(6));
  lv_obj_set_width(body, ui.w - 2 * pad);
  lv_obj_set_style_pad_row(body, print_px(6), 0);
  int buttons = print_px(48);
  lv_obj_set_height(body, ui.h - (print_px(8) + headerH + print_px(6)) - print_px(6) - buttons - print_px(8));
  lv_obj_set_pos(btnRow, pad, ui.h - print_px(8) - buttons);
  lv_obj_set_size(btnRow, ui.w - 2 * pad, buttons);
  lv_obj_set_style_pad_column(btnRow, print_px(8), 0);

  ui_show(lblChip, false);
  const char *model = model_of(s);
  ui_show(lblModel, model[0] != 0);
  if (model[0]) ui_set_text(lblModel, model);
  lv_obj_update_layout(lblName);
  lv_obj_set_style_text_font(lblName, sora_font(700, 17), 0);
  ui_set_text(lblName, s.name);

  if (printing) {
    panel_hide();
    ui_show(body, true);
    actionCount = pick_panel_actions(PanelView::Printing, s, actions);
    draw_wide_print(s, false, false);
    ui_show(btnRow, actionCount > 0);
    ui_show(verdictRow, false);
    draw_buttons();
    style_print_buttons();
    return;
  }

  hide_legacy_status();
  panel_draw(panelView, s);
}

// Solid colour while all is well; blinking when someone needs to come over.
static void update_led(const Snapshot &s)
{
  bool on = (millis() / 500) % 2 == 0;
  if (link_lost(s)) return display_led(on, false, on);
  switch (view) {
  case View::Printing:
  case View::Sending:       display_led(false, false, true); break;
  case View::Paused:        display_led(on, on, false); break;
  case View::QueueHeld:     display_led(on, on, false); break;
  case View::Verdict:       display_led(false, on, on); break;
  case View::PlateClear:    display_led(false, on, false); break;
  case View::Error:         display_led(on, false, false); break;
  case View::Offline:
  case View::CheckSettings: display_led(on, false, on); break;
  default:                  display_led(false, false, false); break;
  }
}

// Views that want someone to come over keep the screen bright by themselves.
static bool wants_someone()
{
  switch (view) {
  case View::Printing:
  case View::Sending:
  case View::Idle:
  case View::PrinterOffline: return false;
  default:                   return true;
  }
}

void ui_set_roster(const Roster &r)
{
  latestRoster = r;
  printers_set(r);
  assign_set_roster(r);
  if ((home_showing() || printers_showing() || assign_showing()) && r.seq != shownRoster) ui_redraw_soon();
}

void ui_update(const Snapshot &incoming)
{
#ifdef PANEL_STATUS_CYCLE
  static Snapshot cycleHold;
  cycleHold = panel_cycle_snapshot();
  const Snapshot &s = cycleHold;
  (void)incoming;
#else
  const Snapshot &s = incoming;
#endif
  ui_session.latest = &s;
  if (home_assign_wanted()) {
    home_close();
    assign_open();
  }
  assign_tick(s);
  // The maintenance screen gives way to the status screen when left alone.
  if (tasks_idle_timeout()) ui_session.shownSeq = UINT32_MAX;
  if (filament_tick()) ui_session.shownSeq = UINT32_MAX; // closed itself, or its spool list has come

  // Don't change the screen under a finger that is in the middle of a hold. A "finger" that
  // stays far longer than any hold is a stuck or noisy touch, and must not freeze the screen.
  bool pressed = lv_indev_get_state(lv_indev_get_next(nullptr)) == LV_INDEV_STATE_PRESSED;
  if (!pressed) pressedSince = 0;
  else if (!pressedSince) pressedSince = millis();
  bool holding = pressed && millis() - pressedSince < PRESS_FREEZE_MS;

  if (holding && (s.reachable != ui_session.rendered.reachable || s.httpCode != ui_session.rendered.httpCode || strcmp(s.state, ui_session.rendered.state) ||
                  s.runningId != ui_session.rendered.runningId || s.fileIdentity != ui_session.rendered.fileIdentity ||
                  s.currentArchive != ui_session.rendered.currentArchive || s.nextId != ui_session.rendered.nextId ||
                  s.runId != ui_session.rendered.runId || s.archiveId != ui_session.rendered.archiveId)) {
    lv_indev_wait_release(lv_indev_get_next(nullptr));
    holding = false;
  }

  // A command's answer: say it, and let go of "under way" once Bambuddy has been read again
  // (or at once when it failed: nothing is going to change).
  if (s.toastSeq != shownToast) {
    shownToast = s.toastSeq;
    // A task marked done, or a spool put in a slot, says so in its own row (ui_tasks.cpp,
    // ui_filament.cpp): a band there would lie over Back and the page buttons. A failure is said in the band wherever it happens.
    bool inRow = !s.toastBad && ui_session.pend.active &&
                 ((ui_session.pend.cmd == Command::PerformTask && tasks_showing()) ||
                  ((ui_session.pend.cmd == Command::AssignSpool || ui_session.pend.cmd == Command::UnassignSpool) && filament_showing() && !strstr(s.toast, "pending")));
    bool assignResult = assign_showing() && ui_session.pend.active && ui_session.pend.cmd == Command::AssignSpool;
    if (assignResult) assign_on_result(!s.toastBad, s.toast);
    else if (s.toast[0] && !inRow) ui_notice(s.toast, s.toastBad);
    if (ui_session.pend.active && s.answeredRequest == ui_session.pend.request) {
      ui_session.pend.answered = !s.toastBad;
      ui_redraw_soon();
    }
  }
  if (ui_session.pend.active && !ui_session.pend.delayed && millis() - ui_session.pend.since > PENDING_NOTICE_MS) {
    ui_session.pend.delayed = true;
    ui_notice("Waiting for a fresh status", true);
  }
  if (ui_session.pend.active && s.settledRequest == ui_session.pend.request) {
    ui_session.pend.active = false;
    ui_redraw_soon();
  }

  // Bambuddy not answering: a band says so and for how long, over the last status. A
  // command's result has the band while it shows.
  bool lost = s.seq != 0 && link_lost(s);
  if (ui_session.noticeUntil && (int32_t)(millis() - ui_session.noticeUntil) > 0) ui_notice_hide();
  if (lost && !ui_session.noticeUntil) {
    char buf[64];
    format_lost(buf, sizeof(buf), s);
    if (!ui_session.lostShown) ui_redraw_soon(); // the buttons go quiet
    // Paused already has the mockup side box for this; other states keep the band.
    if (!(s.connected && strcmp(s.state, "PAUSE") == 0)) ui_notice_draw(buf, true);
    ui_session.lostShown = true;
  } else if (!lost && ui_session.lostShown) {
    ui_notice_hide();
    ui_redraw_soon();
  }

  if (s.printerId > 0 && !waitPrinter) printers_note(s.printerId);
  if (!bootDecided && latestRoster.attempted) {
    bootDecided = true;
#ifdef PANEL_STATUS_CYCLE
    if (latestRoster.known && latestRoster.count > 1) printers_open();
    else if (latestRoster.known && latestRoster.count == 1 && latestRoster.printers[0].id > 0)
      panel_select_printer(latestRoster.printers[0].id);
#endif
  }
  if (latestRoster.attempted) printers_set_back(true);
  // The list closes on the tap. The printer page waits until that printer has been read, so the
  // previous one's job does not flash, and a printer that has not answered is not "Offline" yet.
  int opened = 0;
  if (!holding && printers_claim(opened)) {
    const char *name = "Printer";
    for (int i = 0; i < latestRoster.count; i++)
      if (latestRoster.printers[i].id == opened && latestRoster.printers[i].name[0])
        name = latestRoster.printers[i].name;
    printers_close();
    ui_session.shownSeq = UINT32_MAX;
    if (s.printerId == opened && s.seq != 0) printers_note(opened);
    else {
      waitPrinter = opened;
      ui_message("Opening", name, true);
    }
  }
  if (waitPrinter && !holding && s.printerId == waitPrinter && s.seq != 0) {
    printers_note(waitPrinter);
    waitPrinter = 0;
    ui_session.shownSeq = UINT32_MAX;
  }

  bool home = home_showing();
  bool list = printers_showing();
  bool assign = assign_showing();
  // Boot and setup messages stay until Bambuddy has answered the printer list. After that,
  // Home (or the printer page) takes the screen. A later message, such as Opening, stays
  // until the page it is waiting for is ready to draw.
  bool bootMessage = msgBox && !latestRoster.attempted;
  bool holdMessage = msgBox && (bootMessage || waitPrinter);
  bool drawHome = !holdMessage && home && (ui_session.shownSeq == UINT32_MAX || latestRoster.seq != shownRoster);
  bool drawList = !holdMessage && list && (ui_session.shownSeq == UINT32_MAX || latestRoster.seq != shownRoster);
  bool drawAssign = !holdMessage && assign && (ui_session.shownSeq == UINT32_MAX || latestRoster.seq != shownRoster ||
                                              (s.seq != 0 && s.seq != ui_session.shownSeq));
  bool drawStatus = !holdMessage && !home && !list && !assign && !waitPrinter && s.seq != ui_session.shownSeq && s.seq != 0 && !holding;
  if (drawHome || drawList || drawAssign || drawStatus) {
    // A status redraw can change what a button does, so a finger still down must not land on it.
    // The list redraws in place: cancelling the press there is what made a tap do nothing.
    if (pressed && !list && !home && !assign) lv_indev_wait_release(lv_indev_get_next(nullptr));
    ui_session.rendered = s;
    panelView = resolveView(s, options);
    view = view_of(panelView);
    if (home) {
      drop_message();
      drop_calibration();
      tasks_drop();
      filament_drop();
      printers_close();
      assign_close();
      panel_hide();
      ui_show(mainBox, false);
      home_draw(latestRoster);
      shownRoster = latestRoster.seq;
      ui_session.shownSeq = s.seq;
    } else if (list) {
      drop_message();
      drop_calibration();
      tasks_drop();
      filament_drop();
      home_close();
      assign_close();
      panel_hide();
      ui_show(mainBox, false);
      printers_draw();
      shownRoster = latestRoster.seq;
      ui_session.shownSeq = s.seq;
    } else if (assign) {
      drop_message();
      drop_calibration();
      tasks_drop();
      filament_drop();
      home_close();
      printers_close();
      panel_hide();
      ui_show(mainBox, false);
      assign_draw(s);
      shownRoster = latestRoster.seq;
      ui_session.shownSeq = s.seq;
    } else {
      home_close();
      draw(s);
      ui_session.shownSeq = s.seq; // after draw: a message screen resets it
    }
  }

  if (s.seq != 0 && !waitPrinter) update_led(s);

  // Bright while someone is at the panel or should come to it; dimmed otherwise.
  if (pressed) ui_touched();
  bool status = !lv_obj_has_flag(mainBox, LV_OBJ_FLAG_HIDDEN);
  bool rest = home_showing() || printers_showing() || assign_showing() || (s.seq != 0 && status && !wants_someone() && !lost && !ui_session.pend.active);
  uint32_t idle = millis() - ui_session.activeAt;
  ui_set_dimmed(rest && idle > DIM_AFTER_MS && idle < 0x80000000u);
}
