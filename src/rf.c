/*
 * BoscoVNA by DA6BOC for the NanoVNA-F HW3.1: signal source, receiver and sampling.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 *
 * The NanoVNA-F has the original NanoVNA receiver (edy555's design):
 *   Si5351 (I2C 0x60, 26 MHz crystal): CLK1 = the test signal, CLK0 = the same plus 6 kHz
 *   (the local oscillator). Above 280 MHz harmonics are used (see si5351f.c).
 *   Two mixers give 6 kHz: the reference and the reflected (or transmitted) signal.
 *   TLV320AIC3204 codec (I2C 0x18) samples both at once: left = reference, right = test.
 *   Its right input is switched between IN3 (reflection, PORT 1) and IN1 (transmission, PORT 2).
 *   The processor is the I2S master and gives the codec its clock (12 MHz on PC6); the sample
 *   rate is 72 MHz / 1536 = 46875 Hz. All of this is how BH5HNU's firmware 1.0.5 does it; the
 *   codec settings below are the values that firmware sends.
 *   Soft I2C on PB8 (SCL), PB9 (SDA); codec reset PB11.
 *   I2S2: WS PB12, CK PB13, SD PB15, MCK PC6; DMA1 stream 3 channel 0 into a ring buffer.
 *
 * Reading: 6000 Hz at 46875 Hz is exactly 16 cycles in 125 sample pairs, so a reading is a
 * whole number of 125-pair blocks, correlated with a 6 kHz sine and cosine.
 */
#include <math.h>
#include <string.h>
#include "hw.h"
#include "rf.h"
#include "si5351f.h"

/* ---- soft I2C, about 400 kHz ---- */
#define SCL 8
#define SDA 9
#define I2C_T 25
static void i2c_dly(void) { spin(I2C_T); }
static void scl(int v) { PIN_SET(GPIOB, SCL, v); }
static void sda(int v) { PIN_SET(GPIOB, SDA, v); }
static int  sda_in(void) { return (G_IDR(GPIOB) >> SDA) & 1; }
static void i2c_init(void) {
  PIN_HI(GPIOB, SCL); PIN_HI(GPIOB, SDA);
  pin_mode(GPIOB, SCL, PM_OD50); pin_mode(GPIOB, SDA, PM_OD50);
}
static void i2c_start(void) { sda(1); scl(1); i2c_dly(); sda(0); i2c_dly(); scl(0); i2c_dly(); }
static void i2c_stop(void)  { sda(0); i2c_dly(); scl(1); i2c_dly(); sda(1); i2c_dly(); }
static int i2c_byte(uint8_t b) {                 /* 1 = acknowledged */
  for (int i = 0; i < 8; i++) { sda(b & 0x80); b <<= 1; i2c_dly(); scl(1); i2c_dly(); scl(0); }
  sda(1); i2c_dly(); scl(1); i2c_dly();
  int ack = !sda_in();
  scl(0); i2c_dly();
  return ack;
}
static int i2c_write(uint8_t addr, uint8_t reg, const uint8_t *d, int n) {
  i2c_start();
  int ok = i2c_byte((uint8_t)(addr << 1)) && i2c_byte(reg);
  for (int i = 0; ok && i < n; i++) ok = i2c_byte(d[i]);
  i2c_stop();
  return ok;
}
static int i2c_probe(uint8_t addr) { i2c_start(); int a = i2c_byte((uint8_t)(addr << 1)); i2c_stop(); return a; }

/* ---- Si5351 glue ---- */
void si5351f_i2c_write(uint8_t reg, const uint8_t *data, int len) { i2c_write(0x60, reg, data, len); }
void si5351f_delay_hook(uint32_t us) { udelay(us); }

/* ---- codec ---- */
#define AIC 0x18
static void aic(uint8_t reg, uint8_t v) { i2c_write(AIC, reg, &v, 1); }
/* Firmware 1.0.5's codec set-up (register, value), slave mode, ADC only, with its 6 kHz band-pass
   biquads on pages 8 and 9. It leaves page 1 selected; the input and gain writes rely on that. */
