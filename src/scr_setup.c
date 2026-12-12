/*
 * BoscoVNA by DA6BOC: setup screen, touch calibration, start screen.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#include <string.h>
#include <math.h>
#include "ui.h"
#include "hw.h"
#include "usb.h"

static int page;                   /* 0 device, 1 about */
static uint32_t reset_armed;

static void row(int x, int y, const char *k, const char *v, color_t c) {
  gfx_text(x, y, &f_small, T->muted, AL_LEFT, k);
  gfx_text(x + 104, y, &f_small, c, AL_LEFT, v);
}

void scr_setup_draw(void *ctx) {
  (void)ctx;
  gfx_fill(0, TOP_H, SIDE_X, 480 - TOP_H, T->bg);
  char b[48], *p;
  if (page == 1) {
    ui_card(12, 52, 608, 416, T->panel);
    gfx_mask(32, 72, &img_word_s_bosco, T->text);
    gfx_mask(32, 72, &img_word_s_vna, T->accent_hi);
    gfx_mask(405, 72, &img_logo_s_text, T->text);
    gfx_mask(405, 72, &img_logo_s_trace, T->accent);
    gfx_text(32, 124, &f_body, T->muted, AL_LEFT, "by DA6BOC for the NanoVNA-F HW3.1, version " BOSCOVNA_VERSION);
    static const char *lines[] = {
      "Written from scratch by Rudolf Schuba, DA6BOC (BoscoLab).",
      "BoscoFab is a company of BoscoLab, Rudolf Schuba, DA6BOC.",
      "Contact: da6boc@darc.de",
      "Free software under the GNU GPL version 3 or later.",
      "No warranty. Source code: github.com/BoscoLAB",
      "",
      "With thanks to:",
      "edy555 and the NanoVNA community for the original design,",
      "BH5HNU for the NanoVNA-F hardware,",
      "DiSlord for the Si5351 frequency plan (NanoVNA-D, GPL),",
      "HamRadioDude for DipStick, which this device ran before.",
      "Typefaces Inter and Overpass (SIL Open Font License).",
    };
    for (unsigned i = 0; i < sizeof lines / sizeof lines[0]; i++)
      gfx_text(32, 164 + i * 24, &f_small, i == 6 ? T->accent_hi : T->text, AL_LEFT, lines[i]);
    return;
  }
  /* device page */
  ui_card(12, 52, 298, 416, T->panel);
  gfx_text(28, 64, &f_bold, T->text, AL_LEFT, "Device");
  row(28, 100, "Firmware", "BoscoVNA " BOSCOVNA_VERSION, T->text);
  row(28, 126, "Hardware", "NanoVNA-F HW3.1", T->text);
  row(28, 152, "Processor", "STM32F205 120 MHz", T->text);
  p = strapp(b, "800 x 480, set "); *p++ = (char)('A' + (lcd_id[2] - 0x0A)); *p = 0;
  row(28, 178, "Display", b, T->text);
  row(28, 204, "Generator", rf_flags & RF_SI5351_FOUND ? "Si5351 found" : "Si5351 missing", rf_flags & RF_SI5351_FOUND ? T->good : T->bad);
  row(28, 230, "Receiver", rf_flags & RF_CODEC_FOUND ? "AIC3204 found" : "AIC3204 missing", rf_flags & RF_CODEC_FOUND ? T->good : T->bad);
  row(28, 256, "Sampling", rf_flags & RF_ADC_RUNNING ? "running" : "stopped", rf_flags & RF_ADC_RUNNING ? T->good : T->bad);
  p = fmt_float(b, battery_v(), 2); strapp(p, " V");
  row(28, 282, "Battery", b, T->text);
  row(28, 308, "Range", "10 kHz to 1.5 GHz", T->text);
  row(28, 334, "Touch", cfg.touch_ok ? "calibrated" : "not calibrated", cfg.touch_ok ? T->good : T->warn);
  row(28, 360, "USB", usb_connected() ? "connected" : "waiting", usb_connected() ? T->good : T->muted);

  ui_card(322, 52, 298, 416, T->panel);
  gfx_text(338, 64, &f_bold, T->text, AL_LEFT, "Controls");
  static const char *help[] = {
    "Tap a tab to change the screen.",
    "Drag on a chart to move the marker.",
    "Rocker up and down: marker step.",
    "Rocker press: run or hold.",
    "Rocker press long: menu back.",
    "",
    "Settings are kept only after",
    "SAVE. Calibrations are",
    "kept in their slots (CAL screen).",
  };
  for (unsigned i = 0; i < sizeof help / sizeof help[0]; i++)
    gfx_text(338, 100 + i * 26, &f_small, i >= 6 ? T->muted : T->text, AL_LEFT, help[i]);
}

