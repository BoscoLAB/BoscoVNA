/*
 * BoscoVNA by DA6BOC: spectrum analyzer (experimental).
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 *
 * The test signal (CLK1) is switched off. The local oscillator (CLK0 = f + 6 kHz) scans and
 * the signal at PORT 2 is mixed down to the 6 kHz IF, as in VNA mode. Limits of this simple
 * receiver: the image at f + 12 kHz is received as well, the square wave of the Si5351 also
 * receives at odd multiples of the oscillator (ghost signals), above 300 MHz the harmonic
 * bands give more ghosts, and levels are relative (dB full scale plus an offset).
 * Keep the input below about 0 dBm.
 */
#include <string.h>
#include <math.h>
#include "ui.h"
#include "hw.h"

#define NP 401
static float *const lvl = (float *)(void *)scratch;          /* dB full scale, NP values */
static float *const hold = (float *)(void *)scratch + NP;
static int pos, have, cursor = -1, peak;
static uint32_t seq;
static const uint16_t rbws[4] = {3000, 1000, 300, 100};

static uint32_t sa_freq(int i) { return cfg.sa_start + (uint32_t)(((uint64_t)(cfg.sa_stop - cfg.sa_start) * (uint32_t)i) / (NP - 1)); }
static int rbw_hz(void) {
  if (cfg.sa_rbw && cfg.sa_rbw <= 4) return rbws[cfg.sa_rbw - 1];
  uint32_t step = (cfg.sa_stop - cfg.sa_start) / (NP - 1);
  for (int k = 0; k < 4; k++) if (step >= rbws[k]) return rbws[k];
  return 100;
}

static void restart(void) { pos = 0; have = 0; for (int i = 0; i < NP; i++) { lvl[i] = -150; hold[i] = -150; } }

/* one display point (up to six sub steps when the step is wider than the resolution) */
int scr_sa_step(void) {
  if (sweep_hold) return 0;
  int rbw = rbw_hz();
  uint32_t n = (uint32_t)(1.5f * 46875.0f / (float)rbw);
  uint32_t step = (cfg.sa_stop - cfg.sa_start) / (NP - 1);
  int sub = (int)((step + (uint32_t)rbw - 1) / (uint32_t)rbw);
  if (sub < 1) sub = 1;
  if (sub > 6) sub = 6;
  float best = 0;
  uint32_t f0 = sa_freq(pos);
  for (int s = 0; s < sub; s++) {
    uint32_t f = f0 + (uint32_t)((uint64_t)step * (uint32_t)s / (uint32_t)sub) - step / 2;
    if (pos == 0 && s == 0) f = f0;
    rf_set_freq(f);
    float a = rf_sa_level(n);
    if (a > best) best = a;
  }
  float db = best > 1e-9f ? 20.0f * log10f(best) : -180.0f;
  lvl[pos] = db;
  if (db > hold[pos]) hold[pos] = db;
  if (++pos < NP) return 0;
  pos = 0; have = 1; seq++;
  peak = 0;
  for (int i = 1; i < NP; i++) if (lvl[i] > lvl[peak]) peak = i;
  return 1;
}

/* ---------------- drawing ---------------- */
#define GX 60
#define GY 100
#define GW 552
#define GH 320
static float gy(float db) {
  float y = GY + (cfg.sa_ref - (db + cfg.sa_ofs)) / 100.0f * GH;     /* 10 divisions of 10 dB */
  if (y < GY) y = GY;
  if (y > GY + GH) y = GY + GH;
  return y;
}
static float gx(int i) { return GX + (float)GW * i / (NP - 1); }

