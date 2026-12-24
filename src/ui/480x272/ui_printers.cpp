// 480x272 copy of the default UI. Shared behaviour stays in ui/core and ui/logic.
// Pixel layout for this screen replaces the unit grid here, without changing the other UI.
// The printer list: four cards to a page, and buttons to move a page. A tap manages that
// printer. Made when it is opened and taken away when a printer is chosen, the way the
// maintenance screen is, so both are not in LVGL's memory together.
#include "ui.h"
#include "ui_home.h"
#include "ui_internal.h"
#include "ui_logic.h"

#include <cstdio>
#include <cstring>

static const int MARGIN = 8;
static const int CARD_GAP = 8;
static const int RAIL_GAP = 8; // on both sides of the page buttons
static const int DOT = 6;
static const int DOT_GAP = 8;
static const int MAX_PAGES = (MAX_PRINTERS + PRINTER_PAGE - 1) / PRINTER_PAGE;
static const uint32_t C_ROW_ON = 0x1B324E; // C_ROW with the blue accent laid over it

static lv_obj_t *listBox = nullptr;
static lv_obj_t *lblEmpty;
static lv_obj_t *row[PRINTER_PAGE], *lblName[PRINTER_PAGE], *lblModel[PRINTER_PAGE];
static lv_obj_t *lblState[PRINTER_PAGE], *lblPct[PRINTER_PAGE], *bar[PRINTER_PAGE];
static lv_obj_t *dot[MAX_PAGES];
static UiButton btnBack, btnUp, btnDown, btnHome;
static bool showing = false;
static int page = 0;
static int highlightId = 0; // the printer being managed, outlined on the list
static int openingId = 0;   // a tap is waiting for this printer's first status
static int rowId[PRINTER_PAGE];
static Roster roster;

static const lv_font_t *cardPctFont = nullptr; // the percent while printing
static int cardInner = 0;                      // the width the percent and the state word share

static int line_h(const lv_font_t *f) { return lv_font_get_line_height(f); }

static int rail_x() { return ui.uw - RAIL_GAP - TARGET; }
static int body_top() { return MARGIN + 40; } // room for Back to Home
static int body_h() { return ui.uh - body_top() - MARGIN; }

static int text_w(const char *text, const lv_font_t *font)
{
  lv_point_t size;
  lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  return size.x;
}

static void hidden(lv_obj_t *o, bool hide)
{
  if (hide) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
}

// The page arrows use the wide printing header look: dark fill, thin border, larger corners.
// ui_button_enable paints the quiet grey again, so this runs after every enable.
static void style_rail(UiButton &b)
{
  bool wide = ui.uw > 320;
  lv_obj_set_style_radius(b.btn, wide ? print_px(10) : px(10), 0);
  lv_obj_set_style_bg_color(b.btn, lv_color_hex(C_PRINT_CARD), 0);
  lv_obj_set_style_border_width(b.btn, wide ? print_px(2) : px(2), 0);
  lv_obj_set_style_border_color(b.btn, lv_color_hex(C_PRINT_LINE), 0);
  lv_obj_set_style_text_color(b.label, lv_color_hex(b.enabled ? C_TEXT : C_CARET_OFF), 0);
}

static void back_fire(UiButton &)
{
  openingId = 0;
  ui_cancel_pending();
  panel_show_printers();
  printers_open();
}

static void home_fire(UiButton &)
{
  openingId = 0;
  ui_cancel_pending();
  printers_close();
  home_open();
  panel_show_printers();
}

static void page_fire(UiButton &b)
{
  PrinterWindow w = printer_window(roster.count, page);
  if (b.tag < 0 && w.up) page--;
  if (b.tag > 0 && w.down) page++;
  ui_touched();
  ui_redraw_soon();
}

static void row_fire(lv_event_t *e)
{
  // A dimmed list brightens, and this tap still opens the printer. Waking is not a separate press.
  ui_touch_wakes();
  int slot = (int)(intptr_t)lv_event_get_user_data(e);
  if (slot < 0 || slot >= PRINTER_PAGE || rowId[slot] <= 0) return;
  highlightId = openingId = rowId[slot];
  ui_cancel_pending();
  panel_select_printer(openingId);
  ui_redraw_soon();
}

