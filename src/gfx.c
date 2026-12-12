/*
 * BoscoVNA by DA6BOC: drawing into strips (see gfx.h).
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#include <math.h>
#include "gfx.h"
#include "hw.h"

#define STRIP_H 16
static color_t strip[LCD_W * STRIP_H];
static int cx0, cy0, cx1, cy1;            /* clip, absolute, exclusive end */
static int sx, sy, sw;                    /* strip origin and width (buffer stride) */

int gfx_clip_y0(void) { return cy0; }
int gfx_clip_y1(void) { return cy1; }

void gfx_render(int x, int y, int w, int h, draw_fn fn, void *ctx) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > LCD_W) w = LCD_W - x;
  if (y + h > LCD_H) h = LCD_H - y;
  if (w <= 0 || h <= 0) return;
  int rows = (int)(sizeof strip / sizeof strip[0]) / w;
  if (rows > STRIP_H * 4) rows = STRIP_H * 4;
  for (int yy = y; yy < y + h; yy += rows) {
    int hh = y + h - yy < rows ? y + h - yy : rows;
    sx = x; sy = yy; sw = w;
    cx0 = x; cy0 = yy; cx1 = x + w; cy1 = yy + hh;
    fn(ctx);
    if (gfx_sink) gfx_sink(strip, w, hh);
    else { lcd_window(x, yy, w, hh); lcd_push(strip, (uint32_t)(w * hh)); }
  }
}
void (*gfx_sink)(const color_t *px, int w, int h);
/* inside a render pass: draw fn only within (x, y, w, h) */
void gfx_sub(int x, int y, int w, int h, draw_fn fn, void *ctx) {
  int a0 = cx0, b0 = cy0, a1 = cx1, b1 = cy1;
  if (x > cx0) cx0 = x;
  if (y > cy0) cy0 = y;
  if (x + w < cx1) cx1 = x + w;
  if (y + h < cy1) cy1 = y + h;
  if (cx0 < cx1 && cy0 < cy1) fn(ctx);
  cx0 = a0; cy0 = b0; cx1 = a1; cy1 = b1;
}

static inline color_t *px(int x, int y) { return &strip[(y - sy) * sw + (x - sx)]; }

static inline color_t mix(color_t fg, color_t bg, int a) {   /* a 0..256 */
  if (a >= 256) return fg;
  if (a <= 0) return bg;
  uint32_t f = ((fg & 0xF81F) | ((uint32_t)(fg & 0x07E0) << 16));
  uint32_t b = ((bg & 0xF81F) | ((uint32_t)(bg & 0x07E0) << 16));
  uint32_t m = (b + (((f - b) * (uint32_t)(a >> 3)) >> 5)) & 0x07E0F81F;
  return (color_t)(m | (m >> 16));
}
static inline void plot(int x, int y, color_t c, int a) {
  if (x < cx0 || x >= cx1 || y < cy0 || y >= cy1) return;
  color_t *p = px(x, y);
  *p = mix(c, *p, a);
}

void gfx_fill(int x, int y, int w, int h, color_t c) {
  int x0 = x < cx0 ? cx0 : x, y0 = y < cy0 ? cy0 : y;
  int x1 = x + w > cx1 ? cx1 : x + w, y1 = y + h > cy1 ? cy1 : y + h;
  for (int yy = y0; yy < y1; yy++) {
    color_t *p = px(x0, yy);
    for (int xx = x0; xx < x1; xx++) *p++ = c;
  }
}
void gfx_hline(int x, int y, int w, color_t c) { gfx_fill(x, y, w, 1, c); }
void gfx_vline(int x, int y, int h, color_t c) { gfx_fill(x, y, 1, h, c); }
void gfx_frame(int x, int y, int w, int h, int t, color_t c) {
  gfx_fill(x, y, w, t, c); gfx_fill(x, y + h - t, w, t, c);
  gfx_fill(x, y, t, h, c); gfx_fill(x + w - t, y, t, h, c);
}
void gfx_hdash(int x, int y, int w, int on, int off, color_t c) {
  if (y < cy0 || y >= cy1) return;
  for (int i = 0; i < w; i += on + off) gfx_fill(x + i, y, (i + on > w) ? w - i : on, 1, c);
}
void gfx_vdash(int x, int y, int h, int on, int off, color_t c) {
  for (int i = 0; i < h; i += on + off) gfx_fill(x, y + i, 1, (i + on > h) ? h - i : on, c);
}