void scr_sa_draw(void *ctx) {
  (void)ctx;
  gfx_fill(0, TOP_H, SIDE_X, 480 - TOP_H, T->bg);
  char b[48], *p;
  int i = cursor >= 0 ? cursor : peak;
  int valid = have || pos > 0;
  /* readout */
  ui_card(12, 48, 396, 44, T->panel);
  p = strapp(b, lang(cursor >= 0 ? "Cursor  " : "Peak  "));
  if (valid) { p = fmt_freq(p, sa_freq(i), 4); p = strapp(p, "   "); p = fmt_float(p, lvl[i] + cfg.sa_ofs, 1); strapp(p, " dB"); }
  gfx_text(26, 59, &f_bold, T->text, AL_LEFT, b);
  ui_card(416, 48, 204, 44, HEX(0x3A2E10));
  gfx_text(518, 51, &f_small, T->warn, AL_CENTER, "EXPERIMENTAL");
  p = strapp(b, "RBW "); p = fmt_freq(p, (uint32_t)rbw_hz(), 0); strapp(p, lang("  max 0 dBm"));
  gfx_text(518, 70, &f_small, T->warn, AL_CENTER, b);

  /* grid */
  for (int k = 0; k <= 10; k++) {
    int x = GX + GW * k / 10, y = GY + GH * k / 10;
    if (k == 0 || k == 10) { gfx_vline(x, GY, GH + 1, T->grid2); gfx_hline(GX, y, GW + 1, T->grid2); }
    else { gfx_vdash(x, GY, GH, 2, 3, T->grid2); gfx_hdash(GX, y, GW, 2, 3, T->grid2); }
    if (k % 2 == 0) { fmt_int(b, (int32_t)(cfg.sa_ref - 10 * k)); gfx_text(GX - 8, y - 9, &f_small, T->muted, AL_RIGHT, b); }
  }
  /* traces */
  int y0 = gfx_clip_y0() - 4, y1 = gfx_clip_y1() + 4;
  int n = have ? NP : pos;
  for (int pass = cfg.sa_hold ? 0 : 1; pass < 2; pass++) {
    const float *v = pass ? lvl : hold;
    color_t c = pass ? T->trace[0] : T->trace[1];
    int m = pass ? n : (have ? NP : pos);
    if (m < 2) continue;
    float xp = gx(0), yp = gy(v[0]);
    for (int k = 1; k < m; k++) {
      float xn = gx(k), yn = gy(v[k]);
      if (!((yp < y0 && yn < y0) || (yp > y1 && yn > y1))) gfx_line2(xp, yp, xn, yn, c);
      xp = xn; yp = yn;
    }
  }
  if (have && !sweep_hold && pos > 0) gfx_vline((int)gx(pos), GY, GH, T->grid2);
  if (valid && i < n) {
    int mx = (int)gx(i), my = (int)gy(lvl[i]);
    gfx_tri(mx, my - 9, 6, 1, T->marker);
  }
  if (!valid) gfx_text(GX + GW / 2, GY + GH / 2 - 10, &f_body, T->muted, AL_CENTER, "Measuring" CH_ELLIPSIS);
}

static int16_t bx[5] = {12, 168, 324, 480, 632};
void scr_sa_bottom(void *ctx) {
  (void)ctx;
  gfx_fill(0, BOT_Y, SIDE_X, BOT_H, T->panel);
  gfx_hline(0, BOT_Y, SIDE_X, T->line);
  gfx_fill(0, BOT_Y, pos * SIDE_X / NP, 2, T->accent_hi);
  static const char *lab[4] = {"START", "CENTER", "SPAN", "STOP"};
  uint32_t v[4] = {cfg.sa_start, cfg.sa_start + (cfg.sa_stop - cfg.sa_start) / 2, cfg.sa_stop - cfg.sa_start, cfg.sa_stop};
  int x = 12;
  for (int k = 0; k < 4; k++) {
    bx[k] = (int16_t)x;
    x += gfx_text(x, BOT_Y + 9, &f_small, T->faint, AL_LEFT, lab[k]) + 6;
    char b[20]; fmt_freq(b, v[k], 6);
    char *sp = strchr(b, ' '), *d = strchr(b, '.');
    if (d && sp) { char *e = sp; while (e[-1] == '0') e--; if (e[-1] == '.') e--; memmove(e, sp, strlen(sp) + 1); }
    x += gfx_text(x, BOT_Y + 9, &f_small, T->text, AL_LEFT, b) + 20;
  }
  bx[4] = (int16_t)x;
}

