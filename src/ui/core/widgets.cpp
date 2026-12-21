#include "ui_internal.h"

static int line_height(const lv_font_t *f) { return lv_font_get_line_height(f); }

lv_obj_t *ui_plain(lv_obj_t *parent)
{
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  return o;
}

lv_obj_t *ui_box(lv_obj_t *parent)
{
  lv_obj_t *b = ui_plain(parent);
  lv_obj_set_size(b, ui.w, ui.h);
  // Solid, so a screen covers the one under it: the maintenance screen is still there for a
  // moment after it is closed (see tasks_close), and must not show through.
  lv_obj_set_style_bg_color(b, lv_color_hex(C_BG), 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  return b;
}

// A label on one line; what doesn't fit ends in dots. Give w = 0 for a width set elsewhere.
lv_obj_t *ui_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int x, int y, int w)
{
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  lv_obj_set_pos(l, px(x), px(y));
  if (w) lv_obj_set_width(l, px(w));
  lv_obj_set_height(l, line_height(font));
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  lv_label_set_text(l, "");
  return l;
}

// How many lines `text` takes in `font` at `widthPx`, and how wide its widest line is.
int ui_text_lines(const char *text, const lv_font_t *font, int widthPx, int *widest)
{
  lv_point_t size;
  lv_text_get_size(&size, text, font, 0, 0, widthPx, LV_TEXT_FLAG_NONE);
  if (widest) *widest = size.x;
  int h = line_height(font);
  return size.y <= h ? 1 : (size.y + h - 1) / h;
}

void ui_set_text(lv_obj_t *label, const char *text, int maxLines)
{
  lv_obj_update_layout(label); // its width may come from the row it is in
  const lv_font_t *font = lv_obj_get_style_text_font(label, 0);
  int lines = ui_text_lines(text, font, lv_obj_get_content_width(label));
  if (lines > maxLines) lines = maxLines;
  lv_obj_set_style_text_line_space(label, 0, 0);
  lv_obj_set_height(label, lines * line_height(font));
  lv_label_set_text(label, text);
}

const lv_font_t *ui_fit_font(const char *text, int widthPx, int maxLines, const lv_font_t *from)
{
  const lv_font_t *sizes[] = {ui.large, ui.medium, ui.small};
  bool reached = false;
  for (const lv_font_t *f : sizes) {
    reached = reached || f == from;
    if (!reached) continue;
    int widest;
    if (ui_text_lines(text, f, widthPx, &widest) <= maxLines && widest <= widthPx) return f;
  }
  return ui.small;
}

lv_obj_t *ui_icon(lv_obj_t *parent, const lv_image_dsc_t *icon, uint32_t color)
{
  lv_obj_t *img = lv_image_create(parent);
  lv_image_set_src(img, icon);
  lv_obj_set_style_image_recolor(img, lv_color_hex(color), 0);
  lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
  return img;
}

void ui_show(lv_obj_t *o, bool on)
{
  if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}
