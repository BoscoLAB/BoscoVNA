/*
 * BoscoVNA by DA6BOC: drawing. Screens describe what they show in a draw function; gfx_render()
 * runs it once for every strip of the area being updated and sends the strips to the screen, so
 * nothing flickers and lines and text are blended onto what is under them.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#pragma once
#include <stdint.h>
#include "fonts.h"
#include "images.h"

typedef uint16_t color_t;
#define RGB(r, g, b) (color_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))
#define HEX(h) RGB(((h) >> 16) & 255, ((h) >> 8) & 255, (h) & 255)

/* BoscoFab theme: dark, green accent */
typedef struct {
  color_t bg, panel, panel2, line, grid, grid2, text, muted, faint, accent, accent_hi, accent_dark, on_accent,
          good, warn, bad, trace[4], marker;
} theme_t;
extern const theme_t *T;

#define AL_LEFT   0
#define AL_CENTER 1
#define AL_RIGHT  2

typedef void (*draw_fn)(void *ctx);

void gfx_render(int x, int y, int w, int h, draw_fn fn, void *ctx);   /* draw fn over this area */
void gfx_fill(int x, int y, int w, int h, color_t c);
void gfx_round(int x, int y, int w, int h, int r, color_t c);           /* filled, rounded corners */
void gfx_frame(int x, int y, int w, int h, int t, color_t c);
void gfx_hline(int x, int y, int w, color_t c);
void gfx_vline(int x, int y, int h, color_t c);
void gfx_hdash(int x, int y, int w, int on, int off, color_t c);
void gfx_vdash(int x, int y, int h, int on, int off, color_t c);
void gfx_line(float x0, float y0, float x1, float y1, color_t c);       /* anti-aliased, 1 px */
void gfx_line2(float x0, float y0, float x1, float y1, color_t c);      /* anti-aliased, about 2 px */
void gfx_polyline(const int16_t *xy, int n, color_t c, int thick);
void gfx_circle(float cx, float cy, float r, color_t c);                 /* outline, anti-aliased */
void gfx_disc(int cx, int cy, int r, color_t c);
void gfx_tri(int x, int y, int size, int dir, color_t c);               /* dir 0 up, 1 down, 2 left, 3 right */
int  gfx_text(int x, int y, const font_t *f, color_t c, int align, const char *s);   /* returns width */
int  gfx_text_width(const font_t *f, const char *s);
extern const char *(*gfx_translate)(const char *s);   /* language hook: English text in, shown text out */
void gfx_mask(int x, int y, const mask_t *m, color_t c);   /* image mask in one colour */
extern void (*gfx_sink)(const color_t *px, int w, int h);   /* set: rendered strips go here, not to the LCD */
void gfx_sub(int x, int y, int w, int h, draw_fn fn, void *ctx);
int  gfx_clip_y0(void);
int  gfx_clip_y1(void);
