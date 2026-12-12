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
uint32_t scratch[SCRATCH_WORDS];
uint32_t sweep_seq;
uint16_t sweep_pos;
uint8_t sweep_hold;
int rf_flags;
static uint8_t pass;
static uint8_t cal_valid;          /* cal holds usable terms */

#define CFG_MAGIC 0x4F564E41u      /* "OVNA" */
#define CFG_VERSION 2
#define CAL_MAGIC 0x4243414Cu      /* "BCAL" (801 point layout) */
#define CFG_ADDR  FLASH2_BASE
#define SLOT_SIZE 0x8000u
#define SLOT_ADDR(s) (FLASH2_BASE + 0x800u + ((uint32_t)(s) - 1u) * SLOT_SIZE)
_Static_assert(sizeof(cal_t) <= SLOT_SIZE - 4, "calibration slot too small");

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
/* between two calibration points: magnitude and phase separately, so that a term whose phase
   turns quickly (long cables, high frequencies) does not shrink in the middle */
static cf_t clerp(cf_t a, cf_t b, float t) {
  if (t < 1e-4f) return a;
  float ma = sqrtf(a.re * a.re + a.im * a.im), mb = sqrtf(b.re * b.re + b.im * b.im);
  if (ma < 1e-9f || mb < 1e-9f) return cx(a.re + (b.re - a.re) * t, a.im + (b.im - a.im) * t);
  float pa = atan2f(a.im, a.re), pb = atan2f(b.im, b.re), d = pb - pa;
  if (d > 3.14159265f) d -= 6.2831853f;
  if (d < -3.14159265f) d += 6.2831853f;
  float m = ma + (mb - ma) * t, p = pa + d * t;
  return cx(m * cosf(p), m * sinf(p));
}
/* above 280 MHz the Si5351 works on harmonics: weaker signal, so measure longer */
static uint32_t nsamples(uint32_t n, uint32_t f) { return f > 280000000u ? 2 * n : n; }

float c_abs(cf_t z) { return sqrtf(z.re * z.re + z.im * z.im); }
float to_db(cf_t z) { float m = z.re * z.re + z.im * z.im; return m < 1e-20f ? -200.0f : 10.0f * log10f(m); }
float to_phase(cf_t z) { return atan2f(z.im, z.re) * 57.29578f; }
/* reflection against the chosen reference (50 or 75 ohm; the measurement itself is 50 ohm) */
cf_t to_ref(cf_t g) {
  if (!(cfg.lang & 2)) return g;
  cf_t z = to_z(g);
  return cdiv(cx(z.re - 75, z.im), cx(z.re + 75, z.im));
}
float to_swr(cf_t z) { float m = c_abs(to_ref(z)); if (m >= 0.999f) return 999.0f; return (1 + m) / (1 - m); }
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
  cfg.mk_on = 1; cfg.mk[0] = 100; cfg.mk[1] = 50; cfg.mk[2] = 150; cfg.mk[3] = 180;
  cfg.band = 5;                    /* 20 m */
  cfg.lang = 1;                    /* Deutsch */
  cfg.vf = 0.66f; cfg.cable_len = 2;
  cfg.sa_start = 1000000; cfg.sa_stop = 30000000; cfg.sa_ref = 0; cfg.sa_ofs = 0;
  cfg.usb_on = 1;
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
    for (int m = 0; m < NMARKERS; m++) if (cfg.mk[m] >= cfg.points) cfg.mk[m] = (uint16_t)(cfg.points / 2);
    if (cfg.mk_act >= NMARKERS) cfg.mk_act = 0;
    if (!(cfg.vf > 0.3f && cfg.vf <= 1.0f)) cfg.vf = 0.66f;
    if (cfg.sa_start < RF_FMIN || cfg.sa_stop > RF_FMAX || cfg.sa_start >= cfg.sa_stop) { cfg.sa_start = 1000000; cfg.sa_stop = 30000000; }
  } else {
    /* settings of version 0.1: keep the touch calibration, the rest starts fresh */
    int keep = f->magic == CFG_MAGIC && f->version == 1;
    float t[6]; uint8_t ok = 0, flip = 0;
    if (keep) { memcpy(t, f->touch, sizeof t); ok = f->touch_ok; flip = f->flip; }
    cfg_defaults();
    if (keep && ok) { memcpy(cfg.touch, t, sizeof t); cfg.touch_ok = 1; cfg.flip = flip; }
  }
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
  sweep_seq = 0;
}

