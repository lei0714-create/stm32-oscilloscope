/**
 * @file    bsp_fft.h
 * @brief   1024 point integer FFT used by the spectrum page.
 */
#ifndef __BSP_FFT_H
#define __BSP_FFT_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

#define BSP_FFT_N        1024U
#define SPECTRUM_BARS    64U   /* bars on the spectrum page */

void bsp_fft_init(void);

/* Transform src[BSP_FFT_N] (raw ADC counts, 0..4095).
 * Fills mag_out[bins] with bar heights (max of the bins that fall in a bar)
 * and returns the bin index carrying the most energy. */
uint32_t bsp_fft_run(const uint16_t *src, uint8_t bins, uint16_t *mag_out, uint16_t *peak_bin);

#ifdef __cplusplus
}
#endif

#endif
