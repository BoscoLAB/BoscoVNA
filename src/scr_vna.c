/*
 * BoscoVNA by DA6BOC: the VNA screen (charts, traces, marker, stimulus).
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#include <string.h>
#include <math.h>
#include "ui.h"
#include "hw.h"

#define NGX 10
#define NGY 8
#define CHIP_H 26
static const char *fmt_names[FMT_COUNT] = {"LogMag", "Phase", "SWR", "Smith", "R+jX", "|Z|"};
static const char *fmt_units[FMT_COUNT] = {"dB", CH_DEG, "", "", CH_OHM, CH_OHM};

/* ---------------- values ---------------- */
/* a point as shown: optionally smoothed over 3, 5 or 9 neighbours */
static cf_t sample(const trace_t *t, int i) {
  const cf_t *d = t->ch == CH_S21 ? s21 : s11;
  int w = (cfg.filt >> 4) & 3;
  if (!w) return d[i];
  int h = w == 1 ? 1 : w == 2 ? 2 : 4, n = vna_valid_points(t->ch), a = i - h, b = i + h;
  if (a < 0) a = 0;
  if (b > n - 1) b = n - 1;
  if (b < a) return d[i];
  float re = 0, im = 0;
  for (int k = a; k <= b; k++) { re += d[k].re; im += d[k].im; }
  float q = 1.0f / (float)(b - a + 1);
  cf_t r = {re * q, im * q};
  return r;
}
static float tval(const trace_t *t, int i, int second) {
  cf_t z = sample(t, i);
  switch (t->fmt) {
    case FMT_LOGMAG: return to_db(z);
    case FMT_PHASE:  return to_phase(z);
    case FMT_SWR:    return to_swr(z);
    case FMT_RX:     { cf_t r = to_z(z); return second ? r.im : r.re; }
    case FMT_Z:      return c_abs(to_z(z));
    default:         return 0;
  }
}
static int ref_div(int fmt) { return fmt == FMT_LOGMAG ? 0 : (fmt == FMT_PHASE || fmt == FMT_RX) ? NGY / 2 : NGY; }

static void scale_defaults(trace_t *t) {
  switch (t->fmt) {
    case FMT_LOGMAG: t->scale = 10; t->ref = 0; break;
    case FMT_PHASE:  t->scale = 45; t->ref = 0; break;
    case FMT_SWR:    t->scale = 1;  t->ref = 1; break;
    case FMT_RX:     t->scale = 25; t->ref = 0; t->autoscale = 1; break;
    case FMT_Z:      t->scale = 25; t->ref = 0; t->autoscale = 1; break;
    default: break;
  }
}
static float nice(float v) {
  if (v <= 0) return 1;
  float e = powf(10.0f, floorf(log10f(v))), m = v / e;
  return (m <= 1 ? 1 : m <= 2 ? 2 : m <= 5 ? 5 : 10) * e;
}
static void autoscale(trace_t *t) {
  float lo = 1e30f, hi = -1e30f;
  for (int i = 0; i < cfg.points; i++) {
    for (int s = 0; s < (t->fmt == FMT_RX ? 2 : 1); s++) {
      float v = tval(t, i, s);
      if (v > 900 || v < -900) continue;
      if (v < lo) lo = v;
      if (v > hi) hi = v;
    }
  }
  if (lo > hi) return;
  int rd = ref_div(t->fmt);
  if (rd == NGY / 2) {
    float a = fabsf(hi) > fabsf(lo) ? fabsf(hi) : fabsf(lo);
    t->scale = nice(a * 1.1f / (NGY / 2)); t->ref = 0;
  } else if (rd == 0) {
    t->scale = nice((hi - lo) * 1.1f / NGY + 1e-6f); t->ref = ceilf(hi / t->scale) * t->scale;
  } else {
    if (t->fmt == FMT_SWR) lo = 1;
    t->scale = nice((hi - lo) * 1.1f / NGY + 1e-6f); t->ref = floorf(lo / t->scale) * t->scale;
  }
}

/* ---------------- geometry ---------------- */
typedef struct { int rx, ry, rw, rh;      /* rectangular chart */
                 int sx, sy, sr;          /* Smith centre and radius */
                 int has_rect, has_smith; } geo_t;
static geo_t G;
static void geometry(void) {
  int rect = 0, smith = 0;
  for (int t = 0; t < NTRACES; t++) if (cfg.tr[t].on) { if (cfg.tr[t].fmt == FMT_SMITH) smith = 1; else rect = 1; }
  G.has_rect = rect; G.has_smith = smith;
  int top = PLOT_Y + CHIP_H + 12 + (((cfg.mk_on >> cfg.mk_act) & 1) ? 26 : 0), bottom = BOT_Y - 24;  /* room for the marker line */
  int right = PLOT_X + PLOT_W;
  if (smith) {
    int sw = rect ? 236 : PLOT_W;
    G.sr = ((sw - 24) < (bottom - top + 14) ? (sw - 24) : (bottom - top + 14)) / 2;
    G.sx = right - sw / 2;
    G.sy = (top + bottom + 10) / 2;
    right -= sw;
  }
  G.rx = PLOT_X + 52; G.ry = top; G.rw = right - G.rx - 12; G.rh = bottom - top;
  G.rh -= G.rh % NGY;
  G.rw -= G.rw % NGX;
}
static float px_x(int i) { return G.rx + (float)G.rw * i / (cfg.points - 1); }
static float px_y(const trace_t *t, float v) {
  float y = G.ry + (ref_div(t->fmt) - (v - t->ref) / t->scale) * (G.rh / NGY);
  if (y < G.ry - 2) y = G.ry - 2;
  if (y > G.ry + G.rh + 2) y = G.ry + G.rh + 2;
  return y;
}
static void smith_xy(cf_t g, float *x, float *y) {
  float m = c_abs(g);
  if (m > 1.05f) { g.re *= 1.05f / m; g.im *= 1.05f / m; }
  *x = G.sx + g.re * G.sr; *y = G.sy - g.im * G.sr;
}