/* ---------------- touch calibration ---------------- */
typedef struct { int x, y, n, done; } tc_t;
static void tc_draw(void *ctx) {
  tc_t *t = ctx;
  gfx_fill(0, 0, LCD_W, LCD_H, T->bg);
  gfx_text(400, 200, &f_head, T->text, AL_CENTER, "Touch calibration");
  char b[40], *p = strapp(b, lang("Touch the centre of the cross  (")); p = fmt_int(p, t->n + 1); strapp(p, lang(" of 4)"));
  gfx_text(400, 240, &f_body, T->muted, AL_CENTER, b);
  gfx_text(400, 270, &f_small, T->faint, AL_CENTER, "Press the rocker to cancel");
  gfx_hline(t->x - 16, t->y, 33, T->accent_hi);
  gfx_vline(t->x, t->y - 16, 33, T->accent_hi);
  gfx_circle(t->x, t->y, 8, t->done ? T->good : T->accent_hi);
}
static int solve3(float m[3][4]) {
  for (int c = 0; c < 3; c++) {
    int pv = c;
    for (int r = c + 1; r < 3; r++) if (fabsf(m[r][c]) > fabsf(m[pv][c])) pv = r;
    if (fabsf(m[pv][c]) < 1e-9f) return 0;
    for (int k = 0; k < 4; k++) { float t = m[c][k]; m[c][k] = m[pv][k]; m[pv][k] = t; }
    for (int r = 0; r < 3; r++) {
      if (r == c) continue;
      float f = m[r][c] / m[c][c];
      for (int k = 0; k < 4; k++) m[r][k] -= f * m[c][k];
    }
  }
  for (int r = 0; r < 3; r++) m[r][3] /= m[r][r];
  return 1;
}
void touch_calibrate(void) {
  static const int px[4] = {60, 740, 740, 60}, py[4] = {60, 60, 420, 420};
  float rx[4], ry[4];
  tc_t t;
  while (touch_raw(&(int){0}, &(int){0}) || buttons()) delay_ms(10);
  for (t.n = 0; t.n < 4; t.n++) {
    t.x = px[t.n]; t.y = py[t.n]; t.done = 0;
    gfx_render(0, 0, LCD_W, LCD_H, tc_draw, &t);
    long sx = 0, sy = 0; int cnt = 0;
    for (;;) {
      int x, y;
      if (buttons()) { while (buttons()) delay_ms(10); need_full = 1; return; }
      if (touch_raw(&x, &y)) { if (++cnt > 3) { sx += x; sy += y; } }
      else if (cnt > 12) break;
      else cnt = 0, sx = sy = 0;
      delay_ms(5);
    }
    rx[t.n] = (float)sx / (cnt - 3); ry[t.n] = (float)sy / (cnt - 3);
    t.done = 1;
    gfx_render(t.x - 20, t.y - 20, 41, 41, tc_draw, &t);
    delay_ms(250);
  }
  /* least squares: screen = a rx + b ry + c, on centred raw values (float is enough then) */
  float res[6], mx = (rx[0] + rx[1] + rx[2] + rx[3]) / 4, my = (ry[0] + ry[1] + ry[2] + ry[3]) / 4;
  for (int axis = 0; axis < 2; axis++) {
    float m[3][4] = {{0}};
    for (int i = 0; i < 4; i++) {
      float v[3] = {rx[i] - mx, ry[i] - my, 1}, s = (float)(axis ? py[i] : px[i]);
      for (int r = 0; r < 3; r++) { for (int c = 0; c < 3; c++) m[r][c] += v[r] * v[c]; m[r][3] += v[r] * s; }
    }
    if (!solve3(m)) { ui_status("Touch calibration failed"); need_full = 1; return; }
    for (int k = 0; k < 3; k++) res[axis * 3 + k] = m[k][3];
    res[axis * 3 + 2] -= res[axis * 3] * mx + res[axis * 3 + 1] * my;
  }
  /* plausibility: the corners must land within 25 pixels */
  for (int i = 0; i < 4; i++) {
    float x = res[0] * rx[i] + res[1] * ry[i] + res[2], y = res[3] * rx[i] + res[4] * ry[i] + res[5];
    if (fabsf(x - px[i]) > 25 || fabsf(y - py[i]) > 25) { ui_status("Touch calibration failed, try again"); need_full = 1; return; }
  }
  memcpy(cfg.touch, res, sizeof res);
  cfg.touch_ok = 1;
  ui_status(cfg_save() ? "Touch calibrated and saved" : "Touch calibrated, save failed");
  need_full = 1;
}