static const uint8_t aic_init[][2] = {
  {0x00,0x00},{0x01,0x01},{0x0b,0x81},{0x0c,0x82},{0x0d,0x00},{0x0e,0x80},{0x3c,0x08},{0x1b,0x00},
  {0x1e,0x88},{0x25,0xee},{0x00,0x01},{0x01,0x08},{0x02,0x01},{0x7b,0x01},{0x0a,0x33},{0x00,0x00},
  {0x12,0x81},{0x13,0x82},{0x14,0x80},{0x3d,0x01},{0x3d,0x02},{0x00,0x08},{0x24,0x13},{0x25,0xd8},
  {0x26,0x6b},{0x28,0x13},{0x29,0xd8},{0x2a,0x6b},{0x2c,0x13},{0x2d,0xd8},{0x2e,0x6b},{0x30,0x27},
  {0x31,0xb0},{0x32,0xd7},{0x34,0xe1},{0x35,0x3c},{0x36,0xa3},{0x38,0x58},{0x39,0x3a},{0x3a,0x4a},
  {0x3c,0xa7},{0x3d,0xc5},{0x3e,0xb6},{0x40,0x58},{0x41,0x3a},{0x42,0x4a},{0x44,0x51},{0x45,0xe4},
  {0x46,0xab},{0x48,0xc2},{0x49,0xe0},{0x4a,0x2c},{0x00,0x09},{0x2c,0x13},{0x2d,0xd8},{0x2e,0x6b},
  {0x30,0x13},{0x31,0xd8},{0x32,0x6b},{0x34,0x13},{0x35,0xd8},{0x36,0x6b},{0x38,0x27},{0x39,0xb0},
  {0x3a,0xd7},{0x3c,0xe1},{0x3d,0x3c},{0x3e,0xa3},{0x40,0x58},{0x41,0x3a},{0x42,0x4a},{0x44,0xa7},
  {0x45,0xc5},{0x46,0xb6},{0x48,0x58},{0x49,0x3a},{0x4a,0x4a},{0x4c,0x51},{0x4d,0xe4},{0x4e,0xab},
  {0x50,0xc2},{0x51,0xe0},{0x52,0x2c},{0x00,0x01},{0x3d,0x00},{0x47,0x32},{0x7b,0x01},{0x34,0x10},
  {0x36,0x10},{0x00,0x00},{0x51,0xc2},{0x52,0x00},{0x00,0x01},
};
static int aic_l = -1, aic_r = -1;
static void aic_gain(int l, int r) {             /* page 1 selected */
  if (l < 0) l = 0;
  if (l > 95) l = 95;
  if (r < 0) r = 0;
  if (r > 95) r = 95;
  if (l == aic_l && r == aic_r) return;
  uint8_t d[2] = {(uint8_t)l, (uint8_t)r};
  i2c_write(AIC, 0x3B, d, 2);
  aic_l = l; aic_r = r;
}
void si5351f_gain_hook(int l, int r) { aic_gain(l, r); }
static int aic_port = -1;
static void aic_select(int port2) {                /* right input: IN3 = reflection (PORT 1), IN1 = PORT 2 */
  static const uint8_t p1[3] = {0x04, 0x00, 0x04}, p2[3] = {0x40, 0x00, 0x10};
  if (port2 == aic_port) return;
  i2c_write(AIC, 0x37, port2 ? p2 : p1, 3);
  aic_port = port2;
}

/* ---- I2S receive ring ---- */
#define RCC_AHB1ENR  REG(0x40023830)
#define RCC_APB1ENR  REG(0x40023840)
#define RCC_CFGR     REG(0x40023808)
#define SPI2_CR1     REG(0x40003800)
#define SPI2_CR2     REG(0x40003804)
#define SPI2_DR      REG(0x4000380C)
#define SPI2_I2SCFGR REG(0x4000381C)
#define SPI2_I2SPR   REG(0x40003820)
#define DMA1_LIFCR   REG(0x40026008)
#define S3_CR        REG(0x40026058)
#define S3_NDTR      REG(0x4002605C)
#define S3_PAR       REG(0x40026060)
#define S3_M0AR      REG(0x40026064)
#define S3_FCR       REG(0x4002606C)
#define RING 2048                                 /* sample pairs, 43.7 ms */
static int16_t ring[2 * RING];
static uint32_t rd;                               /* next pair to read */

