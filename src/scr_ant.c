/*
 * BoscoVNA by DA6BOC: antenna screen with three views
 *   ANALYSE  one band: SWR at the lowest point or at a target in the band plan, impedance,
 *            return loss, 2:1 bandwidth, band edges, resonance with a shorten/lengthen hint,
 *            saved results to compare with
 *   TUNE     one frequency, live: for adjusting a tuner, a whip or a matching network
 *   MULTI    the best SWR in every band of a group, for multiband antennas
 * Ideas from DipStick by HamRadioDude, written anew for this firmware.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#include <string.h>
#include <math.h>
#include "ui.h"
#include "hw.h"

typedef struct { const char *name; uint32_t lo, hi, t[4]; } band_t;     /* targets: CW, DIGI, SSB, FM */
/* IARU region 1 amateur bands (German allocations) and a few other services */
static const band_t bands[] = {
  {"160 m", 1810000, 2000000, {1830000, 1840000, 1900000, 0}},
  {"80 m", 3500000, 3800000, {3550000, 3573000, 3700000, 0}},
  {"60 m", 5351500, 5366500, {5353000, 5357000, 5360000, 0}},
  {"40 m", 7000000, 7200000, {7025000, 7074000, 7150000, 0}},
  {"30 m", 10100000, 10150000, {10120000, 10136000, 0, 0}},
  {"20 m", 14000000, 14350000, {14050000, 14074000, 14250000, 0}},
  {"17 m", 18068000, 18168000, {18085000, 18100000, 18130000, 0}},
  {"15 m", 21000000, 21450000, {21050000, 21074000, 21300000, 0}},
  {"12 m", 24890000, 24990000, {24905000, 24915000, 24950000, 0}},
  {"10 m", 28000000, 29700000, {28050000, 28074000, 28500000, 29600000}},
  {"6 m", 50000000, 52000000, {50090000, 50313000, 50150000, 51510000}},
  {"4 m", 70150000, 70200000, {70160000, 0, 70175000, 70190000}},
  {"2 m", 144000000, 146000000, {144050000, 144174000, 144300000, 145500000}},
  {"70 cm", 430000000, 440000000, {432050000, 432174000, 432200000, 438650000}},
  {"23 cm", 1240000000, 1300000000, {1296050000, 1296174000, 1296200000, 1298000000}},
  {"CB", 26565000, 27405000, {0}},
  {"Freenet", 149025000, 149112500, {0}},
  {"PMR446", 446006250, 446193750, {0}},
  {"LoRa 433", 433050000, 434790000, {0}},
  {"LoRa 868", 863000000, 870000000, {0}},
  {"Airband", 118000000, 137000000, {0}},
  {"Marine", 156000000, 162025000, {0}},
};
#define NBANDS (int)(sizeof bands / sizeof bands[0])
#define ANT_POINTS 101
static const char *mode_names[6] = {"lowest SWR", "CW", "DIGI", "SSB", "FM", "band centre"};
static const uint8_t groups[3][2] = {{0, 9}, {10, 14}, {15, 21}};        /* HF, VHF/UHF, other */
static const char *group_names[3] = {"HF 160 to 10 m", "VHF/UHF 6 m to 23 cm", "CB, PMR, LoRa, ..."};

enum { V_ANALYSE, V_TUNE, V_MULTI };
static uint8_t view, mode, picker, group, mb_idx, compare;
static uint32_t sv_start, sv_stop; static uint16_t sv_points;
static int cursor = -1;            /* -1: at the target (or the lowest SWR) */
static int best;                   /* index of the lowest SWR */
static struct { float swr; uint32_t f; } mb[10];

