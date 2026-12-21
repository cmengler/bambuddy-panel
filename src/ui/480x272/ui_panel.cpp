// 480x272 status screens other than plain Printing. One tree, built once; each state
// only shows, hides, and recolours. Diffs skip unchanged labels so a poll does not
// invalidate the whole card.
#include "ui_panel.h"
#include "fonts.h"
#include "icons.h"
#include "ui_internal.h"

#include <cstdio>
#include <cstring>

static const int PAD = 8, GAP = 6, HEADER = 40, BTN_H = 48;
static const int BODY_Y = PAD + HEADER + GAP;
static const int BODY_H = 272 - BODY_Y - GAP - BTN_H - PAD;
static const int CARD_H = 114, TEMP_H = 36, kQueueH = 28, kSideW = 168;
static const int INNER_W = 480 - 2 * PAD;

static lv_obj_t *root, *card, *lblHead, *lblSub, *lblEst, *lblJob;
static lv_obj_t *progTop, *lblProgState, *pctRow, *lblPct, *lblPctSign, *bar, *progFoot, *lblLeft, *lblLayers;
static lv_obj_t *tempRow, *tempCard[3], *lblTempName[3], *lblTempVal[3];
static lv_obj_t *queueBox, *queueRow[3], *lblQName[3], *lblQTime[3];
static lv_obj_t *sideBox, *lblSideTitle, *lblSideBody, *imgSide;
static lv_obj_t *errBox, *imgErr, *lblErrTitle, *lblErrBody, *lblErrJob, *lblErrCount;
static lv_obj_t *offRow, *offCircle, *imgOff, *lblOffHead, *lblOffSub;
static lv_obj_t *btnRow, *verdictRow;
static UiButton btn[MAX_ACTIONS], btnGood, btnBad, btnSkip;
static lv_obj_t *btnIcon[MAX_ACTIONS];
static lv_obj_t *fullBox, *fullCircle, *imgFull, *lblFullTitle, *lblFullBody;
static UiButton btnSettings;
static lv_obj_t *imgSettings;

static bool built = false, showing = false;
static int errorShown = 0;
static Action actions[MAX_ACTIONS];
static int actionCount = 0;
static int shownArchive = 0, shownRun = 0;
static ViewOptions *panelOptions = nullptr;

static char lastHead[72], lastSub[96], lastEst[32], lastJob[64], lastPct[8], lastLeft[24], lastLayers[24];
static char lastTemp[3][8], lastQName[3][64], lastQTime[3][16];
static char lastSideTitle[48], lastSideBody[96], lastErrTitle[48], lastErrBody[96], lastErrJob[64], lastErrCount[32];
static char lastFullTitle[24], lastFullBody[96];
static int lastPctVal = -1;
static bool haveLast = false;

static int rounded_deg(float f) { return (int)(f < 0 ? f - 0.5f : f + 0.5f); }

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  lv_label_set_text(l, "");
  return l;
}

static void paint_card(lv_obj_t *o, int radius)
{
  lv_obj_set_style_bg_color(o, lv_color_hex(C_PRINT_CARD), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, print_px(radius), 0);
  lv_obj_set_style_border_width(o, print_px(2), 0);
  lv_obj_set_style_border_color(o, lv_color_hex(C_PRINT_LINE), 0);
}

static void set_text(lv_obj_t *lbl, char *cache, size_t cacheSize, const char *text)
{
  if (haveLast && strcmp(cache, text) == 0) return;
  snprintf(cache, cacheSize, "%s", text);
  lv_label_set_text(lbl, text);
}

static uint32_t head_color(PanelView v)
{
  switch (v) {
  case PanelView::Heating:
  case PanelView::Starting:
  case PanelView::Ready: return C_PRINT_TEAL;
  case PanelView::Paused:
  case PanelView::PausedNoAnswer:
  case PanelView::QueueHeld: return C_PRINT_PAUSE_TEXT;
  case PanelView::Verdict:
  case PanelView::PlateFinished: return C_PRINT_OK;
  case PanelView::PlateFailed: return C_PRINT_FAIL;
  case PanelView::PrinterOffline:
  case PanelView::Idle: return C_PRINT_WAIT;
  default: return C_TEXT;
  }
}

static void split_error(const char *src, char *title, size_t titleN, char *body, size_t bodyN)
{
  const char *dot = strstr(src, ". ");
  if (dot && (size_t)(dot - src) < titleN) {
    size_t n = (size_t)(dot - src);
    memcpy(title, src, n);
    title[n] = 0;
    snprintf(body, bodyN, "%s", dot + 2);
  } else {
    snprintf(title, titleN, "%s", src);
    body[0] = 0;
  }
}

