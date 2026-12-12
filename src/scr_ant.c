/*
 * BoscoVNA by DA6BOC: antenna analyzer screen.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#include <string.h>
#include <math.h>
#include "ui.h"
#include "hw.h"

typedef struct { const char *name; uint32_t lo, hi; } band_t;
/* IARU region 1 amateur bands (German allocations) */
static const band_t bands[] = {
  {"160 m", 1810000, 2000000},   {"80 m", 3500000, 3800000},    {"60 m", 5351500, 5366500},
  {"40 m", 7000000, 7200000},    {"30 m", 10100000, 10150000},  {"20 m", 14000000, 14350000},
  {"17 m", 18068000, 18168000},  {"15 m", 21000000, 21450000},  {"12 m", 24890000, 24990000},
  {"10 m", 28000000, 29700000},  {"6 m", 50000000, 52000000},   {"4 m", 70150000, 70200000},
  {"2 m", 144000000, 146000000}, {"70 cm", 430000000, 440000000}, {"23 cm", 1240000000, 1300000000},
};
#define NBANDS (int)(sizeof bands / sizeof bands[0])
#define ANT_POINTS 101

static uint32_t sv_start, sv_stop; static uint16_t sv_points, sv_marker;
static int cursor = -1;            /* -1: follow the SWR minimum */
static int picker;                 /* band picker shown */
static int best;                   /* index of the lowest SWR */

/* graph area */
#define GX 64
#define GY 268
#define GW 548
#define GH 168
#define SWR_TOP 5.0f

static const band_t *band(void) { return &bands[cfg.band < NBANDS ? cfg.band : 5]; }

static void set_band_range(void) {
  const band_t *b = band();
  uint32_t w = b->hi - b->lo, m = w / 2;
  uint32_t minm = b->lo / 50;                   /* at least 2 % each side */
  if (m < minm) m = minm;
  vna_set_range(b->lo > m ? b->lo - m : RF_FMIN, b->hi + m);
  vna_set_points(ANT_POINTS);
  sweep_seq = 0; cursor = -1;
}

static float swr_at(int i) { float s = to_swr(s11[i]); return s > 99 ? 99 : s; }

static void analyse(void) {
  best = 0;
  for (int i = 1; i < cfg.points; i++) if (c_abs(s11[i]) < c_abs(s11[best])) best = i;
}

/* frequency where the SWR crosses 2 between point i and j */
static float cross(int i, int j) {
  float a = swr_at(i), b = swr_at(j);
  float t = (a == b) ? 0 : (2.0f - a) / (b - a);
  return vna_freq(i) + t * ((float)vna_freq(j) - (float)vna_freq(i));
}
/* 2:1 bandwidth in Hz, flags: 1 lower edge outside, 2 upper edge outside, 4 no point below 2 */
static float bandwidth(int *flags) {
  *flags = 0;
  if (swr_at(best) > 2.0f) { *flags = 4; return 0; }
  int l = best, h = best;
  while (l > 0 && swr_at(l - 1) <= 2.0f) l--;
  while (h < cfg.points - 1 && swr_at(h + 1) <= 2.0f) h++;
  float fl = l == 0 ? (*flags |= 1, (float)vna_freq(0)) : cross(l - 1, l);
  float fh = h == cfg.points - 1 ? (*flags |= 2, (float)vna_freq(h)) : cross(h, h + 1);
  return fh - fl;
}

static float gx(int i) { return GX + (float)GW * i / (cfg.points - 1); }
static float gy_swr(float s) {
  /* 1..5 on a gently compressed scale so that the region near 1 gets more room */
  if (s > SWR_TOP) s = SWR_TOP;
  float v = log10f(s) / log10f(SWR_TOP);
  return GY + GH - v * GH;
}
static int fx(uint32_t f) { return GX + (int)((float)(f - cfg.start) * GW / (float)(cfg.stop - cfg.start)); }

static color_t swr_color(float s) { return s < 1.5f ? T->good : s < 2.5f ? T->warn : T->bad; }

static void draw_picker(void) {
  gfx_fill(0, TOP_H, SIDE_X, 480 - TOP_H, T->bg);
  gfx_text(20, TOP_H + 14, &f_head, T->text, AL_LEFT, "Choose a band");
  for (int i = 0; i < NBANDS; i++) {
    int c = i % 5, r = i / 5;
    int x = 16 + c * 122, y = TOP_H + 60 + r * 120;
    int sel = i == cfg.band;
    gfx_round(x, y, 112, 106, 10, sel ? T->accent : T->panel2);
    gfx_text(x + 56, y + 22, &f_head, sel ? T->on_accent : T->text, AL_CENTER, bands[i].name);
    char b[20]; fmt_freq(b, bands[i].lo, 3);
    gfx_text(x + 56, y + 62, &f_small, sel ? T->on_accent : T->muted, AL_CENTER, b);
  }
}

