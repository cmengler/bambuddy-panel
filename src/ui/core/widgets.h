// Plain objects, labels and icons. Positions passed to ui_label are in units.
#pragma once
#include <lvgl.h>

lv_obj_t *ui_plain(lv_obj_t *parent); // an object with no style of its own, not scrollable
lv_obj_t *ui_box(lv_obj_t *parent);   // fills the screen
lv_obj_t *ui_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int x, int y, int w);
// Sets a label's text and makes it as tall as the text needs, up to `maxLines`; what doesn't
// fit ends in dots. The label must have its width already.
void ui_set_text(lv_obj_t *label, const char *text, int maxLines = 1);
// The biggest of the three text sizes, starting at `from`, in which `text` fits `maxLines`
// lines of `widthPx`.
const lv_font_t *ui_fit_font(const char *text, int widthPx, int maxLines, const lv_font_t *from);
// An icon, in the given colour and at the size for this screen.
lv_obj_t *ui_icon(lv_obj_t *parent, const lv_image_dsc_t *icon, uint32_t color);
void ui_show(lv_obj_t *o, bool on);
// How many lines `text` takes in `font` at `widthPx`. `widest`, when set, receives the widest line.
int ui_text_lines(const char *text, const lv_font_t *font, int widthPx, int *widest = nullptr);
