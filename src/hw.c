/*
 * BoscoVNA by DA6BOC for the NanoVNA-F HW3.1 (BH5HNU, 4.3", STM32F205): board support
 * (clock, screen, keys, touch, battery, flash). Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 *
 * Board facts (checked on a HW3.1 unit with a bring-up firmware, and from how BH5HNU's
 * firmware 1.0.5 drives it):
 *   MCU      STM32F205VE (Cortex-M3, 512 KB flash, 128 KB RAM), 12 MHz crystal, run at 120 MHz
 *            (BH5HNU's units with an STM32F103 instead are not covered by this build)
 *   Screen   480x800 IPS on the parallel bus (FSMC NE1, RS = A16), reset PD13, backlight PA2.
 *            Three panel types, told apart as 1.0.5 does: A = HX8369 type (8 bit commands),
 *            B and C = NT35510 type. The unit this was written on has panel C.
 *   Keys     PC7 (UP), PC8 (PUSH), PC9 (DOWN), pressed = high
 *   Touch    XPT2046 type: SCK PB3, MISO PB4, MOSI PB5, CS PD6, pen PB6
 *   Drive    16 MB SPI flash (the bootloader's U-disk) on the touch wires, CS PE1: read only here
 *   Battery  PC0 (ADC channel 10)
 *   Flash    0x08000000 bootloader (64 KB, never touched), 0x08010000 application,
 *            0x08040000 sector 6 (scratch), 0x08060000 sector 7 (settings and calibrations)
 */
#include <string.h>
#include "hw.h"
#include "lcd_panels_f.h"

#define RCC_CR         REG(0x40023800)
#define RCC_PLLCFGR    REG(0x40023804)
#define RCC_CFGR       REG(0x40023808)
#define RCC_CIR        REG(0x4002380C)
#define RCC_AHB1ENR    REG(0x40023830)
#define RCC_AHB3ENR    REG(0x40023838)
#define RCC_APB1ENR    REG(0x40023840)
#define RCC_APB2ENR    REG(0x40023844)
#define RCC_PLLI2SCFGR REG(0x40023884)
#define FLASH_ACR      REG(0x40023C00)
#define FLASH_KEYR     REG(0x40023C04)
#define FLASH_SR       REG(0x40023C0C)
#define FLASH_CR       REG(0x40023C10)
#define IWDG_KR        REG(0x40003000)
#define SYST_CSR       REG(0xE000E010)
#define SYST_RVR       REG(0xE000E014)
#define SYST_CVR       REG(0xE000E018)
#define FSMC_BCR1      REG(0xA0000000)
#define FSMC_BTR1      REG(0xA0000004)
#define FSMC_BWTR1     REG(0xA0000104)
#define LCD_CMD (*(volatile uint16_t *)0x60000000)
#define LCD_DAT (*(volatile uint16_t *)0x60020000)

uint32_t cpu_hz = 16000000;

void delay_ms(uint32_t ms) {
  while (ms--) {
    SYST_CVR = 0;
    while (!(SYST_CSR & (1u << 16))) {}
    IWDG_KR = 0xAAAA;                 /* in case the bootloader started the watchdog */
  }
}

void udelay(uint32_t us) {
  uint32_t ticks = us * (cpu_hz / 1000000u), rvr = SYST_RVR + 1, last = SYST_CVR, el = 0;
  while (el < ticks) {
    uint32_t now = SYST_CVR;
    el += last >= now ? last - now : last + rvr - now;
    last = now;
  }
}

void pin_mode(uint32_t port, int pin, uint32_t mode) {
  uint32_t m = mode & 3, ot = (mode >> 2) & 1, pu = (mode >> 4) & 3, sp = (mode & 0x40) ? 2 : 0, af = (mode >> 8) & 15;
  volatile uint32_t *afr = &G_AFR(port, pin >> 3);
  *afr = (*afr & ~(15u << ((pin & 7) * 4))) | (af << ((pin & 7) * 4));
  G_OTYPER(port)  = (G_OTYPER(port)  & ~(1u << pin)) | (ot << pin);
  G_OSPEEDR(port) = (G_OSPEEDR(port) & ~(3u << (2 * pin))) | (sp << (2 * pin));
  G_PUPDR(port)   = (G_PUPDR(port)   & ~(3u << (2 * pin))) | (pu << (2 * pin));
  G_MODER(port)   = (G_MODER(port)   & ~(3u << (2 * pin))) | (m << (2 * pin));
}