void gfx_round(int x, int y, int w, int h, int r, color_t c) {
  if (y + h <= cy0 || y >= cy1) return;
  if (r * 2 > h) r = h / 2;
  if (r * 2 > w) r = w / 2;
  for (int yy = y; yy < y + h; yy++) {
    if (yy < cy0 || yy >= cy1) continue;
    float d = 0;                               /* how far in the corner rows reach */
    int inset = 0, edge_a = 256;
    if (yy < y + r || yy >= y + h - r) {
      float dy = (yy < y + r) ? (y + r - yy - 0.5f) : (yy - (y + h - r) + 0.5f);
      d = r - sqrtf((float)r * r - dy * dy);
      inset = (int)d;
      edge_a = (int)((1.0f - (d - inset)) * 256);
    }
    gfx_fill(x + inset + 1, yy, w - 2 * inset - 2, 1, c);
    plot(x + inset, yy, c, edge_a);
    plot(x + w - 1 - inset, yy, c, edge_a);
  }
}

/* Xiaolin Wu's line, in 16.16 fixed point: the Cortex-M3 has no FPU */
void gfx_line(float x0, float y0, float x1, float y1, color_t c) {
  if ((y0 < cy0 - 2 && y1 < cy0 - 2) || (y0 > cy1 + 2 && y1 > cy1 + 2)) return;
  if ((x0 < cx0 - 2 && x1 < cx0 - 2) || (x0 > cx1 + 2 && x1 > cx1 + 2)) return;
  int32_t X0 = (int32_t)(x0 * 65536.0f), Y0 = (int32_t)(y0 * 65536.0f);
  int32_t X1 = (int32_t)(x1 * 65536.0f), Y1 = (int32_t)(y1 * 65536.0f), t;
  int32_t adx = X1 > X0 ? X1 - X0 : X0 - X1, ady = Y1 > Y0 ? Y1 - Y0 : Y0 - Y1;
  int steep = ady > adx;
  if (steep) { t = X0; X0 = Y0; Y0 = t; t = X1; X1 = Y1; Y1 = t; }
  if (X0 > X1) { t = X0; X0 = X1; X1 = t; t = Y0; Y0 = Y1; Y1 = t; }
  int32_t dx = X1 - X0, dy = Y1 - Y0;
  int32_t g = dx < 256 ? 0 : (int32_t)(((int64_t)dy << 16) / dx);   /* slope, 16.16 */
  int xs = (X0 + 32768) >> 16, xe = (X1 + 32768) >> 16;
  if (!steep) { if (xs < cx0 - 1) xs = cx0 - 1; if (xe > cx1) xe = cx1; }
  else        { if (xs < cy0 - 1) xs = cy0 - 1; if (xe > cy1) xe = cy1; }
  int32_t y = Y0 + (int32_t)(((int64_t)g * (((int32_t)xs << 16) - X0)) >> 16);
  for (int x = xs; x <= xe; x++, y += g) {
    int iy = y >> 16;
    int b2 = (y >> 8) & 255, a2 = 256 - b2;
    if (steep) { plot(iy, x, c, a2); plot(iy + 1, x, c, b2); }
    else       { plot(x, iy, c, a2); plot(x, iy + 1, c, b2); }
  }
}
void gfx_line2(float x0, float y0, float x1, float y1, color_t c) {
  float dx = x1 - x0, dy = y1 - y0;
  float l = sqrtf(dx * dx + dy * dy);
  if (l < 0.01f) { plot((int)x0, (int)y0, c, 256); return; }
  float nx = -dy / l * 0.5f, ny = dx / l * 0.5f;
  gfx_line(x0 + nx, y0 + ny, x1 + nx, y1 + ny, c);
  gfx_line(x0 - nx, y0 - ny, x1 - nx, y1 - ny, c);
}
void gfx_polyline(const int16_t *xy, int n, color_t c, int thick) {
  for (int i = 1; i < n; i++) {
    int x0 = xy[2 * i - 2], y0 = xy[2 * i - 1], x1 = xy[2 * i], y1 = xy[2 * i + 1];
    if ((y0 < cy0 - 3 && y1 < cy0 - 3) || (y0 >= cy1 + 3 && y1 >= cy1 + 3)) continue;
    if (thick) gfx_line2(x0, y0, x1, y1, c); else gfx_line(x0, y0, x1, y1, c);
  }
}
static int16_t sintab[129];                     /* sin over a full turn in 128 steps, Q14 */
void gfx_circle(float cx, float cy, float r, color_t c) {
  if (cy + r < cy0 - 2 || cy - r > cy1 + 2) return;
  if (!sintab[32]) for (int i = 0; i <= 128; i++) sintab[i] = (int16_t)(16384.0f * sinf(6.2831853f * i / 128));
  int step = r > 60 ? 1 : r > 25 ? 2 : 4;
  float k = r / 16384.0f;
  float px0 = cx + r, py0 = cy;
  for (int i = step; i <= 128; i += step) {
    float px1 = cx + k * sintab[(i + 32) & 127], py1 = cy + k * sintab[i & 127];
    if (!((py0 < cy0 - 2 && py1 < cy0 - 2) || (py0 > cy1 + 2 && py1 > cy1 + 2))) gfx_line(px0, py0, px1, py1, c);
    px0 = px1; py0 = py1;
  }
}
void gfx_disc(int cx, int cy, int r, color_t c) {
  for (int yy = -r; yy <= r; yy++) {
    if (cy + yy < cy0 || cy + yy >= cy1) continue;
    float w = sqrtf((float)r * r - yy * yy + 0.25f);
    int iw = (int)w;
    gfx_fill(cx - iw, cy + yy, 2 * iw + 1, 1, c);
    int a = (int)((w - iw) * 256);
    plot(cx - iw - 1, cy + yy, c, a); plot(cx + iw + 1, cy + yy, c, a);
  }
}
void gfx_tri(int x, int y, int s, int dir, color_t c) {
  for (int i = 0; i <= s; i++) {
    switch (dir) {
      case 0: gfx_fill(x - i, y - s / 2 + i, 2 * i + 1, 1, c); break;
      case 1: gfx_fill(x - i, y + s / 2 - i, 2 * i + 1, 1, c); break;
      case 2: gfx_fill(x - s / 2 + i, y - i, 1, 2 * i + 1, c); break;
      default: gfx_fill(x + s / 2 - i, y - i, 1, 2 * i + 1, c); break;
    }
  }
}

