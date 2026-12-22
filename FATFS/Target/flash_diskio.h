/**
  ******************************************************************************
  * @file    flash_diskio.h
  * @brief   FatFs 磁盘驱动：板载 SPI NOR FLASH（NM25Q128 / W25Q 系列）
  *
  *          对标 CubeMX 自动生成的 sd_diskio，把"磁盘"抽象成一块线性块设备：
  *            扇区大小 512 字节、扇区数 256（128 KB）、擦除块 8 扇区（4 KB）
  *
  *          为什么 FLASH 需要一个"假磁盘"层：
  *          FatFS 只认"按扇区读/写/取参数"这三个动作，它不知道底下是 SD 卡、
  *          NAND 还是 SPI FLASH。这一层就是翻译官。
  ******************************************************************************
  */
#ifndef __FLASH_DISKIO_H
#define __FLASH_DISKIO_H

#ifdef __cplusplus
 extern "C" {
#endif

#include "ff_gen_drv.h"

/* 磁盘能力参数（FatFS 通过 ioctl 查询） */
#define FLASH_SECTOR_SIZE     512U        /* 逻辑扇区 = 512 字节，FATFS 的硬要求 */
#define FLASH_SECTOR_COUNT    256U        /* 256 扇区 = 128 KB（f_mkfs 要求 >= 128） */
#define FLASH_BLOCK_SIZE      8U          /* 擦除块 = 8 扇区 = 4 KB（W25Q256 扇区大小） */
extern volatile uint32_t g_flash_rd_cnt;
extern volatile uint32_t g_flash_wr_cnt;
extern volatile uint32_t g_flash_fail_addr;
extern volatile uint32_t g_flash_retry;
extern volatile uint32_t g_flash_rb0;
extern volatile uint32_t g_flash_rb1;
extern volatile uint32_t g_flash_rb2;
extern volatile uint32_t g_flash_cr1;
extern volatile uint32_t g_flash_sr;
extern volatile uint32_t g_flash_spierr;
extern volatile uint32_t g_flash_pre;
extern volatile uint32_t g_flash_id2;
extern volatile uint32_t g_flash_crh;
extern volatile uint32_t g_flash_ide;
extern volatile uint32_t g_flash_idw;

#define FLASH_FATFS_BASE      0U          /* 文件系统起始地址 = FLASH 0 地址 */

DSTATUS FLASH_initialize(BYTE lun);
extern Diskio_drvTypeDef FLASH_Driver;

uint8_t FLASH_GetType(void);   /* 返回读到的 FLASH ID，供 LCD 显示用 */

#ifdef __cplusplus
}
#endif

#endif /* __FLASH_DISKIO_H */
