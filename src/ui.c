/*
 * BoscoVNA by DA6BOC: user interface basics (input, widgets, menus, keypad, top bar).
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#include <string.h>
#include <math.h>
#include "ui.h"
#include "hw.h"

uint8_t tab = TAB_VNA;
uint8_t need_full = 1, need_plot, need_side, need_bottom, need_top;
static char status_msg[48];
static uint32_t status_until;
static uint8_t need_toast;
static int toast_x, toast_w;

/* ---------------- formatting ---------------- */
char *strapp(char *b, const char *s) { while (*s) *b++ = *s++; *b = 0; return b; }
char *fmt_int(char *b, int32_t v) {
  char t[12]; int n = 0; uint32_t u = v < 0 ? (uint32_t)-v : (uint32_t)v;
  do { t[n++] = (char)('0' + u % 10); u /= 10; } while (u);
  if (v < 0) *b++ = '-';
  while (n) *b++ = t[--n];
  *b = 0;
  return b;
}
char *fmt_hex(char *b, uint32_t v, int digits) {
  for (int i = digits - 1; i >= 0; i--) { b[i] = "0123456789ABCDEF"[v & 15]; v >>= 4; }
  b[digits] = 0;
  return b + digits;
}
char *fmt_float(char *b, float v, int dec) {
  if (isnan(v)) return strapp(b, "---");
  if (v < 0) { *b++ = '-'; v = -v; }
  float p = 1; for (int i = 0; i < dec; i++) p *= 10;
  uint32_t u = (uint32_t)(v * p + 0.5f);
  b = fmt_int(b, (int32_t)(u / (uint32_t)p));
  if (dec) {
    *b++ = '.';
    uint32_t fr = u % (uint32_t)p;
    for (uint32_t q = (uint32_t)p / 10; q; q /= 10) *b++ = (char)('0' + fr / q % 10);
    *b = 0;
  }
  return b;
}
/* digits = significant digits after the unit point, trailing zeros kept */
char *fmt_freq(char *b, uint32_t hz, int digits) {
  const char *u; uint32_t div;
  if (hz >= 1000000000u) { u = " GHz"; div = 1000000000u; }
  else if (hz >= 1000000u) { u = " MHz"; div = 1000000u; }
  else if (hz >= 1000u) { u = " kHz"; div = 1000u; }
  else { u = " Hz"; div = 1; }
  b = fmt_int(b, (int32_t)(hz / div));
  if (div > 1 && digits > 0) {
    *b++ = '.';
    uint32_t r = hz % div;
    for (uint32_t q = div / 10; q && digits; q /= 10, digits--) *b++ = (char)('0' + r / q % 10);
  }
  return strapp(b, u);
}

/* decimal number times a power of ten, without floating point: "14.2" with unit 1e6 -> 14200000.
   Accepts digits, one point and an exponent ("1.4e8"). Saturates at 4.2e9. */
uint32_t parse_dec(const char *s, int pow10, const char **end) {
  uint64_t m = 0; int frac = 0, dot = 0, exp = 0;
  while ((*s >= '0' && *s <= '9') || (*s == '.' && !dot)) {
    if (*s == '.') dot = 1;
    else if (m < 100000000000000000ull) { m = m * 10 + (uint64_t)(*s - '0'); if (dot) frac++; }
    s++;
  }
  if (*s == 'e' || *s == 'E') {
    int neg = 0; s++;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') exp = exp * 10 + (*s++ - '0');
    if (neg) exp = -exp;
  }
  if (end) *end = s;
  int e = pow10 + exp - frac;
  while (e > 0) { if (m > 4200000000ull) return 4200000000u; m *= 10; e--; }
  while (e < -1) { m /= 10; e++; }
  if (e == -1) m = (m + 5) / 10;
  return m > 4200000000ull ? 4200000000u : (uint32_t)m;
}

/* ---------------- widgets ---------------- */
void ui_card(int x, int y, int w, int h, color_t c) { gfx_round(x, y, w, h, 8, c); }

/* style 0 normal, 1 accent (selected), 2 dim */
void ui_button(int x, int y, int w, int h, const char *label, const char *value, int style) {
  color_t bg = style == 1 ? T->accent : T->panel2, fg = style == 1 ? T->on_accent : (style == 2 ? T->faint : T->text);
  color_t fv = style == 1 ? T->on_accent : T->accent_hi;
  gfx_round(x, y, w, h, 8, bg);
  const font_t *fl = gfx_text_width(&f_bold, label) <= w - 20 ? &f_bold : &f_small;
  if (value && *value) {
    gfx_text(x + 12, y + h / 2 - 21, fl, fg, AL_LEFT, label);
    gfx_text(x + 12, y + h / 2 + 1, &f_small, fv, AL_LEFT, value);
  } else if (style == 2) gfx_text(x + w / 2, y + (h - fl->height) / 2, fl, fg, AL_CENTER, label);
  else gfx_text(x + 12, y + (h - fl->height) / 2, fl, fg, AL_LEFT, label);
}