void printers_create(lv_obj_t *header)
{
  ui_button_create(btnBack, header, back_fire);
  lv_obj_set_size(btnBack.btn, px(HEADER_ICON_W), px(HEADER_ICON_H));
  lv_obj_set_ext_click_area(btnBack.btn, px(HEADER_ICON_REACH));
  ui_button_set(btnBack, LV_SYMBOL_LEFT, Kind::Quiet, false);
  lv_obj_add_flag(btnBack.btn, LV_OBJ_FLAG_HIDDEN); // until the roster has more than one printer
}

void printers_set_back(bool on)
{
  if (!btnBack.btn) return;
  hidden(btnBack.btn, !on);
}

void printers_print_chrome(bool on)
{
  if (!btnBack.btn) return;
  if (on) {
    lv_obj_set_size(btnBack.btn, print_px(44), print_px(40));
    lv_obj_set_style_radius(btnBack.btn, print_px(10), 0);
    lv_obj_set_style_bg_color(btnBack.btn, lv_color_hex(C_PRINT_CARD), 0);
    lv_obj_set_style_border_width(btnBack.btn, print_px(2), 0);
    lv_obj_set_style_border_color(btnBack.btn, lv_color_hex(C_PRINT_LINE), 0);
  } else {
    lv_obj_set_size(btnBack.btn, px(HEADER_ICON_W), px(HEADER_ICON_H));
    lv_obj_set_style_radius(btnBack.btn, px(6), 0);
    lv_obj_set_style_border_width(btnBack.btn, 0, 0);
    ui_button_set(btnBack, LV_SYMBOL_LEFT, Kind::Quiet, false);
  }
}

void printers_note(int printerId)
{
  if (printerId > 0) highlightId = printerId;
}

void printers_set(const Roster &r) { roster = r; }

bool printers_showing() { return showing; }

bool printers_claim(int &printerId)
{
  if (!showing || openingId <= 0) return false;
  printerId = openingId;
  openingId = 0;
  return true;
}

void printers_open()
{
  showing = true;
  home_close();
  openingId = 0;
  int index = 0;
  for (int i = 0; i < roster.count; i++)
    if (roster.printers[i].id == highlightId) index = i;
  page = printer_window(roster.count, index / PRINTER_PAGE).page;
  ui_redraw_soon();
}

void printers_close()
{
  showing = false;
  openingId = 0;
  if (!listBox) return;
  lv_obj_delete(listBox);
  listBox = nullptr;
}

