/* DipStick for the NanoVNA-F: Si5351 frequency plan (see si5351f.c). GPL v3 or later. */
#pragma once
#include <stdint.h>
/* supplied by the board code */
void si5351f_i2c_write(uint8_t reg, const uint8_t *data, int len);
void si5351f_gain_hook(int l_gain, int r_gain);     /* codec gain change for harmonic bands */
void si5351f_delay_hook(uint32_t us);
/* returns how many sample blocks to throw away before measuring (0 = nothing changed) */
int  si5351f_set_frequency(uint32_t freq, uint8_t drive);
void si5351f_init(void);
void si5351f_set_offset(int32_t hz);
int32_t si5351f_get_offset(void);
void si5351f_outputs(uint8_t oe);                    /* register 3, kept across band changes */