/* ---------------- menus ---------------- */
static const menu_t *mstack[5];
static int mdepth;
void menu_set(const menu_t *m) { mstack[0] = m; mdepth = 1; need_side = 1; }
void menu_push(const menu_t *m) { if (mdepth < 5) mstack[mdepth++] = m; need_side = 1; }
void menu_back(int i) { (void)i; if (mdepth > 1) mdepth--; need_side = 1; }
const menu_t *menu_cur(void) { return mdepth ? mstack[mdepth - 1] : 0; }

static int side_slots(int *bh) {
  const menu_t *m = menu_cur();
  int n = m ? m->n + (mdepth > 1) : 0;
  if (n < 1) n = 1;
  int h = (480 - TOP_H - 8) / n - 6;
  if (h > 58) h = 58;
  *bh = h;
  return n;
}

void side_draw(void *ctx) {
  (void)ctx;
  gfx_fill(SIDE_X, TOP_H, SIDE_W, 480 - TOP_H, T->bg);
  gfx_vline(SIDE_X, TOP_H, 480 - TOP_H, T->line);
  const menu_t *m = menu_cur();
  if (!m) return;
  int bh, n = side_slots(&bh);
  for (int i = 0; i < n; i++) {
    int y = TOP_H + 6 + i * (bh + 6);
    if (i < m->n) {
      const item_t *it = &m->it[i];
      ui_button(SIDE_X + 8, y, SIDE_W - 14, bh, it->label, it->value ? it->value() : 0, it->accent ? 1 : 0);
    } else ui_button(SIDE_X + 8, y, SIDE_W - 14, bh, CH_LEFT " BACK", 0, 2);
  }
}

int side_touch(int x, int y) {
  if (x < SIDE_X) return 0;
  const menu_t *m = menu_cur();
  if (!m) return 1;
  int bh, n = side_slots(&bh);
  int i = (y - TOP_H - 6) / (bh + 6);
  if (i < 0 || i >= n) return 1;
  if (i < m->n) { if (m->it[i].act) m->it[i].act(i); }
  else menu_back(0);
  need_side = 1;
  return 1;
}

/* ---------------- top bar ---------------- */
static const char *tab_names[TAB_COUNT] = {"VNA", "ANTENNA", "CABLE", "SPECTRUM", "CAL", "SETUP"};
static int16_t tab_x[TAB_COUNT + 1];
static void tab_layout(void) {
  int x = 4;
  for (int i = 0; i < TAB_COUNT; i++) { tab_x[i] = (int16_t)x; x += gfx_text_width(&f_bold, tab_names[i]) + 22; }
  tab_x[TAB_COUNT] = (int16_t)x;
}
int ui_tab_at(int x) {
  tab_layout();
  for (int i = 0; i < TAB_COUNT; i++) if (x >= tab_x[i] && x < tab_x[i + 1]) return i;
  return -1;
}

float battery_v(void) {
  static uint32_t t; static float v;
  if (!t || now_ms() - t > 5000) { v = (float)bat_mv() / 1000.0f; t = now_ms() | 1; }
  return v;
}

void ui_status(const char *s) {
  strncpy(status_msg, s, sizeof status_msg - 1);
  status_until = now_ms() + 2500;
  toast_w = gfx_text_width(&f_body, status_msg) + 48;
  toast_x = (SIDE_X - toast_w) / 2;
  need_toast = 1;
}

