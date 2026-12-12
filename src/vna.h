/*
 * BoscoVNA by DA6BOC: sweep, error correction, settings.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#pragma once
#include <stdint.h>
#include "rf.h"

#define MAX_POINTS 801
#define NMARKERS 4
#define NTRACES 4
#define NSLOTS 3
#define marker_idx() (cfg.mk[cfg.mk_act])

enum { CH_S11, CH_S21 };
enum { FMT_LOGMAG, FMT_PHASE, FMT_SWR, FMT_SMITH, FMT_RX, FMT_Z, FMT_COUNT };
enum { CAL_OPEN, CAL_SHORT, CAL_LOAD, CAL_THRU, CAL_ISOL, CAL_STEPS };
enum { SPEED_FAST, SPEED_NORMAL, SPEED_PRECISE };

typedef struct {
  uint8_t on, ch, fmt, autoscale;
  float scale;                    /* per division */
  float ref;                      /* value at the reference line */
} trace_t;

typedef struct {
  uint32_t magic, version;
  float touch[6];                 /* screen = touch matrix x raw */
  uint8_t touch_ok, flip, speed, cal_slot;     /* cal_slot: 0 none, 1..3 */
  uint32_t start, stop;
  uint16_t points, band;
  trace_t tr[NTRACES];
  uint8_t active;
  uint8_t mk_on;                  /* bit per marker */
  uint8_t mk_act;                 /* active marker 0..3 */
  uint8_t mk_delta;               /* readout relative to marker 1 */
  uint16_t mk[NMARKERS];          /* point index */
  uint8_t lang;                   /* 0 English, 1 Deutsch */
  uint8_t cable_type, cable_len, tdr_view;
  float vf;                       /* velocity factor of the cable */
  uint32_t sa_start, sa_stop;
  uint8_t sa_rbw, sa_hold, usb_on, filt;   /* filt: bits 0-1 sweep average 1/2/4/8, bits 4-5 smoothing off/3/5/9 */
  float sa_ref, sa_ofs;           /* top of the screen in dB, level offset in dB */
  uint32_t crc;
} config_t;

typedef struct {
  uint32_t magic, start, stop;
  uint16_t points, done;          /* done: bits of CAL_* captured */
  char name[12];
  cf_t ed[MAX_POINTS], es[MAX_POINTS], er[MAX_POINTS], et[MAX_POINTS], ex[MAX_POINTS];
} cal_t;

#define SCRATCH_WORDS 3300
extern uint32_t scratch[SCRATCH_WORDS];   /* shared by the screens: only one is shown at a time */
int vna_valid_points(int ch);
extern config_t cfg;
extern cal_t cal;                 /* the error terms in use (or being made) */
extern cf_t s11[MAX_POINTS], s21[MAX_POINTS];
extern uint32_t sweep_seq;
extern uint32_t sweep_ms;          /* duration of the last full sweep */        /* counts finished sweeps */
extern uint16_t sweep_pos;        /* point being measured */
extern uint8_t sweep_hold;
extern int rf_flags;
extern uint8_t vna_s11_only;     /* antenna screen: skip the S21 pass */

uint32_t vna_freq(int i);
void vna_init(void);
void vna_set_range(uint32_t start, uint32_t stop);
void vna_set_points(int n);
int  vna_step(void);              /* measure one point; returns 1 when a sweep finished */
int  vna_measure_range(uint32_t start, uint32_t stop, int points, int ch, cf_t *out, uint32_t samples_n);  /* blocking, corrected (USB) */
void vna_restart(void);
int  vna_needs_s21(void);
int  vna_cal_state(void);         /* 0 none, 1 applied, 2 applied but interpolated, 3 range outside */

/* calibration */
void cal_begin(void);             /* new calibration over the current range */
int  cal_measure(int step, void (*progress)(int i, int n));   /* blocking sweep of one standard */
void cal_finish(void);
int  cal_save(int slot);          /* 1..NSLOTS */
int  cal_load(int slot);
int  cal_slot_info(int slot, uint32_t *start, uint32_t *stop, uint16_t *points);
void cal_off(void);

int  cfg_save(void);
void cfg_defaults(void);

/* maths on one corrected point */
float c_abs(cf_t z);
float to_db(cf_t z);
float to_phase(cf_t z);
float to_swr(cf_t z);
cf_t to_ref(cf_t g);              /* re-referenced to 75 ohm when chosen */
cf_t vna_correct11(uint32_t f, cf_t raw);
const char *cal_check(int step);  /* after measuring a standard: a warning or 0 */
cf_t  to_z(cf_t g);               /* impedance in ohms from reflection */
