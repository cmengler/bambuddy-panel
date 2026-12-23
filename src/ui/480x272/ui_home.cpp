// 480x272 home screen. One tree, built once; roster changes only rewrite the labels.
#include "ui_home.h"
#include "fonts.h"
#include "icons.h"
#include "ui.h"
#include "ui_internal.h"

#include <cstdio>
#include <cstring>

static const int PAD = 8;
static const int GAP = 8;
static const int CARD_TOP = 54;
static const int CARD_H = 210;
static const int CIRCLE = 72;
static const uint32_t C_PRINT_TILE = 0x0F1D33;
static const uint32_t C_ASSIGN_TILE = 0x0E2523;
static const uint32_t C_PRINT_RING = 0x2F8CFF;

static lv_obj_t *box, *lblTitle, *lblFleet, *dot, *lblLink;
static lv_obj_t *card[2], *circle[2], *iconPrinter, *nfcArc[3], *lblName[2], *lblHint[2];
static bool showing = false;
static bool assignWanted = false;
static char lastFleet[40] = "";
static char lastLink[20] = "";
static uint32_t lastLinkColor = 0;
static bool lastKnown = false;

static void set_text(lv_obj_t *lbl, char *cache, size_t n, const char *text)
{
  if (strcmp(cache, text) == 0) return;
  snprintf(cache, n, "%s", text);
  lv_label_set_text(lbl, text);
}

static void card_fire(lv_event_t *e)
{
  if (ui_touch_wakes()) return;
  int which = (int)(intptr_t)lv_event_get_user_data(e);
  ui_touched();
  if (which == 0) {
    showing = false;
    printers_open();
    panel_show_printers();
  } else {
    assignWanted = true;
  }
  ui_redraw_soon();
}

static void paint_card(lv_obj_t *o)
{
  lv_obj_set_style_bg_color(o, lv_color_hex(C_PRINT_CARD), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, print_px(16), 0);
  lv_obj_set_style_border_width(o, print_px(2), 0);
  lv_obj_set_style_border_color(o, lv_color_hex(C_PRINT_LINE), 0);
}