void vna_set_points(int n) {
  if (n < 11) n = 11;
  if (n > MAX_POINTS) n = MAX_POINTS;
  for (int m = 0; m < NMARKERS; m++)
    cfg.mk[m] = (uint16_t)((uint32_t)cfg.mk[m] * (uint32_t)(n - 1) / (uint32_t)(cfg.points > 1 ? cfg.points - 1 : 1));
  if (cfg.points != n) sweep_seq = 0;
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

/* corrected S11 of a raw reading at f; S21 needs the corrected S11 at the same point */
static cf_t corr11(uint32_t f, cf_t m11) {
  cf_t ed, es, er, et, ex;
  if (!terms(f, &ed, &es, &er, &et, &ex)) return m11;
  cf_t d = csub(m11, ed);
  return cdiv(d, cadd(er, cmul(es, d)));
}
static cf_t corr21(uint32_t f, cf_t m21, cf_t g11) {
  cf_t ed, es, er, et, ex, one = {1, 0};
  if (!terms(f, &ed, &es, &er, &et, &ex)) return m21;
  return cdiv(cmul(csub(m21, ex), csub(one, cmul(es, g11))), et);
}

uint32_t sweep_ms;                 /* duration of the last full sweep */
static uint32_t sweep_t0;
int vna_step(void) {
  if (sweep_hold) return 0;
  if (sweep_pos >= cfg.points) restart();
  if (sweep_pos == 0 && pass == 0) sweep_t0 = now_ms();
  rf_set_speed(cfg.speed);
  if (sweep_pos == 0) rf_select(pass);
  rf_set_freq(vna_freq(sweep_pos));
  rf_result_t r;
  rf_measure(&r, nsamples(samples[cfg.speed < 3 ? cfg.speed : 1], vna_freq(sweep_pos)));
  uint32_t f = vna_freq(sweep_pos);
  int done = 0;
  /* averaging over sweeps (exponential), only once a full sweep with these settings exists */
  int av = 1 << (cfg.filt & 3);
  float k = (av > 1 && sweep_seq) ? 1.0f / av : 1.0f;
  if (pass == 0) { cf_t c = corr11(f, r.s); s11[sweep_pos] = cx(s11[sweep_pos].re + (c.re - s11[sweep_pos].re) * k, s11[sweep_pos].im + (c.im - s11[sweep_pos].im) * k); }
  else { cf_t c = corr21(f, r.s, s11[sweep_pos]); s21[sweep_pos] = cx(s21[sweep_pos].re + (c.re - s21[sweep_pos].re) * k, s21[sweep_pos].im + (c.im - s21[sweep_pos].im) * k); }
  if (++sweep_pos < cfg.points) return 0;
  if (pass == 0 && vna_needs_s21()) { pass = 1; sweep_pos = 0; return 0; }
  (void)done;
  restart();
  sweep_seq++;
  sweep_ms = now_ms() - sweep_t0;
  return 1;
}

void vna_restart(void) { restart(); }
cf_t vna_correct11(uint32_t f, cf_t raw) { return corr11(f, raw); }

/* does the part just measured look right?  0 = fine, else a short message key */
const char *cal_check(int step) {
  int n = cal.points, cnt = 0;
  float d = 0, l = 0;
  for (int i = 0; i < n; i += (n > 20 ? n / 20 : 1)) {
    cf_t o = cal.er[i], s = cal.es[i], ld = cal.ed[i];
    float mo = c_abs(o), ms = c_abs(s);
    if (mo + ms < 1e-6f) continue;
    d += c_abs(csub(o, s)) / (mo + ms);                 /* open and short: opposite, about 1 */
    l += c_abs(ld) * 2 / (mo + ms);                     /* load: much smaller than open and short */
    cnt++;
  }
  if (!cnt) return 0;
  d /= cnt; l /= cnt;
  if (step == CAL_SHORT && (cal.done & 1) && d < 0.35f) return "OPEN and SHORT read alike: check the parts";
  if (step == CAL_LOAD && (cal.done & 3) == 3 && l > 0.5f) return "The LOAD does not read like 50 ohm: check it";
  return 0;
}

/* how many points of a channel hold data of the present setting */
int vna_valid_points(int ch) {
  if (sweep_seq) return cfg.points;
  if (ch == 0) return pass == 0 ? sweep_pos : cfg.points;
  return pass == 1 ? sweep_pos : 0;
}

/* a sweep for the USB commands: blocking, corrected with the calibration in use */
int vna_measure_range(uint32_t start, uint32_t stop, int points, int ch, cf_t *out, uint32_t n) {
  if (points < 1) return 0;
  rf_select(ch);
  int ok = 1;
  for (int i = 0; i < points; i++) {
    uint32_t f = points > 1 ? start + (uint32_t)(((uint64_t)(stop - start) * (uint32_t)i) / (uint32_t)(points - 1)) : start;
    rf_set_freq(f);
    rf_result_t r;
    if (!rf_measure(&r, n)) ok = 0;
    if (ch == 0) out[i] = corr11(f, r.s);
    else out[i] = corr21(f, r.s, cx(0, 0));
  }
  restart();
  return ok;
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
    if (!rf_measure(&r, f > 280000000u ? 4 * n : n)) ok = 0;   /* calibration: four times as long on harmonics */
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
  if (!flash2_erase(a, SLOT_SIZE)) return 0;
  if (!flash2_write(a, &cal, sizeof cal)) return 0;
  uint32_t c = crc32(&cal, sizeof cal);
  return flash2_write(a + SLOT_SIZE - 4, &c, 4);
}

int cal_load(int slot) {
  if (slot < 1 || slot > NSLOTS) return 0;
  const cal_t *f = (const cal_t *)SLOT_ADDR(slot);
  uint32_t c = *(const uint32_t *)(SLOT_ADDR(slot) + SLOT_SIZE - 4);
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
