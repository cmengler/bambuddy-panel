// 480x272 Assign spool. One tree, built once; scans only rewrite labels and colours.
#include "ui_assign.h"
#include "fonts.h"
#include "icons.h"
#include "nfc.h"
#include "ui.h"
#include "ui_home.h"
#include "ui_internal.h"
#include "ui_logic.h"

#include <cstdio>
#include <cstring>

static const int PAD = 8, GAP = 6, HEADER = 40, CARDS = 84, SLOTS = 66, BTN_H = 48;
static const int CARDS_Y = PAD + HEADER + GAP;
static const int SLOTS_Y = CARDS_Y + CARDS + GAP;
static const int BTN_Y = SLOTS_Y + SLOTS + GAP;
static const uint32_t C_DASH = 0x2A3441, C_PLACE = 0x243040, C_PLACE_TEXT = 0x6B7A8D;
static const uint32_t C_SEL_BG = 0x12262A, C_DONE_BG = 0x102418, C_DONE_LINE = 0x2A6F3E, C_DONE_TEXT = 0x8FE0A8;
static const uint32_t C_SWATCH_RING = 0x3A4658;

static lv_obj_t *box, *lblTitle, *lblHint, *lblPage;
static lv_obj_t *card[2], *emptyNfc[2], *lblScan[2], *lblTap[2];
static lv_obj_t *fillBox[2], *fillCircle[2], *fillIcon, *spoolHole, *lblKicker[2], *lblName[2], *lblSub[2];
static lv_obj_t *slotArea, *lblPlace, *btnPrev, *btnNext, *lblPrev, *lblNext, *tile[ASSIGN_PAGE];
static lv_obj_t *lblSlot[ASSIGN_PAGE], *swatch[ASSIGN_PAGE], *lblType[ASSIGN_PAGE], *lblColor[ASSIGN_PAGE];
static lv_obj_t *assignBtn, *assignLbl;
static UiButton btnBack;
static bool showing = false;
static Roster roster;
static Snapshot lastSnap;

static bool hasPrinter = false, hasSpool = false;
static int printerId = 0;
static char printerName[24] = "", printerModel[51] = "";
static int spoolId = 0;
static char spoolMaterial[12] = "", spoolBrand[24] = "", spoolName[36] = "", spoolDetail[56] = "";
static uint32_t spoolRgb = 0;
static int spoolRemain = -1;
static bool spoolKnown = false;
static int selected = -1, page = 0;
static bool justAssigned = false;
static int assignedSlot = 0;
static char error[48] = "";
static int cycleAt = -1;
static int lastPages = 1;
static AssignSlotIn localSlots[MAX_SLOTS];
static int localSlotCount = 0;
static bool localSlotsOn = false;

static char lastHint[48], lastBtn[32], lastPage[40], lastPlace[40];
static char lastName[2][36], lastSub[2][40], lastKicker[2][24];
static char lastSlot[ASSIGN_PAGE][12], lastType[ASSIGN_PAGE][12], lastColor[ASSIGN_PAGE][36];

static void set_label(lv_obj_t *lbl, char *cache, size_t n, const char *text)
{
  if (strcmp(cache, text) == 0) return;
  snprintf(cache, n, "%s", text);
  lv_label_set_text(lbl, text);
}

static void pulse(void *obj, int32_t v) { lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)v, 0); }

static void start_pulse(lv_obj_t *o)
{
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, o);
  lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_40);
  lv_anim_set_duration(&a, 800);
  lv_anim_set_playback_duration(&a, 800);
  lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
  lv_anim_set_exec_cb(&a, pulse);
  lv_anim_start(&a);
}

static void clear_error() { error[0] = 0; }

static void reset_pick()
{
  selected = -1;
  justAssigned = false;
  assignedSlot = 0;
}

static void lookup_printer()
{
  printerName[0] = printerModel[0] = 0;
  for (int i = 0; i < roster.count; i++)
    if (roster.printers[i].id == printerId) {
      snprintf(printerName, sizeof(printerName), "%s", roster.printers[i].name);
      snprintf(printerModel, sizeof(printerModel), "%s", roster.printers[i].model);
      return;
    }
}

