/*
 * BoscoVNA by DA6BOC for the NanoVNA-F HW3.1.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#include <stdint.h>
#include "ui.h"
#include "hw.h"

#define SCB_VTOR (*(volatile uint32_t *)0xE000ED08)
#define SCB_CCR  (*(volatile uint32_t *)0xE000ED14)
#define SCB_SHCSR (*(volatile uint32_t *)0xE000ED24)

static void dispatch(const event_t *e) {
  if (e->type == EV_TOUCH_DOWN && e->y < TOP_H) {
    int t = (e->x - 6) / (TAB_W + 4);
    if (t >= 0 && t < TAB_COUNT) ui_set_tab(t);
    return;
  }
  switch (tab) {
    case TAB_VNA: scr_vna_event(e); break;
    case TAB_ANT: scr_ant_event(e); break;
    case TAB_CAL: scr_cal_event(e); break;
    default: scr_setup_event(e); break;
  }
}

int main(void) {
  SCB_VTOR = 0x08010000;
  SCB_SHCSR |= 7u << 16;            /* usage, bus and memory faults get their own handler */
  hw_clock_init();
  hw_gpio_init();
  time_init();
  flash2_recover();
  vna_init();
  lcd_init();
  lcd_set_flip(cfg.flip);
  splash();
  lcd_backlight(1);
  uint32_t t0 = now_ms();
  touch_init();
  bat_init();
  rf_flags = rf_init();
  while (now_ms() - t0 < 1800) {}
  scr_vna_enter();
  need_full = 1;
  if (!(rf_flags & RF_SI5351_FOUND)) ui_status("Si5351 not found");
  else if (!(rf_flags & RF_CODEC_FOUND)) ui_status("Codec not found");
  else if (!cfg.touch_ok) ui_status("Touch not calibrated yet, see SETUP");
  uint32_t last_bottom = 0, last_top = now_ms();
  for (;;) {
    event_t e;
    while (ui_poll(&e)) dispatch(&e);
    if (vna_step()) {
      if (tab == TAB_ANT) scr_ant_sweep_done(); else scr_vna_sweep_done();
      need_plot = 1; need_bottom = 1;
      if (tab == TAB_VNA && menu_cur()) need_side = 1;
    }
    uint32_t now = now_ms();
    if (tab == TAB_VNA && now - last_bottom > 250) { need_bottom = 1; last_bottom = now; }
    static uint32_t last_live; static uint16_t live_pos;
    if (tab == TAB_VNA && !sweep_hold && sweep_pos != live_pos && now - last_live > 600) { need_plot = 1; last_live = now; live_pos = sweep_pos; }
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
  gfx_text(40, 270, &f_small, HEX(0xFFD0C8), AL_LEFT, "Please send a photo of this screen to DA6BOC. Power off and on to restart.");
}
__attribute__((used)) void fault_show(uint32_t *sp) {
  char *p = strapp(fault_msg, "PC "); p = fmt_hex(p, sp[6], 8); p = strapp(p, "   LR "); p = fmt_hex(p, sp[5], 8);
  p = strapp(p, "   CFSR "); fmt_hex(p, *(volatile uint32_t *)0xE000ED28, 8);
  lcd_backlight(1);
  gfx_render(0, 0, LCD_W, LCD_H, fault_draw, 0);
  for (;;) {}
}