static void build()
{
  if (listBox) return;
  listBox = ui_box(lv_screen_active());
  lv_obj_set_style_bg_color(listBox, lv_color_hex(C_PRINT_BG), 0);
  btnUp = UiButton();
  btnDown = UiButton();
  btnHome = UiButton();

  ui_button_create(btnHome, listBox, home_fire);
  lv_obj_set_pos(btnHome.btn, print_px(8), print_px(8));
  lv_obj_set_size(btnHome.btn, print_px(44), print_px(40));
  ui_button_set(btnHome, LV_SYMBOL_LEFT, Kind::Quiet, false);
  lv_obj_set_style_radius(btnHome.btn, print_px(10), 0);
  lv_obj_set_style_bg_color(btnHome.btn, lv_color_hex(C_PRINT_CARD), 0);
  lv_obj_set_style_border_width(btnHome.btn, print_px(2), 0);
  lv_obj_set_style_border_color(btnHome.btn, lv_color_hex(C_PRINT_LINE), 0);
  lv_obj_set_style_text_color(btnHome.label, lv_color_hex(C_TEXT), 0);

  const int railX = rail_x();
  const int bodyTop = body_top();
  const int bodyH = body_h();
  ui_button_create(btnUp, listBox, page_fire, -1);
  lv_obj_set_pos(btnUp.btn, px(railX), px(bodyTop));
  lv_obj_set_size(btnUp.btn, px(TARGET), px(TARGET));
  ui_button_set(btnUp, LV_SYMBOL_UP, Kind::Quiet, false);
  style_rail(btnUp);
  ui_button_create(btnDown, listBox, page_fire, 1);
  lv_obj_set_pos(btnDown.btn, px(railX), px(bodyTop + bodyH - TARGET));
  lv_obj_set_size(btnDown.btn, px(TARGET), px(TARGET));
  ui_button_set(btnDown, LV_SYMBOL_DOWN, Kind::Quiet, false);
  style_rail(btnDown);

  for (int i = 0; i < MAX_PAGES; i++) {
    dot[i] = ui_plain(listBox);
    lv_obj_set_size(dot[i], px(DOT), px(DOT));
    lv_obj_set_style_bg_opa(dot[i], LV_OPA_COVER, 0);
    lv_obj_set_style_radius(dot[i], px(DOT / 2), 0);
  }

  const int cardW = (railX - RAIL_GAP - MARGIN - CARD_GAP) / 2;
  const int cardH = (bodyH - CARD_GAP) / 2;
  const int padY = px(8);
  const int padX = px(4); // the rail gaps narrowed the card; this keeps the model on one line
  const int innerW = px(cardW) - padX * 2;
  const int barH = px(6);
  // The large percent when the card has room for it under the name and model; otherwise the
  // middle size, so a 320-wide panel does not stack the lines into each other.
  int room = px(cardH) - padY * 2 - line_h(ui.small) * 2 - px(4) - barH - px(4);
  const lv_font_t *pctFont = line_h(ui.large) <= room ? ui.large : ui.medium;
  cardPctFont = pctFont;
  cardInner = innerW;

  for (int i = 0; i < PRINTER_PAGE; i++) {
    int col = i % 2, line = i / 2;
    lv_obj_t *r = row[i] = ui_plain(listBox);
    lv_obj_set_pos(r, px(MARGIN + col * (cardW + CARD_GAP)), px(bodyTop + line * (cardH + CARD_GAP)));
    lv_obj_set_size(r, px(cardW), px(cardH));
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(r, px(8), 0);
    lv_obj_set_style_border_width(r, px(2), 0);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, row_fire, LV_EVENT_CLICKED, (void *)(intptr_t)i);

    lblName[i] = ui_label(r, ui.small, C_TEXT, 0, 0, 0);
    lv_obj_set_pos(lblName[i], padX, padY);
    lv_obj_set_width(lblName[i], innerW);

    lblModel[i] = ui_label(r, ui.small, C_DIM, 0, 0, 0);
    lv_obj_set_pos(lblModel[i], padX, padY + line_h(ui.small));
    lv_obj_set_width(lblModel[i], innerW);

    int pctY = px(cardH) - padY - barH - px(4) - line_h(pctFont);
    lblPct[i] = ui_label(r, pctFont, C_TEXT, 0, 0, 0);
    lv_obj_set_pos(lblPct[i], padX, pctY);
    lv_obj_set_width(lblPct[i], LV_SIZE_CONTENT);

    // "Paused" or "Error" sits on the percent's line, at the right, so the name keeps the
    // whole width of the card. Width follows the word, so the two labels do not cover each other.
    lblState[i] = ui_label(r, ui.small, C_TEXT, 0, 0, 0);
    lv_obj_set_width(lblState[i], LV_SIZE_CONTENT);

    bar[i] = lv_bar_create(r);
    // Children sit inside the border, so the width is the content width minus the same inset
    // on both sides. Using the full card here left the track flush with the right edge.
    int contentW = px(cardW) - px(2) * 2;
    lv_obj_set_pos(bar[i], padX, px(cardH) - padY - barH);
    lv_obj_set_size(bar[i], contentW - padX * 2, barH);
    lv_bar_set_range(bar[i], 0, 100);
    lv_obj_set_style_bg_color(bar[i], lv_color_hex(C_CHIP), LV_PART_MAIN);
    lv_obj_set_style_radius(bar[i], px(3), LV_PART_MAIN);
    lv_obj_set_style_radius(bar[i], px(3), LV_PART_INDICATOR);
    lv_obj_remove_flag(bar[i], LV_OBJ_FLAG_CLICKABLE);
  }

  lblEmpty = ui_label(listBox, ui.small, C_DIM, MARGIN, body_top(), rail_x() - RAIL_GAP - MARGIN);
  lv_obj_add_flag(lblEmpty, LV_OBJ_FLAG_HIDDEN);
}