static int wait_set(volatile uint32_t *r, uint32_t mask, uint32_t want, uint32_t tries) {
  while (tries--) if ((*r & mask) == want) return 1;
  return 0;
}

static void systick(uint32_t hz) {
  cpu_hz = hz;
  SYST_RVR = hz / 1000 - 1;
  SYST_CVR = 0;
  SYST_CSR = 5;
}

/* PLL: 1 MHz in, x240 = 240 MHz, /2 = 120 MHz system, /5 = 48 MHz USB.
   PLLI2S: 1 MHz x288 = 288 MHz, /4 = 72 MHz for the codec clock, as firmware 1.0.5 has it. */
#define PLL_CFG(src, m) ((m) | (240u << 6) | (0u << 16) | ((src) << 22) | (5u << 24))
static int pll_start(uint32_t cfg) {
  RCC_PLLCFGR = cfg;
  RCC_CR |= 1u << 24;
  if (!wait_set(&RCC_CR, 1u << 25, 1u << 25, 3000000)) return 0;
  RCC_CFGR = (RCC_CFGR & ~3u) | 2;
  if (!wait_set(&RCC_CFGR, 0xC, 8, 3000000)) { RCC_CFGR &= ~3u; return 0; }
  RCC_PLLI2SCFGR = (288u << 6) | (4u << 28);
  RCC_CR |= 1u << 26;
  wait_set(&RCC_CR, 1u << 27, 1u << 27, 3000000);
  return 1;
}

int hw_clock_init(void) {
  /* Back to the internal oscillator, whatever the bootloader left running */
  RCC_CR |= 1;
  wait_set(&RCC_CR, 2, 2, 2000000);
  RCC_CFGR &= ~3u;
  wait_set(&RCC_CFGR, 0xC, 0, 2000000);
  RCC_CR &= ~((1u << 24) | (1u << 26));            /* PLL and PLLI2S off */
  wait_set(&RCC_CR, (1u << 25) | (1u << 27), 0, 2000000);
  RCC_CIR = 0x00BF0000;                            /* no clock interrupts, flags cleared */
  FLASH_ACR = 0x703;                               /* 3 wait states, caches and prefetch on */
  /* AHB /1, APB1 /4 (30 MHz, timers 60 MHz), APB2 /2 (60 MHz, timers 120 MHz) */
  RCC_CFGR = (5u << 10) | (4u << 13);
  RCC_CR |= 1u << 16;                              /* crystal on */
  if (wait_set(&RCC_CR, 1u << 17, 1u << 17, 3000000)) {
    if (pll_start(PLL_CFG(1u, 12u))) { systick(120000000); return 1; }
    RCC_CR &= ~(1u << 24);
    wait_set(&RCC_CR, 1u << 25, 0, 2000000);
  }
  /* Fallback: internal 16 MHz / 16 x 240 / 2 = 120 MHz. Screen and keys work, RF timing does not. */
  pll_start(PLL_CFG(0u, 16u));
  systick((RCC_CFGR & 0xC) == 8 ? 120000000 : 16000000);
  return 0;
}

