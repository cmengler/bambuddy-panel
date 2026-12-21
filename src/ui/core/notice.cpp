#include "notice.h"
#include "backlight.h"
#include "session.h"
#include "ui_internal.h"

#include <cstdio>

static const uint32_t NOTICE_MS = 2500, NOTICE_BAD_MS = 6000; // a failure stays to be read

static void notice_tapped(lv_event_t *)
{
  ui_touched();
  if (ui_session.noticeUntil) ui_notice_hide(); // a command's result can be put away; "no answer" stays
}

void ui_notice_draw(const char *text, bool bad)
{
  char buf[96];
  snprintf(buf, sizeof(buf), "%s%s", bad ? LV_SYMBOL_WARNING "  " : "", text);
  lv_label_set_text(ui_session.lblNotice, buf);
  lv_obj_set_style_bg_color(ui_session.noticeBox, lv_color_hex(bad ? C_RED : C_CHIP), 0);
  lv_obj_set_style_border_width(ui_session.noticeBox, bad ? 0 : 1, 0);
  ui_show(ui_session.noticeBox, true);
}

void ui_notice(const char *text, bool bad)
{
  ui_notice_draw(text, bad);
  ui_session.noticeUntil = (millis() + (bad ? NOTICE_BAD_MS : NOTICE_MS)) | 1;
  ui_session.lostShown = false;
}

void ui_notice_hide()
{
  ui_show(ui_session.noticeBox, false);
  ui_session.noticeUntil = 0;
  ui_session.lostShown = false;
}

void ui_notice_build(int heightPx, int reachPx)
{
  ui_session.noticeBox = ui_plain(lv_layer_top());
  lv_obj_set_size(ui_session.noticeBox, ui.w, heightPx);
  lv_obj_set_style_bg_opa(ui_session.noticeBox, LV_OPA_COVER, 0);
  lv_obj_set_style_border_side(ui_session.noticeBox, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_color(ui_session.noticeBox, lv_color_hex(C_GREY), 0);
  lv_obj_set_style_pad_hor(ui_session.noticeBox, px(10), 0);
  lv_obj_add_flag(ui_session.noticeBox, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(ui_session.noticeBox, reachPx);
  lv_obj_add_event_cb(ui_session.noticeBox, notice_tapped, LV_EVENT_CLICKED, nullptr);
  ui_session.lblNotice = ui_label(ui_session.noticeBox, ui.small, C_TEXT, 0, 0, 0);
  lv_obj_set_width(ui_session.lblNotice, lv_pct(100));
  lv_obj_align(ui_session.lblNotice, LV_ALIGN_LEFT_MID, 0, 0);
  ui_show(ui_session.noticeBox, false);
}