/* screen positions of all points, computed once per redraw (1/4 pixel units) */
static int16_t (*const cache)[MAX_POINTS][2] = (int16_t (*)[MAX_POINTS][2])(void *)scratch;
static int nvalid[2];
static int16_t q4(float v) { v *= 4; if (v > 30000) v = 30000; if (v < -30000) v = -30000; return (int16_t)v; }
void scr_vna_prepare(void) {
  geometry();
  nvalid[0] = vna_valid_points(CH_S11); nvalid[1] = vna_valid_points(CH_S21);
  for (int t = 0; t < NTRACES; t++) {
    const trace_t *tr = &cfg.tr[t];
    if (!tr->on) continue;
    int n = nvalid[tr->ch];
    for (int i = 0; i < n; i++) {
      if (tr->fmt == FMT_SMITH) { float x, y; smith_xy(sample(tr, i), &x, &y); cache[t][i][0] = q4(x); cache[t][i][1] = q4(y); }
      else if (tr->fmt == FMT_RX) {
        cf_t z = to_z(sample(tr, i));
        cache[t][i][0] = q4(px_y(tr, z.re)); cache[t][i][1] = q4(px_y(tr, z.im));
      } else cache[t][i][0] = q4(px_y(tr, tval(tr, i, 0)));
    }
  }
}
#define CX(t, i) (cache[t][i][0] * 0.25f)
#define CY(t, i, s) (cache[t][i][s] * 0.25f)
#define MK_ON(m) ((cfg.mk_on >> (m)) & 1)

/* ---------------- drawing ---------------- */
static void chips(void) {
  int x = PLOT_X + 10, y = PLOT_Y + 8;
  for (int t = 0; t < NTRACES; t++) {
    const trace_t *tr = &cfg.tr[t];
    char b[32], *p = b;
    *p++ = (char)('1' + t); *p++ = ' ';
    if (tr->on) { p = strapp(p, tr->ch == CH_S21 ? "S21 " : "S11 "); p = strapp(p, fmt_names[tr->fmt]); }
    else p = strapp(p, lang("off"));
    int w = gfx_text_width(&f_small, b) + 30;
    color_t c = T->trace[t];
    gfx_round(x, y, w, CHIP_H, 13, t == cfg.active ? T->panel2 : T->bg);
    if (t == cfg.active) gfx_frame(x + 10, y + CHIP_H - 2, w - 20, 2, 1, c);
    gfx_disc(x + 12, y + CHIP_H / 2, 4, tr->on ? c : T->faint);
    gfx_text(x + 22, y + 4, &f_small, tr->on ? T->text : T->faint, AL_LEFT, b);
    x += w + 6;
  }
}

