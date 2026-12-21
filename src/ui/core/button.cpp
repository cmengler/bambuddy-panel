#include "ui_internal.h"

#include <cstdio>

static int line_height(const lv_font_t *f) { return lv_font_get_line_height(f); }

static void style_button(UiButton &b)
{
  uint32_t bg = C_CHIP, text = C_TEXT, fill = C_FILL_QUIET, border = 0;
  switch (b.kind) {
  case Kind::Go:      bg = C_GREEN; fill = C_FILL_GO; break;
  case Kind::Neutral: bg = C_BLUE;  fill = C_FILL_NEUTRAL; break;
  case Kind::Stop:    bg = C_BG; text = C_BAD_TEXT; fill = C_RED; border = C_RED; break;
  case Kind::Quiet:   break;
  }
  if (!b.enabled) {
    bg = b.kind == Kind::Stop ? C_BG : C_ROW;
    text = C_DIM;
    if (border) border = C_GREY;
  }
  lv_obj_set_style_bg_color(b.btn, lv_color_hex(bg), 0);
  lv_obj_set_style_border_width(b.btn, border ? px(2) : 0, 0);
  lv_obj_set_style_border_color(b.btn, lv_color_hex(border), 0);
  lv_obj_set_style_text_color(b.label, lv_color_hex(text), 0);
  if (b.fill) lv_obj_set_style_bg_color(b.fill, lv_color_hex(fill), 0);
}

static void set_fill(UiButton &b, uint32_t elapsed)
{
  if (!b.fill) return;
  if (elapsed > HOLD_MS) elapsed = HOLD_MS;
  int w = (int)((int64_t)lv_obj_get_width(lv_obj_get_parent(b.fill)) * elapsed / HOLD_MS);
  lv_obj_set_width(b.fill, w);
  ui_show(b.fill, w > 0);
  // Stop's light red words would vanish against its red fill.
  if (b.kind == Kind::Stop && b.enabled) lv_obj_set_style_text_color(b.label, lv_color_hex(w > 0 ? C_TEXT : C_BAD_TEXT), 0);
}

static void button_event(lv_event_t *e)
{
  UiButton &b = *(UiButton *)lv_event_get_user_data(e);
  switch (lv_event_get_code(e)) {
  case LV_EVENT_PRESSED:
    b.swallowed = ui_touch_wakes(); // a touch on a dimmed screen only brightens it
    b.idAtPress = b.id;
    b.downAt = millis();
    b.fired = false;
    break;
  case LV_EVENT_PRESSING:
    // The screen can change under a finger that stays: what was pressed is then not what is
    // there, and must not be acted on.
    if (b.swallowed || !b.enabled || !b.hold || b.fired || b.idAtPress != b.id) break;
    set_fill(b, millis() - b.downAt);
    if (millis() - b.downAt >= HOLD_MS) {
      b.fired = true;
      if (b.fire) b.fire(b);
    }
    break;
  case LV_EVENT_RELEASED:
  case LV_EVENT_PRESS_LOST:
    ui_touched();
    if (b.hold && !b.fired) set_fill(b, 0); // let go early: nothing happened
    break;
  case LV_EVENT_CLICKED:
    if (!b.swallowed && b.enabled && !b.hold && b.idAtPress == b.id && b.fire) b.fire(b);
    b.swallowed = false;
    break;
  default:
    break;
  }
}

void ui_button_create(UiButton &b, lv_obj_t *parent, void (*fire)(UiButton &), int tag)
{
  b.fire = fire;
  b.tag = tag;
  b.btn = lv_button_create(parent);
  lv_obj_set_style_shadow_width(b.btn, 0, 0);
  lv_obj_set_style_radius(b.btn, px(6), 0);
  lv_obj_set_style_pad_all(b.btn, 0, 0);
  // The theme grows a pressed button; its parent then clips it into square corners. Keep the
  // size fixed; the theme's darkening is feedback enough.
  lv_obj_set_style_transform_width(b.btn, 0, LV_STATE_PRESSED);
  lv_obj_set_style_transform_height(b.btn, 0, LV_STATE_PRESSED);
  lv_obj_remove_flag(b.btn, LV_OBJ_FLAG_SCROLLABLE);

  b.fill = nullptr; // made when the button first becomes a hold (ui_button_set)
  b.label = lv_label_create(b.btn);
  lv_obj_set_style_text_font(b.label, ui.small, 0);
  lv_obj_set_style_text_align(b.label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_line_space(b.label, 0, 0);
  lv_label_set_text(b.label, "");
  lv_obj_center(b.label);
  lv_obj_add_event_cb(b.btn, button_event, LV_EVENT_ALL, &b);
  style_button(b);
}

void ui_button_set(UiButton &b, const char *text, Kind kind, bool hold, Icon icon, uint64_t id)
{
  b.kind = kind;
  b.hold = hold;
  if (b.id != id) b.swallowed = true;
  b.id = id;
  if (hold && !b.fill) {
    // What a hold fills with. Rounded like the button, not clipped to it: clipping to rounded
    // corners makes LVGL draw the button into a buffer of its own, which the panel has no
    // memory for. Only hold buttons have one: every object costs memory.
    b.fill = ui_plain(b.btn);
    lv_obj_set_style_bg_opa(b.fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b.fill, px(6), 0);
    lv_obj_set_height(b.fill, lv_pct(100));
    lv_obj_set_pos(b.fill, 0, 0);
    lv_obj_add_flag(b.fill, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_move_to_index(b.fill, 0); // under the words
    lv_obj_add_flag(b.fill, LV_OBJ_FLAG_HIDDEN);
  }
  char buf[80];
  const char *symbol = icon == Icon::Pause  ? LV_SYMBOL_PAUSE
                       : icon == Icon::Play ? LV_SYMBOL_PLAY
                       : icon == Icon::Stop ? LV_SYMBOL_STOP
                       : icon == Icon::Check ? LV_SYMBOL_OK
                                             : "";
  snprintf(buf, sizeof(buf), "%s%s%s", symbol, *symbol ? "  " : "", text);
  // The larger size when the words fit the button, on as many lines as they were written in.
  lv_obj_update_layout(b.btn);
  int lines = 1;
  for (const char *p = text; *p; p++) lines += *p == '\n';
  const lv_font_t *font = ui_fit_font(buf, lv_obj_get_width(b.btn) - px(12), lines, ui.medium);
  if (lines * line_height(font) > lv_obj_get_height(b.btn) - px(4)) font = ui.small;
  lv_obj_set_style_text_font(b.label, font, 0);
  lv_label_set_text(b.label, buf);
  set_fill(b, 0);
  style_button(b);
}

void ui_button_enable(UiButton &b, bool on)
{
  b.enabled = on;
  if (on) lv_obj_add_flag(b.btn, LV_OBJ_FLAG_CLICKABLE);
  else lv_obj_remove_flag(b.btn, LV_OBJ_FLAG_CLICKABLE);
  style_button(b);
}
