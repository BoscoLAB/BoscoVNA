/*
 * BoscoVNA by DA6BOC: cable analysis (time domain reflectometry).
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 *
 * The sweep uses the low pass grid f_k = k df (k = 1..N), so that S11 can be turned into
 * the reflection along the cable:
 *   impulse  h(t) = s0 + 2 Re sum W_k S_k e^(j w_k t)        (normalised to 1 for a short at 0)
 *   step     r(t) = s0 df t + 2 Re sum W_k S_k (e^(j w_k t) - 1) / (j 2 pi k)
 * with a Hann window W_k and s0 the value at 0 Hz, extrapolated from the first two points.
 * The step response is the reflection coefficient seen at time t, which gives the impedance
 * along the cable; the peaks of the impulse response are the faults and the cable end.
 * Distance d = t c VF / 2.
 */
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include "ui.h"
#include "hw.h"

typedef struct { const char *name; float vf; } cable_t;
static const cable_t cables[] = {
  {"RG58", 0.66f}, {"RG213", 0.66f}, {"RG174", 0.66f}, {"Aircell 7", 0.83f}, {"Ecoflex 10", 0.86f},
  {"Ecoflex 15", 0.86f}, {"H155", 0.79f}, {"LMR400", 0.85f}, {"Ladder line", 0.95f}, {"Custom", 0},
};
#define NCABLES (int)(sizeof cables / sizeof cables[0])
static const uint16_t lengths[] = {10, 25, 50, 100, 200};
#define NLENGTHS 5
#define M 250                        /* distance points */
#define C0 299792458.0f

static float *const imp = (float *)(void *)scratch;          /* M values */
static float *const stp = (float *)(void *)scratch + M;      /* M values: reflection from the step response */
static int have, peak, cursor = -1;
static uint32_t sv_start, sv_stop; static uint16_t sv_points;
static float df;                     /* frequency step of the grid */

static float length_m(void) { return lengths[cfg.cable_len < NLENGTHS ? cfg.cable_len : 2]; }
static float dist(int m) { return length_m() * m / (M - 1); }

static void set_grid(void) {
  float lr = length_m() * 1.3f;                              /* unambiguous range a bit longer than shown */
  df = cfg.vf * C0 / (2.0f * lr);
  int n = (int)(1.5e9f / df);
  if (n > 401) n = 401;
  if (n < 21) n = 21;
  uint32_t f1 = (uint32_t)df;
  if (f1 < RF_FMIN) f1 = RF_FMIN;
  df = (float)f1;
  vna_set_range(f1, f1 * (uint32_t)n);
  vna_set_points(n);
  have = 0;
}

static void compute(void) {
  int n = cfg.points;
  /* value at 0 Hz: straight line through the first two points, real */
  float s0 = 2 * s11[0].re - s11[1].re;
  if (s0 > 1) s0 = 1;
  if (s0 < -1) s0 = -1;
  float wsum = 0;
  for (int k = 1; k <= n; k++) wsum += 0.5f * (1 + cosf(3.14159265f * k / (n + 1)));
  float norm = 1.0f / (1 + 2 * wsum);
  for (int m = 0; m < M; m++) {
    float t = 2.0f * dist(m) / (cfg.vf * C0);
    float w1 = 2 * 3.14159265f * df * t;
    float rc = cosf(w1), rs = sinf(w1), cr = rc, ci = rs;  /* e^(j w_k t), k = 1 */
    float hi = 0, st = 0;
    for (int k = 1; k <= n; k++) {
      float w = 0.5f * (1 + cosf(3.14159265f * k / (n + 1)));
      cf_t s = s11[k - 1];
      float pr = s.re * cr - s.im * ci, pi = s.re * ci + s.im * cr;   /* S_k e^(jwt) */
      hi += w * pr;
      /* (S_k (e - 1)) (-j) / (2 pi k): real part = imag part of S_k (e - 1) / (2 pi k) */
      float qi = pi - s.im;
      st += w * qi / (6.2831853f * k);
      float nr = cr * rc - ci * rs; ci = cr * rs + ci * rc; cr = nr;
      if ((k & 63) == 0) { float a = 1.0f / sqrtf(cr * cr + ci * ci); cr *= a; ci *= a; }
    }
    imp[m] = (s0 + 2 * hi) * norm;
    float r = s0 * df * t + 2 * st;
    if (r > 0.999f) r = 0.999f;
    if (r < -0.999f) r = -0.999f;
    stp[m] = r;
  }
  peak = 2;
  for (int m = 2; m < M; m++) if (fabsf(imp[m]) > fabsf(imp[peak])) peak = m;
  have = 1;
}