static void rect_chart(void) {
  for (int i = 0; i <= NGX; i++) {
    int x = G.rx + G.rw * i / NGX;
    if (i == 0 || i == NGX) gfx_vline(x, G.ry, G.rh + 1, T->grid2); else gfx_vdash(x, G.ry, G.rh, 2, 3, T->grid2);
  }
  for (int j = 0; j <= NGY; j++) {
    int y = G.ry + G.rh * j / NGY;
    if (j == 0 || j == NGY) gfx_hline(G.rx, y, G.rw + 1, T->grid2); else gfx_hdash(G.rx, y, G.rw, 2, 3, T->grid2);
  }
  /* y labels of the active trace (or the first rectangular one) */
  int at = cfg.active;
  if (!cfg.tr[at].on || cfg.tr[at].fmt == FMT_SMITH)
    for (int t = 0; t < NTRACES; t++) if (cfg.tr[t].on && cfg.tr[t].fmt != FMT_SMITH) { at = t; break; }
  const trace_t *ta = &cfg.tr[at];
  if (ta->on && ta->fmt != FMT_SMITH) {
    for (int j = 0; j <= NGY; j += 2) {
      float v = ta->ref + (ref_div(ta->fmt) - j) * ta->scale;
      char b[16];
      fmt_float(b, v, ta->scale < 0.1f ? 2 : ta->scale < 1 ? 1 : 0);
      gfx_text(G.rx - 6, G.ry + G.rh * j / NGY - 9, &f_small, T->trace[at], AL_RIGHT, b);
    }
  }
  /* frequency labels */
  char b[24];
  fmt_freq(b, cfg.start, 3); gfx_text(G.rx, G.ry + G.rh + 4, &f_small, T->muted, AL_LEFT, b);
  fmt_freq(b, cfg.start + (cfg.stop - cfg.start) / 2, 3); gfx_text(G.rx + G.rw / 2, G.ry + G.rh + 4, &f_small, T->muted, AL_CENTER, b);
  fmt_freq(b, cfg.stop, 3); gfx_text(G.rx + G.rw, G.ry + G.rh + 4, &f_small, T->muted, AL_RIGHT, b);
  /* live sweep position */
  if (sweep_seq && !sweep_hold && sweep_pos > 0 && sweep_pos < cfg.points) gfx_vline((int)px_x(sweep_pos), G.ry, G.rh, T->grid2);
  /* markers: dashed lines */
  for (int m = 0; m < NMARKERS; m++) if (MK_ON(m)) gfx_vdash((int)px_x(cfg.mk[m]), G.ry, G.rh, 4, 3, m == cfg.mk_act ? T->muted : T->grid2);
  /* traces, active one last */
  for (int k = 0; k < NTRACES; k++) {
    int t = (cfg.active + 1 + k) % NTRACES;
    const trace_t *tr = &cfg.tr[t];
    if (!tr->on || tr->fmt == FMT_SMITH) continue;
    int n = nvalid[tr->ch];
    int y0 = gfx_clip_y0() - 4, y1 = gfx_clip_y1() + 4;
    for (int s2 = 0; s2 < (tr->fmt == FMT_RX ? 2 : 1); s2++) {
      color_t c = T->trace[t];
      if (s2) c = (color_t)(((c >> 1) & 0x7BEF) + ((T->text >> 1) & 0x7BEF));   /* X lighter than R */
      if (n < 2) continue;
      int qy0 = y0 * 4, qy1 = y1 * 4, qp = cache[t][0][s2];
      for (int i = 1; i < n; i++) {
        int qn = cache[t][i][s2];
        if (!((qp < qy0 && qn < qy0) || (qp > qy1 && qn > qy1))) gfx_line2(px_x(i - 1), qp * 0.25f, px_x(i), qn * 0.25f, c);
        qp = qn;
      }
    }
    for (int m = 0; m < NMARKERS; m++) {
      if (!MK_ON(m) || cfg.mk[m] >= n) continue;
      float mx = px_x(cfg.mk[m]), my = CY(t, cfg.mk[m], 0);
      gfx_tri((int)mx, (int)my - 9, 6, 1, m == cfg.mk_act ? T->marker : T->trace[t]);
      if (t == cfg.active) {
        char b[2] = {(char)('1' + m), 0};
        int ly = (int)my - 22;
        if (ly < G.ry + 2) ly = G.ry + 2;
        gfx_text((int)mx + 9, ly, &f_small, m == cfg.mk_act ? T->marker : T->muted, AL_LEFT, b);
      }
    }
  }
}

static void smith_chart(void) {
  float cxp = G.sx, cyp = G.sy, R = G.sr;
  gfx_circle(cxp, cyp, R, T->grid2);
  gfx_hline((int)(cxp - R), (int)cyp, (int)(2 * R), T->grid);
  static const float rs[] = {0.2f, 0.5f, 1.0f, 2.0f, 5.0f};
  for (int i = 0; i < 5; i++) {                 /* constant resistance circles */
    float r = rs[i];
    gfx_circle(cxp + R * r / (1 + r), cyp, R / (1 + r), i == 2 ? T->grid2 : T->grid);
  }
  /* constant reactance arcs: unit chart points, computed once */
  static int16_t arc[10][41][2];                /* Q13 */
  static uint8_t arc_ok;
  if (!arc_ok) {
    static const float xs[] = {0.2f, 0.5f, 1.0f, 2.0f, 5.0f};
    for (int i = 0; i < 10; i++) {
      float xv = xs[i >> 1] * ((i & 1) ? 1 : -1);
      for (int k = 0; k <= 40; k++) {
        float r = k == 40 ? 1000.0f : tanf(k * 0.0384f);   /* r from 0 to large */
        cf_t num = {r - 1, xv}, den = {r + 1, xv};
        float d = den.re * den.re + den.im * den.im;
        arc[i][k][0] = (int16_t)(8192.0f * (num.re * den.re + num.im * den.im) / d);
        arc[i][k][1] = (int16_t)(8192.0f * (num.im * den.re - num.re * den.im) / d);
      }
    }
    arc_ok = 1;
  }
  float q = R / 8192.0f;
  for (int i = 0; i < 10; i++) {
    color_t c = (i >> 1) == 2 ? T->grid2 : T->grid;
    float lx = cxp + arc[i][0][0] * q, ly = cyp - arc[i][0][1] * q;
    for (int k = 1; k <= 40; k++) {
      float x = cxp + arc[i][k][0] * q, y = cyp - arc[i][k][1] * q;
      if (!((ly < gfx_clip_y0() - 2 && y < gfx_clip_y0() - 2) || (ly > gfx_clip_y1() + 2 && y > gfx_clip_y1() + 2))) gfx_line(lx, ly, x, y, c);
      lx = x; ly = y;
    }
  }
  gfx_circle(cxp, cyp, R / 3, HEX(0x6B5418));                /* SWR 2 */
  gfx_text((int)(cxp + R), (int)(cyp + 4), &f_small, T->faint, AL_RIGHT, CH_OHM);
  for (int k = 0; k < NTRACES; k++) {
    int t = (cfg.active + 1 + k) % NTRACES;
    const trace_t *tr = &cfg.tr[t];
    if (!tr->on || tr->fmt != FMT_SMITH) continue;
    int n = nvalid[tr->ch];
    if (n < 2) continue;
    int qy0 = (gfx_clip_y0() - 4) * 4, qy1 = (gfx_clip_y1() + 4) * 4, qp = cache[t][0][1];
    for (int i = 1; i < n; i++) {
      int qn = cache[t][i][1];
      if (!((qp < qy0 && qn < qy0) || (qp > qy1 && qn > qy1))) gfx_line2(CX(t, i - 1), qp * 0.25f, CX(t, i), qn * 0.25f, T->trace[t]);
      qp = qn;
    }
    for (int m = 0; m < NMARKERS; m++) {
      if (!MK_ON(m) || cfg.mk[m] >= n) continue;
      int mx = (int)CX(t, cfg.mk[m]), my = (int)CY(t, cfg.mk[m], 1), act = m == cfg.mk_act;
      gfx_disc(mx, my, act ? 6 : 4, T->marker);
      gfx_disc(mx, my, act ? 4 : 2, T->trace[t]);
    }
  }
}

