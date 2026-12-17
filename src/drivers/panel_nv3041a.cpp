// QSPI panel: NewVision NV3041A, 480x272, through GFX Library for Arduino.
// The pins and rotation come from the board's file. Arduino_ESP32QSPI takes SPI2, so a
// resistive touch chip on the same board uses the other SPI bus (touch_xpt2046.cpp).
#include "board.h"
#if PANEL_NV3041A

#include <Arduino_GFX_Library.h>

#include "drivers.h"

#ifndef PANEL_ROTATION
#error "PANEL_ROTATION: 0-3, the rotation that shows the UI the right way up"
#endif
#if !defined(TFT_CS) || !defined(TFT_SCK) || !defined(TFT_D0) || !defined(TFT_D1) || \
    !defined(TFT_D2) || !defined(TFT_D3)
#error "NV3041A QSPI needs TFT_CS, TFT_SCK, TFT_D0, TFT_D1, TFT_D2 and TFT_D3"
#endif
#ifndef PANEL_IPS
#define PANEL_IPS 1
#endif

// The controller's own size, before rotation. Odd rotations swap the axes.
#if PANEL_ROTATION % 2
static_assert(SCREEN_W == NV3041A_TFTHEIGHT && SCREEN_H == NV3041A_TFTWIDTH,
              "SCREEN_W/H don't match the NV3041A at this rotation");
#else
static_assert(SCREEN_W == NV3041A_TFTWIDTH && SCREEN_H == NV3041A_TFTHEIGHT,
              "SCREEN_W/H don't match the NV3041A at this rotation");
#endif

static Arduino_ESP32QSPI panelBus(TFT_CS, TFT_SCK, TFT_D0, TFT_D1, TFT_D2, TFT_D3);
static Arduino_NV3041A panel(&panelBus, GFX_NOT_DEFINED, PANEL_ROTATION, PANEL_IPS);

void panel_begin()
{
  // 32 MHz is this controller's maximum. The QSPI bus default is higher.
  if (!panel.begin(32000000)) return;
  panel.fillScreen(BLACK);
}

void panel_push(int x, int y, int w, int h, uint16_t *pixels)
{
  // LVGL's pixels are RGB565 in the processor's byte order. draw16bitRGBBitmap swaps
  // them on the way out, the same way TFT_eSPI's pushColors does.
  panel.draw16bitRGBBitmap(x, y, pixels, w, h);
}

#endif