const char *(*gfx_translate)(const char *s);

/* next character: plain bytes, or UTF-8 for the few non-ASCII letters the fonts have */
static uint8_t next_ch(const char **ps) {
  const uint8_t *p = (const uint8_t *)*ps;
  uint8_t c = *p++;
  if (c == 0xC3) {
    uint8_t d = *p++;
    switch (d) {
      case 0xA4: c = 136; break; case 0xB6: c = 137; break; case 0xBC: c = 138; break;
      case 0x84: c = 139; break; case 0x96: c = 140; break; case 0x9C: c = 141; break;
      case 0x9F: c = 142; break; default: c = '?'; break;
    }
  } else if (c == 0xCE && *p == 0x94) { p++; c = 135; }          /* Delta */
  else if (c == 0xC2 && *p == 0xB0) { p++; c = 127; }            /* degree */
  else if (c == 0xCE && *p == 0xA9) { p++; c = 128; }            /* Ohm */
  *ps = (const char *)p;
  return c;
}

int gfx_text_width(const font_t *f, const char *s) {
  if (gfx_translate) s = gfx_translate(s);
  int w = 0;
  while (*s) { uint8_t ch = next_ch(&s); if (ch >= f->first && ch <= f->last) w += f->g[ch - f->first].adv; }
  return w;
}
int gfx_text(int x, int y, const font_t *f, color_t c, int align, const char *s) {
  if (gfx_translate) s = gfx_translate(s);
  int w = 0;
  for (const char *q = s; *q;) { uint8_t ch = next_ch(&q); if (ch >= f->first && ch <= f->last) w += f->g[ch - f->first].adv; }
  if (align == AL_CENTER) x -= w / 2;
  else if (align == AL_RIGHT) x -= w;
  if (y + f->height + 8 < cy0 || y - 8 > cy1) return w;
  while (*s) {
    uint8_t ch = next_ch(&s);
    if (ch < f->first || ch > f->last) continue;
    const glyph_t *g = &f->g[ch - f->first];
    int gx = x + g->xo, gy = y + g->yo, gw = g->w, gh = g->h;
    x += g->adv;
    if (!gw || gy + gh <= cy0 || gy >= cy1 || gx + gw <= cx0 || gx >= cx1) continue;
    const uint8_t *d = f->bits + g->off;
    int pos = 0, n = gw * gh;
    while (pos < n) {
      uint8_t v = *d++;
      int a = v >> 4, run = (v & 15) + 1;
      if (a) {
        int al = a * 256 / 15;
        for (int k = 0; k < run; k++) {
          int p = pos + k;
          plot(gx + p % gw, gy + p / gw, c, al);
        }
      }
      pos += run;
    }
  }
  return w;
}

/* a 4-bit alpha mask (images.h) in one colour */
void gfx_mask(int x, int y, const mask_t *m, color_t c) {
  if (y + m->h <= cy0 || y >= cy1 || x + m->w <= cx0 || x >= cx1) return;
  int i = 0, w = m->w, total = m->w * m->h;
  const uint8_t *p = m->rle, *end = m->rle + m->n;
  while (p < end && i < total) {
    int a = *p >> 4, n = (*p & 15) + 1;
    p++;
    if (a) for (int k = 0; k < n; k++) { int q = i + k; plot(x + q % w, y + q / w, c, a == 15 ? 256 : a * 17); }
    i += n;
  }
}
