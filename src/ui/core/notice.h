// The band over the header.
#pragma once

void ui_notice(const char *text, bool bad);
void ui_notice_draw(const char *text, bool bad);
void ui_notice_hide();
// `heightPx` is the band; `reachPx` is the extra touch area below it.
void ui_notice_build(int heightPx, int reachPx);
