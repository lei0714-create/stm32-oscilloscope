/**
  ******************************************************************************
  * @file    flash_diskio.c
  * @brief   FatFs 磁盘驱动：板载 SPI NOR FLASH（W25Q256，32 MB）
  *
  *   FatFs 调用顺序（= 学习这块代码的主线）：
  *     f_mount()  -> disk_initialize()  挂载时先初始化磁盘
  *     f_open/f_read  -> disk_read()    按扇区读
  *     f_write        -> disk_write()   按扇区写（NOR 必须先擦后写，norflash_write 内部已做）
  *     f_mkfs         -> disk_ioctl(GET_SECTOR_COUNT / GET_SECTOR_SIZE / GET_BLOCK_SIZE...)
  *
  *   五个函数必须齐（Diskio_drvTypeDef 的函数指针表），签名不能改。
  ******************************************************************************
  */
#include "flash_diskio.h"
#include "norflash.h"
#include "FreeRTOS.h"
#include "task.h"
#include "spi.h"
#include <string.h>

#define FLASH_TIMEOUT   1000U

static volatile DSTATUS s_stat = STA_NOINIT;

volatile uint32_t g_flash_rd_cnt = 0U;
volatile uint32_t g_flash_wr_cnt = 0U;   /* 磁盘状态：未初始化 / 就绪 */
static uint8_t s_flash_id_ok = 0;

/* ------------------------------------------------------------------------- */
/* 初始化：SPI2 + CS 引脚 + 读 ID + （W25Q256 时）切 4 字节地址模式           */
/* ------------------------------------------------------------------------- */
DSTATUS FLASH_initialize(BYTE lun)
{
    uint8_t id_hi, id_lo;
    uint8_t retry;

    (void)lun;

    /* 上电后 W25Q256 需要一点时间(约 5ms tRES1)才响应指令，
       第一次读 ID 常常读到 0xFFFF，所以这里重试几次再下结论 */
    for (retry = 0U; retry < 5U; retry++)
    {
        norflash_init();             /* 里面会做 spi2_init() + 读 ID + 4 字节地址模式 */

        id_hi = (uint8_t)(g_norflash_type >> 8);
        id_lo = (uint8_t)(g_norflash_type & 0xFF);

        /* 只要 ID 不是 0x00 / 0xFF，就认为 SPI 通了（不同批次板子可能焊 W25Q128 等） */
        if (!((id_hi == 0x00 && id_lo == 0x00) || (id_hi == 0xFF && id_lo == 0xFF)))
        {
            break;
        }

        HAL_Delay(10);
    }

    if ((id_hi == 0x00 && id_lo == 0x00) || (id_hi == 0xFF && id_lo == 0xFF))
    {
        s_flash_id_ok = 0;
        s_stat = STA_NOINIT;
        return s_stat;
    }

    s_flash_id_ok = 1;
    s_stat = 0;                      /* 清除 STA_NOINIT，表示磁盘就绪 */
    return s_stat;
}

DSTATUS FLASH_status(BYTE lun)
{
    (void)lun;
    return s_stat;
}

/* ------------------------------------------------------------------------- */
/* 读扇区：count 个 512 字节块                                                   */
/* ------------------------------------------------------------------------- */
DRESULT FLASH_read(BYTE lun, BYTE *buff, DWORD sector, UINT count)
{
    UINT i;

    (void)lun;

    g_flash_rd_cnt++;
    if (s_stat & STA_NOINIT)  return RES_NOTRDY;
    if (count == 0U)          return RES_PARERR;

    for (i = 0U; i < count; i++)
    {
        norflash_read((uint8_t *)buff + (i * FLASH_SECTOR_SIZE),
                      FLASH_FATFS_BASE + ((sector + i) * FLASH_SECTOR_SIZE),
                      (uint16_t)FLASH_SECTOR_SIZE);
    }

    return RES_OK;
}

/* ------------------------------------------------------------------------- */
/* 写扇区：NOR 只能 1->0 编程，改写已写过的扇区必须先擦。                      */
/* 擦除单位是 4 KB（8 个逻辑扇区），所以这里做"读 4 KB -> 改 512 B -> 擦 -> 写回"。 */
/* 只有内容真的变了才擦写，避免格式化后第一次 f_write 白白磨损。               */
/* ------------------------------------------------------------------------- */
#define FLASH_ERASE_UNIT   4096U
#define FLASH_UNIT_SECTORS (FLASH_ERASE_UNIT / FLASH_SECTOR_SIZE)

static uint8_t s_blk[FLASH_ERASE_UNIT];
static uint8_t s_chk[FLASH_SECTOR_SIZE];

volatile uint32_t g_flash_fail_addr = 0U;
volatile uint32_t g_flash_retry = 0U;
volatile uint32_t g_flash_rb0 = 0U;
volatile uint32_t g_flash_rb1 = 0U;
volatile uint32_t g_flash_rb2 = 0U;
volatile uint32_t g_flash_cr1 = 0U;
volatile uint32_t g_flash_sr = 0U;
volatile uint32_t g_flash_spierr = 0U;
volatile uint32_t g_flash_pre = 0U;
volatile uint32_t g_flash_id2 = 0U;
volatile uint32_t g_flash_crh = 0U;
volatile uint32_t g_flash_ide = 0U;
volatile uint32_t g_flash_idw = 0U;

/* W25Q needs ~45 ms for a 4 KB erase and ~1.5 ms per page program.  Norflash
 * keeps BUSY high the whole time and every access during that window returns
 * junk, so we block until two consecutive status reads agree. */