/* ---------------- menu ---------------- */
static const char *v_flip(void) { return cfg.flip ? "ports right" : "ports left"; }
static const char *speed_names[3] = {"Fast", "Normal", "Precise"};
static const char *v_speed(void) { return speed_names[cfg.speed % 3]; }
static const char *v_page(void) { return page ? "credits" : "device"; }
static const char *v_reset(void) { return reset_armed && now_ms() - reset_armed < 3000 ? "tap again" : "defaults"; }
static void a_touch(int i) { (void)i; touch_calibrate(); }
static void a_flip(int i) { (void)i; cfg.flip = !cfg.flip; lcd_set_flip(cfg.flip); need_full = 1; }
static void a_speed(int i) { (void)i; cfg.speed = (uint8_t)((cfg.speed + 1) % 3); }
static void a_page(int i) { (void)i; page = !page; need_plot = 1; }
static void a_save(int i) { (void)i; ui_status("Saving" CH_ELLIPSIS); ui_redraw(); ui_status(cfg_save() ? "Settings saved" : "Save failed"); }
static void a_reset(int i) {
  (void)i;
  if (reset_armed && now_ms() - reset_armed < 3000) {
    float t[6]; uint8_t ok = cfg.touch_ok; memcpy(t, cfg.touch, sizeof t);
    cfg_defaults(); memcpy(cfg.touch, t, sizeof t); cfg.touch_ok = ok;   /* keep the touch calibration */
    cal_off(); lcd_set_flip(0); vna_set_range(cfg.start, cfg.stop);
    reset_armed = 0; ui_status("Defaults restored (not saved yet)"); need_full = 1;
  } else reset_armed = now_ms();
}
static const char *v_savev(void) { return "settings to flash"; }
static const char *v_lang(void) { return (cfg.lang & 1) ? "Deutsch" : "English"; }
static void a_lang(int i) { (void)i; cfg.lang ^= 1; need_full = 1; }
static const char *v_ref(void) { return (cfg.lang & 2) ? "75 " CH_OHM : "50 " CH_OHM; }
static void a_ref(int i) { (void)i; cfg.lang ^= 2; need_full = 1; }
static const menu_t m_setup = {"SETUP", 8, {
  {"TOUCH CAL", 0, a_touch, 0}, {"SCREEN", v_flip, a_flip, 0}, {"SPEED", v_speed, a_speed, 0},
  {"SAVE", v_savev, a_save, 1}, {"RESET", v_reset, a_reset, 0}, {"PAGE", v_page, a_page, 0}, {"LANGUAGE", v_lang, a_lang, 0}, {"REFERENCE", v_ref, a_ref, 0}}};