static void fill_spool_detail()
{
  const char *shown = spoolName;
  if (spoolBrand[0] && strncmp(spoolName, spoolBrand, strlen(spoolBrand)) == 0) {
    const char *rest = spoolName + strlen(spoolBrand);
    if (*rest == ' ') rest++;
    if (*rest) shown = rest;
  }
  char left[16];
  format_remaining(left, sizeof(left), spoolRemain);
  if (shown[0] && left[0]) snprintf(spoolDetail, sizeof(spoolDetail), "%s - %s", shown, left);
  else if (shown[0]) snprintf(spoolDetail, sizeof(spoolDetail), "%s", shown);
  else snprintf(spoolDetail, sizeof(spoolDetail), "%s", left);
}

static void apply_spool_lookup()
{
  if (!hasSpool || spoolId <= 0) return;
  Spool sp;
  int total;
  SpoolState state;
  bambuddy_spools("", 0, &sp, 0, total, state);
  if (state == SpoolState::Ready) {
    if (bambuddy_spool(spoolId, sp)) {
      spoolKnown = true;
      snprintf(spoolMaterial, sizeof(spoolMaterial), "%s", sp.material);
      snprintf(spoolName, sizeof(spoolName), "%s", sp.name);
      spoolRgb = sp.rgb;
      spoolRemain = sp.remainG;
      fill_spool_detail();
      if (strcmp(error, "Spool not in inventory") == 0) clear_error();
    } else {
      snprintf(error, sizeof(error), "Spool not in inventory");
    }
  }
}

static void take_printer(int id)
{
  printerId = id;
  hasPrinter = true;
  lookup_printer();
  if (!printerName[0]) {
    snprintf(error, sizeof(error), "Printer %d is not in the list", id);
    hasPrinter = false;
    printerId = 0;
    return;
  }
  page = 0;
  reset_pick();
  localSlotsOn = false;
  clear_error();
  panel_select_printer(id);
  ui_redraw_soon();
}

static void take_spool(const NfcScan &scan)
{
  spoolId = scan.id;
  hasSpool = true;
  spoolKnown = false;
  snprintf(spoolMaterial, sizeof(spoolMaterial), "%s", scan.type[0] ? scan.type : "Spool");
  snprintf(spoolBrand, sizeof(spoolBrand), "%s", scan.brand);
  if (scan.brand[0]) snprintf(spoolName, sizeof(spoolName), "%s", scan.brand);
  else snprintf(spoolName, sizeof(spoolName), "Spool %d", scan.id);
  spoolRgb = parse_rgb(scan.colorHex);
  spoolRemain = -1;
  fill_spool_detail();
  reset_pick();
  clear_error();
  apply_spool_lookup();
  ui_redraw_soon();
}

static void clear_printer()
{
  hasPrinter = false;
  printerId = 0;
  printerName[0] = printerModel[0] = 0;
  page = 0;
  reset_pick();
  localSlotsOn = false;
  clear_error();
  panel_show_printers();
  ui_redraw_soon();
}

static void clear_spool()
{
  hasSpool = false;
  spoolId = 0;
  spoolKnown = false;
  spoolBrand[0] = 0;
  reset_pick();
  clear_error();
  ui_redraw_soon();
}

static void cycle_fill_slots()
{
  localSlotsOn = true;
  localSlotCount = 6;
  const char *types[] = {"PLA", "PLA", "", "PETG", "ABS", "TPU"};
  const char *colors[] = {"White", "Black", "", "Red", "Blue", "Green"};
  uint32_t rgb[] = {0xF5F5F0, 0x202020, 0, 0xC12E1F, 0x2F6FDB, 0x1F8A3B};
  for (int i = 0; i < 6; i++) {
    localSlots[i] = AssignSlotIn();
    snprintf(localSlots[i].type, sizeof(localSlots[i].type), "%s", types[i]);
    snprintf(localSlots[i].color, sizeof(localSlots[i].color), "%s", colors[i]);
    localSlots[i].rgb = rgb[i];
    localSlots[i].empty = !types[i][0];
  }
}