void hw_gpio_init(void) {
  RCC_AHB1ENR |= 0x1F;                             /* GPIOA..E */
  RCC_AHB3ENR |= 1;                                /* FSMC */
  (void)RCC_AHB3ENR;
  /* Screen bus: D0-D15, NOE, NWE, NE1, A16 (RS) */
  static const uint8_t pd[] = {0, 1, 4, 5, 7, 8, 9, 10, 11, 14, 15};
  for (unsigned i = 0; i < sizeof pd; i++) pin_mode(GPIOD, pd[i], PM_AF(12));
  for (int p = 7; p <= 15; p++) pin_mode(GPIOE, p, PM_AF(12));
  /* SRAM type, 16 bit, writes on; timings for 120 MHz (one clock 8.3 ns): a slow set for
     lcd_init (reading the panel), a faster one afterwards */
  FSMC_BTR1 = (15u << 0) | (1u << 4) | (30u << 8) | (1u << 16);
  FSMC_BWTR1 = 0x0FFFFFFF;
  FSMC_BCR1 = (FSMC_BCR1 & 0x80) | 0x1011;
  /* Backlight PA2 on (stock dims it with timer 2), buzzer PA10 off, LED PA8 off */
  PIN_HI(GPIOA, 2);  pin_mode(GPIOA, 2, PM_OUT2);
  PIN_LO(GPIOA, 10); pin_mode(GPIOA, 10, PM_OUT2);
  PIN_LO(GPIOA, 8);  pin_mode(GPIOA, 8, PM_OUT2);
  /* Keys PC7, PC8, PC9: inputs with pull-down */
  pin_mode(GPIOC, 7, PM_IN_PD); pin_mode(GPIOC, 8, PM_IN_PD); pin_mode(GPIOC, 9, PM_IN_PD);
  /* Touch chip select PD6 and flash chip select PE1: both idle (high); pen PB6 input */
  PIN_HI(GPIOD, 6); pin_mode(GPIOD, 6, PM_OUT2);
  PIN_HI(GPIOE, 1); pin_mode(GPIOE, 1, PM_OUT2);
  pin_mode(GPIOB, 6, PM_IN_PU);
  /* PC10 high as the stock firmware sets it (USB) */
  PIN_HI(GPIOC, 10); pin_mode(GPIOC, 10, PM_OUT2);
}

/* UP = PC7, PUSH = PC8, DOWN = PC9, pressed = high */
int buttons(void) {
  uint32_t idr = G_IDR(GPIOC);
  return ((idr >> 7) & 1 ? BTN_UP : 0) | ((idr >> 8) & 1 ? BTN_PUSH : 0) | ((idr >> 9) & 1 ? BTN_DOWN : 0);
}

/* ---- screen ---- */
uint8_t lcd_id[3];
uint8_t lcd_alt;
static uint8_t panel;                                  /* 'A', 'B' or 'C' */

static void lcd_reg(uint16_t r, uint16_t v) { LCD_CMD = r; LCD_DAT = v; }

static void lcd_send(const uint16_t *t, unsigned words) {
  for (unsigned i = 0; i + 1 < words; i += 2) {
    uint16_t c = t[i], v = t[i + 1];
    if (c == 0xFFFF) delay_ms(v + 2u);
    else if (c == 0xFFFE) { LCD_CMD = v; if (v == 0x1100) delay_ms(120); }
    else if (c == 0xFFFD) { LCD_CMD = v; if (v == 0x11) delay_ms(120); }
    else if (c == 0xFFFC) LCD_DAT = v;
    else lcd_reg(c, v);
  }
}
#define LCD_SEND(t) lcd_send(t, sizeof t / sizeof t[0])

void lcd_init(void) {
  PIN_HI(GPIOD, 13); pin_mode(GPIOD, 13, PM_OUT50);
  delay_ms(10);
  PIN_LO(GPIOD, 13); delay_ms(20);
  PIN_HI(GPIOD, 13); delay_ms(120);
  /* Firmware 1.0.5's rule: register 0x0A (8 bit) reads 0x08 on panel A; otherwise register
     0x3A00 reads 0x77 on panel B; anything else is panel C. */
  uint16_t r0a, r3a = 0;
  LCD_CMD = 0x000A; (void)LCD_DAT; r0a = LCD_DAT;
  if (r0a == 0x08) panel = 'A';
  else {
    LCD_CMD = 0x3A00; (void)LCD_DAT; r3a = LCD_DAT;
    panel = r3a == 0x77 ? 'B' : 'C';
  }
  lcd_id[0] = (uint8_t)r0a; lcd_id[1] = (uint8_t)r3a; lcd_id[2] = (uint8_t)(panel - 'A' + 0x0A);
  if (panel == 'A') LCD_SEND(lcd_panel_a);
  else if (panel == 'B') LCD_SEND(lcd_panel_b);
  else LCD_SEND(lcd_panel_c);
  /* Landscape 800 x 480, ports on the left: what the stock firmware uses (0x60) */
  lcd_set_flip(lcd_alt);
  if (panel == 'A') { LCD_CMD = 0x3A; LCD_DAT = 0x55; }
  else lcd_reg(0x3A00, 0x55);
  delay_ms(10);
  /* Faster bus from here: address 3 clocks (25 ns), data 6 clocks (50 ns) */
  FSMC_BTR1 = (3u << 0) | (1u << 4) | (6u << 8) | (1u << 16);
}