void scr_setup_enter(void) { page = 0; menu_set(&m_setup); }
void scr_setup_event(const event_t *e) {
  if (e->type == EV_TOUCH_DOWN) side_touch(e->x, e->y);
  else if (e->type == EV_KEY_PUSH) a_page(0);
}

/* ---------------- start screen ---------------- */
/* the start screen picture: a bench network analyzer in the style of 1980s lab equipment
   (light grey front, dark frame, light keys, one blue key), drawn freely with our own name plate */
static float sc;                                        /* size of the drawing */
#define P(v) ((int)((v) * sc + 0.5f))
static void instrument(int ox, int oy, float scale) {
  sc = scale;
  const color_t frame = HEX(0x2C2D2B), panel = HEX(0xC4C0B3), panel2 = HEX(0xB2AEA1), key = HEX(0xE4E0D4);
  const color_t keyd = HEX(0x77756C), blue = HEX(0x3E6DB0), glass = HEX(0x05140A), grat = HEX(0x1C4426);
  const color_t metal = HEX(0xC9CDC5), ink = HEX(0x3A3A36);
  const int W = P(304), H = P(196);
  /* frame with handles and feet */
  gfx_round(ox - P(8), oy + P(30), P(12), H - P(60), 4, HEX(0x5A5B57));
  gfx_round(ox + W - P(4), oy + P(30), P(12), H - P(60), 4, HEX(0x5A5B57));
  gfx_fill(ox + P(18), oy + H, P(40), P(6), frame); gfx_fill(ox + W - P(58), oy + H, P(40), P(6), frame);
  gfx_round(ox, oy, W, H, 6, frame);
  gfx_round(ox + P(5), oy + P(5), W - P(10), H - P(10), 3, panel);
  /* dark band along the top with the name plate */
  gfx_fill(ox + P(5), oy + P(5), W - P(10), P(18) + 2, frame);
  gfx_text(ox + P(14), oy + P(5) - 1, &f_small, HEX(0xE8E6DE), AL_LEFT, "BoscoVNA");
  if (sc > 0.9f) gfx_text(ox + W - P(14), oy + P(5), &f_small, HEX(0xB8B6AE), AL_RIGHT, "NETWORK ANALYZER");
  /* screen in a dark bezel */
  int sx = ox + P(14), sy = oy + P(30), sw = P(148), sh = P(112);
  gfx_round(sx, sy, sw, sh, 6, frame);
  gfx_round(sx + P(7), sy + P(7), sw - P(14), sh - P(14), P(10), glass);
  int gx0 = sx + P(14), gy0 = sy + P(14), gw = sw - P(28), gh = sh - P(28);
  for (int k = 0; k <= 10; k++) gfx_vline(gx0 + gw * k / 10, gy0, gh, grat);
  for (int k = 0; k <= 8; k++) gfx_hline(gx0, gy0 + gh * k / 8, gw, grat);
  float lx = 0, ly = 0;
  for (int k = 0; k <= 60; k++) {                       /* a resonance dip */
    float u = (k - 34) / 5.0f, y = gy0 + P(10) + (gh - P(18)) / (1 + u * u);
    float x = gx0 + gw * k / 60.0f;
    if (k) gfx_line2(lx, ly, x, y, T->accent_hi);
    lx = x; ly = y;
  }
  lx = 0;
  for (int k = 0; k <= 60; k++) {                       /* and a phase trace */
    float x = gx0 + gw * k / 60.0f, y = gy0 + gh * 0.55f - (gh * 0.35f) * atanf((k - 34) / 4.0f) / 1.6f;
    if (k) gfx_line(lx, ly, x, y, HEX(0x7FD39A));
    lx = x; ly = y;
  }
  gfx_tri(gx0 + gw * 34 / 60, gy0 + gh - P(8), 4, 0, T->text);
  /* soft keys with label lines */
  for (int k = 0; k < 8; k++) {
    gfx_round(sx + sw + P(6), sy + P(2 + k * 14), P(20), P(10), 2, key);
    gfx_hline(sx + sw + P(10), sy + P(6 + k * 14), P(12), keyd);
  }
  /* right: knob, key groups, entry keys */
  int rx = ox + P(202);
  gfx_fill(rx - P(4), oy + P(28), P(96), 1, panel2);
  for (int c = 0; c < 4; c++) gfx_round(rx + P(c * 23), oy + P(32), P(19), P(10), 2, key);       /* function keys */
  for (int c = 0; c < 4; c++) gfx_round(rx + P(c * 23), oy + P(46), P(19), P(10), 2, c == 0 ? blue : key);
  int kx = rx + P(22), ky = oy + P(82);
  gfx_disc(kx, ky, P(18), frame);
  gfx_disc(kx, ky, P(15), HEX(0x454642));
  gfx_circle(kx, ky, P(15), HEX(0x6A6B66));
  gfx_disc(kx + P(7), ky - P(7), P(3), HEX(0x6A6B66));
  for (int r = 0; r < 4; r++)                                                    /* number keys */
    for (int c = 0; c < 3; c++) gfx_round(rx + P(48 + c * 15), oy + P(64 + r * 12), P(12), P(9), 2, key);
  /* bottom: line switch, ports in a recess */
  gfx_round(sx, oy + P(156), P(26), P(22), 2, frame);
  gfx_fill(sx + P(6), oy + P(161), P(14), P(12), key);
  if (sc > 0.9f) gfx_text(sx + P(32), oy + P(159), &f_small, ink, AL_LEFT, "LINE");
  for (int k = 0; k < 3; k++) gfx_round(sx + P(78 + k * 24), oy + P(161), P(18), P(11), 2, key);
  gfx_round(rx - P(4), oy + P(134), P(96), P(50), 4, panel2);
  for (int k = 0; k < 2; k++) {
    int px = rx + P(18 + k * 48), py = oy + P(166);
    gfx_disc(px, py, P(12), metal);
    gfx_disc(px, py, P(8), HEX(0x7A7E78));
    gfx_disc(px, py, P(5), frame);
    gfx_disc(px, py, P(2), metal);
  }
}
#undef P

