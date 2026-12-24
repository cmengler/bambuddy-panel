#include "fonts.h"
#include "ui_internal.h"

#if !defined(SCREEN_H) || SCREEN_H >= 272
static const lv_font_t *pick(int want, const lv_font_t *const *fonts, const int *sizes, int n)
{
  const lv_font_t *best = fonts[0];
  int bestDiff = want > sizes[0] ? want - sizes[0] : sizes[0] - want;
  for (int i = 1; i < n; i++) {
    int diff = want > sizes[i] ? want - sizes[i] : sizes[i] - want;
    if (diff < bestDiff) {
      best = fonts[i];
      bestDiff = diff;
    }
  }
  return best;
}
#endif

const lv_font_t *sora_font(int weight, int mockPx)
{
  int want = (mockPx * ui.h + 136) / 272;
  if (want < 1) want = 1;
#if !defined(SCREEN_H) || SCREEN_H >= 480
  if (ui.h >= 480) {
    if (weight == 400) {
      static const lv_font_t *f[] = {&sora_400_19};
      static const int s[] = {19};
      return pick(want, f, s, 1);
    }
    if (weight == 600) {
      static const lv_font_t *f[] = {&sora_600_20, &sora_600_25, &sora_600_26, &sora_600_28, &sora_600_30};
      static const int s[] = {20, 25, 26, 28, 30};
      return pick(want, f, s, 5);
    }
    static const lv_font_t *f[] = {&sora_700_25, &sora_700_30, &sora_700_39, &sora_700_60};
    static const int s[] = {25, 30, 39, 60};
    return pick(want, f, s, 4);
  }
#endif
#if !defined(SCREEN_H) || SCREEN_H == 320 || SCREEN_H >= 480
  if (ui.h >= 320) {
    if (weight == 400) {
      static const lv_font_t *f[] = {&sora_400_13};
      static const int s[] = {13};
      return pick(want, f, s, 1);
    }
    if (weight == 600) {
      static const lv_font_t *f[] = {&sora_600_13, &sora_600_16, &sora_600_18, &sora_600_19, &sora_600_20};
      static const int s[] = {13, 16, 18, 19, 20};
      return pick(want, f, s, 5);
    }
    static const lv_font_t *f[] = {&sora_700_16, &sora_700_20, &sora_700_26, &sora_700_40};
    static const int s[] = {16, 20, 26, 40};
    return pick(want, f, s, 4);
  }
#endif
#if !defined(SCREEN_H) || SCREEN_H == 272 || SCREEN_H >= 480
  if (weight == 400) {
    static const lv_font_t *f[] = {&sora_400_11, &sora_400_12, &sora_400_13, &sora_400_14};
    static const int s[] = {11, 12, 13, 14};
    return pick(want, f, s, 4);
  }
  if (weight == 600) {
    static const lv_font_t *f[] = {&sora_600_10, &sora_600_11, &sora_600_12, &sora_600_13, &sora_600_14, &sora_600_15, &sora_600_16, &sora_600_17};
    static const int s[] = {10, 11, 12, 13, 14, 15, 16, 17};
    return pick(want, f, s, 8);
  }
  static const lv_font_t *f[] = {&sora_700_13, &sora_700_14, &sora_700_17, &sora_700_22, &sora_700_28, &sora_700_34};
  static const int s[] = {13, 14, 17, 22, 28, 34};
  return pick(want, f, s, 6);
#else
  (void)weight;
  return ui.small;
#endif
}