void lcd_set_flip(int flip) {
  lcd_alt = (uint8_t)(flip != 0);
  uint16_t m = lcd_alt ? 0xA0 : 0x60;                 /* 0xA0 = the same turned by 180 degrees */
  if (panel == 'A') { LCD_CMD = 0x36; LCD_DAT = m; }
  else lcd_reg(0x3600, m);
}

void lcd_backlight(int on) { PIN_SET(GPIOA, 2, on); }

void lcd_push(const uint16_t *px, uint32_t n) { while (n--) LCD_DAT = *px++; }

void lcd_window(int x, int y, int w, int h) {
  int x1 = x + w - 1, y1 = y + h - 1;
  if (panel == 'A') {
    LCD_CMD = 0x2A; LCD_DAT = x >> 8; LCD_DAT = x & 0xFF; LCD_DAT = x1 >> 8; LCD_DAT = x1 & 0xFF;
    LCD_CMD = 0x2B; LCD_DAT = y >> 8; LCD_DAT = y & 0xFF; LCD_DAT = y1 >> 8; LCD_DAT = y1 & 0xFF;
    LCD_CMD = 0x2C;
    return;
  }
  lcd_reg(0x2A00, x >> 8); lcd_reg(0x2A01, x & 0xFF); lcd_reg(0x2A02, x1 >> 8); lcd_reg(0x2A03, x1 & 0xFF);
  lcd_reg(0x2B00, y >> 8); lcd_reg(0x2B01, y & 0xFF); lcd_reg(0x2B02, y1 >> 8); lcd_reg(0x2B03, y1 & 0xFF);
  LCD_CMD = 0x2C00;
}

void fill(int x, int y, int w, int h, uint16_t c) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > LCD_W) w = LCD_W - x;
  if (y + h > LCD_H) h = LCD_H - y;
  if (w <= 0 || h <= 0) return;
  lcd_window(x, y, w, h);
  for (int32_t n = (int32_t)w * h; n > 0; n--) LCD_DAT = c;
}

/* ---- clock: timer 5 (32 bit) counts microseconds ---- */
#define TIM5_CR1 REG(0x40000C00)
#define TIM5_EGR REG(0x40000C14)
#define TIM5_CNT REG(0x40000C24)
#define TIM5_PSC REG(0x40000C28)
#define TIM5_ARR REG(0x40000C2C)
static uint32_t t_acc, t_last;                        /* microseconds */
void time_init(void) {
  RCC_APB1ENR |= 1u << 3;
  TIM5_CR1 = 0;
  TIM5_PSC = cpu_hz / 2 / 1000000u - 1;               /* timer clock = APB1 x 2 = core / 2 */
  TIM5_ARR = 0xFFFFFFFF;
  TIM5_EGR = 1;
  TIM5_CR1 = 1;
  t_last = TIM5_CNT;
}
uint32_t now_ms(void) {
  uint32_t c = TIM5_CNT;
  t_acc += c - t_last;
  t_last = c;
  return t_acc / 1000u;
}

/* ---- touch panel (XPT2046 type), bit-banged: SCK PB3, MISO PB4, MOSI PB5, CS PD6 ---- */
void touch_init(void) {
  PIN_LO(GPIOB, 3); PIN_LO(GPIOB, 5);
  pin_mode(GPIOB, 3, PM_OUT2); pin_mode(GPIOB, 5, PM_OUT2); pin_mode(GPIOB, 4, PM_IN_PU);
}
static uint16_t tp_read(uint8_t cmd) {
  enum { T = 70 };
  PIN_LO(GPIOD, 6);
  spin(T);
  for (int b = 7; b >= 0; b--) {
    PIN_SET(GPIOB, 5, (cmd >> b) & 1);
    spin(T); PIN_HI(GPIOB, 3); spin(T); PIN_LO(GPIOB, 3);
  }
  PIN_LO(GPIOB, 5);
  uint32_t r = 0;
  for (int b = 0; b < 16; b++) {
    spin(T); PIN_HI(GPIOB, 3); spin(T);
    r = (r << 1) | ((G_IDR(GPIOB) >> 4) & 1);
    PIN_LO(GPIOB, 3);
  }
  PIN_HI(GPIOD, 6);
  return (uint16_t)((r >> 3) & 0xFFF);
}
#define TOUCH_Z_MIN 120
static int tp_pressure(void) { int z1 = tp_read(0xB1), z2 = tp_read(0xC1); return z1 + 4095 - z2; }
int touch_raw(int *x, int *y) {
  if (tp_pressure() < TOUCH_Z_MIN) return 0;
  int sx = 0, sy = 0;
  for (int k = 0; k < 4; k++) { sx += tp_read(0xD1); sy += tp_read(0x91); }
  sx /= 4; sy /= 4;
  if (tp_pressure() < TOUCH_Z_MIN) return 0;
  if (sx <= 30 || sx >= 4070 || sy <= 30 || sy >= 4070) return 0;
  *x = sx; *y = sy;
  return 1;
}

