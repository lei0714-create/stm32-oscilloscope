/**
 * @file    bsp_cfg.h
 * @brief   Persist the user settings (DAC source + trigger setup) to one
 *          spare 4 KB sector of the SPI NOR flash, right after the FatFs
 *          volume, so they survive a power cycle.
 */
#ifndef __BSP_CFG_H
#define __BSP_CFG_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* Load settings from flash and apply them to bsp_dac / bsp_adc.
 * Returns 1 when a valid record was found, 0 when the flash is blank. */
uint32_t bsp_cfg_load(void);

/* Snapshot the current settings and store them. Returns 0 on success. */
uint32_t bsp_cfg_save(void);

#ifdef __cplusplus
}
#endif

#endif