static char *value_text(char *b, const trace_t *tr, int i) {
  cf_t z = sample(tr, i);
  switch (tr->fmt) {
    case FMT_LOGMAG: b = fmt_float(b, to_db(z), 2); return strapp(b, " dB");
    case FMT_PHASE:  b = fmt_float(b, to_phase(z), 1); return strapp(b, CH_DEG);
    case FMT_SWR:    b = strapp(b, "SWR "); { float s = to_swr(z); return s > 99 ? strapp(b, ">99") : fmt_float(b, s, 2); }
    case FMT_Z:      b = fmt_float(b, c_abs(to_z(z)), 1); return strapp(b, " " CH_OHM);
    default: {
      cf_t r = to_z(z);
      b = fmt_float(b, r.re, 1);
      b = strapp(b, r.im < 0 ? " - j" : " + j");
      b = fmt_float(b, fabsf(r.im), 1);
      return strapp(b, " " CH_OHM);
    }
  }
}

/* difference to marker 1 for the scalar formats */
static char *delta_text(char *b, const trace_t *tr, int i, int r) {
  cf_t z = sample(tr, i), zr = sample(tr, r);
  float d;
  const char *u;
  int dec = 2;
  switch (tr->fmt) {
    case FMT_LOGMAG: d = to_db(z) - to_db(zr); u = " dB"; break;
    case FMT_PHASE:  d = to_phase(z) - to_phase(zr); if (d > 180) d -= 360; if (d < -180) d += 360; u = CH_DEG; dec = 1; break;
    case FMT_SWR:    d = to_swr(z) - to_swr(zr); u = ""; break;
    case FMT_Z:      d = c_abs(to_z(z)) - c_abs(to_z(zr)); u = " " CH_OHM; dec = 1; break;
    default: return value_text(b, tr, i);
  }
  b = strapp(b, CH_DELTA " ");
  if (d >= 0) *b++ = '+';
  b = fmt_float(b, d, dec);
  return strapp(b, u);
}

/* marker readout: one line between the trace chips and the chart, so it never covers a trace */
static void marker_box(void) {
  int m = cfg.mk_act, idx = cfg.mk[m];
  if (!MK_ON(m) || idx >= cfg.points) return;
  int delta = cfg.mk_delta && m != 0 && MK_ON(0);
  int x = PLOT_X + 12, y = PLOT_Y + CHIP_H + 12, right = PLOT_X + PLOT_W - 8;
  char b[40], *p = b;
  *p++ = 'M'; *p++ = (char)('1' + m); *p++ = ' '; *p = 0;
  x += gfx_text(x, y, &f_small, T->accent_hi, AL_LEFT, b);
  p = b;
  if (delta) {
    int32_t df = (int32_t)vna_freq(idx) - (int32_t)vna_freq(cfg.mk[0]);
    p = strapp(p, CH_DELTA);
    *p++ = df < 0 ? '-' : '+';
    fmt_freq(p, (uint32_t)(df < 0 ? -df : df), 4);
  } else fmt_freq(p, vna_freq(idx), 4);
  x += gfx_text(x, y, &f_small, T->text, AL_LEFT, b) + 16;
  for (int t = 0; t < NTRACES; t++) {
    const trace_t *tr = &cfg.tr[t];
    if (!tr->on || idx >= nvalid[tr->ch]) continue;
    if (delta) delta_text(b, tr, idx, cfg.mk[0]); else value_text(b, tr, idx);
    int w = gfx_text_width(&f_small, b);
    if (x + 12 + w > right) break;
    gfx_disc(x + 4, y + 9, 4, T->trace[t]);
    x += 12 + gfx_text(x + 12, y, &f_small, T->text, AL_LEFT, b) + 14;
  }
  gfx_hline(PLOT_X + 10, y + 22, PLOT_W - 20, T->line);
}