/* ---------------- drawing ---------------- */
#define GX 64
#define GY 166
#define GW 548
#define GH 260
static float zval(int m) { float r = stp[m]; return 50.0f * (1 + r) / (1 - r); }
static float gy(float v) {
  float y;
  if (cfg.tdr_view) y = GY + GH / 2 - v * (GH / 2);        /* reflection -1..1 */
  else { if (v > 200) v = 200; y = GY + GH - v / 200.0f * GH; }   /* impedance 0..200 ohm */
  if (y < GY) y = GY;
  if (y > GY + GH) y = GY + GH;
  return y;
}
static float gx(int m) { return GX + (float)GW * m / (M - 1); }

/* coax test: Z0 from the far end open and shorted */
static uint8_t z0_state;            /* 0 off, 1 waiting for OPEN, 2 waiting for SHORT, 3 result */
static float z0_val;
static cf_t *const zopen = (cf_t *)(void *)(scratch + 600);   /* 401 values */

/* cable loss on the amateur bands, from the reflection of the open or shorted far end */
static const struct { const char *n; uint32_t f; } lb[] = {
  {"160 m", 1850000}, {"80 m", 3650000}, {"40 m", 7100000}, {"20 m", 14175000}, {"15 m", 21200000},
  {"10 m", 28850000}, {"6 m", 51000000}, {"2 m", 145000000}, {"70 cm", 435000000}, {"23 cm", 1270000000},
};
static void draw_loss(void) {
  char b[32], *p;
  gfx_text(28, 164, &f_small, T->muted, AL_LEFT, "Loss of the cable (far end open or shorted)");
  float len = dist(peak);
  int row = 0;
  for (unsigned k = 0; k < sizeof lb / sizeof lb[0]; k++) {
    if (lb[k].f < cfg.start || lb[k].f > cfg.stop) continue;
    int i = (int)((float)(lb[k].f - cfg.start) * (cfg.points - 1) / (float)(cfg.stop - cfg.start) + 0.5f);
    float loss = -to_db(s11[i]) / 2;                           /* there and back: half of it */
    int x = 28 + (row / 5) * 300, y = 192 + (row % 5) * 52;
    gfx_text(x, y, &f_bold, T->text, AL_LEFT, lb[k].n);
    p = fmt_float(b, loss, 2); strapp(p, " dB");
    gfx_text(x + 90, y, &f_bold, T->accent_hi, AL_LEFT, b);
    if (len > 1) { p = fmt_float(b, loss * 100 / len, 1); strapp(p, " dB/100 m"); gfx_text(x + 90, y + 22, &f_small, T->muted, AL_LEFT, b); }
    row++;
  }
  if (!row) gfx_text(316, 300, &f_body, T->muted, AL_CENTER, "No band in this range");
}

static void card(int x, const char *k, const char *v, color_t c) {
  ui_card(x, 52, 196, 96, T->panel);
  gfx_text(x + 14, 62, &f_small, T->muted, AL_LEFT, k);
  gfx_text(x + 14, 90, &f_bold, c, AL_LEFT, v);
}

