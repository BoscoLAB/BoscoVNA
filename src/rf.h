/*
 * BoscoVNA by DA6BOC for the NanoVNA-F HW3.1: signal source and receiver.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#pragma once
#include <stdint.h>
typedef struct { float re, im; } cf_t;
typedef struct { cf_t s; float ref_level, dut_level; } rf_result_t;
#define RF_SI5351_FOUND 1
#define RF_CODEC_FOUND  2
#define RF_ADC_RUNNING  4
#define RF_FMIN 10000u
#define RF_FMAX 1500000000u
#define RF_BLOCK 125                     /* samples in one 6 kHz block (2.67 ms) */
int  rf_init(void);
void rf_set_freq(uint32_t hz);
void rf_select(int port2);               /* 0: PORT 1 reflection (S11), 1: PORT 2 transmission (S21) */
int  rf_measure(rf_result_t *r, uint32_t n);   /* n samples (rounded up to whole blocks); 0 = no data */
void  rf_sa_mode(int on);                 /* test signal off, PORT 2 as the receiver input */
float rf_sa_level(uint32_t n);           /* IF level, Hann window over n pairs, full scale = 1 */
void  rf_set_speed(int speed);           /* 0 fast, 1 normal, 2 precise: settling after a step */
