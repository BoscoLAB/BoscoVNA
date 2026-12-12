/*
 * BoscoVNA by DA6BOC: BoscoFab colours. Dark, with BoscoFab green as the accent.
 * accent is the logo green (#008000); accent_hi is used where green has to read as text.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#include "gfx.h"

static const theme_t boscofab = {
  .bg          = HEX(0x0B100D),   /* near black, a touch of green */
  .panel       = HEX(0x141C17),
  .panel2      = HEX(0x1C2720),
  .line        = HEX(0x2A3A30),
  .grid        = HEX(0x1F2B24),
  .grid2       = HEX(0x33463A),
  .text        = HEX(0xE9F3EC),
  .muted       = HEX(0x93AA9B),
  .faint       = HEX(0x5C7064),
  .accent      = HEX(0x008000),   /* BoscoFab green, as in the logo: filled areas */
  .accent_hi   = HEX(0x3CC85A),   /* a lighter shade for text and thin lines on the dark ground */
  .accent_dark = HEX(0x0D4A1C),
  .on_accent   = HEX(0xFFFFFF),
  .good        = HEX(0x45D07A),
  .warn        = HEX(0xF2B53A),
  .bad         = HEX(0xF2584A),
  .trace       = { HEX(0x3EE07F), HEX(0xFFC845), HEX(0x4FC3F7), HEX(0xFF7BAC) },
  .marker      = HEX(0xFFFFFF),
};
const theme_t *T = &boscofab;