static const band_t *band(void) { return &bands[cfg.band < NBANDS ? cfg.band : 5]; }
static uint32_t target(void) {
  const band_t *b = band();
  if (mode >= 1 && mode <= 4) return b->t[mode - 1];
  if (mode == 5) return b->lo + (b->hi - b->lo) / 2;
  return 0;
}
static float swr_at(int i) { float s = to_swr(s11[i]); return s > 99 ? 99 : s; }
static int idx_of(uint32_t f) {
  if (f <= cfg.start) return 0;
  int i = (int)((float)(f - cfg.start) * (cfg.points - 1) / (float)(cfg.stop - cfg.start) + 0.5f);
  return i >= cfg.points ? cfg.points - 1 : i;
}
static int stars(float s) { return s <= 1.2f ? 5 : s <= 1.5f ? 4 : s <= 2.0f ? 3 : s <= 2.5f ? 2 : s <= 3.0f ? 1 : 0; }
static color_t swr_color(float s) { return s < 1.5f ? T->good : s < 2.5f ? T->warn : T->bad; }

static void set_band_range(void) {
  const band_t *b = band();
  uint32_t w = b->hi - b->lo, m = w / 2;
  uint32_t minm = b->lo / 50;                   /* at least 2 % each side */
  if (m < minm) m = minm;
  vna_set_range(b->lo > m ? b->lo - m : RF_FMIN, b->hi + m);
  vna_set_points(ANT_POINTS);
  cursor = -1;
}

/* ---------------- saved results (flash, after the calibration slots) ---------------- */
#define RES_ADDR (FLASH2_BASE + 0x18800u)
#define NRES 10
typedef struct { uint32_t magic; uint8_t band, n; uint16_t seq; uint32_t start, stop; uint8_t swr[ANT_POINTS]; } res_t;
static res_t res[NRES];
static uint8_t res_loaded;
#define RES_MAGIC 0x42524553u
static void res_load(void) {
  if (res_loaded) return;
  memcpy(res, (const void *)RES_ADDR, sizeof res);
  for (int i = 0; i < NRES; i++) if (res[i].magic != RES_MAGIC) memset(&res[i], 0, sizeof res[i]);
  res_loaded = 1;
}
static int res_find(int k) {                       /* the k-th newest result of this band, -1 none */
  int idx[NRES], n = 0;
  for (int i = 0; i < NRES; i++) if (res[i].magic && res[i].band == cfg.band) idx[n++] = i;
  for (int a = 0; a < n; a++) for (int b = a + 1; b < n; b++) if (res[idx[b]].seq > res[idx[a]].seq) { int t = idx[a]; idx[a] = idx[b]; idx[b] = t; }
  return k < n ? idx[k] : -1;
}
static void res_save(void) {
  res_load();
  int slot = 0; uint16_t top = 0;
  for (int i = 0; i < NRES; i++) {
    if (!res[i].magic) { slot = i; break; }
    if (res[i].seq < res[slot].seq) slot = i;      /* replace the oldest */
  }
  for (int i = 0; i < NRES; i++) if (res[i].magic && res[i].seq > top) top = res[i].seq;
  res_t *r = &res[slot];
  r->magic = RES_MAGIC; r->band = (uint8_t)cfg.band; r->n = (uint8_t)cfg.points; r->seq = (uint16_t)(top + 1);
  r->start = cfg.start; r->stop = cfg.stop;
  for (int i = 0; i < cfg.points && i < ANT_POINTS; i++) { float s = swr_at(i) * 20; r->swr[i] = (uint8_t)(s > 255 ? 255 : s); }
  ui_status("Saving" CH_ELLIPSIS); ui_redraw();
  int ok = flash2_erase(RES_ADDR, 0x800) && flash2_write(RES_ADDR, res, sizeof res);
  ui_status(ok ? "Result saved" : "Save failed");
}