static void action_fire(UiButton &b)
{
  if (b.tag >= actionCount) return;
  const Action a = actions[b.tag];
  ui_send(a.cmd, a.arg, a.arg2);
}

static void verdict_fire(UiButton &b)
{
  if (b.tag == 3) {
    if (panelOptions) {
      panelOptions->skippedArchive = shownArchive;
      panelOptions->skippedRun = shownRun;
    }
    ui_redraw_soon();
    return;
  }
  ui_send(b.tag == 1 ? Command::VerdictGood : Command::VerdictReject, shownArchive, shownRun);
}

static void settings_fire(UiButton &) { ui_open_settings(); }

static void error_tap(lv_event_t *)
{
  if (ui_touch_wakes()) return;
  errorShown++;
  ui_redraw_soon();
}

#ifdef PANEL_STATUS_CYCLE
static void cycle_tap(lv_event_t *)
{
  if (ui_touch_wakes()) return;
  panel_cycle_tap();
  ui_redraw_soon();
}
#endif

static void outline_button(UiButton &b, uint32_t border, uint32_t text, const lv_font_t *font)
{
  lv_obj_set_style_bg_opa(b.btn, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(b.btn, print_px(2), 0);
  lv_obj_set_style_border_color(b.btn, lv_color_hex(border), 0);
  lv_obj_set_style_text_color(b.label, lv_color_hex(text), 0);
  lv_obj_set_style_text_font(b.label, font, 0);
  lv_obj_set_style_radius(b.btn, print_px(10), 0);
  if (b.fill) lv_obj_set_style_radius(b.fill, print_px(10), 0);
}

static void fill_button(UiButton &b, uint32_t fill, uint32_t text, const lv_font_t *font)
{
  lv_obj_set_style_bg_opa(b.btn, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(b.btn, lv_color_hex(fill), 0);
  lv_obj_set_style_border_width(b.btn, print_px(2), 0);
  lv_obj_set_style_border_color(b.btn, lv_color_hex(fill), 0);
  lv_obj_set_style_text_color(b.label, lv_color_hex(text), 0);
  lv_obj_set_style_text_font(b.label, font, 0);
  lv_obj_set_style_radius(b.btn, print_px(10), 0);
  if (b.fill) lv_obj_set_style_radius(b.fill, print_px(10), 0);
}

static void place_icon(UiButton &b, lv_obj_t *icon, const lv_image_dsc_t *glyph, uint32_t color)
{
  if (!glyph) {
    ui_show(icon, false);
    lv_obj_center(b.label);
    return;
  }
  lv_image_set_src(icon, glyph);
  lv_obj_set_style_image_recolor(icon, lv_color_hex(color), 0);
  ui_show(icon, true);
  lv_obj_update_layout(b.btn);
  int gap = print_px(8);
  int total = lv_obj_get_width(icon) + gap + lv_obj_get_width(b.label);
  int x = (lv_obj_get_width(b.btn) - total) / 2;
  if (x < print_px(8)) x = print_px(8);
  lv_obj_align(icon, LV_ALIGN_LEFT_MID, x, 0);
  lv_obj_align(b.label, LV_ALIGN_LEFT_MID, x + lv_obj_get_width(icon) + gap, 0);
}

void panel_create(lv_obj_t *mainBox)
{
  if (built) return;
  built = true;

  root = ui_plain(mainBox);
  lv_obj_set_pos(root, print_px(PAD), print_px(BODY_Y));
  lv_obj_set_size(root, print_px(INNER_W), print_px(BODY_H));

  card = ui_plain(root);
  lv_obj_set_pos(card, 0, 0);
  lv_obj_set_size(card, lv_pct(100), print_px(CARD_H));
  paint_card(card, 12);
  lv_obj_set_style_pad_hor(card, print_px(12), 0);
  lv_obj_set_style_pad_ver(card, print_px(10), 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(card, print_px(4), 0);

  lblHead = make_label(card, sora_font(700, 22), C_PRINT_TEAL);
  lblSub = make_label(card, sora_font(400, 14), C_PRINT_DIM);
  lv_obj_set_width(lblSub, lv_pct(100));
  lv_label_set_long_mode(lblSub, LV_LABEL_LONG_DOT);
  lblEst = make_label(card, sora_font(600, 14), C_TEXT);
  lblJob = make_label(card, sora_font(400, 11), C_PRINT_DIM);
  lv_obj_set_width(lblJob, lv_pct(100));
  lv_label_set_long_mode(lblJob, LV_LABEL_LONG_DOT);

  progTop = ui_plain(card);
  lv_obj_set_size(progTop, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(progTop, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(progTop, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lblProgState = make_label(progTop, sora_font(700, 22), C_PRINT_BLUE);
  pctRow = ui_plain(progTop);
  lv_obj_set_size(pctRow, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(pctRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(pctRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lblPct = make_label(pctRow, sora_font(700, 34), C_TEXT);
  lblPctSign = make_label(pctRow, sora_font(600, 11), C_PRINT_DIM);
  lv_label_set_text(lblPctSign, "%");
  lv_obj_set_style_translate_y(lblPctSign, sora_font(600, 11)->base_line - sora_font(700, 34)->base_line, 0);

  bar = lv_bar_create(card);
  lv_obj_set_width(bar, lv_pct(100));
  lv_obj_set_height(bar, print_px(7));
  lv_bar_set_range(bar, 0, 100);
  lv_obj_set_style_bg_color(bar, lv_color_hex(C_PRINT_TRACK), LV_PART_MAIN);
  lv_obj_set_style_radius(bar, print_px(4), LV_PART_MAIN);
  lv_obj_set_style_radius(bar, print_px(4), LV_PART_INDICATOR);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE);

  progFoot = ui_plain(card);
  lv_obj_set_width(progFoot, lv_pct(100));
  lv_obj_set_height(progFoot, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(progFoot, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(progFoot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lblLeft = make_label(progFoot, sora_font(600, 14), C_TEXT);
  lblLayers = make_label(progFoot, sora_font(400, 11), C_PRINT_DIM);

  queueBox = ui_plain(card);
  lv_obj_set_width(queueBox, lv_pct(100));
  lv_obj_set_height(queueBox, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(queueBox, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(queueBox, print_px(6), 0);
  for (int i = 0; i < 3; i++) {
    queueRow[i] = ui_plain(queueBox);
    lv_obj_set_size(queueRow[i], lv_pct(100), print_px(kQueueH));
    lv_obj_set_style_bg_color(queueRow[i], lv_color_hex(C_PRINT_QUEUE), 0);
    lv_obj_set_style_bg_opa(queueRow[i], LV_OPA_COVER, 0);
    lv_obj_set_style_radius(queueRow[i], print_px(8), 0);
    lv_obj_set_style_pad_hor(queueRow[i], print_px(10), 0);
    lv_obj_set_flex_flow(queueRow[i], LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(queueRow[i], LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lblQName[i] = make_label(queueRow[i], sora_font(600, 13), C_TEXT);
    lv_obj_set_flex_grow(lblQName[i], 1);
    lv_obj_set_style_min_width(lblQName[i], 0, 0);
    lv_label_set_long_mode(lblQName[i], LV_LABEL_LONG_DOT);
    lblQTime[i] = make_label(queueRow[i], sora_font(600, 12), C_PRINT_DIM);
  }

  offRow = ui_plain(card);
  lv_obj_set_size(offRow, lv_pct(100), lv_pct(100));
  lv_obj_set_flex_flow(offRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(offRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(offRow, print_px(12), 0);
  offCircle = ui_plain(offRow);
  lv_obj_set_size(offCircle, print_px(48), print_px(48));
  lv_obj_set_style_radius(offCircle, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(offCircle, print_px(2), 0);
  lv_obj_set_style_border_color(offCircle, lv_color_hex(C_PRINT_LINE), 0);
  imgOff = ui_icon(offCircle, &icon_power, C_PRINT_WAIT);
  lv_obj_center(imgOff);
  lv_obj_t *offText = ui_plain(offRow);
  lv_obj_set_flex_grow(offText, 1);
  lv_obj_set_height(offText, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(offText, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(offText, print_px(4), 0);
  lblOffHead = make_label(offText, sora_font(700, 22), C_PRINT_WAIT);
  lblOffSub = make_label(offText, sora_font(400, 14), C_PRINT_DIM);
  lv_obj_set_width(lblOffSub, lv_pct(100));
  lv_label_set_long_mode(lblOffSub, LV_LABEL_LONG_DOT);

  sideBox = ui_plain(root);
  lv_obj_set_size(sideBox, print_px(kSideW), print_px(CARD_H));
  lv_obj_set_style_radius(sideBox, print_px(12), 0);
  lv_obj_set_style_border_width(sideBox, print_px(2), 0);
  lv_obj_set_style_bg_opa(sideBox, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(sideBox, print_px(10), 0);
  imgSide = ui_icon(sideBox, &icon_warn, C_PRINT_ERR_TITLE);
  lv_image_set_scale(imgSide, 160);
  lv_obj_set_pos(imgSide, 0, 0);
  lblSideTitle = make_label(sideBox, sora_font(700, 13), C_PRINT_ERR_TITLE);
  lv_obj_set_pos(lblSideTitle, print_px(22), print_px(1));
  lv_obj_set_width(lblSideTitle, print_px(kSideW - 44));
  lv_label_set_long_mode(lblSideTitle, LV_LABEL_LONG_DOT);
  lblSideBody = make_label(sideBox, sora_font(400, 13), C_PRINT_ERR_TITLE);
  lv_obj_set_pos(lblSideBody, 0, print_px(26));
  lv_obj_set_width(lblSideBody, print_px(kSideW - 24));
  lv_label_set_long_mode(lblSideBody, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(lblSideBody, print_px(68));

  tempRow = ui_plain(root);
  lv_obj_set_pos(tempRow, 0, print_px(CARD_H + GAP));
  lv_obj_set_size(tempRow, lv_pct(100), print_px(TEMP_H));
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
    paint_card(tempCard[i], 10);
    lblTempName[i] = make_label(tempCard[i], sora_font(400, 11), C_PRINT_DIM);
    lv_label_set_text(lblTempName[i], names[i]);
    lblTempVal[i] = make_label(tempCard[i], sora_font(700, 14), C_TEXT);
  }

  errBox = ui_plain(root);
  lv_obj_set_pos(errBox, 0, 0);
  lv_obj_set_size(errBox, lv_pct(100), print_px(BODY_H));
  lv_obj_set_style_bg_color(errBox, lv_color_hex(C_PRINT_ERR_BG), 0);
  lv_obj_set_style_bg_opa(errBox, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(errBox, print_px(12), 0);
  lv_obj_set_style_border_width(errBox, print_px(2), 0);
  lv_obj_set_style_border_color(errBox, lv_color_hex(C_PRINT_STOP), 0);
  lv_obj_set_style_pad_all(errBox, print_px(12), 0);
  lv_obj_add_flag(errBox, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(errBox, error_tap, LV_EVENT_CLICKED, nullptr);
  imgErr = ui_icon(errBox, &icon_warn, C_PRINT_ERR_TITLE);
  lv_obj_set_pos(imgErr, 0, 0);
  lblErrTitle = make_label(errBox, sora_font(700, 17), C_PRINT_ERR_TITLE);
  lv_obj_set_pos(lblErrTitle, print_px(40), print_px(4));
  lv_obj_set_width(lblErrTitle, print_px(INNER_W - 68));
  lv_label_set_long_mode(lblErrTitle, LV_LABEL_LONG_DOT);
  lblErrBody = make_label(errBox, sora_font(400, 13), C_PRINT_ERR_TITLE);
  lv_obj_set_pos(lblErrBody, print_px(40), print_px(32));
  lv_obj_set_width(lblErrBody, print_px(INNER_W - 68));
  lv_label_set_long_mode(lblErrBody, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(lblErrBody, print_px(72));
  lblErrJob = make_label(errBox, sora_font(400, 12), C_PRINT_JOB_DIM);
  lv_obj_align(lblErrJob, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  lv_obj_set_width(lblErrJob, print_px(240));
  lv_label_set_long_mode(lblErrJob, LV_LABEL_LONG_DOT);
  lblErrCount = make_label(errBox, sora_font(400, 12), C_PRINT_DIM);
  lv_obj_align(lblErrCount, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

  btnRow = ui_plain(mainBox);
  lv_obj_set_pos(btnRow, print_px(PAD), print_px(272 - PAD - BTN_H));
  lv_obj_set_size(btnRow, print_px(INNER_W), print_px(BTN_H));
  lv_obj_set_flex_flow(btnRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(btnRow, print_px(8), 0);
  lv_obj_set_flex_align(btnRow, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  for (int i = 0; i < MAX_ACTIONS; i++) {
    ui_button_create(btn[i], btnRow, action_fire, i);
    lv_obj_set_height(btn[i].btn, lv_pct(100));
    lv_obj_set_flex_grow(btn[i].btn, 1);
    btnIcon[i] = ui_icon(btn[i].btn, &icon_hold, C_PRINT_BTN_TEXT);
    lv_obj_add_flag(btnIcon[i], LV_OBJ_FLAG_IGNORE_LAYOUT);
    ui_show(btnIcon[i], false);
  }

  verdictRow = ui_plain(mainBox);
  lv_obj_set_pos(verdictRow, print_px(PAD), print_px(272 - PAD - BTN_H));
  lv_obj_set_size(verdictRow, print_px(INNER_W), print_px(BTN_H));
  lv_obj_set_flex_flow(verdictRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(verdictRow, print_px(8), 0);
  ui_button_create(btnGood, verdictRow, verdict_fire, 1);
  ui_button_create(btnBad, verdictRow, verdict_fire, 2);
  ui_button_create(btnSkip, verdictRow, verdict_fire, 3);
  lv_obj_set_height(btnGood.btn, lv_pct(100));
  lv_obj_set_height(btnBad.btn, lv_pct(100));
  lv_obj_set_height(btnSkip.btn, lv_pct(100));
  lv_obj_set_flex_grow(btnGood.btn, 5);
  lv_obj_set_flex_grow(btnBad.btn, 5);
  lv_obj_set_flex_grow(btnSkip.btn, 3);
  lv_obj_add_flag(btnGood.label, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(btnBad.label, LV_OBJ_FLAG_HIDDEN);
  lv_obj_center(ui_icon(btnGood.btn, &icon_thumb_up_sm, C_PRINT_OK));
  lv_obj_center(ui_icon(btnBad.btn, &icon_thumb_down_sm, C_PRINT_FAIL));
  ui_button_set(btnSkip, "Skip", Kind::Quiet, false);

  fullBox = ui_box(lv_screen_active());
  lv_obj_set_style_bg_color(fullBox, lv_color_hex(C_PRINT_BG), 0);
  fullCircle = ui_plain(fullBox);
  lv_obj_set_size(fullCircle, print_px(52), print_px(52));
  lv_obj_set_style_radius(fullCircle, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(fullCircle, print_px(2), 0);
  lv_obj_set_style_border_color(fullCircle, lv_color_hex(C_PRINT_LINE), 0);
  lv_obj_align(fullCircle, LV_ALIGN_TOP_MID, 0, print_px(48));
  imgFull = ui_icon(fullCircle, &icon_wifi_off, C_PRINT_WAIT);
  lv_obj_center(imgFull);
  lblFullTitle = make_label(fullBox, sora_font(700, 28), C_TEXT);
  lv_obj_align(lblFullTitle, LV_ALIGN_TOP_MID, 0, print_px(112));
  lblFullBody = make_label(fullBox, sora_font(400, 14), C_PRINT_DIM);
  lv_obj_set_width(lblFullBody, print_px(380));
  lv_obj_set_style_text_align(lblFullBody, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(lblFullBody, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(lblFullBody, print_px(40));
  lv_obj_align(lblFullBody, LV_ALIGN_TOP_MID, 0, print_px(150));
  ui_button_create(btnSettings, fullBox, settings_fire, 1);
  lv_obj_set_size(btnSettings.btn, print_px(220), print_px(BTN_H));
  lv_obj_align(btnSettings.btn, LV_ALIGN_BOTTOM_RIGHT, print_px(-PAD), print_px(-PAD));
  ui_button_set(btnSettings, "Open settings", Kind::Neutral, true);
  imgSettings = ui_icon(btnSettings.btn, &icon_hold, C_PRINT_BTN_TEXT);
  lv_obj_add_flag(imgSettings, LV_OBJ_FLAG_IGNORE_LAYOUT);

#ifdef PANEL_STATUS_CYCLE
  lv_obj_add_flag(mainBox, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(mainBox, cycle_tap, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(fullBox, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(fullBox, cycle_tap, LV_EVENT_CLICKED, nullptr);
#endif

  panel_hide();
}

void panel_hide()
{
  showing = false;
  if (root) ui_show(root, false);
  if (btnRow) ui_show(btnRow, false);
  if (verdictRow) ui_show(verdictRow, false);
  if (fullBox) ui_show(fullBox, false);
}

bool panel_showing() { return showing; }

void panel_set_options(ViewOptions *o) { panelOptions = o; }

static void style_action(UiButton &b, lv_obj_t *icon, const Action &a, bool locked, bool single)
{
  bool under = ui_pending(a.cmd, a.arg);
  ui_button_set(b, under ? a.pending : a.text, a.kind, a.hold, Icon::None, ((uint64_t)a.cmd << 32) | (uint32_t)a.arg);
  bool enable = !locked && ui_can_write() && command_target({a.cmd, a.arg, a.arg2}, ui_session.rendered).printer;
  ui_button_enable(b, enable);

  lv_obj_set_flex_grow(b.btn, single ? 0 : 1);
  lv_obj_set_width(b.btn, single ? print_px(232) : lv_pct(100));

  uint32_t text = C_TEXT;
  if (a.kind == Kind::Stop) {
    outline_button(b, C_PRINT_STOP, C_PRINT_STOP_TEXT, sora_font(600, 15));
    text = C_PRINT_STOP_TEXT;
  } else if (a.kind == Kind::Quiet) {
    outline_button(b, C_PRINT_QUIET, C_PRINT_QUIET_TEXT, sora_font(600, 17));
    text = C_PRINT_QUIET_TEXT;
  } else if (single) {
    outline_button(b, C_PRINT_PAUSE, C_PRINT_BTN_TEXT, sora_font(600, 17));
    text = C_PRINT_BTN_TEXT;
  } else {
    fill_button(b, C_PRINT_PAUSE, C_TEXT, sora_font(600, 17));
  }

  const lv_image_dsc_t *glyph = nullptr;
  if (!under && a.icon == Icon::Pause) glyph = &icon_pause;
  else if (!under && a.icon == Icon::Play) glyph = &icon_play;
  else if (!under && a.hold) glyph = &icon_hold;
  place_icon(b, icon, glyph, text);
  lv_obj_set_style_opa(b.btn, locked ? LV_OPA_40 : LV_OPA_COVER, 0);
}

static void draw_temps(const Snapshot &s)
{
  const float vals[3] = {s.nozzle, s.bed, s.chamber};
  char buf[8];
  for (int i = 0; i < 3; i++) {
    snprintf(buf, sizeof(buf), "%d\xC2\xB0", rounded_deg(vals[i]));
    set_text(lblTempVal[i], lastTemp[i], sizeof(lastTemp[i]), buf);
  }
}

static void fill_queue(const Snapshot &s, int maxRows, bool readyOutline)
{
  char dur[16];
  int n = 0;
  auto put = [&](const char *name, int seconds) {
    if (n >= maxRows) return;
    format_duration(dur, sizeof(dur), seconds / 60);
    set_text(lblQName[n], lastQName[n], sizeof(lastQName[n]), name);
    set_text(lblQTime[n], lastQTime[n], sizeof(lastQTime[n]), dur);
    lv_obj_set_style_border_width(queueRow[n], (readyOutline && n == 0) ? print_px(2) : 0, 0);
    lv_obj_set_style_border_color(queueRow[n], lv_color_hex(C_PRINT_TEAL), 0);
    ui_show(queueRow[n], true);
    n++;
  };
  for (int i = 0; i < 3; i++) ui_show(queueRow[i], false);
  if (s.nextId) {
    put(s.nextName, s.nextSeconds);
    for (int i = 0; i < s.moreCount; i++) put(s.more[i].name, s.more[i].seconds);
  }
  ui_show(queueBox, n > 0);
}

static void hide_card_bits()
{
  ui_show(lblHead, false);
  ui_show(lblSub, false);
  ui_show(lblEst, false);
  ui_show(lblJob, false);
  ui_show(progTop, false);
  ui_show(bar, false);
  ui_show(progFoot, false);
  ui_show(queueBox, false);
  ui_show(offRow, false);
}

static void layout_progress(bool side)
{
  lv_obj_set_y(card, 0);
  lv_obj_set_width(card, side ? print_px(INNER_W - GAP - kSideW) : lv_pct(100));
  lv_obj_set_height(card, print_px(CARD_H));
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_pos(sideBox, print_px(INNER_W - kSideW), 0);
  ui_show(sideBox, side);
  hide_card_bits();
  ui_show(lblJob, true);
  ui_show(progTop, true);
  ui_show(bar, true);
  ui_show(progFoot, true);
}

static void layout_message(int cardH, int y)
{
  lv_obj_set_y(card, print_px(y));
  lv_obj_set_width(card, lv_pct(100));
  lv_obj_set_height(card, print_px(cardH));
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  ui_show(sideBox, false);
  hide_card_bits();
  ui_show(lblHead, true);
}

void panel_draw(PanelView v, const Snapshot &s)
{
  if (!built) return;
  showing = true;
  bool locked = panel_buttons_locked(s);
  bool full = v == PanelView::Offline || v == PanelView::CheckSettings;
  ui_show(fullBox, full);
  ui_show(root, !full);
  if (full) {
    ui_show(btnRow, false);
    ui_show(verdictRow, false);
    Face f;
    pick_panel_face(v, s, f);
    set_text(lblFullTitle, lastFullTitle, sizeof(lastFullTitle), f.headline);
    set_text(lblFullBody, lastFullBody, sizeof(lastFullBody), f.sub);
    lv_obj_align(lblFullTitle, LV_ALIGN_TOP_MID, 0, print_px(112));
    lv_image_set_src(imgFull, v == PanelView::CheckSettings ? &icon_sliders : &icon_wifi_off);
    ui_button_set(btnSettings, "Open settings", Kind::Neutral, true);
    ui_button_enable(btnSettings, true);
    outline_button(btnSettings, C_PRINT_PAUSE, C_PRINT_BTN_TEXT, sora_font(600, 17));
    place_icon(btnSettings, imgSettings, &icon_hold, C_PRINT_BTN_TEXT);
    haveLast = true;
    return;
  }

  ui_show(errBox, v == PanelView::Error);
  ui_show(card, v != PanelView::Error);
  bool temps = v == PanelView::Heating || v == PanelView::Starting || v == PanelView::PrintingError ||
               v == PanelView::Paused || v == PanelView::PausedNoAnswer;
  ui_show(tempRow, temps);
  if (temps) draw_temps(s);

  Face f;
  pick_panel_face(v, s, f);
  char buf[96];

  if (v == PanelView::PrintingError || v == PanelView::Paused || v == PanelView::PausedNoAnswer) {
    bool paused = v != PanelView::PrintingError;
    bool side = v == PanelView::PrintingError || v == PanelView::PausedNoAnswer;
    layout_progress(side);
    uint32_t tone = paused ? C_PRINT_PAUSE_TEXT : C_PRINT_BLUE;
    lv_obj_set_style_text_color(lblProgState, lv_color_hex(tone), 0);
    set_text(lblProgState, lastHead, sizeof(lastHead), paused ? "Paused" : "Printing");
    char pctText[8];
    snprintf(pctText, sizeof(pctText), "%d", progress_percent(s));
    if (!haveLast || strcmp(lastPct, pctText) != 0) {
      snprintf(lastPct, sizeof(lastPct), "%s", pctText);
      lv_label_set_text(lblPct, pctText);
    }
    int pct = progress_percent(s);
    if (pct != lastPctVal) {
      lv_bar_set_value(bar, pct, LV_ANIM_OFF);
      lastPctVal = pct;
    }
    lv_obj_set_style_bg_color(bar, lv_color_hex(paused ? C_PRINT_AMBER : C_PRINT_BLUE), LV_PART_INDICATOR);
    set_text(lblJob, lastJob, sizeof(lastJob), s.job);
    format_left(buf, sizeof(buf), s);
    set_text(lblLeft, lastLeft, sizeof(lastLeft), buf);
    buf[0] = 0;
    if (s.totalLayers > 0) snprintf(buf, sizeof(buf), "Layer %d/%d", s.layer, s.totalLayers);
    set_text(lblLayers, lastLayers, sizeof(lastLayers), buf);
    ui_show(lblLayers, buf[0] != 0);
    if (side) {
      if (v == PanelView::PausedNoAnswer) {
        lv_obj_set_style_bg_color(sideBox, lv_color_hex(C_PRINT_LOST_BG), 0);
        lv_obj_set_style_border_color(sideBox, lv_color_hex(C_PRINT_WRENCH), 0);
        lv_obj_set_style_text_color(lblSideTitle, lv_color_hex(C_PRINT_PAUSE_TEXT), 0);
        lv_obj_set_style_text_color(lblSideBody, lv_color_hex(C_PRINT_PAUSE_TEXT), 0);
        lv_obj_set_style_image_recolor(imgSide, lv_color_hex(C_PRINT_PAUSE_TEXT), 0);
        set_text(lblSideTitle, lastSideTitle, sizeof(lastSideTitle), "No answer");
        format_lost(buf, sizeof(buf), s);
        set_text(lblSideBody, lastSideBody, sizeof(lastSideBody), buf);
      } else {
        lv_obj_set_style_bg_color(sideBox, lv_color_hex(C_PRINT_ERR_BG), 0);
        lv_obj_set_style_border_color(sideBox, lv_color_hex(C_PRINT_STOP), 0);
        lv_obj_set_style_text_color(lblSideTitle, lv_color_hex(C_PRINT_ERR_TITLE), 0);
        lv_obj_set_style_text_color(lblSideBody, lv_color_hex(C_PRINT_ERR_TITLE), 0);
        lv_obj_set_style_image_recolor(imgSide, lv_color_hex(C_PRINT_ERR_TITLE), 0);
        char title[48], body[96];
        split_error(s.errors[0], title, sizeof(title), body, sizeof(body));
        set_text(lblSideTitle, lastSideTitle, sizeof(lastSideTitle), title);
        set_text(lblSideBody, lastSideBody, sizeof(lastSideBody), body[0] ? body : s.errors[0]);
      }
    }
  } else if (v == PanelView::Error) {
    ui_show(sideBox, false);
    int kept = s.errorCount < MAX_ERRORS ? s.errorCount : MAX_ERRORS;
    if (kept < 1) kept = 1;
    if (errorShown >= kept) errorShown = 0;
    char title[48], body[96];
    split_error(s.errorCount ? s.errors[errorShown] : "", title, sizeof(title), body, sizeof(body));
    set_text(lblErrTitle, lastErrTitle, sizeof(lastErrTitle), title);
    set_text(lblErrBody, lastErrBody, sizeof(lastErrBody), body);
    set_text(lblErrJob, lastErrJob, sizeof(lastErrJob), s.job);
    if (s.errorCount > 1) snprintf(buf, sizeof(buf), "%d of %d · tap for next", errorShown + 1, s.errorCount);
    else buf[0] = 0;
    set_text(lblErrCount, lastErrCount, sizeof(lastErrCount), buf);
    if (s.errorCount > 1) lv_obj_add_flag(errBox, LV_OBJ_FLAG_CLICKABLE);
    else lv_obj_remove_flag(errBox, LV_OBJ_FLAG_CLICKABLE);
  } else if (v == PanelView::PrinterOffline) {
    layout_message(BODY_H, 0);
    ui_show(lblHead, false);
    ui_show(offRow, true);
    set_text(lblOffHead, lastHead, sizeof(lastHead), f.headline);
    set_text(lblOffSub, lastSub, sizeof(lastSub), f.sub);
  } else {
    int cardH = BODY_H, y = 0;
    if (v == PanelView::Heating || v == PanelView::Starting) cardH = CARD_H;
    if (v == PanelView::Verdict) {
      cardH = CARD_H;
      y = (BODY_H - CARD_H) / 2;
    }
    layout_message(cardH, y);
    lv_obj_set_style_text_color(lblHead, lv_color_hex(head_color(v)), 0);
    set_text(lblHead, lastHead, sizeof(lastHead), f.headline);
    ui_show(lblSub, f.sub[0] != 0);
    if (f.sub[0]) set_text(lblSub, lastSub, sizeof(lastSub), f.sub);
    bool est = v == PanelView::Heating || v == PanelView::Starting;
    ui_show(lblEst, est);
    if (est) {
      format_estimated(buf, sizeof(buf), s);
      set_text(lblEst, lastEst, sizeof(lastEst), buf);
    }
    int rows = 0;
    if (v == PanelView::PlateFinished || v == PanelView::Ready || v == PanelView::QueueHeld) rows = 2;
    else if (v == PanelView::PlateFailed) rows = 1;
    else if (v == PanelView::Idle) rows = 3;
    if (rows) fill_queue(s, rows, v == PanelView::Ready);
  }

  bool verdict = v == PanelView::Verdict;
  actionCount = verdict ? 0 : pick_panel_actions(v, s, actions);
  ui_show(verdictRow, verdict);
  ui_show(btnRow, !verdict && actionCount > 0);
  if (verdict) {
    shownArchive = s.archiveId;
    shownRun = s.runId;
    ui_button_enable(btnGood, !locked && ui_can_write());
    ui_button_enable(btnBad, !locked && ui_can_write());
    ui_button_enable(btnSkip, true);
    outline_button(btnGood, C_PRINT_OK, C_PRINT_OK, sora_font(600, 17));
    outline_button(btnBad, C_PRINT_STOP, C_PRINT_FAIL, sora_font(600, 17));
    outline_button(btnSkip, C_PRINT_QUIET, C_PRINT_QUIET_TEXT, sora_font(600, 17));
    lv_obj_set_style_opa(btnGood.btn, locked ? LV_OPA_40 : LV_OPA_COVER, 0);
    lv_obj_set_style_opa(btnBad.btn, locked ? LV_OPA_40 : LV_OPA_COVER, 0);
  } else {
    bool single = actionCount == 1;
    for (int i = 0; i < MAX_ACTIONS; i++) {
      ui_show(btn[i].btn, i < actionCount);
      if (i < actionCount) style_action(btn[i], btnIcon[i], actions[i], locked, single);
    }
    lv_obj_set_flex_align(btnRow, single ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
  }

  haveLast = true;
}

void panel_error_cycle() { errorShown++; }
