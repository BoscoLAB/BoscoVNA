/*
 * BoscoVNA by DA6BOC: calibration screen and guided calibration.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#include <string.h>
#include "ui.h"
#include "hw.h"

static const char *std_names[CAL_STEPS] = {"OPEN", "SHORT", "LOAD", "THRU", "ISOLATION"};
static const char *std_help[CAL_STEPS] = {
  "Open standard on PORT 1", "Short standard on PORT 1", "50 " CH_OHM " load on PORT 1",
  "Cable from PORT 1 to PORT 2", "Loads on PORT 1 and PORT 2"};
static int working = 1;            /* a new calibration was started on this screen */
static int busy_step = -1, prog_i, prog_n;

/* ---------------- progress ---------------- */
#define PR_X 40
#define PR_Y 420
#define PR_W 552
static void prog_draw(void *ctx) {
  (void)ctx;
  gfx_fill(PR_X - 4, PR_Y - 4, PR_W + 8, 18, T->bg);
  gfx_round(PR_X, PR_Y, PR_W, 10, 5, T->panel2);
  int w = prog_n ? PR_W * (prog_i + 1) / prog_n : 0;
  if (w > 10) gfx_round(PR_X, PR_Y, w, 10, 5, T->accent_hi);
}
static void progress(int i, int n) {
  prog_i = i; prog_n = n;
  if ((i & 7) == 7 || i == n - 1) gfx_render(PR_X - 4, PR_Y - 4, PR_W + 8, 18, prog_draw, 0);
}

/* ---------------- screen ---------------- */
#define CARD_Y 136
#define CARD_W 112
#define CARD_H 140
static int card_x(int k) { return 16 + k * (CARD_W + 8); }

void scr_cal_draw(void *ctx) {
  (void)ctx;
  gfx_fill(0, TOP_H, SIDE_X, 480 - TOP_H, T->bg);
  char b[48], *p;
  gfx_text(20, TOP_H + 12, &f_head, T->text, AL_LEFT, "Calibration");
  p = fmt_freq(b, cal.points ? cal.start : cfg.start, 3); p = strapp(p, lang("  to  "));
  p = fmt_freq(p, cal.points ? cal.stop : cfg.stop, 3); p = strapp(p, "    ");
  p = fmt_int(p, cal.points ? cal.points : cfg.points); strapp(p, lang(" points"));
  gfx_text(20, TOP_H + 46, &f_body, T->muted, AL_LEFT, b);
  if (cal.points && (cal.start != cfg.start || cal.stop != cfg.stop || cal.points != cfg.points))
    gfx_text(20, TOP_H + 70, &f_small, T->warn, AL_LEFT, "Sweep differs from the calibration: values are interpolated");

  for (int k = 0; k < CAL_STEPS; k++) {
    int x = card_x(k), done = (cal.done >> k) & 1, act = busy_step == k;
    gfx_round(x, CARD_Y, CARD_W, CARD_H, 10, act ? T->accent_dark : T->panel);
    if (done) gfx_frame(x, CARD_Y, CARD_W, CARD_H, 2, T->accent_hi);
    gfx_text(x + CARD_W / 2, CARD_Y + 14, &f_bold, T->text, AL_CENTER, std_names[k]);
    gfx_text(x + CARD_W / 2, CARD_Y + 40, &f_small, T->faint, AL_CENTER, k < 3 ? "PORT 1" : "PORT 1 + 2");
    /* state symbol */
    int cx = x + CARD_W / 2, cy = CARD_Y + 86;
    if (act) gfx_text(cx, cy - 12, &f_body, T->accent_hi, AL_CENTER, CH_ELLIPSIS);
    else if (done) {
      gfx_disc(cx, cy, 18, T->accent);
      gfx_line2(cx - 8, cy, cx - 2, cy + 7, T->on_accent);
      gfx_line2(cx - 2, cy + 7, cx + 9, cy - 7, T->on_accent);
    } else gfx_circle(cx, cy, 18, T->grid2);
    gfx_text(cx, CARD_Y + 112, &f_small, done ? T->accent_hi : T->muted, AL_CENTER, done ? "measured" : k < 3 ? "tap to measure" : "optional");
  }
  const char *hint = busy_step >= 0 ? std_help[busy_step] :
    (cal.done & 7) == 7 ? "Tap APPLY to use it, then SAVE it to a slot" :
    "Connect each standard and tap its card.";
  gfx_text(20, CARD_Y + CARD_H + 12, &f_body, busy_step >= 0 ? T->text : T->muted, AL_LEFT, hint);
  gfx_text(20, CARD_Y + CARD_H + 40, &f_small, T->faint, AL_LEFT, "OPEN, SHORT and LOAD correct S11. THRU (and ISOLATION) correct S21.");

  /* slots */
  for (int s = 1; s <= NSLOTS; s++) {
    uint32_t a, e; uint16_t n;
    int x = 16 + (s - 1) * 204, y = 352;
    gfx_round(x, y, 196, 56, 8, cfg.cal_slot == s ? T->accent_dark : T->panel);
    p = strapp(b, lang("SLOT ")); fmt_int(p, s);
    gfx_text(x + 12, y + 6, &f_small, T->muted, AL_LEFT, b);
    if (cal_slot_info(s, &a, &e, &n)) {
      p = fmt_freq(b, a, 1); p = strapp(p, " " CH_RIGHT " "); fmt_freq(p, e, 1);
      gfx_text(x + 12, y + 28, &f_small, T->text, AL_LEFT, b);
    } else gfx_text(x + 12, y + 28, &f_small, T->faint, AL_LEFT, "empty");
  }
}

