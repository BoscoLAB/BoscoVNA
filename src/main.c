/*
 * BoscoVNA by DA6BOC for the NanoVNA-F HW3.1.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#include <stdint.h>
#include "ui.h"
#include "hw.h"
#include "usb.h"

#define SCB_VTOR (*(volatile uint32_t *)0xE000ED08)
#define SCB_CCR  (*(volatile uint32_t *)0xE000ED14)
#define SCB_SHCSR (*(volatile uint32_t *)0xE000ED24)

static void dispatch(const event_t *e) {
  if (e->type == EV_TOUCH_DOWN && e->y < TOP_H) {
    int t = ui_tab_at(e->x);
    if (t >= 0) ui_set_tab(t);
    return;
  }
  switch (tab) {
    case TAB_VNA: scr_vna_event(e); break;
    case TAB_ANT: scr_ant_event(e); break;
    case TAB_CABLE: scr_cable_event(e); break;
    case TAB_SA: scr_sa_event(e); break;
    case TAB_CAL: scr_cal_event(e); break;
    default: scr_setup_event(e); break;
  }
}

int main(void) {
  SCB_VTOR = 0x08010000;
  /* start clean: the bootloader may leave SysTick and its interrupts on */
  *(volatile uint32_t *)0xE000E010u = 0;                       /* SysTick off */
  for (int i = 0; i < 3; i++) {
    ((volatile uint32_t *)0xE000E180u)[i] = 0xFFFFFFFFu;        /* NVIC: all off */
    ((volatile uint32_t *)0xE000E280u)[i] = 0xFFFFFFFFu;        /* and nothing pending */
  }
  *(volatile uint32_t *)0xE000ED04u = (1u << 25) | (1u << 27);  /* clear pending SysTick, PendSV */
  SCB_SHCSR |= 7u << 16;            /* usage, bus and memory faults get their own handler */
  hw_clock_init();
  hw_gpio_init();
  time_init();
  flash2_recover();
  vna_init();
  gfx_translate = lang;
  lcd_init();
  lcd_set_flip(cfg.flip);
  splash();
  lcd_backlight(1);
  uint32_t t0 = now_ms();
  touch_init();
  bat_init();
  rf_flags = rf_init();
  if (cfg.usb_on) usb_init();
  while (now_ms() - t0 < 1800) {}
  scr_vna_enter();
  { int st = (cfg.lang >> 4) & 7; if (st > 0 && st < TAB_CAL) ui_set_tab(st); }
  need_full = 1;
  if (!(rf_flags & RF_SI5351_FOUND)) ui_status("Si5351 not found");
  else if (!(rf_flags & RF_CODEC_FOUND)) ui_status("Codec not found");
  else if (!cfg.touch_ok) ui_status("Touch not calibrated yet, see SETUP");
  uint32_t last_bottom = 0, last_top = now_ms();
  for (;;) {
    event_t e;
    while (ui_poll(&e)) dispatch(&e);
    usb_poll();
    if (tab == TAB_SA) {
      if (scr_sa_step()) need_plot = 1;
    } else if (tab == TAB_ANT) {
      if (scr_ant_step()) need_plot = 1;
    } else if (vna_step()) {
      if (tab == TAB_ANT) scr_ant_sweep_done();
      else if (tab == TAB_CABLE) scr_cable_sweep_done();
      else scr_vna_sweep_done();
      need_plot = 1; need_bottom = 1;
      if (tab == TAB_VNA && menu_cur()) need_side = 1;
    }
    uint32_t now = now_ms();
    int has_bottom = tab == TAB_VNA || tab == TAB_SA;
    if (has_bottom && now - last_bottom > 250) { need_bottom = 1; last_bottom = now; }
    static uint32_t last_live; static uint32_t live_mark;
    uint32_t mark = tab == TAB_SA ? (uint32_t)now : sweep_pos;
    if ((tab == TAB_VNA || tab == TAB_SA) && !sweep_hold && mark != live_mark && now - last_live > 1000) { need_plot = 1; last_live = now; live_mark = mark; }
    if (now - last_top > 10000) { need_top = 1; last_top = now; }    /* battery */
    ui_redraw();
  }
}

/* a crash: show where, so that a photo of the screen tells the story */
static char fault_msg[64];
static void fault_draw(void *ctx) {
  (void)ctx;
  gfx_fill(0, 0, LCD_W, LCD_H, HEX(0x5A1410));
  gfx_text(40, 180, &f_head, HEX(0xFFFFFF), AL_LEFT, "BoscoVNA stopped");
  gfx_text(40, 226, &f_body, HEX(0xFFD0C8), AL_LEFT, fault_msg);
  gfx_text(40, 270, &f_small, HEX(0xFFD0C8), AL_LEFT, "Please send a photo of this screen to da6boc@darc.de. Power off and on to restart.");
}
__attribute__((used)) void fault_show(uint32_t *sp) {
  char *p = strapp(fault_msg, "PC "); p = fmt_hex(p, sp[6], 8); p = strapp(p, "   LR "); p = fmt_hex(p, sp[5], 8);
  p = strapp(p, "   CFSR "); p = fmt_hex(p, *(volatile uint32_t *)0xE000ED28, 8);
  uint32_t ipsr; __asm volatile ("mrs %0, ipsr" : "=r"(ipsr));
  p = strapp(p, "   EXC "); fmt_int(p, (int32_t)(ipsr & 0x1FF));
  lcd_backlight(1);
  gfx_render(0, 0, LCD_W, LCD_H, fault_draw, 0);
  for (;;) {}
}