void scr_vna_draw_plot(void *ctx) {
  (void)ctx;
  geometry();
  gfx_fill(PLOT_X, PLOT_Y, PLOT_W, PLOT_H, T->bg);
  chips();
  if (G.has_rect) rect_chart();
  if (G.has_smith) smith_chart();
  if (!G.has_rect && !G.has_smith) gfx_text(PLOT_X + PLOT_W / 2, PLOT_Y + PLOT_H / 2, &f_body, T->muted, AL_CENTER, "All traces off");
  marker_box();
  if (!sweep_seq && nvalid[0] < 2) gfx_text(PLOT_X + PLOT_W / 2, PLOT_Y + PLOT_H / 2 + 30, &f_body, T->muted, AL_CENTER, "Measuring" CH_ELLIPSIS);
}

/* ---------------- bottom bar ---------------- */
static const char *speed_names[3] = {"Fast", "Normal", "Precise"};
static int16_t bot_x[5] = {12, 168, 324, 480, 632};
void scr_vna_bottom(void *ctx) {
  (void)ctx;
  gfx_fill(0, BOT_Y, SIDE_X, BOT_H, T->panel);
  gfx_hline(0, BOT_Y, SIDE_X, T->line);
  int pw = sweep_pos * SIDE_X / (cfg.points ? cfg.points : 1);
  gfx_fill(0, BOT_Y, pw, 2, T->accent_hi);
  static const char *lab[4] = {"START", "CENTER", "SPAN", "STOP"};
  uint32_t v[4] = {cfg.start, cfg.start + (cfg.stop - cfg.start) / 2, cfg.stop - cfg.start, cfg.stop};
  int x = 12;
  for (int i = 0; i < 4; i++) {
    bot_x[i] = (int16_t)x;
    x += gfx_text(x, BOT_Y + 9, &f_small, T->faint, AL_LEFT, lab[i]) + 6;
    char b[20]; fmt_freq(b, v[i], 6);
    char *sp = strchr(b, ' '), *d = strchr(b, '.');      /* drop trailing zeros: 25.500 MHz -> 25.5 MHz */
    if (d && sp) { char *e = sp; while (e[-1] == '0') e--; if (e[-1] == '.') e--; memmove(e, sp, strlen(sp) + 1); }
    x += gfx_text(x, BOT_Y + 9, &f_small, T->text, AL_LEFT, b) + 20;
  }
  bot_x[4] = (int16_t)x;
  if (sweep_ms) {                                        /* how long one sweep takes */
    char b[16], *p = fmt_float(b, sweep_ms / 1000.0f, 1); strapp(p, " s");
    gfx_text(SIDE_X - 10, BOT_Y + 9, &f_small, T->faint, AL_RIGHT, b);
  }
}

/* ---------------- menus ---------------- */
static char vbuf[8][32];
static const char *v_trace(void) { char *p = vbuf[0]; *p++ = (char)('1' + cfg.active); *p++ = ' '; strapp(p, lang(cfg.tr[cfg.active].on ? "on" : "off")); return vbuf[0]; }
static const char *v_format(void) { return fmt_names[cfg.tr[cfg.active].fmt]; }
static const char *v_channel(void) { return cfg.tr[cfg.active].ch == CH_S21 ? "S21  PORT 2" : "S11  PORT 1"; }
static const char *v_scale(void) {
  trace_t *t = &cfg.tr[cfg.active];
  if (t->fmt == FMT_SMITH) return "-";
  char *p = fmt_float(vbuf[1], t->scale, t->scale < 1 ? 2 : 0);
  p = strapp(p, " "); p = strapp(p, fmt_units[t->fmt]); p = strapp(p, "/div");
  if (t->autoscale) strapp(p, " A");
  return vbuf[1];
}
static const char *v_marker(void) {
  if (!MK_ON(cfg.mk_act)) return "off";
  char *p = vbuf[2]; *p++ = 'M'; *p++ = (char)('1' + cfg.mk_act); *p++ = ' ';
  fmt_freq(p, vna_freq(marker_idx()), 3); return vbuf[2];
}
static const char *v_stim(void) {
  /* "1.0 > 50.0 MHz": the start without its unit when both share one */
  char a[16], *p = fmt_freq(a, cfg.start, 1), *e = fmt_freq(vbuf[3] + 16, cfg.stop, 1);
  (void)e;
  const char *ua = strchr(a, ' '), *ub = strchr(vbuf[3] + 16, ' ');
  if (ua && ub && !strcmp(ua, ub)) *(char *)ua = 0;
  (void)p;
  char tmp[16]; strcpy(tmp, vbuf[3] + 16);
  p = strapp(vbuf[3], a); p = strapp(p, " " CH_RIGHT " "); strapp(p, tmp);
  return vbuf[3];
}
static const char *v_run(void) { return sweep_hold ? "on hold" : "running"; }
static const char *v_points(void) { fmt_int(vbuf[4], cfg.points); return vbuf[4]; }
static const char *v_speed(void) { return speed_names[cfg.speed % 3]; }
static const char *v_auto(void) { return cfg.tr[cfg.active].autoscale ? "on" : "off"; }
static const char *v_delta(void) { return cfg.mk_delta ? "to M1, on" : "off"; }

static void redraw_all(void) { need_plot = need_side = need_bottom = 1; }

