/*
 * BoscoVNA by DA6BOC: sweep, error correction, settings.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 *
 * Error model (one path, two port):
 *   reflection   S11m = Ed + Er S11 / (1 - Es S11)
 *   transmission S21m = Ex + Et S21 / (1 - Es S11)
 * From OPEN (+1), SHORT (-1) and LOAD (0) on PORT 1, THRU between the ports, ISOLATION
 * with both ports loaded. A calibration made over one range is interpolated when the
 * sweep covers a part of it with other points.
 */
#include <string.h>
#include <math.h>
#include "vna.h"
#include "hw.h"

config_t cfg;
cal_t cal;
cf_t s11[MAX_POINTS], s21[MAX_POINTS];
static cf_t raw11[MAX_POINTS], raw21[MAX_POINTS];
uint32_t sweep_seq;
uint16_t sweep_pos;
uint8_t sweep_hold;
int rf_flags;
static uint8_t pass;
static uint8_t cal_valid;          /* cal holds usable terms */

#define CFG_MAGIC 0x4F564E41u      /* "OVNA" */
#define CFG_VERSION 1
#define CAL_MAGIC 0x4F43414Cu      /* "OCAL" */
#define CFG_ADDR  FLASH2_BASE
#define SLOT_ADDR(s) (FLASH2_BASE + 0x800u + ((uint32_t)(s) - 1u) * 0x5000u)

static const uint16_t samples[3] = {125, 250, 1000};

static uint32_t crc32(const void *p, uint32_t n) {
  const uint8_t *b = p;
  uint32_t c = 0xFFFFFFFFu;
  while (n--) { c ^= *b++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1)); }
  return ~c;
}

