#ifndef __BSP_DAC_H
#define __BSP_DAC_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* Waveform identifiers, also used as index into the name table. */
#define DAC_WAVE_SINE       0U
#define DAC_WAVE_SQUARE     1U
#define DAC_WAVE_TRIANGLE   2U
#define DAC_WAVE_COUNT      3U

/* Number of points in one period of the lookup tables. */
#define DAC_TABLE_LEN       64U

void bsp_dac_init(void);
void dac_sample_isr(void);
void bsp_dac_set_wave(uint8_t wave);
void bsp_dac_set_freq(uint32_t freq_hz);
uint32_t bsp_dac_get_freq(void);
uint8_t bsp_dac_get_wave(void);
const char *bsp_dac_wave_name(uint8_t wave);

#ifdef __cplusplus
}
#endif

#endif