static const menu_t m_trace, m_format, m_scale, m_marker, m_stim;
static void a_push_trace(int i)  { (void)i; menu_push(&m_trace); }
static void a_push_format(int i) { (void)i; menu_push(&m_format); }
static void a_push_scale(int i)  { (void)i; menu_push(&m_scale); }
static void a_push_marker(int i) { (void)i; menu_push(&m_marker); }
static void a_push_stim(int i)   { (void)i; menu_push(&m_stim); }
static void a_channel(int i) {
  (void)i; trace_t *t = &cfg.tr[cfg.active];
  t->ch = t->ch == CH_S11 ? CH_S21 : CH_S11;
  if (t->ch == CH_S21 && (t->fmt == FMT_SMITH || t->fmt == FMT_SWR || t->fmt == FMT_RX || t->fmt == FMT_Z)) { t->fmt = FMT_LOGMAG; scale_defaults(t); }
  sweep_pos = 0; redraw_all();
}
static void a_run(int i) { (void)i; sweep_hold = !sweep_hold; need_top = 1; redraw_all(); }

static const menu_t m_main = {"VNA", 7, {
  {"TRACE", v_trace, a_push_trace, 0}, {"FORMAT", v_format, a_push_format, 0}, {"CHANNEL", v_channel, a_channel, 0},
  {"SCALE", v_scale, a_push_scale, 0}, {"MARKER", v_marker, a_push_marker, 0}, {"STIMULUS", v_stim, a_push_stim, 0},
  {"RUN / HOLD", v_run, a_run, 0}}};

/* trace menu */
static char tlab[4][24];
static const char *v_t(int t) {
  const trace_t *tr = &cfg.tr[t];
  char *p = tlab[t];
  if (!tr->on) { strapp(p, lang("off")); return tlab[t]; }
  p = strapp(p, tr->ch == CH_S21 ? "S21 " : "S11 "); strapp(p, fmt_names[tr->fmt]);
  return tlab[t];
}
static const char *v_t0(void) { return v_t(0); }
static const char *v_t1(void) { return v_t(1); }
static const char *v_t2(void) { return v_t(2); }
static const char *v_t3(void) { return v_t(3); }
static void a_sel(int i) {
  if (cfg.active == i) cfg.tr[i].on = !cfg.tr[i].on;     /* second tap switches it on or off */
  else { cfg.active = (uint8_t)i; if (!cfg.tr[i].on) cfg.tr[i].on = 1; }
  sweep_pos = 0; redraw_all();
}
static const menu_t m_trace = {"TRACE", 4, {
  {"TRACE 1", v_t0, a_sel, 0}, {"TRACE 2", v_t1, a_sel, 0}, {"TRACE 3", v_t2, a_sel, 0}, {"TRACE 4", v_t3, a_sel, 0}}};

/* format menu */
static void a_fmt(int i) {
  trace_t *t = &cfg.tr[cfg.active];
  t->fmt = (uint8_t)i; t->on = 1; t->autoscale = 0;
  if (t->ch == CH_S21 && i != FMT_LOGMAG && i != FMT_PHASE) t->ch = CH_S11;
  scale_defaults(t);
  menu_back(0); redraw_all();
}
static const menu_t m_format = {"FORMAT", 6, {
  {"LogMag", 0, a_fmt, 0}, {"Phase", 0, a_fmt, 0}, {"SWR", 0, a_fmt, 0},
  {"Smith", 0, a_fmt, 0}, {"R + jX", 0, a_fmt, 0}, {"|Z|", 0, a_fmt, 0}}};

/* scale menu */
static void a_auto(int i) { (void)i; trace_t *t = &cfg.tr[cfg.active]; t->autoscale = !t->autoscale; if (t->autoscale) autoscale(t); redraw_all(); }
static float step125(float v, int up) {
  float e = powf(10.0f, floorf(log10f(v) + 1e-4f)), m = v / e;
  if (up) return (m < 1.5f ? 2 : m < 3.5f ? 5 : 10) * e;
  return (m > 7 ? 5 : m > 3 ? 2 : m > 1.5f ? 1 : 0.5f) * e;
}
static void a_sc_up(int i)  { (void)i; trace_t *t = &cfg.tr[cfg.active]; t->autoscale = 0; t->scale = step125(t->scale, 1); redraw_all(); }
static void a_sc_dn(int i)  { (void)i; trace_t *t = &cfg.tr[cfg.active]; t->autoscale = 0; t->scale = step125(t->scale, 0); redraw_all(); }
static void a_ref_up(int i) { (void)i; trace_t *t = &cfg.tr[cfg.active]; t->autoscale = 0; t->ref += t->scale; redraw_all(); }
static void a_ref_dn(int i) { (void)i; trace_t *t = &cfg.tr[cfg.active]; t->autoscale = 0; t->ref -= t->scale; redraw_all(); }
static void a_sc_def(int i) { (void)i; trace_t *t = &cfg.tr[cfg.active]; t->autoscale = 0; scale_defaults(t); t->autoscale = 0; redraw_all(); }
static const char *v_smooth(void) { static const char *n[4] = {"off", "3 points", "5 points", "9 points"}; return n[(cfg.filt >> 4) & 3]; }
static void a_smooth(int i) { (void)i; cfg.filt = (uint8_t)((cfg.filt & 0x0F) | ((((cfg.filt >> 4) + 1) & 3) << 4)); need_plot = need_side = 1; }
static const char *v_avg(void) { static const char *n[4] = {"off", "2 sweeps", "4 sweeps", "8 sweeps"}; return n[cfg.filt & 3]; }
static void a_avg(int i) { (void)i; cfg.filt = (uint8_t)((cfg.filt & 0xF0) | ((cfg.filt + 1) & 3)); need_side = 1; }
static const menu_t m_scale = {"SCALE", 7, {
  {"AUTO SCALE", v_auto, a_auto, 0}, {"SCALE +", v_scale, a_sc_up, 0}, {"SCALE " "-", v_scale, a_sc_dn, 0},
  {"REF UP", 0, a_ref_up, 0}, {"REF DOWN", 0, a_ref_dn, 0}, {"DEFAULT", 0, a_sc_def, 0},
  {"SMOOTH", v_smooth, a_smooth, 0}}};

