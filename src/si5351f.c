/*
 * DipStick for the NanoVNA-F (BH5HNU, HW3.1): Si5351 frequency plan.
 *
 * Same algorithm as DiSlord's NanoVNA-D si5351.c (GPL v3), with the band table and the
 * sequencing that BH5HNU's firmware 1.0.5 uses on this board. Checked register for register
 * against that firmware run in an emulator (see tools in the DipStick repository).
 *   CLK0: frequency + IF offset (receiver local oscillator)
 *   CLK1: frequency (the signal at PORT 1)
 *   Crystal 26 MHz. Above 280 MHz the 3rd, 5th, 7th harmonics are used.
 *
 * GPL v3 or later.
 */
#include <stdint.h>
#include "si5351f.h"

#define SI_XTAL        26000000u
#define SI_THRESHOLD   280000000u      /* "harmonic threshold" in the stock firmware */

#define MODE_FIXED_PLL  1
#define MODE_FIXED_MULT 2

typedef struct {
  uint32_t freq;      /* upper limit; below 20 it is a multiple of SI_THRESHOLD */
  uint8_t  mode;
  uint8_t  div1;      /* FIXED_PLL: PLL multiplier; FIXED_MULT: CLK1 divider */
  uint8_t  div0;      /* FIXED_MULT: CLK0 divider */
  uint8_t  mul;       /* low nibble: CLK1 harmonic, high nibble: CLK0 harmonic */
  uint8_t  pow;       /* low nibble: CLK1 drive, high nibble: CLK0 drive */
  uint8_t  l_gain, r_gain;
  uint16_t align;
} band_t;

/* The table of firmware 1.0.5 (values read from it) */
static const band_t bands[] = {
  {           0, 0,              0,  0, 0x00, 0x00,  0,  0,   1},  /*  0 */
  {       10000, MODE_FIXED_PLL,  8,  8, 0x11, 0x33,  0,  0,   1},  /*  1 */
  {   100000000, MODE_FIXED_PLL, 32, 32, 0x11, 0x33,  0,  0,   1},  /*  2 */
  {   130000000, MODE_FIXED_MULT, 8,  8, 0x11, 0x33,  0,  0,   1},  /*  3 */
  {   180000000, MODE_FIXED_MULT, 6,  6, 0x11, 0x33,  0,  0,   1},  /*  4 */
  {           1, MODE_FIXED_MULT, 4,  4, 0x11, 0x33,  0,  0,   1},  /*  5 */
  {   460000000, MODE_FIXED_MULT, 6,  8, 0x53, 0x23, 40, 40,   1},  /*  6 */
  {   600000000, MODE_FIXED_MULT, 4,  6, 0x53, 0x23, 40, 40,   1},  /*  7 */
  {           3, MODE_FIXED_MULT, 4,  6, 0x53, 0x23, 50, 50,   1},  /*  8 */
  {  1200000000, MODE_FIXED_MULT, 4,  6, 0x75, 0x33, 70, 70,   1},  /*  9 */
  {           5, MODE_FIXED_MULT, 4,  4, 0x75, 0x33, 70, 70,   1},  /* 10 */
  {  1800000000, MODE_FIXED_MULT, 4,  4, 0x97, 0x33, 85, 85, 252},  /* 11 */
};
#define NBANDS (sizeof bands / sizeof bands[0])

static uint8_t  cur_band, cur_drive = 0xFF;
static uint32_t cur_freq;
static int32_t  if_offset = 6000;
static uint8_t  clk_cache[3];

void si5351f_set_offset(int32_t hz) { if_offset = hz; cur_band = 0; cur_freq = 0; }
int32_t si5351f_get_offset(void) { return if_offset; }

static void wr(uint8_t reg, uint8_t v) { si5351f_i2c_write(reg, &v, 1); }
uint8_t si5351f_oe = 0xF8;              /* register 3: CLK0 and CLK1 on (0xFA: CLK1 off) */
void si5351f_outputs(uint8_t oe) { si5351f_oe = oe; wr(3, oe); }

void si5351f_init(void) {
  static const uint8_t pd[3] = {0x80, 0x80, 0x80};
  wr(3, 0xFF);                         /* all outputs off */
  si5351f_i2c_write(16, pd, 3);        /* CLK0..2 powered down */
  wr(183, 0x40);                       /* crystal load 6 pF */
  wr(3, 0xF8);                         /* CLK0..2 enabled */
  cur_band = 0; cur_freq = 0; cur_drive = 0xFF;
  clk_cache[0] = clk_cache[1] = clk_cache[2] = 0;
}

static unsigned band_of(uint32_t f) {
  unsigned i;
  for (i = 0; i < 16 && i < NBANDS; i++) {
    uint32_t b = bands[i].freq;
    if (b < 20) b *= SI_THRESHOLD;
    if (f <= b) break;
  }
  return i < NBANDS ? i : NBANDS - 1;
}

static void setup_pll(uint8_t reg, uint32_t mult, uint32_t num, uint32_t denom) {
  /* mult is the integer part, num / denom the fraction */
  uint32_t fl = (128 * num) / denom;
  uint32_t P1 = 128 * mult + fl - 512;
  uint32_t P2 = 128 * num - denom * fl;
  uint32_t P3 = denom;
  uint8_t r[8] = {
    (uint8_t)(P3 >> 8), (uint8_t)P3, (uint8_t)((P1 >> 16) & 3), (uint8_t)(P1 >> 8), (uint8_t)P1,
    (uint8_t)(((P3 >> 12) & 0xF0) | ((P2 >> 16) & 0x0F)), (uint8_t)(P2 >> 8), (uint8_t)P2 };
  si5351f_i2c_write(reg, r, 8);
}