/* ---------------- analysis ---------------- */
static void analyse(void) {
  best = 0;
  for (int i = 1; i < cfg.points; i++) if (c_abs(to_ref(s11[i])) < c_abs(to_ref(s11[best]))) best = i;
}
static float cross(int i, int j) {                 /* where the SWR crosses 2 */
  float a = swr_at(i), b = swr_at(j);
  float t = (a == b) ? 0 : (2.0f - a) / (b - a);
  return vna_freq(i) + t * ((float)vna_freq(j) - (float)vna_freq(i));
}
static float bandwidth(int *flags) {               /* flags: 1/2 edge outside, 4 never below 2 */
  *flags = 0;
  if (swr_at(best) > 2.0f) { *flags = 4; return 0; }
  int l = best, h = best;
  while (l > 0 && swr_at(l - 1) <= 2.0f) l--;
  while (h < cfg.points - 1 && swr_at(h + 1) <= 2.0f) h++;
  float fl = l == 0 ? (*flags |= 1, (float)vna_freq(0)) : cross(l - 1, l);
  float fh = h == cfg.points - 1 ? (*flags |= 2, (float)vna_freq(h)) : cross(h, h + 1);
  return fh - fl;
}
/* 0 fine, 1 nothing connected, 2 flat (dummy load or lossy cable) */
static int warning(void) {
  float lo = 1e9f, hi = 0;
  for (int i = 0; i < cfg.points; i++) { float s = swr_at(i); if (s < lo) lo = s; if (s > hi) hi = s; }
  if (lo > 15) return 1;
  if (hi < 1.5f && hi - lo < 0.15f) return 2;
  return 0;
}

/* ---------------- drawing helpers ---------------- */
static void draw_stars(int x, int y, int n) {
  for (int k = 0; k < 5; k++) {
    if (k < n) gfx_disc(x + k * 16, y, 5, T->warn);
    else gfx_circle(x + k * 16, y, 5, T->faint);
  }
}

#define GX 64
#define GY 280
#define GW 548
#define GH 156
#define SWR_TOP 5.0f
static float gx(int i) { return GX + (float)GW * i / (cfg.points - 1); }
static float gy_swr(float s) {
  if (s > SWR_TOP) s = SWR_TOP;
  if (s < 1) s = 1;
  return GY + GH - log10f(s) / log10f(SWR_TOP) * GH;
}
static int fx(uint32_t f) {
  if (f < cfg.start) f = cfg.start;
  if (f > cfg.stop) f = cfg.stop;
  return GX + (int)((float)(f - cfg.start) * GW / (float)(cfg.stop - cfg.start));
}

static void draw_picker(void) {
  gfx_text(20, TOP_H + 10, &f_head, T->text, AL_LEFT, "Choose a band");
  for (int i = 0; i < NBANDS; i++) {
    int c = i % 5, r = i / 5;
    int x = 16 + c * 122, y = TOP_H + 48 + r * 78;
    int sel = i == cfg.band;
    gfx_round(x, y, 112, 70, 10, sel ? T->accent : T->panel2);
    gfx_text(x + 56, y + 10, &f_bold, sel ? T->on_accent : T->text, AL_CENTER, bands[i].name);
    char b[20]; fmt_freq(b, bands[i].lo, 3);
    gfx_text(x + 56, y + 40, &f_small, sel ? T->on_accent : T->muted, AL_CENTER, b);
  }
}