static void apply_cycle()
{
  hasPrinter = hasSpool = false;
  justAssigned = false;
  selected = -1;
  page = 0;
  assignedSlot = 0;
  localSlotsOn = false;
  clear_error();
  snprintf(printerName, sizeof(printerName), "X1C");
  snprintf(printerModel, sizeof(printerModel), "Bambu Lab X1 Carbon");
  printerId = 1;
  snprintf(spoolMaterial, sizeof(spoolMaterial), "PLA Basic");
  snprintf(spoolBrand, sizeof(spoolBrand), "Bambu Lab");
  snprintf(spoolName, sizeof(spoolName), "Orange");
  snprintf(spoolDetail, sizeof(spoolDetail), "Orange - 840 g left");
  spoolRgb = 0xFF7A1A;
  spoolId = 1;
  spoolKnown = true;
  switch (cycleAt) {
  case 1:
    hasPrinter = true;
    cycle_fill_slots();
    break;
  case 2:
    hasSpool = true;
    break;
  case 3:
    hasPrinter = hasSpool = true;
    cycle_fill_slots();
    break;
  case 4:
    hasPrinter = hasSpool = true;
    selected = 2;
    cycle_fill_slots();
    break;
  case 5:
    hasPrinter = true;
    justAssigned = true;
    assignedSlot = 3;
    cycle_fill_slots();
    localSlots[2].assignedMark = true;
    break;
  default:
    break;
  }
  ui_redraw_soon();
}

static void title_hold(lv_event_t *e)
{
  if (lv_event_get_code(e) != LV_EVENT_LONG_PRESSED) return;
  if (ui_touch_wakes()) return;
  cycleAt = (cycleAt + 1) % 6;
  apply_cycle();
}

static void back_fire(UiButton &)
{
  showing = false;
  cycleAt = -1;
  ui_cancel_pending();
  assign_close();
  home_open();
  panel_show_printers();
}

static void card_fire(lv_event_t *e)
{
  if (ui_touch_wakes()) return;
  int which = (int)(intptr_t)lv_event_get_user_data(e);
  ui_touched();
  cycleAt = -1;
  if (which == 0 && hasPrinter) clear_printer();
  else if (which == 1 && hasSpool && !justAssigned) clear_spool();
#ifndef ARDUINO
  else if (which == 0 && !hasPrinter) {
    NfcScan s;
    s.kind = NfcKind::Printer;
    s.id = roster.count ? roster.printers[0].id : 1;
    nfc_inject(s);
  } else if (which == 1 && !hasSpool) {
    NfcScan s;
    s.kind = NfcKind::Spool;
    s.id = 1;
    snprintf(s.type, sizeof(s.type), "PLA");
    snprintf(s.brand, sizeof(s.brand), "Bambu Lab");
    snprintf(s.colorHex, sizeof(s.colorHex), "FF7A1A");
    nfc_inject(s);
  }
#endif
}

static void page_fire(lv_event_t *e)
{
  if (ui_touch_wakes()) return;
  int dir = (int)(intptr_t)lv_event_get_user_data(e);
  ui_touched();
  if (dir < 0 && page <= 0) return;
  if (dir > 0 && page + 1 >= lastPages) return;
  page += dir;
  ui_redraw_soon();
}

static void tile_fire(lv_event_t *e)
{
  if (ui_touch_wakes()) return;
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  ui_touched();
  if (!hasPrinter || !hasSpool || justAssigned) return;
  selected = page * ASSIGN_PAGE + i;
  clear_error();
  ui_redraw_soon();
}

static void assign_fire(lv_event_t *e)
{
  (void)e;
  if (ui_touch_wakes()) return;
  ui_touched();
  if (!hasPrinter || !hasSpool || selected < 0 || justAssigned || ui_busy()) return;
  const Snapshot &s = lastSnap;
  if (s.printerId != printerId || selected >= s.slotCount) {
    snprintf(error, sizeof(error), "Slots are not ready yet");
    ui_redraw_soon();
    return;
  }
  const Slot &slot = s.slots[selected];
  ui_send(Command::AssignSpool, spoolId, slot_code(slot.ams, slot.tray));
  ui_redraw_soon();
}

static void paint_tile(lv_obj_t *o)
{
  lv_obj_set_style_bg_color(o, lv_color_hex(C_PRINT_CARD), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, print_px(10), 0);
  lv_obj_set_style_border_width(o, print_px(2), 0);
  lv_obj_set_style_border_color(o, lv_color_hex(C_PRINT_LINE), 0);
  lv_obj_set_style_pad_all(o, 0, 0);
}