void scr_ant_draw(void *ctx) {
  (void)ctx;
  if (picker) { draw_picker(); return; }
  gfx_fill(0, TOP_H, SIDE_X, 480 - TOP_H, T->bg);
  const band_t *b = band();
  int have = sweep_seq != 0;
  int i = cursor >= 0 ? cursor : best;
  char t[40];

  /* big SWR card */
  ui_card(12, 52, 292, 204, T->panel);
  gfx_text(28, 62, &f_small, T->muted, AL_LEFT, cursor >= 0 ? "SWR AT CURSOR" : "LOWEST SWR");
  gfx_text(290, 62, &f_small, T->accent_hi, AL_RIGHT, b->name);
  if (have) {
    float s = swr_at(i);
    if (s >= 10) strapp(fmt_float(t, s, 0), ""); else fmt_float(t, s, 2);
    if (s >= 99) strcpy(t, "99+");
    gfx_text(158, 84, &f_huge, swr_color(s), AL_CENTER, t);
    fmt_freq(t, vna_freq(i), 4);
    gfx_text(158, 196, &f_head, T->text, AL_CENTER, t);
    const char *q = s < 1.5f ? "very good match" : s < 2.0f ? "good match" : s < 3.0f ? "usable, tuner advised" : "poor match";
    gfx_text(158, 226, &f_small, T->muted, AL_CENTER, q);
  } else gfx_text(158, 140, &f_body, T->muted, AL_CENTER, "Measuring" CH_ELLIPSIS);

  /* detail card */
  ui_card(316, 52, 304, 204, T->panel);
  static const char *lab[4] = {"Impedance", "Return loss", "2:1 bandwidth", "Resonance"};
  for (int k = 0; k < 4; k++) {
    int y = 64 + k * 48;
    gfx_text(332, y, &f_small, T->muted, AL_LEFT, lab[k]);
    if (k) gfx_hline(332, y - 8, 272, T->line);
    if (!have) continue;
    char *p = t;
    if (k == 0) {
      cf_t z = to_z(s11[i]);
      p = fmt_float(p, z.re, 1); p = strapp(p, z.im < 0 ? " - j" : " + j"); p = fmt_float(p, fabsf(z.im), 1); strapp(p, " " CH_OHM);
    } else if (k == 1) {
      p = fmt_float(p, -to_db(s11[i]), 1); strapp(p, " dB");
    } else if (k == 2) {
      int fl; float bw = bandwidth(&fl);
      if (fl & 4) strapp(p, "SWR never below 2");
      else { if (fl & 3) p = strapp(p, "> "); fmt_freq(p, (uint32_t)bw, 1); }
    } else {
      /* X = 0 crossing nearest to the best point */
      int r = -1;
      for (int d = 0; d < cfg.points && r < 0; d++)
        for (int sgn = -1; sgn <= 1; sgn += 2) {
          int a = best + sgn * d, c = a + 1;
          if (a < 0 || c >= cfg.points) continue;
          float xa = to_z(s11[a]).im, xc = to_z(s11[c]).im;
          if ((xa <= 0 && xc > 0) || (xa >= 0 && xc < 0)) { r = a; break; }
        }
      if (r < 0) strapp(p, "outside the sweep");
      else {
        float xa = to_z(s11[r]).im, xc = to_z(s11[r + 1]).im;
        float f = vna_freq(r) + xa / (xa - xc) * ((float)vna_freq(r + 1) - (float)vna_freq(r));
        p = fmt_freq(p, (uint32_t)f, 4);
        cf_t z = to_z(s11[fabsf(xa) < fabsf(xc) ? r : r + 1]);
        p = strapp(p, "   R "); p = fmt_float(p, z.re, 0); strapp(p, " " CH_OHM);
      }
    }
    gfx_text(332, y + 18, &f_bold, T->text, AL_LEFT, t);
  }

  /* SWR graph */
  ui_card(12, 264, 608, 210, T->panel);
  int bx0 = fx(b->lo), bx1 = fx(b->hi);
  gfx_fill(bx0, GY, bx1 - bx0, GH, HEX(0x16281D));
  gfx_vline(bx0, GY, GH, T->accent_dark); gfx_vline(bx1, GY, GH, T->accent_dark);
  static const float lines[] = {1.0f, 1.5f, 2.0f, 3.0f, 5.0f};
  for (int k = 0; k < 5; k++) {
    int y = (int)gy_swr(lines[k]);
    if (k == 2) gfx_hdash(GX, y, GW, 6, 4, T->warn); else gfx_hdash(GX, y, GW, 2, 3, T->grid2);
    fmt_float(t, lines[k], k == 1 ? 1 : 0);
    gfx_text(GX - 8, y - 9, &f_small, k == 2 ? T->warn : T->muted, AL_RIGHT, t);
  }
  fmt_freq(t, cfg.start, 3); gfx_text(GX, GY + GH + 6, &f_small, T->faint, AL_LEFT, t);
  fmt_freq(t, cfg.stop, 3);  gfx_text(GX + GW, GY + GH + 6, &f_small, T->faint, AL_RIGHT, t);
  gfx_text((bx0 + bx1) / 2, GY + GH + 6, &f_small, T->accent_hi, AL_CENTER, b->name);
  if (!have) return;
  int y0 = gfx_clip_y0() - 4, y1 = gfx_clip_y1() + 4;
  float xp = gx(0), yp = gy_swr(swr_at(0));
  for (int k = 1; k < cfg.points; k++) {
    float xn = gx(k), yn = gy_swr(swr_at(k));
    if (!((yp < y0 && yn < y0) || (yp > y1 && yn > y1))) gfx_line2(xp, yp, xn, yn, T->trace[0]);
    xp = xn; yp = yn;
  }
  int mx = (int)gx(i);
  gfx_vdash(mx, GY, GH, 4, 3, T->muted);
  gfx_disc(mx, (int)gy_swr(swr_at(i)), 6, T->marker);
  gfx_disc(mx, (int)gy_swr(swr_at(i)), 4, swr_color(swr_at(i)));
}