/* ---- the update drive's flash chip (16 MB), read only ---- */
static uint8_t sf_byte(uint8_t out) {
  enum { T = 20 };
  uint8_t in = 0;
  for (int b = 7; b >= 0; b--) {
    PIN_SET(GPIOB, 5, (out >> b) & 1);
    spin(T); PIN_HI(GPIOB, 3); spin(T);
    in = (uint8_t)((in << 1) | ((G_IDR(GPIOB) >> 4) & 1));
    PIN_LO(GPIOB, 3);
  }
  return in;
}
void spi_flash_read(uint32_t addr, uint8_t *buf, uint32_t len) {
  PIN_HI(GPIOD, 6); PIN_LO(GPIOB, 3);
  PIN_LO(GPIOE, 1);
  sf_byte(0x03); sf_byte((uint8_t)(addr >> 16)); sf_byte((uint8_t)(addr >> 8)); sf_byte((uint8_t)addr);
  while (len--) *buf++ = sf_byte(0);
  PIN_HI(GPIOE, 1);
  PIN_LO(GPIOB, 5);
}

/* ---- flash for settings and calibrations ----
   The STM32F2 erases 128 KB sectors only. DipStick wants 2 KB pieces, so an erase that is
   really needed copies the used area of sector 7 to sector 6, erases sector 7 and copies
   everything back except the piece being erased. That takes a few seconds; it only happens
   when a calibration or a setting is saved. If power fails half way, the copy in sector 6
   is used at the next start (flash2_recover). Sectors 0..5 are never erased here. */
