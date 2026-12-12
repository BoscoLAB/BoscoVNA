/*
 * BoscoVNA by DA6BOC for the NanoVNA-F HW3.1 (BH5HNU, 4.3", STM32F205): board support.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#pragma once
#include <stdint.h>

#define REG(a) (*(volatile uint32_t *)(a))
/* STM32F2 GPIO (port n at 0x40020000 + 0x400 n) */
#define GPIOA 0x40020000
#define GPIOB 0x40020400
#define GPIOC 0x40020800
#define GPIOD 0x40020C00
#define GPIOE 0x40021000
#define G_MODER(p)   REG((p) + 0x00)
#define G_OTYPER(p)  REG((p) + 0x04)
#define G_OSPEEDR(p) REG((p) + 0x08)
#define G_PUPDR(p)   REG((p) + 0x0C)
#define G_IDR(p)     REG((p) + 0x10)
#define G_ODR(p)     REG((p) + 0x14)
#define G_BSRR(p)    REG((p) + 0x18)
#define G_AFR(p, n)  REG((p) + 0x20 + 4 * (n))
#define PIN_HI(port, n) (G_BSRR(port) = 1u << (n))
#define PIN_LO(port, n) (G_BSRR(port) = 1u << ((n) + 16))
#define PIN_SET(port, n, v) ((v) ? PIN_HI(port, n) : PIN_LO(port, n))

/* pin modes for pin_mode(): low byte = mode, bits 8-11 = alternate function */
#define PM_ANALOG 0x03
#define PM_IN     0x00
#define PM_IN_PU  0x10
#define PM_IN_PD  0x20
#define PM_OUT2   0x01                 /* output, slow edges */
#define PM_OUT50  0x41                 /* output, fast edges */
#define PM_OD50   0x45                 /* open drain, fast */
#define PM_AF(af) (0x42 | ((af) << 8)) /* alternate function, fast */

#define LCD_W 800                 /* landscape, ports on the left (as the stock firmware) */
#define LCD_H 480

extern uint32_t cpu_hz;          /* 120000000 on the crystal */
int  hw_clock_init(void);        /* 1 = running from the crystal, 0 = internal oscillator fallback */
void hw_gpio_init(void);
void pin_mode(uint32_t port, int pin, uint32_t mode);
void delay_ms(uint32_t ms);
void udelay(uint32_t us);
void lcd_init(void);
extern uint8_t lcd_id[3];      /* register 0x0A, register 0x3A00, panel set (0x0A, 0x0B, 0x0C) */
extern uint8_t lcd_alt;        /* 1 = picture turned over (setting) */
void lcd_set_flip(int flip);
void fill(int x, int y, int w, int h, uint16_t c);
void lcd_window(int x, int y, int w, int h);
void lcd_push(const uint16_t *px, uint32_t n);
void lcd_backlight(int on);
#define BTN_UP 1                /* PC7 */
#define BTN_PUSH 2              /* PC8 */
#define BTN_DOWN 4              /* PC9 */
int  buttons(void);
void time_init(void);
uint32_t now_ms(void);
static inline void spin(uint32_t n) { n = n * 3 / 4; while (n--) __asm volatile ("nop"); }   /* about 20 ns a turn at 120 MHz */
void touch_init(void);
int  touch_raw(int *x, int *y);
void spi_flash_read(uint32_t addr, uint8_t *buf, uint32_t len);

/* Settings and calibrations: flash sector 7 (0x08060000, 128 KB). The chip erases only whole
   128 KB sectors, so flash2_erase() keeps the rest of the area by copying it through sector 6. */
#define FLASH2_BASE   0x08060000u
#define FLASH2_SIZE   0x1F000u          /* settings 2 KB + 3 calibration slots of 32 KB */
#define FLASH2_SECTOR 0x800u
int  flash2_erase(uint32_t addr, uint32_t len);
int  flash2_write(uint32_t addr, const void *data, uint32_t len);
void flash2_recover(void);      /* at start-up: finish a save that a power cut interrupted */
void bat_init(void);
int  bat_mv(void);