/* ---------------- menu ---------------- */
static const char *v_band(void) { return band()->name; }
static const char *v_cursor(void) { return cursor < 0 ? "follows minimum" : "manual"; }
static const char *v_hold(void) { return sweep_hold ? "on hold" : "running"; }
static const char *v_cal(void) {
  int s = vna_cal_state();
  return s == 1 ? "exact" : s == 2 ? "interpolated" : s == 3 ? "not for this band" : "not calibrated";
}
static void a_band(int i) { (void)i; picker = !picker; need_plot = 1; }
static void a_cursor(int i) { (void)i; cursor = -1; need_plot = need_side = 1; }
static void a_hold(int i) { (void)i; sweep_hold = !sweep_hold; need_top = need_side = 1; }
static void a_cal(int i) { (void)i; if (cal_wizard(1)) ui_status("Calibrated for this band"); need_full = 1; }
static void a_wide(int i) {
  (void)i; uint32_t c = cfg.start + (cfg.stop - cfg.start) / 2, sp = (cfg.stop - cfg.start) * 2;
  vna_set_range(c > sp / 2 ? c - sp / 2 : RF_FMIN, c + sp / 2); sweep_seq = 0; cursor = -1; need_plot = 1;
}
static void a_reset(int i) { (void)i; set_band_range(); need_plot = 1; }
static const menu_t m_ant = {"ANTENNA", 6, {
  {"BAND", v_band, a_band, 0}, {"CURSOR", v_cursor, a_cursor, 0}, {"WIDER", 0, a_wide, 0},
  {"BAND ONLY", 0, a_reset, 0}, {"CALIBRATE", v_cal, a_cal, 0}, {"RUN / HOLD", v_hold, a_hold, 0}}};

void scr_ant_enter(void) {
  sv_start = cfg.start; sv_stop = cfg.stop; sv_points = cfg.points; sv_marker = cfg.marker;
  vna_s11_only = 1; picker = 0;
  set_band_range();
  menu_set(&m_ant);
}
void scr_ant_leave(void) {
  vna_s11_only = 0;
  vna_set_range(sv_start, sv_stop);
  vna_set_points(sv_points);
  cfg.marker = sv_marker < cfg.points ? sv_marker : cfg.points / 2;
  sweep_seq = 0;
}
void scr_ant_sweep_done(void) { analyse(); }

void scr_ant_event(const event_t *e) {
  switch (e->type) {
    case EV_KEY_UP:   if (cursor < 0) cursor = best; if (cursor + 1 < cfg.points) cursor++; need_plot = need_side = 1; break;
    case EV_KEY_DOWN: if (cursor < 0) cursor = best; if (cursor > 0) cursor--; need_plot = need_side = 1; break;
    case EV_KEY_PUSH: a_hold(0); break;
    case EV_KEY_PUSH_LONG: a_cursor(0); break;
    case EV_TOUCH_DOWN:
    case EV_TOUCH_MOVE:
      if (e->type == EV_TOUCH_DOWN && side_touch(e->x, e->y)) return;
      if (e->x >= SIDE_X) return;
      if (picker) {
        if (e->type != EV_TOUCH_DOWN) return;
        int c = (e->x - 16) / 122, r = (e->y - TOP_H - 60) / 120;
        if (c >= 0 && c < 5 && r >= 0 && r < 3 && r * 5 + c < NBANDS) {
          cfg.band = (uint16_t)(r * 5 + c); picker = 0; set_band_range(); need_plot = need_side = 1;
        }
        return;
      }
      if (e->y >= GY - 10 && e->x >= GX - 10 && e->x <= GX + GW + 10) {
        int k = (int)((e->x - GX) * (cfg.points - 1) / (float)GW + 0.5f);
        if (k < 0) k = 0;
        if (k >= cfg.points) k = cfg.points - 1;
        cursor = k; need_plot = need_side = 1;
      } else if (e->type == EV_TOUCH_DOWN && e->y < GY - 10 && e->x < 304) a_band(0);
      break;
    default: break;
  }
}