void ui_top(void *ctx) {
  (void)ctx;
  gfx_fill(0, 0, LCD_W, TOP_H, T->panel);
  gfx_hline(0, TOP_H - 1, LCD_W, T->line);
  tab_layout();
  for (int i = 0; i < TAB_COUNT; i++) {
    int x = tab_x[i], w = tab_x[i + 1] - x - 2;
    if (i == tab) gfx_round(x, 5, w, TOP_H - 10, 8, T->accent);
    gfx_text(x + w / 2, 9, &f_bold, i == tab ? T->on_accent : T->muted, AL_CENTER, tab_names[i]);
  }
  /* battery */
  char b[16];
  float v = battery_v();
  int pct = (int)((v - 3.3f) * 100.0f / 0.9f);
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  int bx = LCD_W - 58;
  gfx_frame(bx, 12, 34, 16, 2, pct < 15 ? T->bad : T->muted);
  gfx_fill(bx + 34, 16, 3, 8, T->muted);
  gfx_fill(bx + 4, 16, (26 * pct) / 100, 8, pct < 15 ? T->bad : T->good);
  strapp(fmt_int(b, pct), "%");
  gfx_text(bx - 6, 11, &f_small, T->muted, AL_RIGHT, b);
  /* calibration state */
  int cs = vna_cal_state();
  const char *ct = cs == 0 ? "NO CAL" : cs == 1 ? "CAL" : cs == 2 ? "CAL ~" : "CAL ?";
  if (cs && cfg.cal_slot) { static char t2[12]; char *p = strapp(t2, ct); *p++ = ' '; fmt_int(p, cfg.cal_slot); ct = t2; }
  color_t cc = cs == 1 || cs == 2 ? T->good : cs == 3 ? T->warn : T->warn;
  int cw = gfx_text_width(&f_small, ct) + 20, cxp = bx - 60 - cw;
  gfx_round(cxp, 9, cw, 22, 11, cs == 1 || cs == 2 ? T->accent_dark : HEX(0x4A3A12));
  gfx_text(cxp + cw / 2, 11, &f_small, cc, AL_CENTER, ct);
  if (sweep_hold) {
    int hx = cxp - 70;
    gfx_round(hx, 9, 60, 22, 11, HEX(0x4A1A16));
    gfx_text(hx + 30, 11, &f_small, T->bad, AL_CENTER, "HOLD");
  }
}

/* short messages: a toast above the bottom of the main area */
#define TOAST_Y 384
static void toast_draw(void *ctx) {
  (void)ctx;
  gfx_fill(toast_x, TOAST_Y, toast_w, 40, T->bg);
  gfx_round(toast_x, TOAST_Y, toast_w, 40, 20, T->panel2);
  gfx_frame(toast_x + 18, TOAST_Y + 39, toast_w - 36, 1, 1, T->accent_hi);
  gfx_text(toast_x + toast_w / 2, TOAST_Y + 10, &f_body, T->text, AL_CENTER, status_msg);
}

/* ---------------- input ---------------- */
static uint8_t tdown, tcount, tmiss;
static int16_t tlx, tly;
static uint8_t kprev;
static uint32_t kt0, krep;
static uint8_t klong;

/* events from the USB commands "touch" and "key" (remote control from the PC) */
static event_t rq[4];
static uint8_t rq_n;
void ui_inject(int type, int x, int y) {
  if (rq_n < 4) { rq[rq_n].type = (uint8_t)type; rq[rq_n].x = (int16_t)x; rq[rq_n].y = (int16_t)y; rq_n++; }
}

int ui_poll(event_t *e) {
  e->type = EV_NONE;
  if (rq_n) { *e = rq[0]; for (int i = 1; i < rq_n; i++) rq[i - 1] = rq[i]; rq_n--; return 1; }
  if (status_msg[0] && now_ms() >= status_until) { status_msg[0] = 0; need_plot = need_bottom = 1; }
  /* keys */
  int k = buttons();
  uint32_t now = now_ms();
  if (k != kprev) {
    int pressed = k & ~kprev, released = kprev & ~k;
    kprev = (uint8_t)k;
    if (pressed & BTN_UP) { e->type = EV_KEY_UP; kt0 = now; krep = now + 450; return 1; }
    if (pressed & BTN_DOWN) { e->type = EV_KEY_DOWN; kt0 = now; krep = now + 450; return 1; }
    if (pressed & BTN_PUSH) { kt0 = now; klong = 0; }
    if ((released & BTN_PUSH) && !klong) { e->type = EV_KEY_PUSH; return 1; }
  } else if (k) {
    if ((k & BTN_PUSH) && !klong && now - kt0 > 700) { klong = 1; e->type = EV_KEY_PUSH_LONG; return 1; }
    if ((k & (BTN_UP | BTN_DOWN)) && now >= krep) { krep = now + 70; e->type = (k & BTN_UP) ? EV_KEY_UP : EV_KEY_DOWN; return 1; }
  }
  /* touch: every 8 ms is enough, the read takes time */
  static uint32_t tpoll;
  if (now - tpoll < 8) return 0;
  tpoll = now;
  int rx, ry;
  {
    if (touch_raw(&rx, &ry)) {
      float sx = cfg.touch[0] * rx + cfg.touch[1] * ry + cfg.touch[2];
      float sy = cfg.touch[3] * rx + cfg.touch[4] * ry + cfg.touch[5];
      int x = (int)sx, y = (int)sy;
      if (x < 0) x = 0;
      if (x > LCD_W - 1) x = LCD_W - 1;
      if (y < 0) y = 0;
      if (y > LCD_H - 1) y = LCD_H - 1;
      tmiss = 0;
      if (!tdown) {
        if (++tcount >= 2) { tdown = 1; tlx = (int16_t)x; tly = (int16_t)y; e->type = EV_TOUCH_DOWN; e->x = tlx; e->y = tly; return 1; }
      } else if ((x - tlx) * (x - tlx) + (y - tly) * (y - tly) > 9) {
        tlx = (int16_t)x; tly = (int16_t)y; e->type = EV_TOUCH_MOVE; e->x = tlx; e->y = tly; return 1;
      }
    } else {
      tcount = 0;
      if (tdown && ++tmiss >= 3) { tdown = 0; e->type = EV_TOUCH_UP; e->x = tlx; e->y = tly; return 1; }
    }
  }
  return 0;
}