static void splash_draw(void *ctx) {
  (void)ctx;
  gfx_fill(0, 0, LCD_W, LCD_H, T->bg);
  instrument(34, 86, 0.76f);
  int tx = 318;
  gfx_mask(tx, 84, &img_word_bosco, T->text);
  gfx_mask(tx, 84, &img_word_vna, T->accent_hi);
  gfx_text(tx + 2, 160, &f_big, T->text, AL_LEFT, "by DA6BOC");
  gfx_text(tx + 2, 212, &f_head, T->muted, AL_LEFT, "for NanoVNA-F HW3.1");
  gfx_text(tx + 2, 248, &f_body, T->faint, AL_LEFT, "Version " BOSCOVNA_VERSION "   GPL v3");
  gfx_hline(60, 304, LCD_W - 120, T->line);
  gfx_mask((LCD_W - img_logo_text.w) / 2, 332, &img_logo_text, T->text);
  gfx_mask((LCD_W - img_logo_text.w) / 2, 332, &img_logo_trace, T->accent);
  gfx_text(400, 418, &f_head, T->muted, AL_CENTER, "A company of BoscoLab, Rudolf Schuba, DA6BOC");
}
void splash(void) { gfx_render(0, 0, LCD_W, LCD_H, splash_draw, 0); }