static void i2s_start(void) {
  RCC_AHB1ENR |= 1u << 21;                        /* DMA1 */
  RCC_APB1ENR |= 1u << 14;                        /* SPI2 */
  RCC_CFGR &= ~(1u << 23);                        /* I2S clock from PLLI2S (72 MHz) */
  pin_mode(GPIOB, 12, PM_AF(5)); pin_mode(GPIOB, 13, PM_AF(5)); pin_mode(GPIOB, 15, PM_AF(5));
  pin_mode(GPIOC, 6, PM_AF(5));
  SPI2_I2SCFGR = 0; SPI2_CR2 = 0;
  S3_CR = 0;
  while (S3_CR & 1) {}
  DMA1_LIFCR = 0x0F400000;                        /* clear stream 3 flags */
  S3_PAR = (uint32_t)&SPI2_DR;
  S3_M0AR = (uint32_t)ring;
  S3_NDTR = 2 * RING;
  S3_FCR = 0;                                     /* direct mode */
  /* channel 0, priority high, 16 bit both sides, memory increment, circular, peripheral to memory */
  S3_CR = (0u << 25) | (2u << 16) | (1u << 13) | (1u << 11) | (1u << 10) | (1u << 8);
  S3_CR |= 1;
  SPI2_I2SPR = 3u | (1u << 9);                    /* divide by 6, master clock out: 72 MHz / 256 / 6 */
  SPI2_I2SCFGR = (1u << 11) | (3u << 8);          /* I2S, master receive, Philips, 16 bit */
  SPI2_CR2 = 1u;                                  /* RX DMA */
  SPI2_I2SCFGR |= 1u << 10;                       /* on: the frame starts with the left channel */
}
static inline uint32_t wr_pair(void) { return (2 * RING - S3_NDTR) / 2; }
static inline uint32_t avail(void) { return (wr_pair() - rd) & (RING - 1); }
/* RING is a power of two */

/* 6 kHz at 46875 Hz: 16 cycles in 125 pairs */
#define BLK 125
static int16_t sn[BLK], cs[BLK];
static int adc_dead;

/* n pairs (a multiple of 125): correlate both channels */
static void acc(uint32_t n, cf_t *ref, cf_t *dut) {
  int64_t rs = 0, rc = 0, ds = 0, dc = 0;
  uint32_t k = 0, t0 = now_ms();
  while (k < n) {
    uint32_t a = avail();
    if (!a) { if (now_ms() - t0 > 50) { adc_dead = 1; break; } continue; }
    t0 = now_ms();
    if (a > n - k) a = n - k;
    while (a--) {
      int16_t l = ring[2 * rd], r = ring[2 * rd + 1];
      int i = (int)(k % BLK);
      rs += (int32_t)l * sn[i]; rc += (int32_t)l * cs[i];
      ds += (int32_t)r * sn[i]; dc += (int32_t)r * cs[i];
      rd = (rd + 1) & (RING - 1);
      k++;
    }
  }
  /* as the stock firmware: z = cos part + j sin part */
  ref->re = (float)rc; ref->im = (float)rs;
  dut->re = (float)dc; dut->im = (float)ds;
}

/* ---- interface ---- */
static uint32_t settle;                          /* pairs to throw away after a change */
static uint32_t chg_pos, chg_ms;                 /* ring position and time of the last change */
static uint32_t base_settle = 96;                /* per speed, see rf_set_speed() */
/* a change of frequency or input: the samples from now on need `s` pairs to settle.
   The work done meanwhile (drawing, touch) counts towards it. */
static void changed(uint32_t s) {
  uint32_t el = (now_ms() - chg_ms >= 30) ? RING : ((wr_pair() - chg_pos) & (RING - 1));
  uint32_t left = settle > el ? settle - el : 0;
  chg_pos = wr_pair(); chg_ms = now_ms();
  settle = s > left ? s : left;
}
/* wait for the settling, then point rd at the first good sample */
static void settled(void) {
  if (!settle || now_ms() - chg_ms >= 30) { rd = wr_pair(); settle = 0; return; }
  uint32_t t0 = now_ms();
  for (;;) {
    uint32_t el = (wr_pair() - chg_pos) & (RING - 1);
    if (el >= settle) break;
    if (now_ms() - t0 > 50) { adc_dead = 1; break; }
  }
  uint32_t el = (wr_pair() - chg_pos) & (RING - 1);
  rd = el + 64 < RING - 256 ? (chg_pos + settle) & (RING - 1) : wr_pair();
  settle = 0;
}
void rf_set_speed(int speed) { base_settle = speed == 0 ? 64 : speed == 1 ? 96 : 144; }

