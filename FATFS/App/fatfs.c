/**
  ******************************************************************************
  * @file    fatfs.c
  * @brief   FatFs 应用层胶水：把"板载 SPI FLASH"注册成 0: 盘
  ******************************************************************************
  */
#include "fatfs.h"

uint8_t retFLASH;      /* FATFS_LinkDriver 返回值：0 = 注册成功 */
char    FLASHPath[4];  /* 注册完成后写入 "0:" */
FATFS   FLASHFatFS;    /* 文件系统对象 */
FIL     FLASHFile;     /* 文件对象 */

/**
  * @brief  把 FLASH 磁盘驱动注册到 FatFs，得到一个逻辑盘符（"0:"）
  * @note   只做"注册"，还没真正初始化磁盘 —— disk_initialize 要等到 f_mount 才调用
  */
void MX_FATFS_Init(void)
{
    retFLASH = FATFS_LinkDriver(&FLASH_Driver, FLASHPath);
}

/**
  * @brief  FatFs 取当前时间戳的回调
  * @note   返回 0 就表示"没有 RTC，文件时间记 1980-01-01"，功能不受影响
  */
DWORD get_fattime(void)
{
    return 0;
}