void scr_cable_draw(void *ctx) {
  (void)ctx;
  gfx_fill(0, TOP_H, SIDE_X, 480 - TOP_H, T->bg);
  char b[40], *p;
  int i = cursor >= 0 ? cursor : peak;
  if (have) {
    p = fmt_float(b, dist(peak), dist(peak) < 10 ? 2 : 1); p = strapp(p, " m  ");
    strapp(p, lang(imp[peak] > 0.15f ? "open" : imp[peak] < -0.15f ? "short" : ""));
    card(12, "Largest reflection at", b, T->accent_hi);
    p = fmt_float(b, dist(i), dist(i) < 10 ? 2 : 1); p = strapp(p, " m   ");
    if (cfg.tdr_view) { fmt_float(p, imp[i], 2); }
    else { float z = zval(i); if (z > 999) strapp(p, ">999 " CH_OHM); else { p = fmt_float(p, z, 0); strapp(p, " " CH_OHM); } }
    card(216, cursor >= 0 ? "Cursor" : "At the reflection", b, T->text);
  } else {
    card(12, "Largest reflection at", CH_ELLIPSIS, T->muted);
    card(216, "Cursor", CH_ELLIPSIS, T->muted);
  }
  if (z0_state) {                                       /* coax test running or done */
    if (z0_state == 3) { p = strapp(b, "Z0 "); p = fmt_float(p, z0_val, 1); strapp(p, " " CH_OHM); }
    else strapp(b, lang(z0_state == 1 ? "far end OPEN" CH_ELLIPSIS : "far end SHORT" CH_ELLIPSIS));
    card(420, "Coax test", b, z0_state == 3 ? T->accent_hi : T->warn);
  } else {
    const cable_t *cb = &cables[cfg.cable_type < NCABLES ? cfg.cable_type : 0];
    p = strapp(b, cb->vf > 0 ? cb->name : "VF"); p = strapp(p, "  "); fmt_float(p, cfg.vf, 2);
    card(420, "Cable, velocity factor", b, T->text);
  }

  /* chart */
  ui_card(12, 156, 608, 318, T->panel);
  if (cfg.tdr_view == 2) { draw_loss(); return; }
  for (int k = 0; k <= 10; k++) gfx_vdash(GX + GW * k / 10, GY, GH, 2, 3, T->grid2);
  if (cfg.tdr_view) {
    static const float lv[] = {1, 0.5f, 0, -0.5f, -1};
    for (int k = 0; k < 5; k++) {
      int y = (int)gy(lv[k]);
      if (k == 2) gfx_hline(GX, y, GW, T->grid2); else gfx_hdash(GX, y, GW, 2, 3, T->grid2);
      fmt_float(b, lv[k], 1); gfx_text(GX - 8, y - 9, &f_small, T->muted, AL_RIGHT, b);
    }
  } else {
    for (int v = 0; v <= 200; v += 50) {
      int y = (int)gy((float)v);
      if (v == 50) gfx_hdash(GX, y, GW, 6, 4, T->accent_hi); else gfx_hdash(GX, y, GW, 2, 3, T->grid2);
      fmt_int(b, v); gfx_text(GX - 8, y - 9, &f_small, v == 50 ? T->accent_hi : T->muted, AL_RIGHT, b);
    }
  }
  for (int k = 0; k <= 5; k++) {
    p = fmt_float(b, length_m() * k / 5, 0); strapp(p, k == 5 ? " m" : "");
    gfx_text(GX + GW * k / 5, GY + GH + 6, &f_small, T->faint, k == 0 ? AL_LEFT : k == 5 ? AL_RIGHT : AL_CENTER, b);
  }
  gfx_text(GX + 4, GY + 4, &f_small, T->muted, AL_LEFT, cfg.tdr_view ? "Reflection (impulse)" : "Impedance (step), " CH_OHM);
  if (!have) { gfx_text(GX + GW / 2, GY + GH / 2 - 10, &f_body, T->muted, AL_CENTER, "Measuring" CH_ELLIPSIS); return; }
  int y0 = gfx_clip_y0() - 4, y1 = gfx_clip_y1() + 4;
  float xp = gx(0), yp = gy(cfg.tdr_view ? imp[0] : zval(0));
  for (int m = 1; m < M; m++) {
    float xn = gx(m), yn = gy(cfg.tdr_view ? imp[m] : zval(m));
    if (!((yp < y0 && yn < y0) || (yp > y1 && yn > y1))) gfx_line2(xp, yp, xn, yn, T->trace[0]);
    xp = xn; yp = yn;
  }
  int mx = (int)gx(i);
  gfx_vdash(mx, GY, GH, 4, 3, T->muted);
  float my = gy(cfg.tdr_view ? imp[i] : zval(i));
  gfx_disc(mx, (int)my, 6, T->marker);
  gfx_disc(mx, (int)my, 4, T->accent_hi);
}