static void style_card(int slot, const PrinterCard &card, bool on)
{
  lv_obj_set_style_bg_color(row[slot], lv_color_hex(on ? C_ROW_ON : C_ROW), 0);
  // The border stays, in the card's own colour when it is not the selected printer, so the text
  // does not jump when the outline appears.
  lv_obj_set_style_border_color(row[slot], lv_color_hex(on ? C_BLUE : C_ROW), 0);

  uint32_t nameColor = C_TEXT;
  const char *state = "";
  uint32_t stateColor = C_TEXT;
  char pct[8] = "";
  uint32_t pctColor = C_TEXT;
  bool barOn = false;
  uint32_t barColor = C_BAR;
  int shown = (int)card.progress;
  if (shown < 0) shown = 0;
  if (shown > 100) shown = 100;

  switch (card.pill) {
  case PrinterPill::Printing:
    snprintf(pct, sizeof(pct), "%d%%", shown);
    barOn = true;
    barColor = C_BAR;
    break;
  case PrinterPill::Paused:
    state = "Paused";
    stateColor = C_WARN_TEXT;
    snprintf(pct, sizeof(pct), "%d%%", shown);
    pctColor = C_WARN_TEXT;
    barOn = true;
    barColor = C_WARN_TEXT;
    break;
  case PrinterPill::Error:
    state = "Error";
    stateColor = C_BAD_TEXT;
    break;
  case PrinterPill::Offline:
    nameColor = C_DIM;
    break;
  case PrinterPill::Idle:
    break;
  }

  lv_obj_set_style_text_color(lblName[slot], lv_color_hex(nameColor), 0);
  lv_label_set_text(lblName[slot], card.name[0] ? card.name : "Printer");
  lv_label_set_text(lblModel[slot], card.model);
  hidden(lblModel[slot], !card.model[0]);
  lv_obj_set_style_text_color(lblState[slot], lv_color_hex(stateColor), 0);
  lv_label_set_text(lblState[slot], state);
  hidden(lblState[slot], !state[0]);
  // The large percent when it fits beside "Paused"; the small one when the card is too narrow
  // for both, so the two words stay apart.
  const lv_font_t *font = cardPctFont;
  if (state[0] && pct[0] && text_w(pct, font) + text_w(state, ui.small) + px(8) > cardInner)
    font = ui.small;
  lv_obj_set_style_text_font(lblPct[slot], font, 0);
  lv_obj_set_height(lblPct[slot], line_h(font));
  lv_obj_set_style_text_color(lblPct[slot], lv_color_hex(pctColor), 0);
  lv_label_set_text(lblPct[slot], pct);
  hidden(lblPct[slot], !pct[0]);
  const int lift = -(px(8) + px(6) + px(4));
  lv_obj_update_layout(lblPct[slot]);
  lv_obj_update_layout(lblState[slot]);
  lv_obj_align(lblPct[slot], LV_ALIGN_BOTTOM_LEFT, px(4), lift);
  lv_obj_align(lblState[slot], LV_ALIGN_BOTTOM_RIGHT, -px(4), lift);
  hidden(bar[slot], !barOn);
  if (barOn) {
    lv_obj_set_style_bg_color(bar[slot], lv_color_hex(barColor), LV_PART_INDICATOR);
    lv_bar_set_value(bar[slot], shown, LV_ANIM_OFF);
  }
}

static void place_dots(const PrinterWindow &w)
{
  int pages = w.pages < 1 ? 1 : w.pages > MAX_PAGES ? MAX_PAGES : w.pages;
  const int railX = rail_x();
  const int bodyTop = body_top();
  const int bodyH = body_h();
  int upBottom = bodyTop + TARGET + 4;
  int downTop = bodyTop + bodyH - TARGET - 4;
  int group = pages * DOT + (pages - 1) * DOT_GAP;
  int y = upBottom + (downTop - upBottom - group) / 2;
  int x = railX + (TARGET - DOT) / 2;
  for (int i = 0; i < MAX_PAGES; i++) {
    bool on = i < pages;
    hidden(dot[i], !on);
    if (!on) continue;
    lv_obj_set_pos(dot[i], px(x), px(y + i * (DOT + DOT_GAP)));
    lv_obj_set_style_bg_color(dot[i], lv_color_hex(i == w.page ? C_BLUE : C_GREY), 0);
  }
}

void printers_draw()
{
  build();
  PrinterWindow w = printer_window(roster.count, page);
  page = w.page;
  ui_button_enable(btnUp, w.up);
  ui_button_enable(btnDown, w.down);
  style_rail(btnUp);
  style_rail(btnDown);
  place_dots(w);

  hidden(lblEmpty, roster.count > 0);
  if (roster.count == 0) lv_label_set_text(lblEmpty, roster.known ? "No printers." : "Asking Bambuddy...");

  for (int slot = 0; slot < PRINTER_PAGE; slot++) {
    bool on = slot < w.count;
    hidden(row[slot], !on);
    rowId[slot] = 0;
    if (!on) continue;
    const PrinterCard &card = roster.printers[w.first + slot];
    rowId[slot] = card.id;
    style_card(slot, card, card.id == highlightId || card.id == openingId);
  }
}