static void measure(int k) {
  if (!working || !cal.points) { cal_begin(); working = 1; }
  busy_step = k;
  gfx_render(0, TOP_H, SIDE_X, 480 - TOP_H, scr_cal_draw, 0);
  int ok = cal_measure(k, progress);
  busy_step = -1;
  if (!ok) ui_status("No signal, check the hardware");
  else { const char *w = cal_check(k); if (w) ui_status(w); }
  need_plot = need_top = 1;
}

/* ---------------- menu ---------------- */
static const menu_t m_save, m_load;
static void a_new(int i) { (void)i; cal_begin(); working = 1; need_plot = 1; }
static void a_apply(int i) {
  (void)i;
  if (!(cal.done & 7) && !(cal.done & (1 << CAL_THRU))) { ui_status("Measure the standards first"); return; }
  cal_finish(); cfg.cal_slot = 0; working = 0; ui_status("Calibration applied"); need_plot = need_top = 1;
}
static void a_save_menu(int i) { (void)i; menu_push(&m_save); }
static void a_load_menu(int i) { (void)i; menu_push(&m_load); }
static void a_off(int i) { (void)i; cal_off(); ui_status("Correction off"); need_plot = need_top = 1; }
static void a_save(int i) {
  if (vna_cal_state() == 0) { ui_status("Apply a calibration first"); return; }
  ui_status("Saving" CH_ELLIPSIS); ui_redraw();
  if (cal_save(i + 1)) { cfg.cal_slot = (uint8_t)(i + 1); cfg_save(); ui_status("Saved"); }
  else ui_status("Save failed");
  menu_back(0); need_plot = need_top = 1;
}
static void a_load(int i) {
  if (cal_load(i + 1)) {
    cfg.cal_slot = (uint8_t)(i + 1);
    vna_set_range(cal.start, cal.stop); vna_set_points(cal.points);
    working = 0; ui_status("Loaded, sweep set to its range");
  } else ui_status("Slot is empty");
  menu_back(0); need_plot = need_top = 1;
}
static char sl[3][24];
static const char *v_slot(int s) {
  uint32_t a, e; uint16_t n;
  if (!cal_slot_info(s, &a, &e, &n)) return "empty";
  char *p = fmt_freq(sl[s - 1], a, 0); p = strapp(p, CH_RIGHT); fmt_freq(p, e, 0);
  return sl[s - 1];
}
static const char *v_s1(void) { return v_slot(1); }
static const char *v_s2(void) { return v_slot(2); }
static const char *v_s3(void) { return v_slot(3); }
static const menu_t m_save = {"SAVE", 3, {{"SAVE 1", v_s1, a_save, 0}, {"SAVE 2", v_s2, a_save, 0}, {"SAVE 3", v_s3, a_save, 0}}};
static const menu_t m_load = {"LOAD", 3, {{"LOAD 1", v_s1, a_load, 0}, {"LOAD 2", v_s2, a_load, 0}, {"LOAD 3", v_s3, a_load, 0}}};
static const char *v_state(void) {
  int s = vna_cal_state();
  return s == 1 ? "active" : s == 2 ? "interpolated" : s == 3 ? "outside range" : "off";
}
static const char *v_off(void) { return "no correction"; }
static const menu_t m_cal = {"CAL", 5, {
  {"NEW", 0, a_new, 0}, {"APPLY", v_state, a_apply, 1}, {"SAVE", 0, a_save_menu, 0},
  {"RECALL", 0, a_load_menu, 0}, {"OFF", v_off, a_off, 0}}};