/* marker menu */
/* marker menu: tap a marker to select it, tap the selected one to switch it on or off */
static char mlab[4][24];
static const char *v_m(int m) {
  if (!MK_ON(m)) return "off";
  char *p = mlab[m];
  if (m == cfg.mk_act) p = strapp(p, CH_RIGHT " ");
  fmt_freq(p, vna_freq(cfg.mk[m]), 3);
  return mlab[m];
}
static const char *v_m0(void) { return v_m(0); }
static const char *v_m1(void) { return v_m(1); }
static const char *v_m2(void) { return v_m(2); }
static const char *v_m3(void) { return v_m(3); }
static void a_msel(int i) {
  if (cfg.mk_act == i && MK_ON(i)) cfg.mk_on &= (uint8_t)~(1u << i);
  else { cfg.mk_act = (uint8_t)i; cfg.mk_on |= (uint8_t)(1u << i); }
  redraw_all();
}
static void a_delta(int i) { (void)i; cfg.mk_delta = !cfg.mk_delta; if (cfg.mk_delta) cfg.mk_on |= 1; redraw_all(); }
static void search(int mx) {
  trace_t *t = &cfg.tr[cfg.active];
  int best = 0; float bv = 0;
  int n = nvalid[t->ch] > 1 ? nvalid[t->ch] : cfg.points;
  for (int i = 0; i < n; i++) {
    float v;
    if (t->fmt == FMT_SMITH || t->fmt == FMT_SWR) v = c_abs(sample(t, i));   /* min = best match */
    else v = tval(t, i, 0);
    if (!mx) v = -v;
    if (i == 0 || v > bv) { bv = v; best = i; }
  }
  cfg.mk[cfg.mk_act] = (uint16_t)best; cfg.mk_on |= (uint8_t)(1u << cfg.mk_act); redraw_all();
}
static void a_min(int i) { (void)i; search(0); }
static void a_max(int i) { (void)i; search(1); }
static void a_mk_center(int i) {
  (void)i;
  uint32_t f = vna_freq(marker_idx()), span = cfg.stop - cfg.start;
  uint32_t s = f > span / 2 ? f - span / 2 : RF_FMIN;
  vna_set_range(s, s + span); cfg.mk[cfg.mk_act] = (uint16_t)(cfg.points / 2); redraw_all();
}
static void a_mk_zoom(int i) {
  (void)i;
  uint32_t f = vna_freq(marker_idx()), span = (cfg.stop - cfg.start) / 4;
  if (span < 1000) span = 1000;
  uint32_t s = f > span / 2 ? f - span / 2 : RF_FMIN;
  vna_set_range(s, s + span); cfg.mk[cfg.mk_act] = (uint16_t)(cfg.points / 2); sweep_seq = 0; redraw_all();
}
static const char *v_zoom(void) { return "span / 4"; }
static const menu_t m_marker = {"MARKER", 8, {
  {"MARKER 1", v_m0, a_msel, 0}, {"MARKER 2", v_m1, a_msel, 0}, {"MARKER 3", v_m2, a_msel, 0},
  {"MARKER 4", v_m3, a_msel, 0}, {"DELTA", v_delta, a_delta, 0}, {"SEARCH MIN", 0, a_min, 0},
  {"SEARCH MAX", 0, a_max, 0}, {"TO CENTER", 0, a_mk_center, 0}}};

