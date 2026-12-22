/**
  ******************************************************************************
  * @file    fatfs.h
  * @brief   FatFs 应用层胶水：把"板载 SPI FLASH"注册成 0: 盘
  *
  *   这里保留的是 CubeMX 生成的命名习惯（MX_FATFS_Init / retFLASH / FLASHPath），
  *   只是把原来的 SD 卡驱动换成了 FLASH 驱动。
  ******************************************************************************
  */
#ifndef __fatfs_H
#define __fatfs_H

#ifdef __cplusplus
 extern "C" {
#endif

#include "ff.h"
#include "ff_gen_drv.h"
#include "flash_diskio.h"   /* 提供 FLASH_Driver */

/* FatFs 用到的全局对象（放全局区，不要放栈上 —— FATFS 600 字节、FIL 570 字节） */
extern uint8_t retFLASH;      /* FATFS_LinkDriver 返回值：0 = 成功 */
extern char    FLASHPath[4];  /* 逻辑盘路径，注册后内容是 "0:" */
extern FATFS   FLASHFatFS;    /* 文件系统对象：一次挂载，之后所有 API 都用它 */
extern FIL     FLASHFile;     /* 文件对象：f_open 之后代表一个打开的文件 */

void MX_FATFS_Init(void);

#ifdef __cplusplus
}
#endif

#endif /* __fatfs_H */