/* ---------------- keypad ---------------- */
typedef struct { const char *title; char entry[16]; int n; const char *const *units; } kp_t;
#define KP_X 150
#define KP_Y 60
#define KP_W 500
#define KP_H 380
static const char *kp_keys[] = {"7", "8", "9", 0, "4", "5", "6", 0, "1", "2", "3", 0, "0", ".", CH_LEFT, 0};
static const char *const fq_units[4] = {"GHz", "MHz", "kHz", "Hz"};
static const int8_t fq_pw[4] = {9, 6, 3, 0};
static void kp_draw(void *ctx) {
  kp_t *k = ctx;
  gfx_round(KP_X, KP_Y, KP_W, KP_H, 12, T->panel);
  gfx_frame(KP_X, KP_Y, KP_W, KP_H, 1, T->line);
  gfx_text(KP_X + 20, KP_Y + 14, &f_bold, T->muted, AL_LEFT, k->title);
  gfx_text(KP_X + KP_W - 20, KP_Y + 14, &f_bold, T->bad, AL_RIGHT, "CANCEL");
  gfx_round(KP_X + 16, KP_Y + 46, KP_W - 32, 56, 8, T->bg);
  gfx_text(KP_X + KP_W - 32, KP_Y + 52, &f_big, T->text, AL_RIGHT, k->n ? k->entry : "0");
  for (int i = 0; i < 16; i++) {
    int c = i % 4, r = i / 4;
    int x = KP_X + 16 + c * 118, y = KP_Y + 116 + r * 64;
    int unit = c == 3;
    gfx_round(x, y, 110, 56, 8, unit ? T->accent_dark : T->panel2);
    gfx_text(x + 55, y + 16, &f_head, T->text, AL_CENTER, unit ? k->units[r] : kp_keys[i]);
  }
}
/* a number with one of four units; the value is the text times 10^pw[unit] */
int keypad_value(const char *title, const char *const units[4], const int8_t pw[4], uint32_t *out) {
  kp_t k; memset(&k, 0, sizeof k); k.title = title; k.units = units;
  gfx_render(KP_X, KP_Y, KP_W, KP_H, kp_draw, &k);
  event_t e;
  for (;;) {
    if (!ui_poll(&e)) continue;
    if (e.type == EV_KEY_PUSH_LONG) break;
    if (e.type != EV_TOUCH_DOWN) continue;
    int x = e.x, y = e.y;
    if (y < KP_Y + 44 && x > KP_X + KP_W - 140) break;           /* cancel */
    if (x < KP_X || x > KP_X + KP_W || y < KP_Y + 116 || y > KP_Y + KP_H) {
      if (x < KP_X || x > KP_X + KP_W || y < KP_Y || y > KP_Y + KP_H) break;
      continue;
    }
    int c = (x - KP_X - 16) / 118, r = (y - KP_Y - 116) / 64;
    if (c < 0 || c > 3 || r < 0 || r > 3) continue;
    int i = r * 4 + c;
    if (c == 3) {                                                 /* unit: done */
      if (!k.n || !units[r][0]) { if (!k.n) break; continue; }
      *out = parse_dec(k.entry, pw[r], 0);
      need_full = 1;
      return 1;
    }
    const char *key = kp_keys[i];
    if (key[0] == '.') { if (!strchr(k.entry, '.') && k.n < 12) k.entry[k.n++] = '.'; }
    else if (key[0] >= '0' && key[0] <= '9') { if (k.n < 12) k.entry[k.n++] = key[0]; }
    else if (k.n) k.n--;
    k.entry[k.n] = 0;
    gfx_render(KP_X + 16, KP_Y + 46, KP_W - 32, 56, kp_draw, &k);
  }
  need_full = 1;
  return 0;
}