/* stimulus menu */
static void edit(int what) {
  static const char *titles[4] = {"START FREQUENCY", "STOP FREQUENCY", "CENTER FREQUENCY", "SPAN"};
  uint32_t f;
  if (!keypad_freq(titles[what], &f)) return;
  uint32_t s = cfg.start, e = cfg.stop, c = s + (e - s) / 2, sp = e - s;
  switch (what) {
    case 0: s = f; if (e <= s) e = s + sp; break;
    case 1: e = f; if (e <= s) s = e > sp ? e - sp : RF_FMIN; break;
    case 2: s = f > sp / 2 ? f - sp / 2 : RF_FMIN; e = s + sp; break;
    default: sp = f < 1000 ? 1000 : f; s = c > sp / 2 ? c - sp / 2 : RF_FMIN; e = s + sp; break;
  }
  vna_set_range(s, e);
  sweep_seq = 0;
  redraw_all(); need_top = 1;
}
static void a_start(int i) { (void)i; edit(0); }
static void a_stop(int i) { (void)i; edit(1); }
static void a_center(int i) { (void)i; edit(2); }
static void a_span(int i) { (void)i; edit(3); }
static void a_points(int i) {
  (void)i; static const uint16_t p[5] = {51, 101, 201, 401, 801};
  int k = 0; while (k < 5 && p[k] != cfg.points) k++;
  vna_set_points(p[(k + 1) % 5]); sweep_seq = 0; redraw_all(); need_top = 1;
}
static void a_speed(int i) { (void)i; cfg.speed = (uint8_t)((cfg.speed + 1) % 3); redraw_all(); }
static char sv[4][20];
static const char *v_start(void) { fmt_freq(sv[0], cfg.start, 3); return sv[0]; }
static const char *v_stop(void) { fmt_freq(sv[1], cfg.stop, 3); return sv[1]; }
static const char *v_center(void) { fmt_freq(sv[2], cfg.start + (cfg.stop - cfg.start) / 2, 3); return sv[2]; }
static const char *v_span(void) { fmt_freq(sv[3], cfg.stop - cfg.start, 3); return sv[3]; }
static const menu_t m_stim = {"STIMULUS", 8, {
  {"START", v_start, a_start, 0}, {"STOP", v_stop, a_stop, 0}, {"CENTER", v_center, a_center, 0},
  {"SPAN", v_span, a_span, 0}, {"POINTS", v_points, a_points, 0}, {"SPEED", v_speed, a_speed, 0},
  {"ZOOM AT MARKER", v_zoom, a_mk_zoom, 0}, {"AVERAGE", v_avg, a_avg, 0}}};

void scr_vna_enter(void) { menu_set(&m_main); }

/* after every sweep */
void scr_vna_sweep_done(void) {
  for (int t = 0; t < NTRACES; t++) if (cfg.tr[t].on && cfg.tr[t].autoscale && cfg.tr[t].fmt != FMT_SMITH) autoscale(&cfg.tr[t]);
}

/* ---------------- events ---------------- */
static int dragging;
static void marker_at(int x, int y) {
  geometry();
  if (G.has_smith && (x - G.sx) * (x - G.sx) + (y - G.sy) * (y - G.sy) <= (G.sr + 10) * (G.sr + 10)) {
    int t = -1;
    for (int k = 0; k < NTRACES; k++) if (cfg.tr[k].on && cfg.tr[k].fmt == FMT_SMITH) { t = k; if (k == cfg.active) break; }
    if (t < 0) return;
    int best = 0; float bd = 1e30f;
    for (int i = 0; i < nvalid[cfg.tr[t].ch]; i++) {
      float px = CX(t, i), py = CY(t, i, 1);
      float d = (px - x) * (px - x) + (py - y) * (py - y);
      if (d < bd) { bd = d; best = i; }
    }
    cfg.mk[cfg.mk_act] = (uint16_t)best;
  } else if (G.has_rect && x >= G.rx - 10 && x <= G.rx + G.rw + 10) {
    int i = (int)((x - G.rx) * (cfg.points - 1) / (float)G.rw + 0.5f);
    if (i < 0) i = 0;
    if (i >= cfg.points) i = cfg.points - 1;
    cfg.mk[cfg.mk_act] = (uint16_t)i;
  } else return;
  cfg.mk_on |= (uint8_t)(1u << cfg.mk_act);
  need_plot = 1; need_side = 1;
}

void scr_vna_event(const event_t *e) {
  switch (e->type) {
    case EV_KEY_UP:   if (marker_idx() + 1 < cfg.points) { cfg.mk[cfg.mk_act]++; cfg.mk_on |= (uint8_t)(1u << cfg.mk_act); need_plot = need_side = 1; } break;
    case EV_KEY_DOWN: if (marker_idx() > 0) { cfg.mk[cfg.mk_act]--; cfg.mk_on |= (uint8_t)(1u << cfg.mk_act); need_plot = need_side = 1; } break;
    case EV_KEY_PUSH: a_run(0); break;
    case EV_KEY_PUSH_LONG: menu_back(0); break;
    case EV_TOUCH_DOWN:
      if (side_touch(e->x, e->y)) return;
      if (e->y >= BOT_Y) {                                  /* stimulus bar */
        int seg = 0;
        while (seg < 3 && e->x >= bot_x[seg + 1] - 11) seg++;
        static const int what[4] = {0, 2, 3, 1};
        edit(what[seg]);
        return;
      }
      if (e->y < PLOT_Y + CHIP_H + 10) {                    /* trace chips */
        int x = PLOT_X + 10;
        for (int t = 0; t < NTRACES; t++) {
          char b[32], *p = b; *p++ = (char)('1' + t); *p++ = ' ';
          if (cfg.tr[t].on) { p = strapp(p, cfg.tr[t].ch == CH_S21 ? "S21 " : "S11 "); p = strapp(p, fmt_names[cfg.tr[t].fmt]); }
          else p = strapp(p, lang("off"));
          int w = gfx_text_width(&f_small, b) + 30;
          if (e->x >= x && e->x < x + w) { cfg.active = (uint8_t)t; redraw_all(); return; }
          x += w + 6;
        }
        return;
      }
      dragging = 1; marker_at(e->x, e->y); break;
    case EV_TOUCH_MOVE: if (dragging) marker_at(e->x, e->y); break;
    case EV_TOUCH_UP: dragging = 0; break;
    default: break;
  }
}
