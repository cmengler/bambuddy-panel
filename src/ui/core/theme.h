// Colours and the hold time, shared by every screen. Not for use outside the UI.
#pragma once
#include <stdint.h>

// Colours, by role (docs/ux-design.md). Every fill keeps C_TEXT at a contrast of 4.5:1 or more.
static const uint32_t C_BG = 0x101418, C_TEXT = 0xECEFF1, C_DIM = 0x90A4AE;
// Disabled page and scroll carets. Darker than C_DIM so an unavailable arrow recedes.
static const uint32_t C_CARET_OFF = 0x3A4658;
// The wide printing screen, from its 480x272 mockup.
static const uint32_t C_PRINT_BG = 0x0B0F14, C_PRINT_CARD = 0x121820, C_PRINT_LINE = 0x1C2430;
static const uint32_t C_PRINT_DIM = 0x8B98A9, C_PRINT_BLUE = 0x2F8CFF, C_PRINT_AMBER = 0xE08A1E;
static const uint32_t C_PRINT_PAUSE = 0x1E5FC0, C_PRINT_TRACK = 0x243040, C_PRINT_WRENCH = 0x8A4B05;
static const uint32_t C_PRINT_STOP = 0xB3261E, C_PRINT_STOP_TEXT = 0xFF9A92;
static const uint32_t C_PRINT_TEAL = 0x4FD1C5, C_PRINT_PAUSE_TEXT = 0xFFB454, C_PRINT_OK = 0x7DDC9A;
static const uint32_t C_PRINT_FAIL = 0xFF9A92, C_PRINT_WAIT = 0xA9B5C5, C_PRINT_JOB_DIM = 0x7D8A9C;
static const uint32_t C_PRINT_ERR_BG = 0x2A1311, C_PRINT_ERR_TITLE = 0xFFB4AB;
static const uint32_t C_PRINT_LOST_BG = 0x3A2606, C_PRINT_QUEUE = 0x1A2230;
static const uint32_t C_PRINT_QUIET = 0x2A3441, C_PRINT_QUIET_TEXT = 0xD3DCE8;
static const uint32_t C_PRINT_BTN_TEXT = 0x8FB4F0;
static const uint32_t C_BLUE = 0x1A62C2, C_AMBER = 0x9C5700, C_GREEN = 0x2A722E, C_RED = 0xC62828, C_GREY = 0x455A64;
static const uint32_t C_OK_TEXT = 0x81C784, C_BAD_TEXT = 0xFF8A80, C_WARN_TEXT = 0xFFB74D;
static const uint32_t C_CHIP = 0x263238, C_ROW = 0x1B2228, C_LIT = 0xF2C037, C_BAR = 0x2196F3;
// What a held button fills with, per kind: a lighter shade of its own colour.
static const uint32_t C_FILL_GO = 0x43A047, C_FILL_NEUTRAL = 0x3B82E0, C_FILL_QUIET = 0x607D8B;

static const uint32_t HOLD_MS = 1500; // for anything that starts a print or can't be undone