int keypad_freq(const char *title, uint32_t *hz) { return keypad_value(title, fq_units, fq_pw, hz); }

/* ---------------- tabs and redraw ---------------- */
void ui_set_tab(int t) {
  if (t == tab) return;
  if (tab == TAB_ANT) scr_ant_leave();
  if (tab == TAB_CABLE) scr_cable_leave();
  if (tab == TAB_SA) scr_sa_leave();
  tab = (uint8_t)t;
  if (t < TAB_CAL) cfg.lang = (uint8_t)((cfg.lang & 0x0F) | (t << 4));   /* start here next time (after SAVE) */
  switch (tab) {
    case TAB_VNA: scr_vna_enter(); break;
    case TAB_ANT: scr_ant_enter(); break;
    case TAB_CABLE: scr_cable_enter(); break;
    case TAB_SA: scr_sa_enter(); break;
    case TAB_CAL: scr_cal_enter(); break;
    default: scr_setup_enter(); break;
  }
  need_full = 1;
}

static void main_area(void *ctx) {
  switch (tab) {
    case TAB_VNA: scr_vna_draw_plot(ctx); break;
    case TAB_ANT: scr_ant_draw(ctx); break;
    case TAB_CABLE: scr_cable_draw(ctx); break;
    case TAB_SA: scr_sa_draw(ctx); break;
    case TAB_CAL: scr_cal_draw(ctx); break;
    default: scr_setup_draw(ctx); break;
  }
}

/* the whole screen in one pass, for the USB screenshot */
static void compose(void *ctx) {
  gfx_sub(0, 0, LCD_W, TOP_H, ui_top, ctx);
  gfx_sub(SIDE_X, TOP_H, SIDE_W, 480 - TOP_H, side_draw, ctx);
  if (tab == TAB_VNA) { gfx_sub(PLOT_X, PLOT_Y, PLOT_W, PLOT_H, main_area, ctx); gfx_sub(0, BOT_Y, SIDE_X, BOT_H, scr_vna_bottom, ctx); }
  else if (tab == TAB_SA) { gfx_sub(0, TOP_H, SIDE_X, BOT_Y - TOP_H, main_area, ctx); gfx_sub(0, BOT_Y, SIDE_X, BOT_H, scr_sa_bottom, ctx); }
  else gfx_sub(0, TOP_H, SIDE_X, 480 - TOP_H, main_area, ctx);
}
void ui_capture(void (*sink)(const color_t *px, int w, int h)) {
  if (tab == TAB_VNA) scr_vna_prepare();
  gfx_sink = sink;
  gfx_render(0, 0, LCD_W, LCD_H, compose, 0);
  gfx_sink = 0;
}

void ui_redraw(void) {
  if (need_full) { need_top = need_plot = need_side = need_bottom = 1; need_full = 0; }
  if (need_top) { gfx_render(0, 0, LCD_W, TOP_H, ui_top, 0); need_top = 0; }
  if (need_side) { gfx_render(SIDE_X, TOP_H, SIDE_W, 480 - TOP_H, side_draw, 0); need_side = 0; }
  if (need_plot) {
    if (tab == TAB_VNA) { scr_vna_prepare(); gfx_render(PLOT_X, PLOT_Y, PLOT_W, PLOT_H, main_area, 0); }
    else if (tab == TAB_SA) gfx_render(0, TOP_H, SIDE_X, BOT_Y - TOP_H, main_area, 0);
    else gfx_render(0, TOP_H, SIDE_X, 480 - TOP_H, main_area, 0);
    need_plot = 0; need_toast |= status_msg[0] != 0;
  }
  if (need_bottom) {
    if (tab == TAB_VNA) gfx_render(0, BOT_Y, SIDE_X, BOT_H, scr_vna_bottom, 0);
    else if (tab == TAB_SA) gfx_render(0, BOT_Y, SIDE_X, BOT_H, scr_sa_bottom, 0);
    need_bottom = 0; need_toast |= status_msg[0] != 0;
  }
  if (need_toast) { if (status_msg[0]) gfx_render(toast_x, TOAST_Y, toast_w, 40, toast_draw, 0); need_toast = 0; }
}