/* ---------------- menu ---------------- */
static char vb[3][28];
static const char *v_type(void) {
  const cable_t *cb = &cables[cfg.cable_type < NCABLES ? cfg.cable_type : 0];
  char *p = strapp(vb[0], cb->name); p = strapp(p, "  "); fmt_float(p, cfg.vf, 2);
  return vb[0];
}
static const char *v_len(void) { char *p = strapp(vb[1], lang("0 to ")); p = fmt_int(p, (int32_t)length_m()); strapp(p, " m"); return vb[1]; }
static const char *v_view(void) { return cfg.tdr_view == 2 ? "loss" : cfg.tdr_view ? "reflection" : "impedance"; }
static const char *v_vf(void) { fmt_float(vb[2], cfg.vf, 2); return vb[2]; }
static const char *v_hold(void) { return sweep_hold ? "on hold" : "running"; }
static const char *v_cal(void) {
  int s = vna_cal_state();
  return s == 1 ? "exact" : s == 2 ? "interpolated" : s == 3 ? "not for this range" : "not calibrated";
}
static void a_type(int i) {
  (void)i;
  cfg.cable_type = (uint8_t)((cfg.cable_type + 1) % NCABLES);
  if (cables[cfg.cable_type].vf > 0) cfg.vf = cables[cfg.cable_type].vf;
  set_grid(); need_plot = need_side = 1;
}
static void vf_step(float d) {
  cfg.vf += d;
  if (cfg.vf < 0.40f) cfg.vf = 0.40f;
  if (cfg.vf > 1.00f) cfg.vf = 1.00f;
  cfg.cable_type = NCABLES - 1;                               /* custom */
  set_grid(); need_plot = need_side = 1;
}
static void a_vfup(int i) { (void)i; vf_step(0.01f); }
static void a_vfdn(int i) { (void)i; vf_step(-0.01f); }
static void a_len(int i) { (void)i; cfg.cable_len = (uint8_t)((cfg.cable_len + 1) % NLENGTHS); set_grid(); cursor = -1; need_plot = need_side = 1; }
static void a_view(int i) { (void)i; cfg.tdr_view = (uint8_t)((cfg.tdr_view + 1) % 3); need_plot = need_side = 1; }
static const char *v_z0(void) { return z0_state == 0 ? "start: far end open" : z0_state == 3 ? "again" : "running"; }
static void a_z0(int i) { (void)i; z0_state = 1; ui_status("Far end OPEN, wait one sweep"); need_plot = need_side = 1; }
static const menu_t m_vf;
static void a_vfmenu(int i) { (void)i; menu_push(&m_vf); }
static void a_reallen(int i) {
  (void)i;
  static const char *const u[4] = {"km", "m", "cm", "mm"};
  static const int8_t pw[4] = {6, 3, 1, 0};
  uint32_t mm;
  if (!have) { ui_status("Measure first"); return; }
  if (!keypad_value("REAL LENGTH", u, pw, &mm) || mm < 100) return;
  float d = dist(peak);                                       /* measured with the present VF */
  if (d < 0.1f) return;
  float vf = cfg.vf * (mm / 1000.0f) / d;
  if (vf < 0.4f || vf > 1.0f) { ui_status("Length does not fit the measurement"); return; }
  cfg.vf = vf; cfg.cable_type = NCABLES - 1;
  set_grid(); ui_status("VF set from the real length");
  need_full = 1;
}
static const menu_t m_vf = {"VF", 3, {
  {"VF +", v_vf, a_vfup, 0}, {"VF -", v_vf, a_vfdn, 0}, {"FROM REAL LENGTH", 0, a_reallen, 0}}};