static void setup_ms(int ch, uint32_t div, uint32_t num, uint32_t denom, uint32_t rdiv, uint8_t ctrl) {
  uint32_t fl = (128 * num) / denom;
  uint32_t P1 = 128 * div + fl - 512;
  uint32_t P2 = 128 * num - denom * fl;
  uint32_t P3 = denom;
  uint8_t r3 = (uint8_t)(((P1 >> 16) & 3) | rdiv);
  if (div == 4) r3 |= 0x0C;            /* divide by 4 */
  uint8_t r[8] = {
    (uint8_t)(P3 >> 8), (uint8_t)P3, r3, (uint8_t)(P1 >> 8), (uint8_t)P1,
    (uint8_t)(((P3 >> 12) & 0xF0) | ((P2 >> 16) & 0x0F)), (uint8_t)(P2 >> 8), (uint8_t)P2 };
  si5351f_i2c_write((uint8_t)(42 + 8 * ch), r, 8);
  ctrl |= 0x0C;                        /* multisynth as source */
  if (num == 0) ctrl |= 0x40;          /* integer mode */
  if (clk_cache[ch] != ctrl) { wr((uint8_t)(16 + ch), ctrl); clk_cache[ch] = ctrl; }
}

#define MAX_DEN ((1u << 20) - 1)
static void approx(uint32_t *n, uint32_t *d, uint32_t max) {
  if (*n == 0) { *d = 1; return; }
  if (*d <= max) return;              /* as firmware 1.0.5: only reduce when it does not fit */
  uint32_t denom = *d, num = *n, a, p0 = 0, q0 = 1, p1 = 1, q1 = 0;
  for (;;) {
    if (num == 0 || (q1 += (a = denom / num) * q0) > max) { *n = p0; *d = q0; return; }
    denom -= a * num; p1 += a * p0;
    if (denom == 0 || (q0 += (a = num / denom) * q1) > max) { *n = p1; *d = q1; return; }
    num -= a * denom; p0 += a * p1;
  }
}

/* multisynth for freq from a fixed PLL frequency */
static void fixedpll(int ch, uint64_t pll, uint32_t freq, uint32_t rdiv, uint8_t ctrl) {
  uint32_t div = (uint32_t)(pll / freq), num = (uint32_t)(pll % freq), den = freq;
  approx(&num, &den, MAX_DEN);
  if (num == den) { num = 0; div++; }
  setup_ms(ch, div, num, den, rdiv, ctrl);
}

/* PLL so that pll / div = freq * ... : pll = freq * div / mul */
static void pll_for(uint8_t reg, uint32_t freq, uint32_t div, uint32_t mul) {
  uint64_t p = (uint64_t)freq * div;
  uint32_t x = SI_XTAL * mul;
  uint32_t m = (uint32_t)(p / x), num = (uint32_t)(p % x), den = x;
  approx(&num, &den, MAX_DEN);
  if (num == den) { num = 0; m++; }
  setup_pll(reg, m, num, den);
}

int si5351f_set_frequency(uint32_t freq, uint8_t drive) {
  if (freq == 0) return 0;
  uint32_t rdiv = 0, ofreq = freq + (uint32_t)if_offset;
  unsigned band;
  if (freq < 10000)        { freq <<= 7; ofreq <<= 7; rdiv = 0x70; band = 1; }
  else if (freq <= 500000)  { freq <<= 6; ofreq <<= 6; rdiv = 0x60; band = 2; }
  else if (freq <= 4000000) { freq <<= 3; ofreq <<= 3; rdiv = 0x30; band = 2; }
  else band = band_of(freq);
  const band_t *b = &bands[band];
  if (b->align > 1) { freq = freq / b->align * b->align; ofreq = freq + (uint32_t)if_offset; }
  if (cur_drive != drive) { cur_band = 0; cur_freq = 0; cur_drive = drive; }
  if (freq == cur_freq) return 0;
  const band_t *ob = &bands[cur_band];
  if (cur_band != band) {
    wr(3, 3);                                          /* CLK0, CLK1 off */
    wr(177, 0xAC);                                     /* reset both PLLs */
    if (ob->l_gain != b->l_gain || ob->r_gain != b->r_gain) si5351f_gain_hook(b->l_gain, b->r_gain);
    si5351f_delay_hook(5000);
  }
  uint32_t mul = b->mul & 15, omul = b->mul >> 4, pow = b->pow & 15, opow = b->pow >> 4;
  int sb = 0;
  if (b->mode == MODE_FIXED_PLL) {
    uint32_t n = b->div1;
    if (cur_band != band) { setup_pll(26, n, 0, 1); setup_pll(34, 32, 0, 1); }
    fixedpll(0, (uint64_t)omul * n * SI_XTAL, ofreq, rdiv, (uint8_t)opow);
    fixedpll(1, (uint64_t)mul * n * SI_XTAL, freq, rdiv, (uint8_t)pow);
    sb = 4;
  } else if (b->mode == MODE_FIXED_MULT) {
    pll_for(26, ofreq, b->div0, omul);
    pll_for(34, freq, b->div1, mul);
    if (ob->div1 != b->div1 || ob->div0 != b->div0 || ob->pow != b->pow) {
      setup_ms(0, b->div0, 0, 1, 0, (uint8_t)opow);
      setup_ms(1, b->div1, 0, 1, 0, (uint8_t)(pow | 0x20));
    }
    sb = 3;
  }
  if (cur_band != band) {
    wr(3, si5351f_oe);                                 /* outputs on */
    si5351f_delay_hook(9000);
    wr(177, 0xAC);
    cur_band = (uint8_t)band;
    sb = 20;
  }
  cur_freq = freq;
  if (sb <= 10) return 1;
  return sb / 10 + 1;
}