void scr_cal_enter(void) { menu_set(&m_cal); }

void scr_cal_event(const event_t *e) {
  if (e->type == EV_KEY_PUSH_LONG) { menu_back(0); return; }
  if (e->type != EV_TOUCH_DOWN) return;
  if (side_touch(e->x, e->y)) return;
  if (e->y >= CARD_Y && e->y < CARD_Y + CARD_H)
    for (int k = 0; k < CAL_STEPS; k++)
      if (e->x >= card_x(k) && e->x < card_x(k) + CARD_W) { measure(k); return; }
}

/* ---------------- guided calibration (dialog) ---------------- */
typedef struct { int step, n, k; } wz_t;
#define WZ_X 116
#define WZ_Y 110
#define WZ_W 400
#define WZ_H 280
static void wz_draw(void *ctx) {
  wz_t *w = ctx;
  gfx_round(WZ_X, WZ_Y, WZ_W, WZ_H, 12, T->panel);
  gfx_frame(WZ_X, WZ_Y, WZ_W, WZ_H, 1, T->line);
  char b[24], *p = strapp(b, lang("Step ")); p = fmt_int(p, w->k + 1); p = strapp(p, lang(" of ")); fmt_int(p, w->n);
  gfx_text(WZ_X + 20, WZ_Y + 16, &f_small, T->muted, AL_LEFT, b);
  gfx_text(WZ_X + 20, WZ_Y + 44, &f_big, T->text, AL_LEFT, std_names[w->step]);
  gfx_text(WZ_X + 20, WZ_Y + 104, &f_body, T->muted, AL_LEFT, std_help[w->step]);
  gfx_round(WZ_X + 20, WZ_Y + 200, 170, 56, 8, T->panel2);
  gfx_text(WZ_X + 105, WZ_Y + 216, &f_bold, T->text, AL_CENTER, "CANCEL");
  gfx_round(WZ_X + 210, WZ_Y + 200, 170, 56, 8, T->accent);
  gfx_text(WZ_X + 295, WZ_Y + 216, &f_bold, T->on_accent, AL_CENTER, "MEASURE");
}
static int wz_bar_x;
static void wz_prog_draw(void *ctx) {
  (void)ctx;
  gfx_fill(WZ_X + 20, WZ_Y + 160, WZ_W - 40, 12, T->panel);
  gfx_round(WZ_X + 20, WZ_Y + 160, WZ_W - 40, 10, 5, T->panel2);
  if (wz_bar_x > 10) gfx_round(WZ_X + 20, WZ_Y + 160, wz_bar_x, 10, 5, T->accent_hi);
}
static void wz_progress(int i, int n) {
  wz_bar_x = (WZ_W - 40) * (i + 1) / n;
  if ((i & 7) == 7 || i == n - 1) gfx_render(WZ_X + 20, WZ_Y + 160, WZ_W - 40, 12, wz_prog_draw, 0);
}

int cal_wizard(int s11_only) {
  static const int seq[4] = {CAL_OPEN, CAL_SHORT, CAL_LOAD, CAL_THRU};
  wz_t w; w.n = s11_only ? 3 : 4;
  cal_begin();
  for (w.k = 0; w.k < w.n; w.k++) {
    w.step = seq[w.k];
    gfx_render(WZ_X, WZ_Y, WZ_W, WZ_H, wz_draw, &w);
    event_t e;
    for (;;) {
      if (!ui_poll(&e)) continue;
      if (e.type == EV_KEY_PUSH) break;
      if (e.type == EV_KEY_PUSH_LONG) { cal_off(); return 0; }
      if (e.type != EV_TOUCH_DOWN || e.y < WZ_Y + 196 || e.y > WZ_Y + 260) continue;
      if (e.x >= WZ_X + 20 && e.x < WZ_X + 190) { cal_off(); need_full = 1; return 0; }
      if (e.x >= WZ_X + 210 && e.x < WZ_X + 380) break;
    }
    if (!cal_measure(w.step, wz_progress)) { cal_off(); ui_status("No signal, check the hardware"); need_full = 1; return 0; }
    const char *warn = cal_check(w.step);
    static int8_t retried = -1;
    if (warn && retried != w.k) { retried = (int8_t)w.k; ui_status(warn); ui_redraw(); w.k--; continue; }  /* once more; a second time it is accepted */
    retried = -1;
  }
  cal_finish();
  cfg.cal_slot = 0;
  working = 0;
  need_full = 1;
  return 1;
}