static void a_cal(int i) { (void)i; if (cal_wizard(1)) ui_status("Calibrated for this range"); have = 0; need_full = 1; }
static void a_hold(int i) { (void)i; sweep_hold = !sweep_hold; need_top = need_side = 1; }
static const menu_t m_cable = {"CABLE", 7, {
  {"CABLE TYPE", v_type, a_type, 0}, {"VF", v_vf, a_vfmenu, 0}, {"LENGTH", v_len, a_len, 0},
  {"VIEW", v_view, a_view, 0}, {"Z0 TEST", v_z0, a_z0, 0}, {"CALIBRATE", v_cal, a_cal, 0},
  {"RUN / HOLD", v_hold, a_hold, 0}}};

void scr_cable_enter(void) {
  sv_start = cfg.start; sv_stop = cfg.stop; sv_points = cfg.points;
  vna_s11_only = 1; cursor = -1;
  set_grid();
  menu_set(&m_cable);
}
void scr_cable_leave(void) {
  vna_s11_only = 0;
  vna_set_range(sv_start, sv_stop);
  vna_set_points(sv_points);
}
static int cmp_f(const void *a, const void *b) { float d = *(const float *)a - *(const float *)b; return d < 0 ? -1 : d > 0; }
void scr_cable_sweep_done(void) {
  compute();
  if (z0_state == 1) { memcpy(zopen, s11, sizeof(cf_t) * (size_t)cfg.points); z0_state = 2; ui_status("Now short the far end"); }
  else if (z0_state == 2) {
    /* Z0 = sqrt(Z open x Z short) at every point; the median of the usable ones */
    float *v = (float *)(void *)(scratch + 1500);            /* up to 401 values */
    int n = 0;
    for (int i = 0; i < cfg.points; i++) {
      cf_t zo = to_z(zopen[i]), zs = to_z(s11[i]);
      float ao = c_abs(zo), as = c_abs(zs);
      if (ao < 2 || as < 2 || ao > 5000 || as > 5000) continue;
      v[n++] = sqrtf(ao * as);                              /* |sqrt(zo zs)| */
    }
    if (n < 5) { ui_status("Coax test failed, check the cable"); z0_state = 0; return; }
    qsort(v, (size_t)n, sizeof(float), cmp_f);
    z0_val = v[n / 2]; z0_state = 3;
  }
}

void scr_cable_event(const event_t *e) {
  switch (e->type) {
    case EV_KEY_UP:   if (cursor < 0) cursor = peak; if (cursor + 1 < M) cursor++; need_plot = 1; break;
    case EV_KEY_DOWN: if (cursor < 0) cursor = peak; if (cursor > 0) cursor--; need_plot = 1; break;
    case EV_KEY_PUSH: a_hold(0); break;
    case EV_KEY_PUSH_LONG: if (menu_cur() == &m_vf) menu_back(0); else { cursor = -1; need_plot = 1; } break;
    case EV_TOUCH_DOWN:
    case EV_TOUCH_MOVE:
      if (e->type == EV_TOUCH_DOWN && side_touch(e->x, e->y)) return;
      if (e->x >= SIDE_X) return;
      if (e->y >= GY - 10 && e->x >= GX - 10 && e->x <= GX + GW + 10) {
        int m = (int)((e->x - GX) * (M - 1) / (float)GW + 0.5f);
        if (m < 0) m = 0;
        if (m >= M) m = M - 1;
        cursor = m; need_plot = 1;
      } else if (e->type == EV_TOUCH_DOWN && e->y < GY - 10 && e->x < 210) { cursor = -1; need_plot = 1; }
      break;
    default: break;
  }
}