static void draw_analyse(void) {
  const band_t *b = band();
  int have = sweep_seq != 0;
  uint32_t tf = target();
  int i = cursor >= 0 ? cursor : tf ? idx_of(tf) : best;
  char t[48], *p;

  /* big SWR card */
  ui_card(12, 50, 292, 218, T->panel);
  p = t;
  if (cursor >= 0) strapp(p, lang("SWR AT CURSOR"));
  else if (tf) { p = strapp(p, "SWR "); strapp(p, lang(mode_names[mode])); }
  else strapp(p, lang("LOWEST SWR"));
  gfx_text(28, 58, &f_small, T->muted, AL_LEFT, t);
  gfx_text(290, 58, &f_small, T->accent_hi, AL_RIGHT, b->name);
  if (have) {
    float s = swr_at(i);
    if (s >= 99) strcpy(t, "99+"); else fmt_float(t, s, s >= 10 ? 0 : 2);
    gfx_text(158, 76, &f_huge, swr_color(s), AL_CENTER, t);
    fmt_freq(t, vna_freq(i), 4);
    gfx_text(158, 184, &f_head, T->text, AL_CENTER, t);
    int w = warning();
    const char *q = w == 1 ? "Nothing connected?" : w == 2 ? "Flat: dummy load or lossy cable?" :
                    s < 1.5f ? "very good match" : s < 2.0f ? "good match" : s < 3.0f ? "usable, tuner advised" : "poor match";
    gfx_text(158, 216, &f_small, w ? T->warn : T->muted, AL_CENTER, q);
    draw_stars(126, 252, stars(s));
  } else gfx_text(158, 140, &f_body, T->muted, AL_CENTER, "Measuring" CH_ELLIPSIS);

  /* detail card */
  ui_card(316, 50, 304, 218, T->panel);
  static const char *lab[5] = {"Impedance", "Return loss", "2:1 bandwidth", "SWR at the band edges", "Resonance"};
  for (int k = 0; k < 5; k++) {
    int y = 56 + k * 42;
    gfx_text(332, y, &f_small, T->muted, AL_LEFT, lab[k]);
    if (k) gfx_hline(332, y - 3, 272, T->line);
    if (!have) continue;
    p = t;
    if (k == 0) {
      cf_t z = to_z(s11[i]);
      p = fmt_float(p, z.re, 1); p = strapp(p, z.im < 0 ? " - j" : " + j"); p = fmt_float(p, fabsf(z.im), 1); strapp(p, " " CH_OHM);
    } else if (k == 1) {
      p = fmt_float(p, -to_db(to_ref(s11[i])), 1); strapp(p, " dB");
    } else if (k == 2) {
      int fl; float bw = bandwidth(&fl);
      if (fl & 4) strapp(p, lang("SWR never below 2"));
      else { if (fl & 3) p = strapp(p, "> "); fmt_freq(p, (uint32_t)bw, 1); }
    } else if (k == 3) {
      p = fmt_float(p, swr_at(idx_of(b->lo)), 2); p = strapp(p, "  /  "); fmt_float(p, swr_at(idx_of(b->hi)), 2);
    } else {
      uint32_t fr = vna_freq(best), ft = tf ? tf : b->lo + (b->hi - b->lo) / 2;
      p = fmt_freq(p, fr, 3);
      if (best == 0 || best == cfg.points - 1) strapp(p, lang("  (edge of the sweep)"));
      else {
        float d = ((float)fr / (float)ft - 1) * 100;           /* length scales with 1/f */
        if (d < -0.3f) { p = strapp(p, lang("  shorten ")); p = fmt_float(p, -d, 1); strapp(p, " %"); }
        else if (d > 0.3f) { p = strapp(p, lang("  lengthen ")); p = fmt_float(p, d, 1); strapp(p, " %"); }
        else strapp(p, lang("  on target"));
      }
    }
    gfx_text(332, y + 14, &f_bold, T->text, AL_LEFT, t);
  }

  /* SWR graph */
  ui_card(12, 276, 608, 198, T->panel);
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
  fmt_freq(t, cfg.start, 3); gfx_text(GX, GY + GH + 4, &f_small, T->faint, AL_LEFT, t);
  fmt_freq(t, cfg.stop, 3);  gfx_text(GX + GW, GY + GH + 4, &f_small, T->faint, AL_RIGHT, t);
  if (tf) { int x = fx(tf); gfx_vdash(x, GY, GH, 2, 2, T->accent_hi); }
  int y0 = gfx_clip_y0() - 4, y1 = gfx_clip_y1() + 4;
  int r = compare ? res_find(compare - 1) : -1;
  if (r >= 0) {                                               /* a saved result under the live one */
    const res_t *q = &res[r];
    float xp = 0, yp = 0;
    for (int k = 0; k < q->n; k++) {
      uint32_t f = q->start + (uint32_t)((uint64_t)(q->stop - q->start) * (uint32_t)k / (uint32_t)(q->n - 1));
      float xn = (float)fx(f), yn = gy_swr(q->swr[k] / 20.0f);
      if (k && !((yp < y0 && yn < y0) || (yp > y1 && yn > y1))) gfx_line(xp, yp, xn, yn, T->muted);
      xp = xn; yp = yn;
    }
    p = strapp(t, lang("compared with saved #")); fmt_int(p, q->seq);
    gfx_text(GX + GW, GY + 2, &f_small, T->muted, AL_RIGHT, t);
  }
  if (!have) return;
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

/* ---------------- tune view ---------------- */
static uint32_t tune_f, tune_step = 1000;
static cf_t tune_g;
static float tune_best = 99;
static uint8_t tune_have;
static uint32_t tune_drawn;
static void tune_init(void) {
  uint32_t t = target();
  const band_t *b = band();
  tune_f = t ? t : b->lo + (b->hi - b->lo) / 2;
  tune_best = 99; tune_have = 0;
}
static int tune_step_measure(void) {
  rf_select(0);
  rf_set_freq(tune_f);
  rf_result_t r;
  static const uint16_t ns[3] = {125, 250, 1000};
  uint32_t n = ns[cfg.speed % 3];
  rf_measure(&r, tune_f > 280000000u ? 2 * n : n);
  cf_t g = vna_correct11(tune_f, r.s);
  if (tune_have) { tune_g.re += (g.re - tune_g.re) * 0.5f; tune_g.im += (g.im - tune_g.im) * 0.5f; }
  else tune_g = g;
  tune_have = 1;
  float s = to_swr(tune_g);
  if (s < tune_best) tune_best = s;
  if (now_ms() - tune_drawn > 200) { tune_drawn = now_ms(); return 1; }
  return 0;
}
static void draw_tune(void) {
  char t[48], *p;
  ui_card(12, 50, 608, 136, T->panel);
  gfx_text(28, 58, &f_small, T->muted, AL_LEFT, "TUNE: one frequency, live");
  fmt_freq(t, tune_f, 4);
  gfx_text(604, 58, &f_head, T->text, AL_RIGHT, t);
  p = strapp(t, lang("step ")); fmt_freq(p, tune_step, 0);
  gfx_text(604, 90, &f_small, T->muted, AL_RIGHT, t);
  if (!tune_have) { gfx_text(316, 120, &f_body, T->muted, AL_CENTER, "Measuring" CH_ELLIPSIS); return; }
  float s = to_swr(tune_g);
  if (s >= 99) strcpy(t, "99+"); else fmt_float(t, s, s >= 10 ? 0 : 2);
  gfx_text(150, 74, &f_huge, swr_color(s), AL_CENTER, t);
  draw_stars(330, 150, stars(s));
  /* meter: SWR 1 to 5 on the log scale, with the best value seen */
  int mx0 = 24, mw = 584, my = 196;
  ui_card(12, my - 4, 608, 52, T->panel);
  gfx_round(mx0, my + 10, mw, 14, 7, T->panel2);
  float u = log10f(s > 5 ? 5 : s) / log10f(5.0f);
  if (u > 0.01f) gfx_round(mx0, my + 10, (int)(mw * u) < 14 ? 14 : (int)(mw * u), 14, 7, swr_color(s));
  float ub = log10f(tune_best > 5 ? 5 : tune_best) / log10f(5.0f);
  int bxp = mx0 + (int)(mw * ub);
  gfx_fill(bxp - 1, my + 4, 3, 26, T->text);
  p = strapp(t, lang("best ")); fmt_float(p, tune_best, 2);
  gfx_text(bxp + 6, my + 26, &f_small, T->muted, AL_LEFT, t);
  /* values */
  cf_t z = to_z(tune_g);
  float w = 6.2831853f * (float)tune_f;
  static const char *lab[6] = {"Impedance", "|Z|", "Phase", "Return loss", "Series L or C", "Q"};
  ui_card(12, 252, 608, 222, T->panel);
  for (int k = 0; k < 6; k++) {
    int x = 28 + (k % 2) * 300, y = 262 + (k / 2) * 70;
    gfx_text(x, y, &f_small, T->muted, AL_LEFT, lab[k]);
    p = t;
    switch (k) {
      case 0: p = fmt_float(p, z.re, 1); p = strapp(p, z.im < 0 ? " - j" : " + j"); p = fmt_float(p, fabsf(z.im), 1); strapp(p, " " CH_OHM); break;
      case 1: p = fmt_float(p, c_abs(z), 1); strapp(p, " " CH_OHM); break;
      case 2: p = fmt_float(p, atan2f(z.im, z.re) * 57.29578f, 1); strapp(p, CH_DEG); break;
      case 3: p = fmt_float(p, -to_db(to_ref(tune_g)), 1); strapp(p, " dB"); break;
      case 4:
        if (fabsf(z.im) < 0.05f) strapp(p, "-");
        else if (z.im > 0) { float l = z.im / w * 1e9f; p = fmt_float(p, l < 1000 ? l : l / 1000, 1); strapp(p, l < 1000 ? " nH" : " " CH_MICRO "H"); }
        else { float c = -1e12f / (w * z.im); p = fmt_float(p, c < 1000 ? c : c / 1000, 1); strapp(p, c < 1000 ? " pF" : " nF"); }
        break;
      default: if (z.re > 0.01f) fmt_float(p, fabsf(z.im) / z.re, 2); else strapp(p, "-"); break;
    }
    gfx_text(x, y + 20, &f_head, T->text, AL_LEFT, t);
  }
}

/* ---------------- multi-band view ---------------- */
static void mb_start_band(void) {
  const band_t *b = &bands[groups[group][0] + mb_idx];
  vna_set_range(b->lo, b->hi);
  vna_set_points(51);
}
static void draw_multi(void) {
  char t[40], *p;
  int n = groups[group][1] - groups[group][0] + 1;
  gfx_text(20, TOP_H + 10, &f_head, T->text, AL_LEFT, group_names[group]);
  int rh = n > 6 ? 38 : 56;
  for (int k = 0; k < n; k++) {
    const band_t *b = &bands[groups[group][0] + k];
    int y = TOP_H + 46 + k * rh;
    gfx_round(12, y, 608, rh - 4, 8, k == mb_idx ? T->panel2 : T->panel);
    gfx_text(26, y + (rh - 4 - 19) / 2, &f_bold, T->text, AL_LEFT, b->name);
    if (mb[k].f) {
      float s = mb[k].swr;
      if (s >= 99) strcpy(t, "99+"); else fmt_float(t, s, 2);
      gfx_text(190, y + (rh - 4 - 19) / 2, &f_bold, swr_color(s), AL_LEFT, t);
      p = strapp(t, lang("at ")); fmt_freq(p, mb[k].f, 3);
      gfx_text(270, y + (rh - 4 - 19) / 2 + 2, &f_small, T->muted, AL_LEFT, t);
      draw_stars(522, y + (rh - 4) / 2, stars(s));
    } else gfx_text(190, y + (rh - 4 - 19) / 2, &f_body, T->faint, AL_LEFT, k == mb_idx ? "Measuring" CH_ELLIPSIS : "-");
  }
}

/* ---------------- screen ---------------- */
void scr_ant_draw(void *ctx) {
  (void)ctx;
  gfx_fill(0, TOP_H, SIDE_X, 480 - TOP_H, T->bg);
  if (picker) draw_picker();
  else if (view == V_TUNE) draw_tune();
  else if (view == V_MULTI) draw_multi();
  else draw_analyse();
}

/* one measurement step; 1 when the screen should be drawn again */
int scr_ant_step(void) {
  if (sweep_hold) return 0;
  if (view == V_TUNE) return tune_step_measure();
  if (!vna_step()) return 0;
  if (view == V_MULTI) {
    analyse();
    int n = groups[group][1] - groups[group][0] + 1;
    mb[mb_idx].swr = swr_at(best); mb[mb_idx].f = vna_freq(best);
    mb_idx = (uint8_t)((mb_idx + 1) % n);
    mb_start_band();
    return 1;
  }
  analyse();
  return 1;
}

/* ---------------- menus ---------------- */
static const menu_t m_analyse, m_tune, m_multi, m_res;
static const char *v_band(void) { return band()->name; }
static const char *v_mode(void) { return mode_names[mode]; }
static const char *v_view(void) { return view == V_TUNE ? "tune" : view == V_MULTI ? "multi-band" : "analyse"; }
static const char *v_hold(void) { return sweep_hold ? "on hold" : "running"; }
static const char *v_cal(void) {
  int s = vna_cal_state();
  return s == 1 ? "exact" : s == 2 ? "interpolated" : s == 3 ? "not for this band" : "not calibrated";
}
static void new_band(void) { set_band_range(); compare = 0; tune_init(); need_plot = need_side = 1; }
static void a_band(int i) { (void)i; picker = !picker; need_plot = 1; }
static void a_bup(int i) { (void)i; cfg.band = (uint16_t)((cfg.band + 1) % NBANDS); new_band(); }
static void a_bdn(int i) { (void)i; cfg.band = (uint16_t)((cfg.band + NBANDS - 1) % NBANDS); new_band(); }
static void a_mode(int i) {
  (void)i;
  do mode = (uint8_t)((mode + 1) % 6); while (mode >= 1 && mode <= 4 && !band()->t[mode - 1]);
  cursor = -1; tune_init(); need_plot = need_side = 1;
}
static void set_view(int v) {
  view = (uint8_t)v; picker = 0; cursor = -1;
  if (v == V_MULTI) { memset(mb, 0, sizeof mb); mb_idx = 0; mb_start_band(); menu_set(&m_multi); }
  else { set_band_range(); if (v == V_TUNE) { tune_init(); menu_set(&m_tune); } else menu_set(&m_analyse); }
  need_plot = need_side = 1;
}
static void a_view(int i) { (void)i; set_view((view + 1) % 3); }
static void a_hold(int i) { (void)i; sweep_hold = !sweep_hold; need_top = need_side = 1; }
static void a_cal(int i) {
  (void)i;
  if (view == V_MULTI) {                          /* one calibration over the whole group */
    vna_set_range(bands[groups[group][0]].lo / 100 * 98, bands[groups[group][1]].hi / 98 * 100);
    vna_set_points(201);
  }
  if (cal_wizard(1)) ui_status(view == V_MULTI ? "Calibrated for this range" : "Calibrated for this band");
  if (view == V_MULTI) mb_start_band();
  need_full = 1;
}
static void a_res(int i) { (void)i; res_load(); menu_push(&m_res); }
static void a_save(int i) { (void)i; if (sweep_seq) res_save(); else ui_status("Measure first"); need_side = 1; }
static char cmpv[24];
static const char *v_cmp(void) {
  int r = compare ? res_find(compare - 1) : -1;
  if (r < 0) return "off";
  char *p = strapp(cmpv, "#"); fmt_int(p, res[r].seq);
  return cmpv;
}
static void a_cmp(int i) { (void)i; compare++; if (res_find(compare - 1) < 0) compare = 0; need_plot = need_side = 1; }
static void a_clear(int i) {
  (void)i;
  for (int k = 0; k < NRES; k++) if (res[k].band == cfg.band) memset(&res[k], 0, sizeof res[k]);
  compare = 0;
  ui_status(flash2_erase(RES_ADDR, 0x800) && flash2_write(RES_ADDR, res, sizeof res) ? "Deleted" : "Save failed");
  need_plot = need_side = 1;
}
static const menu_t m_res = {"RESULTS", 3, {
  {"SAVE", 0, a_save, 1}, {"COMPARE", v_cmp, a_cmp, 0}, {"DELETE BAND", 0, a_clear, 0}}};
static const menu_t m_analyse = {"ANTENNA", 8, {
  {"BAND", v_band, a_band, 0}, {"BAND " CH_UP, 0, a_bup, 0}, {"BAND " CH_DOWN, 0, a_bdn, 0},
  {"TARGET", v_mode, a_mode, 0}, {"VIEW", v_view, a_view, 0}, {"RESULTS", 0, a_res, 0},
  {"CALIBRATE", v_cal, a_cal, 0}, {"RUN / HOLD", v_hold, a_hold, 0}}};

static char tfv[20], tsv[16];
static const char *v_tf(void) { fmt_freq(tfv, tune_f, 4); return tfv; }
static const char *v_ts(void) { fmt_freq(tsv, tune_step, 0); return tsv; }
static void a_tf(int i) { (void)i; uint32_t f; if (keypad_freq("FREQUENCY", &f) && f >= RF_FMIN && f <= RF_FMAX) { tune_f = f; tune_have = 0; tune_best = 99; } need_full = 1; }
static void a_ts(int i) { (void)i; tune_step = tune_step >= 1000000 ? 100 : tune_step * 10; need_plot = need_side = 1; }
static void a_tb(int i) { (void)i; tune_best = 99; need_plot = 1; }
static const menu_t m_tune = {"TUNE", 7, {
  {"FREQUENCY", v_tf, a_tf, 0}, {"STEP", v_ts, a_ts, 0}, {"TARGET", v_mode, a_mode, 0},
  {"BEST RESET", 0, a_tb, 0}, {"VIEW", v_view, a_view, 0}, {"CALIBRATE", v_cal, a_cal, 0},
  {"RUN / HOLD", v_hold, a_hold, 0}}};

static const char *v_group(void) { return group_names[group]; }
static void a_group(int i) { (void)i; group = (uint8_t)((group + 1) % 3); set_view(V_MULTI); }
static const menu_t m_multi = {"MULTI-BAND", 4, {
  {"GROUP", v_group, a_group, 0}, {"VIEW", v_view, a_view, 0}, {"CALIBRATE", v_cal, a_cal, 0},
  {"RUN / HOLD", v_hold, a_hold, 0}}};

void scr_ant_enter(void) {
  sv_start = cfg.start; sv_stop = cfg.stop; sv_points = cfg.points;
  vna_s11_only = 1; picker = 0;
  res_load();
  set_view(view);
}
void scr_ant_leave(void) {
  vna_s11_only = 0;
  vna_set_range(sv_start, sv_stop);
  vna_set_points(sv_points);
}
void scr_ant_sweep_done(void) { }

void scr_ant_event(const event_t *e) {
  int step = 0;
  switch (e->type) {
    case EV_KEY_UP:   step = 1; break;
    case EV_KEY_DOWN: step = -1; break;
    case EV_KEY_PUSH: a_hold(0); return;
    case EV_KEY_PUSH_LONG: if (menu_cur() == &m_res) menu_back(0); else { cursor = -1; need_plot = 1; } return;
    case EV_TOUCH_DOWN:
    case EV_TOUCH_MOVE:
      if (e->type == EV_TOUCH_DOWN && side_touch(e->x, e->y)) return;
      if (e->x >= SIDE_X) return;
      if (picker) {
        if (e->type != EV_TOUCH_DOWN) return;
        int c = (e->x - 16) / 122, r = (e->y - TOP_H - 48) / 78;
        if (c >= 0 && c < 5 && r >= 0 && r * 5 + c < NBANDS && e->y >= TOP_H + 48) {
          cfg.band = (uint16_t)(r * 5 + c); picker = 0;
          if (mode >= 1 && mode <= 4 && !band()->t[mode - 1]) mode = 0;
          new_band();
        }
        return;
      }
      if (view == V_MULTI) {                      /* a band in the list: analyse it */
        if (e->type != EV_TOUCH_DOWN) return;
        int n = groups[group][1] - groups[group][0] + 1, rh = n > 6 ? 38 : 56, k = (e->y - TOP_H - 46) / rh;
        if (k >= 0 && k < n && e->y >= TOP_H + 46) { cfg.band = (uint16_t)(groups[group][0] + k); set_view(V_ANALYSE); }
        return;
      }
      if (view == V_TUNE) { if (e->type == EV_TOUCH_DOWN && e->y < 190) a_tf(0); return; }
      if (e->y >= GY - 10 && e->x >= GX - 10 && e->x <= GX + GW + 10) {
        int k = (int)((e->x - GX) * (cfg.points - 1) / (float)GW + 0.5f);
        if (k < 0) k = 0;
        if (k >= cfg.points) k = cfg.points - 1;
        cursor = k; need_plot = 1;
      } else if (e->type == EV_TOUCH_DOWN && e->y < GY - 10 && e->x < 304) a_band(0);
      return;
    default: return;
  }
  if (view == V_TUNE) {
    if (step > 0 && tune_f + tune_step <= RF_FMAX) tune_f += tune_step;
    if (step < 0 && tune_f > RF_FMIN + tune_step) tune_f -= tune_step;
    tune_have = 0; need_plot = need_side = 1;
  } else if (view == V_ANALYSE) {
    if (cursor < 0) { uint32_t tf = target(); cursor = tf ? idx_of(tf) : best; }
    cursor += step;
    if (cursor < 0) cursor = 0;
    if (cursor >= cfg.points) cursor = cfg.points - 1;
    need_plot = 1;
  }
}
