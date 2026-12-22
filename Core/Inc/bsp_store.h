/**
 * @file    bsp_store.h
 * @brief   Small FatFs wrapper that keeps waveform frames on the SPI flash.
 */
#ifndef __BSP_STORE_H
#define __BSP_STORE_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* All entry points return 0 on success, otherwise 0x100 + FatFs FRESULT so
 * the LCD can show the exact failure code without a string table. */
extern volatile uint8_t g_store_phase;
extern volatile uint32_t g_store_res;
extern volatile uint32_t g_store_r[5];
extern uint8_t retFLASH;
extern volatile uint32_t g_store_kb;
extern char     g_store_first_name[16];
extern uint32_t g_store_entries;
extern uint32_t g_store_last_fr;

uint32_t bsp_store_init(void);
uint32_t bsp_store_list_root(void);
uint32_t bsp_store_mount(void);
uint32_t bsp_store_jedec(void);
uint32_t bsp_store_jedec_bb(void);
uint32_t bsp_store_diag(void);
extern volatile uint32_t g_flash_early_id;
uint32_t bsp_store_raw_jedec(void);
extern volatile uint32_t g_dbg_crh;
extern volatile uint32_t g_dbg_raw;
extern volatile uint32_t g_dbg_cr1;
extern volatile uint32_t g_dbg_cr2;
uint32_t bsp_store_flash_id(void);
uint32_t bsp_store_free_kb(void);
uint32_t bsp_store_boot_sig(void);
void     bsp_store_erase_volume(void);
uint32_t bsp_store_save(const uint16_t *buf, uint16_t n);
uint32_t bsp_store_load(uint16_t *buf, uint16_t n);

#ifdef __cplusplus
}
#endif

#endif