static void build()
{
  if (box) return;
  box = ui_box(lv_screen_active());
  lv_obj_set_style_bg_color(box, lv_color_hex(C_PRINT_BG), 0);

  lblTitle = lv_label_create(box);
  lv_obj_set_style_text_font(lblTitle, sora_font(700, 22), 0);
  lv_obj_set_style_text_color(lblTitle, lv_color_hex(C_TEXT), 0);
  lv_obj_set_pos(lblTitle, print_px(PAD), print_px(10));
  lv_label_set_text(lblTitle, "Bambuddy");

  lblFleet = lv_label_create(box);
  lv_obj_set_style_text_font(lblFleet, sora_font(400, 13), 0);
  lv_obj_set_style_text_color(lblFleet, lv_color_hex(C_PRINT_DIM), 0);
  lv_obj_set_pos(lblFleet, print_px(PAD), print_px(36));
  lv_label_set_text(lblFleet, "");

  lblLink = lv_label_create(box);
  lv_obj_set_style_text_font(lblLink, sora_font(600, 13), 0);
  lv_obj_set_style_text_color(lblLink, lv_color_hex(C_PRINT_OK), 0);
  lv_label_set_text(lblLink, "Connected");
  lv_obj_align(lblLink, LV_ALIGN_TOP_RIGHT, print_px(-PAD), print_px(16));

  dot = ui_plain(box);
  lv_obj_set_size(dot, print_px(8), print_px(8));
  lv_obj_set_style_radius(dot, print_px(4), 0);
  lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(dot, lv_color_hex(C_PRINT_OK), 0);

  const int inner = 480 - 2 * PAD;
  const int cardW = (inner - GAP) / 2;
  const char *names[2] = {"Printers", "Assign"};
  const char *hints[2] = {"Status and controls", "Scan a spool to a slot"};
  const uint32_t tile[2] = {C_PRINT_TILE, C_ASSIGN_TILE};
  const uint32_t ring[2] = {C_PRINT_RING, C_PRINT_TEAL};

  for (int i = 0; i < 2; i++) {
    card[i] = ui_plain(box);
    lv_obj_set_pos(card[i], print_px(PAD + i * (cardW + GAP)), print_px(CARD_TOP));
    lv_obj_set_size(card[i], print_px(cardW), print_px(CARD_H));
    paint_card(card[i]);
    lv_obj_add_flag(card[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(card[i], card_fire, LV_EVENT_CLICKED, (void *)(intptr_t)i);

    circle[i] = ui_plain(card[i]);
    lv_obj_set_size(circle[i], print_px(CIRCLE), print_px(CIRCLE));
    lv_obj_align(circle[i], LV_ALIGN_TOP_MID, 0, print_px(42));
    lv_obj_set_style_radius(circle[i], print_px(CIRCLE / 2), 0);
    lv_obj_set_style_bg_color(circle[i], lv_color_hex(tile[i]), 0);
    lv_obj_set_style_bg_opa(circle[i], LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(circle[i], print_px(2), 0);
    lv_obj_set_style_border_color(circle[i], lv_color_hex(ring[i]), 0);

    if (i == 0) {
      iconPrinter = ui_icon(circle[i], &icon_print, ring[i]);
      lv_obj_center(iconPrinter);
    } else {
      // Three right-facing waves, matching the mockup. Drawn as arcs so the strokes stay even.
      const int size[3] = {20, 32, 44};
      for (int a = 0; a < 3; a++) {
        nfcArc[a] = lv_arc_create(circle[i]);
        lv_obj_set_size(nfcArc[a], print_px(size[a]), print_px(size[a]));
        lv_obj_center(nfcArc[a]);
        lv_arc_set_bg_angles(nfcArc[a], 300, 60);
        lv_arc_set_angles(nfcArc[a], 300, 60);
        lv_obj_set_style_arc_width(nfcArc[a], print_px(2), LV_PART_MAIN);
        lv_obj_set_style_arc_width(nfcArc[a], print_px(2), LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(nfcArc[a], lv_color_hex(ring[i]), LV_PART_MAIN);
        lv_obj_set_style_arc_color(nfcArc[a], lv_color_hex(ring[i]), LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(nfcArc[a], LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_remove_style(nfcArc[a], nullptr, LV_PART_KNOB);
        lv_obj_remove_flag(nfcArc[a], LV_OBJ_FLAG_CLICKABLE);
      }
    }

    lblName[i] = lv_label_create(card[i]);
    lv_obj_set_style_text_font(lblName[i], sora_font(700, 22), 0);
    lv_obj_set_style_text_color(lblName[i], lv_color_hex(C_TEXT), 0);
    lv_label_set_text(lblName[i], names[i]);
    lv_obj_align(lblName[i], LV_ALIGN_TOP_MID, 0, print_px(128));

    lblHint[i] = lv_label_create(card[i]);
    lv_obj_set_style_text_font(lblHint[i], sora_font(400, 13), 0);
    lv_obj_set_style_text_color(lblHint[i], lv_color_hex(C_PRINT_DIM), 0);
    lv_label_set_text(lblHint[i], hints[i]);
    lv_obj_align(lblHint[i], LV_ALIGN_TOP_MID, 0, print_px(156));
  }
}

void home_open()
{
  showing = true;
  assignWanted = false;
  ui_redraw_soon();
}

void home_close()
{
  showing = false;
  if (box) ui_show(box, false);
}

bool home_showing() { return showing; }

bool home_assign_wanted()
{
  bool wanted = assignWanted;
  assignWanted = false;
  return wanted;
}

void home_draw(const Roster &r)
{
  build();
  ui_show(box, true);

  char fleet[40];
  if (!r.known) snprintf(fleet, sizeof(fleet), "Asking Bambuddy...");
  else if (r.count == 1) snprintf(fleet, sizeof(fleet), "1 printer · %d printing", r.printing);
  else snprintf(fleet, sizeof(fleet), "%d printers · %d printing", r.count, r.printing);
  set_text(lblFleet, lastFleet, sizeof(lastFleet), fleet);

  const char *link = r.known ? "Connected" : "No connection";
  uint32_t color = r.known ? C_PRINT_OK : C_PRINT_DIM;
  if (strcmp(lastLink, link) != 0 || lastLinkColor != color || lastKnown != r.known) {
    snprintf(lastLink, sizeof(lastLink), "%s", link);
    lastLinkColor = color;
    lastKnown = r.known;
    lv_label_set_text(lblLink, link);
    lv_obj_set_style_text_color(lblLink, lv_color_hex(color), 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(color), 0);
    lv_obj_align(lblLink, LV_ALIGN_TOP_RIGHT, print_px(-PAD), print_px(16));
    lv_obj_update_layout(lblLink);
    lv_obj_align_to(dot, lblLink, LV_ALIGN_OUT_LEFT_MID, print_px(-6), 0);
  }
}