/* ---------------- menu ---------------- */
static void set_range(uint32_t s, uint32_t e) {
  if (s < RF_FMIN) s = RF_FMIN;
  if (e > RF_FMAX) e = RF_FMAX;
  if (e < s + 4000) e = s + 4000;
  cfg.sa_start = s; cfg.sa_stop = e;
  restart(); cursor = -1;
  need_plot = need_bottom = need_side = 1;
}
static void edit(int what) {
  static const char *titles[4] = {"START FREQUENCY", "STOP FREQUENCY", "CENTER FREQUENCY", "SPAN"};
  uint32_t f;
  if (!keypad_freq(titles[what], &f)) return;
  uint32_t s = cfg.sa_start, e = cfg.sa_stop, c = s + (e - s) / 2, sp = e - s;
  switch (what) {
    case 0: s = f; if (e <= s) e = s + sp; break;
    case 1: e = f; if (e <= s) s = e > sp ? e - sp : RF_FMIN; break;
    case 2: s = f > sp / 2 ? f - sp / 2 : RF_FMIN; e = s + sp; break;
    default: sp = f; s = c > sp / 2 ? c - sp / 2 : RF_FMIN; e = s + sp; break;
  }
  set_range(s, e);
}
static char vb[4][24];
static const char *v_center(void) { fmt_freq(vb[0], cfg.sa_start + (cfg.sa_stop - cfg.sa_start) / 2, 3); return vb[0]; }
static const char *v_span(void) { fmt_freq(vb[1], cfg.sa_stop - cfg.sa_start, 3); return vb[1]; }
static const char *v_rbw(void) {
  char *p = vb[2];
  if (!cfg.sa_rbw) p = strapp(p, lang("auto "));
  fmt_freq(p, (uint32_t)rbw_hz(), 0);
  return vb[2];
}
static const char *v_ref(void) { char *p = fmt_int(vb[3], (int32_t)cfg.sa_ref); strapp(p, " dB"); return vb[3]; }
static char vo[16];
static const char *v_ofs(void) { char *p = vo; if (cfg.sa_ofs >= 0) *p++ = '+'; p = fmt_float(p, cfg.sa_ofs, 0); strapp(p, " dB"); return vo; }
static const char *v_hold(void) { return cfg.sa_hold ? "on" : "off"; }
static const char *v_run(void) { return sweep_hold ? "on hold" : "running"; }
static void a_center(int i) { (void)i; edit(2); }
static void a_span(int i) { (void)i; edit(3); }
static void a_rbw(int i) { (void)i; cfg.sa_rbw = (uint8_t)((cfg.sa_rbw + 1) % 5); restart(); need_plot = need_side = 1; }
static void a_ref(int i) { (void)i; cfg.sa_ref += 10; if (cfg.sa_ref > 40) cfg.sa_ref = -60; need_plot = need_side = 1; }
static void a_ofs_up(int i) { (void)i; cfg.sa_ofs += 1; need_plot = need_side = 1; }
static void a_ofs_dn(int i) { (void)i; cfg.sa_ofs -= 1; need_plot = need_side = 1; }
static void a_hold(int i) { (void)i; cfg.sa_hold = !cfg.sa_hold; for (int k = 0; k < NP; k++) hold[k] = lvl[k]; need_plot = need_side = 1; }
static void a_peak(int i) {
  (void)i;
  if (!have) return;
  uint32_t f = sa_freq(peak), sp = (cfg.sa_stop - cfg.sa_start);
  set_range(f > sp / 2 ? f - sp / 2 : RF_FMIN, (f > sp / 2 ? f - sp / 2 : RF_FMIN) + sp);
}
static void a_run(int i) { (void)i; sweep_hold = !sweep_hold; need_top = need_side = 1; }
static const menu_t m_sa = {"SPECTRUM", 8, {
  {"CENTER", v_center, a_center, 0}, {"SPAN", v_span, a_span, 0}, {"RBW", v_rbw, a_rbw, 0},
  {"REF LEVEL", v_ref, a_ref, 0}, {"OFFSET +1", v_ofs, a_ofs_up, 0}, {"OFFSET -1", v_ofs, a_ofs_dn, 0},
  {"MAX HOLD", v_hold, a_hold, 0}, {"PEAK TO CENTER", 0, a_peak, 0}}};

void scr_sa_enter(void) {
  rf_sa_mode(1);
  restart(); cursor = -1;
  menu_set(&m_sa);
  (void)v_run; (void)a_run;
}
void scr_sa_leave(void) {
  rf_sa_mode(0);
  vna_restart();
  sweep_seq = 0;
}

void scr_sa_event(const event_t *e) {
  switch (e->type) {
    case EV_KEY_UP:   if (cursor < 0) cursor = peak; if (cursor + 1 < NP) cursor++; need_plot = 1; break;
    case EV_KEY_DOWN: if (cursor < 0) cursor = peak; if (cursor > 0) cursor--; need_plot = 1; break;
    case EV_KEY_PUSH: a_run(0); break;
    case EV_KEY_PUSH_LONG: if (menu_cur() != &m_sa) menu_back(0); else { cursor = -1; need_plot = 1; } break;
    case EV_TOUCH_DOWN:
    case EV_TOUCH_MOVE:
      if (e->type == EV_TOUCH_DOWN && side_touch(e->x, e->y)) return;
      if (e->x >= SIDE_X) return;
      if (e->type == EV_TOUCH_DOWN && e->y >= BOT_Y) {
        int seg = 0;
        while (seg < 3 && e->x >= bx[seg + 1] - 11) seg++;
        static const int what[4] = {0, 2, 3, 1};
        edit(what[seg]);
        return;
      }
      if (e->y >= GY - 10 && e->y < BOT_Y && e->x >= GX - 10 && e->x <= GX + GW + 10) {
        int k = (int)((e->x - GX) * (NP - 1) / (float)GW + 0.5f);
        if (k < 0) k = 0;
        if (k >= NP) k = NP - 1;
        cursor = k; need_plot = 1;
      } else if (e->type == EV_TOUCH_DOWN && e->y < GY - 4) { cursor = -1; need_plot = 1; }
      break;
    default: break;
  }
}
