/**
 * @file    bsp_info.h
 * @brief   One-shot hardware identification for the boot banner.
 *
 * Reads the LCD controller id straight from the driver and the SPI flash
 * JEDEC id with a bit-banged transaction on SPI2, so it works without
 * pulling the HAL_SPI module into this project.
 */
#ifndef __BSP_INFO_H
#define __BSP_INFO_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* Returns the 24 bit JEDEC id (manufacturer, memory type, capacity).
 * 0xFFFFFF means nothing answered on the bus. */
uint32_t bsp_flash_jedec_id(void);

/* Short human readable name for a JEDEC id, e.g. "W25Q128". */
const char *bsp_flash_name(uint32_t id);

#ifdef __cplusplus
}
#endif

#endif