static void build()
{
  if (box) return;
  box = ui_box(lv_screen_active());
  lv_obj_set_style_bg_color(box, lv_color_hex(C_PRINT_BG), 0);

  ui_button_create(btnBack, box, back_fire);
  lv_obj_set_pos(btnBack.btn, print_px(PAD), print_px(PAD));
  lv_obj_set_size(btnBack.btn, print_px(44), print_px(HEADER));
  ui_button_set(btnBack, LV_SYMBOL_LEFT, Kind::Quiet, false);
  lv_obj_set_style_radius(btnBack.btn, print_px(10), 0);
  lv_obj_set_style_bg_color(btnBack.btn, lv_color_hex(C_PRINT_CARD), 0);
  lv_obj_set_style_border_width(btnBack.btn, print_px(2), 0);
  lv_obj_set_style_border_color(btnBack.btn, lv_color_hex(C_PRINT_LINE), 0);

  // Title and helper sit as one block, centred on the Back button.
  const lv_font_t *titleFont = sora_font(700, 17);
  const lv_font_t *hintFont = sora_font(400, 11);
  int titleH = lv_font_get_line_height(titleFont);
  int hintH = lv_font_get_line_height(hintFont);
  int textY = print_px(PAD) + (print_px(HEADER) - titleH - hintH) / 2;

  lblTitle = lv_label_create(box);
  lv_obj_set_style_text_font(lblTitle, titleFont, 0);
  lv_obj_set_style_text_color(lblTitle, lv_color_hex(C_TEXT), 0);
  lv_obj_set_pos(lblTitle, print_px(60), textY);
  lv_label_set_text(lblTitle, "Assign spool");
  lv_obj_add_flag(lblTitle, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(lblTitle, title_hold, LV_EVENT_LONG_PRESSED, nullptr);

  lblHint = lv_label_create(box);
  lv_obj_set_style_text_font(lblHint, hintFont, 0);
  lv_obj_set_style_text_color(lblHint, lv_color_hex(C_PRINT_DIM), 0);
  lv_obj_set_pos(lblHint, print_px(60), textY + titleH);
  lv_obj_set_width(lblHint, print_px(280));
  lv_label_set_long_mode(lblHint, LV_LABEL_LONG_DOT);

  lblPage = lv_label_create(box);
  lv_obj_set_style_text_font(lblPage, sora_font(600, 11), 0);
  lv_obj_set_style_text_color(lblPage, lv_color_hex(C_PRINT_DIM), 0);
  lv_label_set_text(lblPage, "");

  const int cardW = (480 - 2 * PAD - GAP) / 2;
  for (int i = 0; i < 2; i++) {
    card[i] = ui_plain(box);
    lv_obj_set_pos(card[i], print_px(PAD + i * (cardW + GAP)), print_px(CARDS_Y));
    lv_obj_set_size(card[i], print_px(cardW), print_px(CARDS));
    lv_obj_set_style_radius(card[i], print_px(12), 0);
    lv_obj_set_style_border_width(card[i], print_px(1), 0);
    lv_obj_set_style_border_color(card[i], lv_color_hex(C_DASH), 0);
    lv_obj_add_flag(card[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(card[i], card_fire, LV_EVENT_CLICKED, (void *)(intptr_t)i);

    emptyNfc[i] = ui_icon(card[i], &icon_nfc, C_PRINT_TEAL);
    lv_obj_align(emptyNfc[i], LV_ALIGN_TOP_MID, 0, print_px(10));
    start_pulse(emptyNfc[i]);

    lblScan[i] = lv_label_create(card[i]);
    lv_obj_set_style_text_font(lblScan[i], sora_font(700, 14), 0);
    lv_obj_set_style_text_color(lblScan[i], lv_color_hex(C_TEXT), 0);
    lv_label_set_text(lblScan[i], i == 0 ? "Scan printer" : "Scan spool");
    lv_obj_align(lblScan[i], LV_ALIGN_TOP_MID, 0, print_px(40));

    lblTap[i] = lv_label_create(card[i]);
    lv_obj_set_style_text_font(lblTap[i], sora_font(400, 11), 0);
    lv_obj_set_style_text_color(lblTap[i], lv_color_hex(C_PRINT_DIM), 0);
    lv_label_set_text(lblTap[i], "Tap its tag on the reader");
    lv_obj_align(lblTap[i], LV_ALIGN_TOP_MID, 0, print_px(60));

    fillBox[i] = ui_plain(card[i]);
    lv_obj_set_size(fillBox[i], print_px(cardW - 16), print_px(CARDS - 16));
    lv_obj_align(fillBox[i], LV_ALIGN_LEFT_MID, print_px(8), 0);

    fillCircle[i] = ui_plain(fillBox[i]);
    lv_obj_set_size(fillCircle[i], print_px(40), print_px(40));
    lv_obj_align(fillCircle[i], LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_style_radius(fillCircle[i], print_px(20), 0);
    lv_obj_set_style_bg_opa(fillCircle[i], LV_OPA_COVER, 0);

    lblKicker[i] = lv_label_create(fillBox[i]);
    lv_obj_set_style_text_font(lblKicker[i], sora_font(600, 10), 0);
    lv_obj_set_style_text_color(lblKicker[i], lv_color_hex(C_PRINT_TEAL), 0);
    lv_obj_set_pos(lblKicker[i], print_px(48), print_px(4));

    lblName[i] = lv_label_create(fillBox[i]);
    lv_obj_set_style_text_font(lblName[i], sora_font(700, 17), 0);
    lv_obj_set_style_text_color(lblName[i], lv_color_hex(C_TEXT), 0);
    lv_obj_set_pos(lblName[i], print_px(48), print_px(18));
    lv_obj_set_width(lblName[i], print_px(cardW - 72));
    lv_label_set_long_mode(lblName[i], LV_LABEL_LONG_DOT);

    lblSub[i] = lv_label_create(fillBox[i]);
    lv_obj_set_style_text_font(lblSub[i], sora_font(400, 11), 0);
    lv_obj_set_style_text_color(lblSub[i], lv_color_hex(C_PRINT_DIM), 0);
    lv_obj_set_pos(lblSub[i], print_px(48), print_px(42));
    lv_obj_set_width(lblSub[i], print_px(cardW - 72));
    lv_label_set_long_mode(lblSub[i], LV_LABEL_LONG_DOT);
  }
  fillIcon = ui_icon(fillCircle[0], &icon_print, C_PRINT_BLUE);
  lv_obj_center(fillIcon);
  lv_obj_set_style_bg_color(fillCircle[0], lv_color_hex(0x0F1D33), 0);
  lv_obj_set_style_border_width(fillCircle[0], print_px(2), 0);
  lv_obj_set_style_border_color(fillCircle[0], lv_color_hex(C_PRINT_BLUE), 0);

  spoolHole = ui_plain(fillCircle[1]);
  lv_obj_set_size(spoolHole, print_px(14), print_px(14));
  lv_obj_center(spoolHole);
  lv_obj_set_style_radius(spoolHole, print_px(7), 0);
  lv_obj_set_style_bg_color(spoolHole, lv_color_hex(C_PRINT_CARD), 0);
  lv_obj_set_style_bg_opa(spoolHole, LV_OPA_COVER, 0);

  slotArea = ui_plain(box);
  lv_obj_set_pos(slotArea, print_px(PAD), print_px(SLOTS_Y));
  lv_obj_set_size(slotArea, print_px(480 - 2 * PAD), print_px(SLOTS));
  lv_obj_set_style_radius(slotArea, print_px(12), 0);
  lv_obj_set_style_border_width(slotArea, print_px(1), 0);
  lv_obj_set_style_border_color(slotArea, lv_color_hex(C_DASH), 0);

  lblPlace = lv_label_create(slotArea);
  lv_obj_set_style_text_font(lblPlace, sora_font(400, 12), 0);
  lv_obj_set_style_text_color(lblPlace, lv_color_hex(C_PLACE_TEXT), 0);
  lv_obj_center(lblPlace);

  btnPrev = ui_plain(box);
  btnNext = ui_plain(box);
  lv_obj_set_size(btnPrev, print_px(36), print_px(SLOTS));
  lv_obj_set_size(btnNext, print_px(36), print_px(SLOTS));
  lv_obj_set_pos(btnPrev, print_px(PAD), print_px(SLOTS_Y));
  lv_obj_set_pos(btnNext, print_px(480 - PAD - 36), print_px(SLOTS_Y));
  lv_obj_add_flag(btnPrev, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(btnNext, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(btnPrev, page_fire, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
  lv_obj_add_event_cb(btnNext, page_fire, LV_EVENT_CLICKED, (void *)(intptr_t)1);
  lblPrev = lv_label_create(btnPrev);
  lv_label_set_text(lblPrev, LV_SYMBOL_LEFT);
  lv_obj_center(lblPrev);
  lv_obj_set_style_text_color(lblPrev, lv_color_hex(C_TEXT), 0);
  lblNext = lv_label_create(btnNext);
  lv_label_set_text(lblNext, LV_SYMBOL_RIGHT);
  lv_obj_center(lblNext);
  lv_obj_set_style_text_color(lblNext, lv_color_hex(C_TEXT), 0);

  const int tileX0 = PAD + 36 + GAP;
  const int tileW = (480 - 2 * PAD - 72 - 2 * GAP - 3 * GAP) / 4;
  for (int i = 0; i < ASSIGN_PAGE; i++) {
    tile[i] = ui_plain(box);
    lv_obj_set_pos(tile[i], print_px(tileX0 + i * (tileW + GAP)), print_px(SLOTS_Y));
    lv_obj_set_size(tile[i], print_px(tileW), print_px(SLOTS));
    paint_tile(tile[i]);
    lv_obj_add_event_cb(tile[i], tile_fire, LV_EVENT_CLICKED, (void *)(intptr_t)i);

    lblSlot[i] = lv_label_create(tile[i]);
    lv_obj_set_style_text_font(lblSlot[i], sora_font(600, 10), 0);
    lv_obj_set_style_text_color(lblSlot[i], lv_color_hex(C_PRINT_DIM), 0);
    lv_obj_set_pos(lblSlot[i], print_px(8), print_px(6));

    swatch[i] = ui_plain(tile[i]);
    lv_obj_set_size(swatch[i], print_px(18), print_px(18));
    lv_obj_set_pos(swatch[i], print_px(8), print_px(22));
    lv_obj_set_style_radius(swatch[i], print_px(9), 0);
    lv_obj_set_style_bg_opa(swatch[i], LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(swatch[i], print_px(2), 0);

    lblType[i] = lv_label_create(tile[i]);
    lv_obj_set_style_text_font(lblType[i], sora_font(700, 14), 0);
    lv_obj_set_pos(lblType[i], print_px(30), print_px(22));
    lv_obj_set_width(lblType[i], print_px(tileW - 36));
    lv_label_set_long_mode(lblType[i], LV_LABEL_LONG_DOT);

    lblColor[i] = lv_label_create(tile[i]);
    lv_obj_set_style_text_font(lblColor[i], sora_font(400, 11), 0);
    lv_obj_set_style_text_color(lblColor[i], lv_color_hex(C_PRINT_DIM), 0);
    lv_obj_set_pos(lblColor[i], print_px(8), print_px(44));
    lv_obj_set_width(lblColor[i], print_px(tileW - 16));
    lv_label_set_long_mode(lblColor[i], LV_LABEL_LONG_DOT);
    lv_label_set_text(lblColor[i], "");
  }

  assignBtn = ui_plain(box);
  lv_obj_set_pos(assignBtn, print_px(PAD), print_px(BTN_Y));
  lv_obj_set_size(assignBtn, print_px(480 - 2 * PAD), print_px(BTN_H));
  lv_obj_set_style_radius(assignBtn, print_px(10), 0);
  lv_obj_add_flag(assignBtn, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(assignBtn, assign_fire, LV_EVENT_CLICKED, nullptr);
  assignLbl = lv_label_create(assignBtn);
  lv_obj_set_style_text_font(assignLbl, sora_font(600, 16), 0);
  lv_obj_center(assignLbl);
}

static void fill_input(const Snapshot &s, AssignIn &in)
{
  in = AssignIn();
  in.printer = hasPrinter;
  in.spool = hasSpool;
  in.selected = selected;
  in.page = page;
  in.justAssigned = justAssigned;
  in.assignedSlot = assignedSlot;
  in.inFlight = ui_pending(Command::AssignSpool, spoolId);
  snprintf(in.error, sizeof(in.error), "%s", error);

  if (cycleAt >= 0 && localSlotsOn) {
    in.slotsReady = true;
    in.slotCount = localSlotCount;
    for (int i = 0; i < localSlotCount; i++) in.slots[i] = localSlots[i];
    return;
  }
  if (!hasPrinter) return;
  if (s.printerId != printerId || s.seq == 0 || !s.assignedKnown) return;
  in.slotsReady = true;
  in.slotCount = s.slotCount;
  for (int i = 0; i < s.slotCount && i < MAX_SLOTS; i++) {
    const Slot &slot = s.slots[i];
    AssignSlotIn &d = in.slots[i];
    snprintf(d.type, sizeof(d.type), "%s", slot.type);
    d.rgb = slot.rgb;
    d.empty = slot.empty || !slot.type[0];
    const Assignment *a = assignment_of(s, slot);
    if (a && a->name[0]) snprintf(d.color, sizeof(d.color), "%s", a->name);
    if (localSlotsOn && i < localSlotCount && localSlots[i].assignedMark) d.assignedMark = true;
  }
}

void assign_open()
{
  showing = true;
  hasPrinter = hasSpool = false;
  printerId = spoolId = 0;
  spoolBrand[0] = 0;
  selected = -1;
  page = 0;
  justAssigned = false;
  assignedSlot = 0;
  cycleAt = -1;
  localSlotsOn = false;
  clear_error();
  bambuddy_send(Command::LoadSpools);
  panel_show_printers();
  ui_redraw_soon();
}

void assign_close()
{
  showing = false;
  if (box) ui_show(box, false);
}

bool assign_showing() { return showing; }

void assign_set_roster(const Roster &r)
{
  roster = r;
  if (hasPrinter) lookup_printer();
}

void assign_tick(const Snapshot &s)
{
  lastSnap = s;
  if (!showing) return;
  NfcScan scan;
  while (nfc_take(scan)) {
    cycleAt = -1;
    if (scan.kind == NfcKind::Printer) take_printer(scan.id);
    else if (scan.kind == NfcKind::Spool) take_spool(scan);
  }
  char before[sizeof(error)];
  snprintf(before, sizeof(before), "%s", error);
  apply_spool_lookup();
  if (strcmp(before, error) != 0) ui_redraw_soon();
}

void assign_on_result(bool ok, const char *toast)
{
  if (!showing) return;
  if (!ok) {
    snprintf(error, sizeof(error), "%s", toast && toast[0] ? toast : "Assign failed");
    ui_redraw_soon();
    return;
  }
  justAssigned = true;
  assignedSlot = selected + 1;
  if (selected >= 0 && selected < MAX_SLOTS) {
    if (!localSlotsOn) {
      localSlotCount = lastSnap.slotCount;
      for (int i = 0; i < localSlotCount; i++) {
        localSlots[i] = AssignSlotIn();
      }
    }
    localSlots[selected].assignedMark = true;
    localSlotsOn = true;
  }
  hasSpool = false;
  selected = -1;
  clear_error();
  ui_redraw_soon();
}

void assign_draw(const Snapshot &s)
{
  lastSnap = s;
  build();
  ui_show(box, true);

  AssignIn in;
  fill_input(s, in);
  AssignOut v;
  resolveAssign(in, v);
  page = v.page;
  lastPages = v.pages;

  uint32_t hintColor = C_PRINT_DIM;
  if (v.hintTone == AssignHintTone::Teal) hintColor = C_PRINT_TEAL;
  else if (v.hintTone == AssignHintTone::Ok) hintColor = C_PRINT_OK;
  else if (v.hintTone == AssignHintTone::Fail) hintColor = C_PRINT_FAIL;
  set_label(lblHint, lastHint, sizeof(lastHint), v.hint);
  lv_obj_set_style_text_color(lblHint, lv_color_hex(hintColor), 0);

  ui_show(lblPage, v.showPageLabel);
  if (v.showPageLabel) {
    set_label(lblPage, lastPage, sizeof(lastPage), v.pageLabel);
    int pageH = lv_font_get_line_height(sora_font(600, 11));
    lv_obj_align(lblPage, LV_ALIGN_TOP_RIGHT, print_px(-PAD),
                 print_px(PAD) + (print_px(HEADER) - pageH) / 2);
  }

  for (int i = 0; i < 2; i++) {
    bool filled = i == 0 ? v.printerFilled : v.spoolFilled;
    lv_obj_set_style_bg_opa(card[i], filled ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(card[i], lv_color_hex(C_PRINT_CARD), 0);
    lv_obj_set_style_border_width(card[i], print_px(filled ? 2 : 1), 0);
    lv_obj_set_style_border_color(card[i], lv_color_hex(filled ? C_PRINT_TEAL : C_DASH), 0);
    ui_show(emptyNfc[i], !filled);
    ui_show(lblScan[i], !filled);
    ui_show(lblTap[i], !filled);
    ui_show(fillBox[i], filled);
  }
  if (v.printerFilled) {
    set_label(lblKicker[0], lastKicker[0], sizeof(lastKicker[0]), v.printerKicker);
    set_label(lblName[0], lastName[0], sizeof(lastName[0]), printerName);
    set_label(lblSub[0], lastSub[0], sizeof(lastSub[0]), printerModel);
  }
  if (v.spoolFilled) {
    set_label(lblKicker[1], lastKicker[1], sizeof(lastKicker[1]), "SPOOL");
    set_label(lblName[1], lastName[1], sizeof(lastName[1]), spoolMaterial);
    set_label(lblSub[1], lastSub[1], sizeof(lastSub[1]), spoolDetail);
    lv_obj_set_style_bg_color(fillCircle[1], lv_color_hex(spoolRgb ? spoolRgb : 0x888888), 0);
  }

  ui_show(slotArea, !v.showSlots);
  ui_show(lblPlace, !v.showSlots);
  if (!v.showSlots) set_label(lblPlace, lastPlace, sizeof(lastPlace), v.slotPlaceholder);
  ui_show(btnPrev, v.showSlots);
  ui_show(btnNext, v.showSlots);
  lv_obj_set_style_text_color(lblPrev, lv_color_hex(v.prevOn ? C_TEXT : C_CARET_OFF), 0);
  lv_obj_set_style_text_color(lblNext, lv_color_hex(v.nextOn ? C_TEXT : C_CARET_OFF), 0);

  for (int i = 0; i < ASSIGN_PAGE; i++) {
    bool on = v.showSlots && i < v.tileCount;
    ui_show(tile[i], on);
    if (!on) continue;
    const AssignTile &t = v.tiles[i];
    char slotBuf[12];
    snprintf(slotBuf, sizeof(slotBuf), "SLOT %d", t.number);
    set_label(lblSlot[i], lastSlot[i], sizeof(lastSlot[i]), slotBuf);
    set_label(lblType[i], lastType[i], sizeof(lastType[i]), t.type);
    set_label(lblColor[i], lastColor[i], sizeof(lastColor[i]), t.color);
    lv_obj_set_style_text_color(lblType[i], lv_color_hex(t.empty ? C_PRINT_DIM : C_TEXT), 0);
    lv_obj_set_style_text_color(lblColor[i], lv_color_hex(t.assigned ? C_PRINT_OK : C_PRINT_DIM), 0);
    lv_obj_set_style_bg_color(swatch[i], lv_color_hex(t.empty ? C_PRINT_CARD : (t.rgb ? t.rgb : 0x888888)), 0);
    lv_obj_set_style_border_color(swatch[i], lv_color_hex(C_SWATCH_RING), 0);
    uint32_t bg = C_PRINT_CARD, line = C_PRINT_LINE;
    if (t.assigned) {
      bg = C_DONE_BG;
      line = C_PRINT_OK;
    } else if (t.selected) {
      bg = C_SEL_BG;
      line = C_PRINT_TEAL;
    }
    lv_obj_set_style_bg_color(tile[i], lv_color_hex(bg), 0);
    lv_obj_set_style_border_color(tile[i], lv_color_hex(line), 0);
    if (v.tilesLive) lv_obj_add_flag(tile[i], LV_OBJ_FLAG_CLICKABLE);
    else lv_obj_remove_flag(tile[i], LV_OBJ_FLAG_CLICKABLE);
  }

  set_label(assignLbl, lastBtn, sizeof(lastBtn), v.button);
  if (v.btn == AssignBtnStyle::Enabled) {
    lv_obj_set_style_bg_opa(assignBtn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(assignBtn, lv_color_hex(C_PRINT_PAUSE), 0);
    lv_obj_set_style_border_width(assignBtn, 0, 0);
    lv_obj_set_style_text_color(assignLbl, lv_color_hex(0xFFFFFF), 0);
  } else if (v.btn == AssignBtnStyle::Assigned) {
    lv_obj_set_style_bg_opa(assignBtn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(assignBtn, lv_color_hex(C_PRINT_CARD), 0);
    lv_obj_set_style_border_width(assignBtn, print_px(2), 0);
    lv_obj_set_style_border_color(assignBtn, lv_color_hex(C_DONE_LINE), 0);
    lv_obj_set_style_text_color(assignLbl, lv_color_hex(C_DONE_TEXT), 0);
  } else {
    lv_obj_set_style_bg_opa(assignBtn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(assignBtn, print_px(2), 0);
    lv_obj_set_style_border_color(assignBtn, lv_color_hex(C_PLACE), 0);
    lv_obj_set_style_text_color(assignLbl, lv_color_hex(C_PLACE_TEXT), 0);
  }
}