#define SEC6      0x08040000u
#define SEC7      0x08060000u
#define COPY_MARK (SEC6 + 0x1FFF0u)                    /* written last: the copy in sector 6 is whole */
static int fl_wait(void) {
  for (uint32_t n = 0; n < 40000000u; n++) {
    uint32_t st = FLASH_SR;
    if (!(st & (1u << 16))) {                          /* not busy */
      FLASH_SR = 0xF3;                                 /* clear flags */
      return !(st & 0xF0);                             /* no error */
    }
    if ((n & 0xFFFF) == 0) IWDG_KR = 0xAAAA;
  }
  return 0;
}
static void fl_unlock(void) {
  if (FLASH_CR & (1u << 31)) { FLASH_KEYR = 0x45670123; FLASH_KEYR = 0xCDEF89AB; }
}
static void fl_lock(void) { FLASH_CR = 1u << 31; }
static int fl_erase_sector(int s) {
  if (s != 6 && s != 7) return 0;                      /* never anything else */
  fl_unlock();
  fl_wait();
  FLASH_CR = (2u << 8) | ((uint32_t)s << 3) | 2u;      /* x32 parallelism, sector erase */
  FLASH_CR |= 1u << 16;                                /* start */
  int ok = fl_wait();
  FLASH_CR = 0;
  fl_lock();
  return ok;
}
static int fl_prog(uint32_t addr, const uint8_t *d, uint32_t len) {
  if (addr < SEC6 || addr + len > SEC7 + 0x20000u) return 0;
  fl_unlock();
  fl_wait();
  FLASH_CR = (0u << 8) | 1u;                           /* byte programming */
  int ok = 1;
  for (uint32_t i = 0; i < len && ok; i++) {
    if (d[i] == 0xFF) continue;                        /* erased state already */
    *(volatile uint8_t *)(addr + i) = d[i];
    ok = fl_wait();
  }
  FLASH_CR = 0;
  fl_lock();
  return ok;
}
static int blank(uint32_t addr, uint32_t len) {
  for (const uint32_t *p = (const uint32_t *)addr; p < (const uint32_t *)(addr + len); p++) if (*p != 0xFFFFFFFFu) return 0;
  return 1;
}
static int fl_inside(uint32_t addr, uint32_t len) {
  return addr >= FLASH2_BASE && len <= FLASH2_SIZE && addr + len <= FLASH2_BASE + FLASH2_SIZE;
}
/* After a power cut between "erase sector 7" and "copy back": finish the copy */
void flash2_recover(void) {
  static const uint8_t mark[4] = {0x42, 0x4C, 0x46, 0x30};     /* "BLF0" */
  if (memcmp((const void *)COPY_MARK, mark, 4) != 0) return;
  if (!blank(SEC7, FLASH2_SIZE)) { fl_erase_sector(6); return; } /* sector 7 is fine: drop the copy */
  fl_prog(SEC7, (const uint8_t *)SEC6, FLASH2_SIZE);
  fl_erase_sector(6);
}
int flash2_erase(uint32_t addr, uint32_t len) {
  static const uint8_t mark[4] = {0x42, 0x4C, 0x46, 0x30};
  if (!fl_inside(addr, len) || (addr & (FLASH2_SECTOR - 1))) return 0;
  if (blank(addr, len)) return 1;                      /* nothing to do: the usual case */
  uint32_t off = addr - SEC7;
  if (!blank(SEC6, 0x20000u) && !fl_erase_sector(6)) return 0;
  /* copy all of the used area except the piece, then the mark */
  if (!fl_prog(SEC6, (const uint8_t *)SEC7, off)) return 0;
  if (!fl_prog(SEC6 + off + len, (const uint8_t *)(SEC7 + off + len), FLASH2_SIZE - off - len)) return 0;
  if (!fl_prog(COPY_MARK, mark, 4)) return 0;
  if (!fl_erase_sector(7)) return 0;
  if (!fl_prog(SEC7, (const uint8_t *)SEC6, FLASH2_SIZE)) return 0;
  fl_erase_sector(6);
  return blank(addr, len);
}
int flash2_write(uint32_t addr, const void *data, uint32_t len) {
  if (!fl_inside(addr, len)) return 0;
  if (!fl_prog(addr, (const uint8_t *)data, len)) return 0;
  return memcmp((const void *)addr, data, len) == 0;
}

/* ---- battery: PC0 on ADC1 channel 10, divider switched on by PA15 ----
 * As BH5HNU's firmware 1.0.5 does it: battery mV = 13420 x pin / VREFINT (channel 17),
 * which needs no assumption about the supply of the ADC. */
#define ADC1_SR    REG(0x40012000)
#define ADC1_CR2   REG(0x40012008)
#define ADC1_SMPR1 REG(0x4001200C)
#define ADC1_SQR1  REG(0x4001202C)
#define ADC1_SQR3  REG(0x40012034)
#define ADC1_DR    REG(0x4001204C)
#define ADC_CCR    REG(0x40012304)
void bat_init(void) {
  RCC_APB2ENR |= 1u << 8;
  PIN_HI(GPIOA, 15); pin_mode(GPIOA, 15, PM_OUT2);
  pin_mode(GPIOC, 0, PM_ANALOG);
  ADC_CCR = (1u << 16) | (1u << 23);                    /* ADC clock = APB2 / 4, VREFINT on */
  ADC1_SMPR1 = 7u | (7u << 21);                         /* channels 10 and 17: longest sample time */
  ADC1_SQR1 = 0; ADC1_SQR3 = 10;
  ADC1_CR2 = 1u;                                        /* on */
  delay_ms(1);
}
static uint32_t adc_sum(int ch, int n) {
  uint32_t sum = 0;
  ADC1_SQR3 = (uint32_t)ch;
  for (int k = 0; k < n; k++) {
    ADC1_SR = 0;
    ADC1_CR2 |= 1u << 30;                               /* start */
    wait_set(&ADC1_SR, 2, 2, 200000);
    sum += ADC1_DR & 0xFFF;
  }
  return sum;
}
int bat_mv(void) {                                  /* now the battery itself, in mV */
  uint32_t ref = adc_sum(17, 32), bat = adc_sum(10, 32);
  if (ref < 32 * 500) return (int)(bat / 32 * 3300 / 4095 * 11);   /* no VREFINT reading: rough */
  return (int)(13420u * bat / ref);
}