static void flash_wait_ready(void)
{
    uint32_t guard = 0U;
    uint32_t quiet = 0U;

    while ((quiet < 2U) && (guard < 2000000U))
    {
        if ((norflash_read_sr(1) & 0x01U) == 0U)
        {
            quiet++;
        }
        else
        {
            quiet = 0U;
        }
        guard++;
    }
}

/* The block is erased unconditionally: relying on "the target bytes are already
 * 0xFF, so skip the erase" went wrong once the buffer readback was stale, and a
 * missed erase leaves the new bytes AND-ed into the old ones.  4 KB * 45 ms is a
 * price we can pay on a key press. */
DRESULT FLASH_write(BYTE lun, const BYTE *buff, DWORD sector, UINT count)
{
    UINT i;
    UINT attempt;
    DWORD addr;
    DWORD bblk;
    UINT off;
    const uint8_t *src;
    uint8_t ok;

    (void)lun;

    g_flash_wr_cnt++;
    if (s_stat & STA_NOINIT)  return RES_NOTRDY;
    if (count == 0U)          return RES_PARERR;

    for (i = 0U; i < count; i++)
    {
        addr = FLASH_FATFS_BASE + ((sector + i) * FLASH_SECTOR_SIZE);
        bblk = addr & ~((DWORD)FLASH_ERASE_UNIT - 1U);
        off  = (UINT)(addr - bblk);
        src  = buff + (i * FLASH_SECTOR_SIZE);

        ok = 0U;
        /* Keep the RTOS from switching in the middle of an erase/program pair:
         * a 4 KB erase is ~45 ms and any interleaved SPI traffic leaves the chip
         * busy while the next command is clocked out. */
        taskENTER_CRITICAL();
        for (attempt = 0U; (attempt < 3U) && (ok == 0U); attempt++)
        {
            if (attempt != 0U)
            {
                g_flash_retry++;
            }

            flash_wait_ready();
            norflash_read(s_blk, bblk, (uint16_t)FLASH_ERASE_UNIT);
            memcpy(&s_blk[off], src, FLASH_SECTOR_SIZE);

            norflash_erase_sector(bblk >> 12);   /* argument is a sector number */
            flash_wait_ready();
            norflash_write(s_blk, bblk, (uint16_t)FLASH_ERASE_UNIT);
            flash_wait_ready();

            norflash_read(s_chk, addr, (uint16_t)FLASH_SECTOR_SIZE);
            if (memcmp(s_chk, src, FLASH_SECTOR_SIZE) == 0)
            {
                ok = 1U;
            }
        }
        taskEXIT_CRITICAL();

        if (ok == 0U)
        {
            g_flash_fail_addr = addr;
            g_flash_rb0 = (uint32_t)s_chk[0] | ((uint32_t)s_chk[1] << 8) |
                          ((uint32_t)s_chk[2] << 16) | ((uint32_t)s_chk[3] << 24);
            g_flash_rb1 = (uint32_t)s_chk[508] | ((uint32_t)s_chk[509] << 8) |
                          ((uint32_t)s_chk[510] << 16) | ((uint32_t)s_chk[511] << 24);
            /* A plain read of sector 0 right after the failure: if this is zero
             * too, the bus itself is dead at that moment, not the programming. */
            norflash_read(s_chk, FLASH_FATFS_BASE, (uint16_t)FLASH_SECTOR_SIZE);
            g_flash_rb2 = (uint32_t)s_chk[0] | ((uint32_t)s_chk[1] << 8) |
                          ((uint32_t)s_chk[2] << 16) | ((uint32_t)s_chk[3] << 24);
            g_flash_pre = (uint32_t)s_blk[0] | ((uint32_t)s_blk[1] << 8) |
                          ((uint32_t)s_blk[2] << 16) | ((uint32_t)s_blk[3] << 24);
            g_flash_crh = GPIOB->CRH;
            g_flash_id2 = norflash_read_id();
            g_flash_cr1 = SPI2->CR1;
            g_flash_sr  = SPI2->SR;
            g_flash_spierr = g_spi_err_cnt;
            return RES_ERROR;
        }
    }

    return RES_OK;
}

/* ------------------------------------------------------------------------- */
/* ioctl：把磁盘几何信息报给 FatFS（f_mkfs / f_mount 会问）                    */
/* ------------------------------------------------------------------------- */
DRESULT FLASH_ioctl(BYTE lun, BYTE cmd, void *buff)
{
    DRESULT res = RES_ERROR;

    (void)lun;

    if (s_stat & STA_NOINIT)  return RES_NOTRDY;

    switch (cmd)
    {
    case CTRL_SYNC:                        /* 写缓存同步：NOR 每次写完就落地，无需处理 */
        res = RES_OK;
        break;

    case GET_SECTOR_COUNT:                 /* 卷有多少个扇区（决定 FAT 大小） */
        *(DWORD *)buff = FLASH_SECTOR_COUNT;
        res = RES_OK;
        break;

    case GET_SECTOR_SIZE:                  /* 每个扇区多少字节 */
        *(WORD *)buff = FLASH_SECTOR_SIZE;
        res = RES_OK;
        break;

    case GET_BLOCK_SIZE:                   /* 擦除块大小（单位：扇区） */
        *(DWORD *)buff = FLASH_BLOCK_SIZE;
        res = RES_OK;
        break;

    default:
        res = RES_PARERR;
        break;
    }

    return res;
}

uint8_t FLASH_GetType(void)
{
    return s_flash_id_ok;
}

/* 把五个函数挂成一张表，FATFS_LinkDriver 会用这张表 */
Diskio_drvTypeDef FLASH_Driver =
{
    FLASH_initialize,
    FLASH_status,
    FLASH_read,
    FLASH_write,
    FLASH_ioctl
};