int rf_init(void) {
  for (int i = 0; i < BLK; i++) {
    double ph = 2.0 * 3.14159265358979 * 16.0 * i / BLK;
    sn[i] = (int16_t)lrint(32767.0 * sin(ph));
    cs[i] = (int16_t)lrint(32767.0 * cos(ph));
  }
  i2c_init();
  delay_ms(5);
  int flags = 0;
  if (i2c_probe(0x60)) flags |= RF_SI5351_FOUND;
  si5351f_init();
  PIN_HI(GPIOB, 11); pin_mode(GPIOB, 11, PM_OUT2);
  PIN_LO(GPIOB, 11); delay_ms(5);
  PIN_HI(GPIOB, 11); delay_ms(5);
  if (i2c_probe(AIC)) flags |= RF_CODEC_FOUND;
  i2s_start();                                    /* the codec needs its clock before it starts */
  delay_ms(5);
  for (unsigned i = 0; i < sizeof aic_init / sizeof aic_init[0]; i++) aic(aic_init[i][0], aic_init[i][1]);
  aic_port = -1;
  aic_select(0);
  aic_l = aic_r = -1;
  aic_gain(0, 0);
  delay_ms(50);
  uint32_t a = wr_pair();
  delay_ms(5);
  if ((flags & RF_CODEC_FOUND) && wr_pair() != a) flags |= RF_ADC_RUNNING;
  rf_set_freq(14000000);
  return flags;
}

void rf_set_freq(uint32_t hz) {
  if (hz < RF_FMIN) hz = RF_FMIN;
  if (hz > RF_FMAX) hz = RF_FMAX;
  int k = si5351f_set_frequency(hz, 0x33);       /* drive strengths from the band table */
  if (!k) return;                                /* same frequency: nothing to settle */
  changed(base_settle + 48u * (uint32_t)(k - 1));  /* the codec filters; more after a band change */
}

__attribute__((noinline)) void rf_select(int port2) {
  if (port2 == aic_port) return;
  aic_select(port2);
  changed(144);                                  /* the codec filters settle on the new input */
}

int rf_measure(rf_result_t *r, uint32_t n) {
  cf_t ref, dut;
  adc_dead = 0;
  settled();
  n = (n + BLK - 1) / BLK * BLK;
  acc(n, &ref, &dut);
  float d = ref.re * ref.re + ref.im * ref.im;
  r->ref_level = sqrtf(d) * 2.0f / ((float)n * 32767.0f) / 32768.0f;   /* reference amplitude, full scale = 1 */
  r->dut_level = sqrtf(dut.re * dut.re + dut.im * dut.im) * 2.0f / ((float)n * 32767.0f) / 32768.0f;
  if (adc_dead || d <= 0) { r->s.re = r->s.im = 0; return 0; }
  r->s.re = (dut.re * ref.re + dut.im * ref.im) / d;
  r->s.im = (dut.im * ref.re - dut.re * ref.im) / d;
  return 1;
}

/* ---- spectrum analyzer: no test signal, the local oscillator scans, PORT 2 is the input ---- */
void rf_sa_mode(int on) {
  si5351f_outputs(on ? 0xFA : 0xF8);
  rf_select(on ? 1 : 0);
}
/* level of the 6 kHz IF at the right channel, Hann window over n pairs (n <= 1024); full scale = 1 */
#define WMAX 1024
static int16_t win[WMAX];
static uint32_t win_n;
float rf_sa_level(uint32_t n) {
  if (n > WMAX) n = WMAX;
  if (n < 16) n = 16;
  if (n != win_n) {
    for (uint32_t k = 0; k < n; k++) win[k] = (int16_t)lrintf(32767.0f * 0.5f * (1 - cosf(6.2831853f * (k + 0.5f) / n)));
    win_n = n;
  }
  adc_dead = 0;
  settled();
  int64_t ds = 0, dc = 0, wsum = 0;
  uint32_t k = 0, t0 = now_ms(), ph = 0;
  while (k < n) {
    uint32_t a = avail();
    if (!a) { if (now_ms() - t0 > 50) { adc_dead = 1; break; } continue; }
    t0 = now_ms();
    if (a > n - k) a = n - k;
    while (a--) {
      int32_t r = ((int32_t)ring[2 * rd + 1] * win[k]) >> 15;
      ds += r * sn[ph]; dc += r * cs[ph];
      wsum += win[k];
      if (++ph == BLK) ph = 0;
      rd = (rd + 1) & (RING - 1);
      k++;
    }
  }
  if (adc_dead || !wsum) return 0;
  float m = sqrtf((float)ds * (float)ds + (float)dc * (float)dc);
  return m * 2.0f / ((float)wsum * 32768.0f);   /* sum of win/32767 times 32767 of the table */
}
