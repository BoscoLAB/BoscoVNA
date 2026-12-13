/*
 * BoscoVNA by DA6BOC: user interface.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#pragma once
#include <stdint.h>
#include "gfx.h"
#include "vna.h"

#define BOSCOVNA_VERSION "0.4.1"

/* layout, landscape 800 x 480 */
#define TOP_H    40
#define SIDE_X   632
#define SIDE_W   (800 - SIDE_X)
#define BOT_Y    444
#define BOT_H    (480 - BOT_Y)
#define PLOT_X   0
#define PLOT_Y   TOP_H
#define PLOT_W   SIDE_X
#define PLOT_H   (BOT_Y - TOP_H)

enum { TAB_VNA, TAB_ANT, TAB_CABLE, TAB_SA, TAB_CAL, TAB_SETUP, TAB_COUNT };
int  ui_tab_at(int x);             /* tab under x in the top bar, -1 none */

/* events */
enum { EV_NONE, EV_TOUCH_DOWN, EV_TOUCH_MOVE, EV_TOUCH_UP, EV_KEY_UP, EV_KEY_DOWN, EV_KEY_PUSH, EV_KEY_PUSH_LONG };
typedef struct { uint8_t type; int16_t x, y; } event_t;

/* side menu */
typedef struct {
  const char *label;
  const char *(*value)(void);       /* second line, may be 0 */
  void (*act)(int i);
  uint8_t accent;                   /* drawn highlighted */
} item_t;
typedef struct { const char *title; uint8_t n; item_t it[8]; } menu_t;

extern uint8_t tab;
extern uint8_t need_full, need_plot, need_side, need_bottom, need_top;

/* widgets (draw inside gfx_render) */
void ui_button(int x, int y, int w, int h, const char *label, const char *value, int style);
void ui_card(int x, int y, int w, int h, color_t c);

/* formatting */
char *fmt_freq(char *b, uint32_t hz, int digits);      /* "14.2000 MHz" */
char *fmt_float(char *b, float v, int dec);
char *fmt_int(char *b, int32_t v);
char *fmt_hex(char *b, uint32_t v, int digits);
char *strapp(char *b, const char *s);

/* keypad for a frequency; returns 1 and the value if confirmed (blocking, still draws) */
int  keypad_value(const char *title, const char *const units[4], const int8_t pw[4], uint32_t *out);
int  keypad_freq(const char *title, uint32_t *hz);

/* menus */
void menu_set(const menu_t *m);
void menu_push(const menu_t *m);
void menu_back(int i);
const menu_t *menu_cur(void);
void side_draw(void *ctx);
int  side_touch(int x, int y);

/* screens */
void scr_vna_draw_plot(void *ctx);
void scr_vna_event(const event_t *e);
void scr_vna_enter(void);
void scr_vna_bottom(void *ctx);
void scr_ant_enter(void);
void scr_ant_leave(void);
void scr_ant_draw(void *ctx);
void scr_ant_event(const event_t *e);
void scr_ant_sweep_done(void);
int  scr_ant_step(void);
void scr_cable_enter(void);
void scr_cable_leave(void);
void scr_cable_draw(void *ctx);
void scr_cable_event(const event_t *e);
void scr_cable_sweep_done(void);
void scr_sa_enter(void);
void scr_sa_leave(void);
void scr_sa_draw(void *ctx);
void scr_sa_bottom(void *ctx);
void scr_sa_event(const event_t *e);
int  scr_sa_step(void);
void scr_cal_enter(void);
void scr_cal_draw(void *ctx);
void scr_cal_event(const event_t *e);
void scr_setup_enter(void);
void scr_setup_draw(void *ctx);
void scr_setup_event(const event_t *e);
void touch_calibrate(void);
int  cal_wizard(int s11_only);     /* guided OPEN, SHORT, LOAD (and THRU); 1 = done */
void splash(void);
void scr_vna_sweep_done(void);
void scr_vna_prepare(void);
void ui_top(void *ctx);
void ui_set_tab(int t);
int  ui_poll(event_t *e);           /* input, non-blocking */
void ui_redraw(void);
void ui_inject(int type, int x, int y);   /* a touch or key from the USB remote control */
void ui_capture(void (*sink)(const color_t *px, int w, int h));   /* screen to a sink, strip by strip */
void ui_status(const char *s);      /* short message in the bottom bar */
float battery_v(void);
const char *lang(const char *s);
uint32_t parse_dec(const char *s, int pow10, const char **end);  /* decimal text times 10^pow10 */     /* lang.c: the shown text in the chosen language */