/* ---- complex helpers ---- */
static inline cf_t cx(float re, float im) { cf_t z = {re, im}; return z; }
static inline cf_t cadd(cf_t a, cf_t b) { return cx(a.re + b.re, a.im + b.im); }
static inline cf_t csub(cf_t a, cf_t b) { return cx(a.re - b.re, a.im - b.im); }
static inline cf_t cmul(cf_t a, cf_t b) { return cx(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re); }
static inline cf_t cdiv(cf_t a, cf_t b) {
  float d = b.re * b.re + b.im * b.im;
  if (d < 1e-30f) return cx(0, 0);
  return cx((a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d);
}
static inline cf_t clerp(cf_t a, cf_t b, float t) { return cx(a.re + (b.re - a.re) * t, a.im + (b.im - a.im) * t); }

float c_abs(cf_t z) { return sqrtf(z.re * z.re + z.im * z.im); }
float to_db(cf_t z) { float m = z.re * z.re + z.im * z.im; return m < 1e-20f ? -200.0f : 10.0f * log10f(m); }
float to_phase(cf_t z) { return atan2f(z.im, z.re) * 57.29578f; }
float to_swr(cf_t z) { float m = c_abs(z); if (m >= 0.999f) return 999.0f; return (1 + m) / (1 - m); }
cf_t to_z(cf_t g) { cf_t one = cx(1, 0); return cmul(cx(50, 0), cdiv(cadd(one, g), csub(one, g))); }

/* ---- settings ---- */
void cfg_defaults(void) {
  memset(&cfg, 0, sizeof cfg);
  cfg.magic = CFG_MAGIC; cfg.version = CFG_VERSION;
  /* until the touch panel is calibrated: what the bring-up firmware measured (x mirrored) */
  cfg.touch[0] = -800.0f / 3800; cfg.touch[1] = 0; cfg.touch[2] = 800.0f * 4000 / 3800;
  cfg.touch[3] = 0; cfg.touch[4] = 480.0f / 3700; cfg.touch[5] = -480.0f * 250 / 3700;
  cfg.speed = SPEED_NORMAL;
  cfg.start = 1000000; cfg.stop = 50000000; cfg.points = 201;
  cfg.tr[0] = (trace_t){1, CH_S11, FMT_LOGMAG, 0, 10.0f, 0.0f};
  cfg.tr[1] = (trace_t){1, CH_S11, FMT_SWR,    0, 1.0f, 1.0f};
  cfg.tr[2] = (trace_t){1, CH_S11, FMT_SMITH,  0, 1.0f, 0.0f};
  cfg.tr[3] = (trace_t){0, CH_S21, FMT_LOGMAG, 0, 10.0f, 0.0f};
  cfg.marker_on = 1; cfg.marker = 100;
  cfg.band = 5;                    /* 20 m */
}

int cfg_save(void) {
  cfg.magic = CFG_MAGIC; cfg.version = CFG_VERSION;
  cfg.crc = crc32(&cfg, offsetof(config_t, crc));
  if (!flash2_erase(CFG_ADDR, 0x800)) return 0;
  return flash2_write(CFG_ADDR, &cfg, sizeof cfg);
}

static void cfg_load(void) {
  const config_t *f = (const config_t *)CFG_ADDR;
  if (f->magic == CFG_MAGIC && f->version == CFG_VERSION && f->crc == crc32(f, offsetof(config_t, crc))) {
    memcpy(&cfg, f, sizeof cfg);
    if (cfg.points < 11 || cfg.points > MAX_POINTS) cfg.points = 201;
    if (cfg.start < RF_FMIN || cfg.stop > RF_FMAX || cfg.start >= cfg.stop) { cfg.start = 1000000; cfg.stop = 50000000; }
    if (cfg.marker >= cfg.points) cfg.marker = cfg.points / 2;
  } else cfg_defaults();
}

/* ---- sweep ---- */
uint32_t vna_freq(int i) {
  if (cfg.points < 2) return cfg.start;
  return cfg.start + (uint32_t)(((uint64_t)(cfg.stop - cfg.start) * (uint32_t)i) / (uint32_t)(cfg.points - 1));
}

uint8_t vna_s11_only;
int vna_needs_s21(void) {
  if (vna_s11_only) return 0;
  for (int t = 0; t < NTRACES; t++) if (cfg.tr[t].on && cfg.tr[t].ch == CH_S21) return 1;
  return 0;
}

static void restart(void) { pass = 0; sweep_pos = 0; }

void vna_set_range(uint32_t start, uint32_t stop) {
  if (start < RF_FMIN) start = RF_FMIN;
  if (stop > RF_FMAX) stop = RF_FMAX;
  if (stop <= start) stop = start + 1000;
  if (stop > RF_FMAX) { stop = RF_FMAX; start = stop - 1000; }
  cfg.start = start; cfg.stop = stop;
  restart();
}

void vna_set_points(int n) {
  if (n < 11) n = 11;
  if (n > MAX_POINTS) n = MAX_POINTS;
  cfg.marker = (uint16_t)((uint32_t)cfg.marker * (uint32_t)(n - 1) / (uint32_t)(cfg.points > 1 ? cfg.points - 1 : 1));
  cfg.points = (uint16_t)n;
  restart();
}

/* error terms at frequency f, interpolated from the calibration grid; 0 = outside */
static int terms(uint32_t f, cf_t *ed, cf_t *es, cf_t *er, cf_t *et, cf_t *ex) {
  if (!cal_valid || cal.points < 2 || f < cal.start || f > cal.stop) return 0;
  float pos = (float)(f - cal.start) / (float)(cal.stop - cal.start) * (float)(cal.points - 1);
  int i = (int)pos;
  if (i >= cal.points - 1) i = cal.points - 2;
  float t = pos - (float)i;
  *ed = clerp(cal.ed[i], cal.ed[i + 1], t); *es = clerp(cal.es[i], cal.es[i + 1], t);
  *er = clerp(cal.er[i], cal.er[i + 1], t); *et = clerp(cal.et[i], cal.et[i + 1], t);
  *ex = clerp(cal.ex[i], cal.ex[i + 1], t);
  return 1;
}

int vna_cal_state(void) {
  if (!cal_valid) return 0;
  if (cfg.start < cal.start || cfg.stop > cal.stop) return 3;
  if (cfg.start == cal.start && cfg.stop == cal.stop && cfg.points == cal.points) return 1;
  return 2;
}

static void correct_all(int with21) {
  for (int i = 0; i < cfg.points; i++) {
    cf_t ed, es, er, et, ex;
    cf_t m11 = raw11[i], m21 = raw21[i];
    if (terms(vna_freq(i), &ed, &es, &er, &et, &ex)) {
      cf_t d = csub(m11, ed);
      cf_t g = cdiv(d, cadd(er, cmul(es, d)));
      s11[i] = g;
      if (with21) {
        cf_t one = {1, 0};
        s21[i] = cdiv(cmul(csub(m21, ex), csub(one, cmul(es, g))), et);
      }
    } else {
      s11[i] = m11;
      if (with21) s21[i] = m21;
    }
  }
}

int vna_step(void) {
  if (sweep_hold) return 0;
  if (sweep_pos >= cfg.points) restart();
  if (sweep_pos == 0) rf_select(pass);
  rf_set_freq(vna_freq(sweep_pos));
  rf_result_t r;
  rf_measure(&r, samples[cfg.speed < 3 ? cfg.speed : 1]);
  if (pass == 0) raw11[sweep_pos] = r.s; else raw21[sweep_pos] = r.s;
  if (++sweep_pos < cfg.points) return 0;
  if (pass == 0 && vna_needs_s21()) { pass = 1; sweep_pos = 0; return 0; }
  correct_all(pass == 1);
  restart();
  sweep_seq++;
  return 1;
}

void vna_init(void) {
  cfg_load();
  cal_valid = 0;
  if (cfg.cal_slot && !cal_load(cfg.cal_slot)) cfg.cal_slot = 0;
  restart();
}

/* ---- calibration ---- */
void cal_begin(void) {
  memset(&cal, 0, sizeof cal);
  cal.magic = CAL_MAGIC; cal.start = cfg.start; cal.stop = cfg.stop; cal.points = cfg.points;
  for (int i = 0; i < MAX_POINTS; i++) { cal.er[i] = cx(1, 0); cal.et[i] = cx(1, 0); }
  cal_valid = 0;
}

int cal_measure(int step, void (*progress)(int i, int n)) {
  int port2 = step == CAL_THRU || step == CAL_ISOL;
  rf_select(port2);
  uint32_t n = samples[SPEED_PRECISE];
  int ok = 1;
  for (int i = 0; i < cal.points; i++) {
    uint32_t f = cal.start + (uint32_t)(((uint64_t)(cal.stop - cal.start) * (uint32_t)i) / (uint32_t)(cal.points - 1));
    rf_set_freq(f);
    rf_result_t r;
    if (!rf_measure(&r, n)) ok = 0;
    switch (step) {
      case CAL_OPEN:  cal.er[i] = r.s; break;    /* raw values, solved in cal_finish() */
      case CAL_SHORT: cal.es[i] = r.s; break;
      case CAL_LOAD:  cal.ed[i] = r.s; break;
      case CAL_THRU:  cal.et[i] = r.s; break;
      case CAL_ISOL:  cal.ex[i] = r.s; break;
    }
    if (progress) progress(i, cal.points);
  }
  if (ok) cal.done |= (uint16_t)(1u << step);
  restart();
  return ok;
}

void cal_finish(void) {
  int osl = (cal.done & 7) == 7;
  for (int i = 0; i < cal.points; i++) {
    if (osl) {
      cf_t a = csub(cal.er[i], cal.ed[i]), b = csub(cal.es[i], cal.ed[i]);
      cf_t amb = csub(a, b);
      cal.es[i] = cdiv(cadd(a, b), amb);
      cf_t ab = cmul(a, b);
      cal.er[i] = cdiv(cx(-2 * ab.re, -2 * ab.im), amb);
    } else {
      cal.ed[i] = cx(0, 0); cal.es[i] = cx(0, 0); cal.er[i] = cx(1, 0);
    }
    if (!(cal.done & (1u << CAL_ISOL))) cal.ex[i] = cx(0, 0);
    if (cal.done & (1u << CAL_THRU)) cal.et[i] = csub(cal.et[i], cal.ex[i]);
    else cal.et[i] = cx(1, 0);
  }
  cal_valid = 1;
  restart();
}

int cal_save(int slot) {
  if (slot < 1 || slot > NSLOTS) return 0;
  uint32_t a = SLOT_ADDR(slot);
  if (!flash2_erase(a, 0x5000)) return 0;
  if (!flash2_write(a, &cal, sizeof cal)) return 0;
  uint32_t c = crc32(&cal, sizeof cal);
  return flash2_write(a + 0x5000 - 4, &c, 4);
}

int cal_load(int slot) {
  if (slot < 1 || slot > NSLOTS) return 0;
  const cal_t *f = (const cal_t *)SLOT_ADDR(slot);
  uint32_t c = *(const uint32_t *)(SLOT_ADDR(slot) + 0x5000 - 4);
  if (f->magic != CAL_MAGIC || c != crc32(f, sizeof cal) || f->points < 2 || f->points > MAX_POINTS) return 0;
  memcpy(&cal, f, sizeof cal);
  cal_valid = 1;
  restart();
  return 1;
}

int cal_slot_info(int slot, uint32_t *start, uint32_t *stop, uint16_t *points) {
  if (slot < 1 || slot > NSLOTS) return 0;
  const cal_t *f = (const cal_t *)SLOT_ADDR(slot);
  if (f->magic != CAL_MAGIC || f->points < 2 || f->points > MAX_POINTS) return 0;
  *start = f->start; *stop = f->stop; *points = f->points;
  return 1;
}

void cal_off(void) { cal_valid = 0; cfg.cal_slot = 0; restart(); }
