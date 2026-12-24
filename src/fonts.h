// Sora faces for the wide printing screen. Sizes are mockup pixels at 480x272.
#pragma once
#include <lvgl.h>

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(SCREEN_H) || SCREEN_H == 272 || SCREEN_H >= 480
extern const lv_font_t sora_400_11, sora_400_12, sora_400_14;
extern const lv_font_t sora_600_10, sora_600_11, sora_600_12, sora_600_14, sora_600_15, sora_600_16, sora_600_17;
extern const lv_font_t sora_700_13, sora_700_14, sora_700_17, sora_700_22, sora_700_28, sora_700_34;
#endif
#if !defined(SCREEN_H) || SCREEN_H == 272 || SCREEN_H == 320 || SCREEN_H >= 480
extern const lv_font_t sora_400_13;
extern const lv_font_t sora_600_13;
#endif
#if !defined(SCREEN_H) || SCREEN_H == 320 || SCREEN_H >= 480
extern const lv_font_t sora_600_16, sora_600_18, sora_600_19, sora_600_20;
extern const lv_font_t sora_700_16, sora_700_20, sora_700_26, sora_700_40;
#endif
#if !defined(SCREEN_H) || SCREEN_H >= 480
extern const lv_font_t sora_400_19;
extern const lv_font_t sora_600_25, sora_600_26, sora_600_28, sora_600_30;
extern const lv_font_t sora_700_25, sora_700_30, sora_700_39, sora_700_60;
#endif

#ifdef __cplusplus
}
#endif

// The Sora face of `weight` (400, 600 or 700) closest to `mockPx` scaled to this screen.
const lv_font_t *sora_font(int weight, int mockPx);
