/**
 * @file    bsp_store.c
 * @brief   FatFs on the onboard W25Q256, used to park waveform frames.
 *
 * The volume geometry comes from flash_diskio.c (512 B sectors, 8 sectors per
 * block, 12 MB window at address 0). Everything here is deliberately small:
 * one FATFS object, one FIL object, no long file names, no code page table.
 */
#include "bsp_store.h"
#include "ff.h"
#include "spi.h"
#include "norflash.h"
#include "flash_diskio.h"
#include <string.h>

#define STORE_FILE   "wave.bin"
#define STORE_MAGIC0 'W'
#define STORE_MAGIC1 'V'

static FATFS s_fs;
static FIL   s_file;

char     g_store_first_name[16] = {0};
uint32_t g_store_entries = 0U;
uint32_t g_store_last_fr = 0U;

uint32_t bsp_store_flash_id(void)
{
    return (uint32_t)g_norflash_type;
}

extern uint8_t retFLASH;
void MX_FATFS_Init(void);

uint32_t bsp_store_init(void)
{
    /* Register FLASH_Driver into disk.drv[0] before anything tries to mount.
     * Without this the diskio glue dispatches through a zeroed driver table,
     * i.e. it jumps to address 0 and the core sits in HardFault. */
    MX_FATFS_Init();

    if (retFLASH != 0U)
    {
        return 0x300U + (uint32_t)retFLASH;
    }

    return bsp_store_mount();
}

volatile uint8_t g_store_phase = 0U;
volatile uint32_t g_store_r[5] = {0xFFU,0xFFU,0xFFU,0xFFU,0xFFU};
volatile uint32_t g_store_res = 0xFFFFU;
volatile uint32_t g_store_kb = 0U;

uint32_t bsp_store_mount(void)
{
    FRESULT fr;
    FATFS  *fs = &s_fs;
    DWORD   free_clust = 0U;

    g_store_phase = 1U;
    fr = f_mount(&s_fs, "0:", 1);
    g_store_r[0] = (uint32_t)fr;

    g_store_phase = 2U;
    if (fr == FR_OK)
    {
        fr = f_getfree("0:", &free_clust, &fs);
    }
    g_store_r[1] = (uint32_t)fr;

    /* Anything other than FR_OK here means "this window does not carry a
     * usable FAT volume": FR_NO_FILESYSTEM (13) on a blank chip,
     * FR_NOT_ENABLED (12) when the mount left the volume untyped. Both end in
     * the same place - wipe the window and format it. */
    if (fr != FR_OK)
    {
        g_store_phase = 3U;
        /* Do NOT unmount here: f_mkfs() starts with
         *     fs = FatFs[vol]; if (!fs) return FR_NOT_ENABLED;
         * so dropping the mount point makes the format itself fail with 12. */

        g_store_phase = 4U;
        bsp_store_erase_volume();

        g_store_phase = 5U;
        fr = f_mkfs("0:", 0, 0);
        g_store_r[2] = (uint32_t)fr;

        if (fr == FR_OK)
        {
            g_store_phase = 6U;
            fr = f_mount(&s_fs, "0:", 1);
            g_store_r[3] = (uint32_t)fr;
            if (fr == FR_OK)
            {
                g_store_phase = 7U;
                fr = f_getfree("0:", &free_clust, &fs);
                g_store_r[4] = (uint32_t)fr;
            }
        }
    }

    g_store_phase = (fr == FR_OK) ? 200U : 100U;
    return (fr == FR_OK) ? 0U : (0x100U + (uint32_t)fr);
}

void bsp_store_erase_volume(void)
{
    uint32_t addr;
    uint32_t span = (uint32_t)FLASH_SECTOR_COUNT * (uint32_t)FLASH_SECTOR_SIZE;

    for (addr = FLASH_FATFS_BASE; addr < (FLASH_FATFS_BASE + span); addr += 4096U)
    {
        norflash_erase_sector(addr);
    }
}

uint32_t bsp_store_boot_sig(void)
{
    static uint8_t bs[512];

    norflash_read(bs, FLASH_FATFS_BASE, 512U);
    return ((uint32_t)bs[0] << 24) | ((uint32_t)bs[1] << 16) |
           ((uint32_t)bs[510] << 8) | (uint32_t)bs[511];
}

uint32_t bsp_store_free_kb(void)
{
    FATFS *fs = &s_fs;
    DWORD  free_clust = 0U;

    if (f_getfree("0:", &free_clust, &fs) != FR_OK)
    {
        return 0U;
    }
    /* free_clust is in clusters, each 512 B x sects_per_clust. */
    return (uint32_t)((free_clust * (DWORD)fs->csize) / 2U);
}

uint32_t bsp_store_save(const uint16_t *buf, uint16_t n)
{
    FRESULT fr;
    UINT    bw = 0U;
    uint8_t hdr[4];

    if ((buf == NULL) || (n == 0U))
    {
        return 0x1FFU;
    }

    fr = f_open(&s_file, STORE_FILE, FA_CREATE_ALWAYS | FA_WRITE);
    if (fr != FR_OK)
    {
        return 0x100U + (uint32_t)fr;
    }

    hdr[0] = (uint8_t)STORE_MAGIC0;
    hdr[1] = (uint8_t)STORE_MAGIC1;
    hdr[2] = (uint8_t)(n & 0xFFU);
    hdr[3] = (uint8_t)(n >> 8);

    fr = f_write(&s_file, hdr, 4U, &bw);
    if (fr == FR_OK)
    {
        fr = f_write(&s_file, buf, (UINT)(n * 2U), &bw);
    }
    (void)f_close(&s_file);

    if (fr != FR_OK)
    {
        return 0x100U + (uint32_t)fr;
    }

    /* Read it back: a successful f_write() only proves the RAM window was
     * updated. If the bus or the erase sequence is wrong the sector never
     * lands, and the failure would only surface as FR_NO_FILE on load. */
    fr = f_open(&s_file, STORE_FILE, FA_READ);
    if (fr != FR_OK)
    {
        return 0x200U + (uint32_t)fr;
    }

    fr = f_read(&s_file, hdr, 4U, &bw);
    if ((fr != FR_OK) || (bw != 4U) || (hdr[0] != (uint8_t)STORE_MAGIC0) ||
        (hdr[1] != (uint8_t)STORE_MAGIC1))
    {
        (void)f_close(&s_file);
        return 0x2FFU;
    }

    (void)f_close(&s_file);

    return 0U;
}

uint32_t bsp_store_load(uint16_t *buf, uint16_t n)
{
    FRESULT fr;
    UINT    br = 0U;
    uint8_t hdr[4];

    if ((buf == NULL) || (n == 0U))
    {
        return 0x1FFU;
    }

    fr = f_open(&s_file, STORE_FILE, FA_READ);
    if (fr != FR_OK)
    {
        return 0x100U + (uint32_t)fr;
    }

    fr = f_read(&s_file, hdr, 4U, &br);
    if ((fr == FR_OK) && ((br != 4U) || (hdr[0] != STORE_MAGIC0) || (hdr[1] != STORE_MAGIC1)))
    {
        fr = FR_INT_ERR;
    }
    if (fr == FR_OK)
    {
        fr = f_read(&s_file, buf, (UINT)(n * 2U), &br);
        if ((fr == FR_OK) && (br != (UINT)(n * 2U)))
        {
            fr = FR_INT_ERR;
        }
    }
    (void)f_close(&s_file);

    return (fr == FR_OK) ? 0U : (0x100U + (uint32_t)fr);
}

/* Raw JEDEC read (0x9F): returns EF4018 style 24-bit value, 0xFFFFFF on failure.
 * Used purely as a diagnostic so the screen shows the three literal bytes. */
uint32_t bsp_store_jedec(void)
{
    uint32_t v;
    uint32_t b1;
    uint32_t b2;
    uint32_t b3;

    NORFLASH_CS(0);
    (void)spi2_read_write_byte(0x9FU);
    b1 = spi2_read_write_byte(0xFFU);
    b2 = spi2_read_write_byte(0xFFU);
    b3 = spi2_read_write_byte(0xFFU);
    NORFLASH_CS(1);

    v = (b1 << 16) | (b2 << 8) | b3;
    return v;
}

/* ---- Slow bit-banged JEDEC read ------------------------------------------
 * The SPI peripheral path reads 0xFFFFFF, i.e. nothing drives MISO. Before
 * blaming the driver any further, drive the four wires by hand at a few
 * hundred kHz so the peripheral (mode, prescaler, NSS) is out of the picture.
 * Returns EF4018 style value, or 0xFFFFFF when MISO stays high. */
static void bb_short_delay(void)
{
    volatile uint32_t i;

    for (i = 0U; i < 30U; i++)
    {
    }
}

static void bb_sck(int level)
{
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_13, level ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void bb_mosi(int level)
{
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_15, level ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void bb_cs(int level)
{
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_12, level ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static uint8_t bb_xfer(uint8_t out)
{
    uint8_t in = 0U;
    int i;

    for (i = 7; i >= 0; i--)
    {
        bb_mosi((out >> i) & 1);
        bb_short_delay();
        bb_sck(1);
        bb_short_delay();
        if (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_14) == GPIO_PIN_SET)
        {
            in |= (uint8_t)(1U << i);
        }
        bb_sck(0);
        bb_short_delay();
    }
    return in;
}

volatile uint32_t g_flash_early_id;

/* 裸寄存器读 JEDEC：完全不经过 HAL，看 SPI 外设本身能不能收到字节 */
uint32_t bsp_store_raw_jedec(void)
{
    uint32_t rx[4];
    uint8_t i;
    uint32_t out = 0U;

    for (i = 0U; i < 4U; i++)
    {
        rx[i] = 0U;
    }

    NORFLASH_CS(0);

    for (i = 0U; i < 4U; i++)
    {
        uint8_t tx = (i == 0U) ? 0x9FU : 0xFFU;
        uint32_t guard = 0U;

        while ((SPI2->SR & SPI_SR_TXE) == 0U) { if (++guard > 100000U) { break; } }
        *(volatile uint8_t *)&SPI2->DR = tx;
        guard = 0U;
        while ((SPI2->SR & SPI_SR_RXNE) == 0U) { if (++guard > 100000U) { break; } }
        rx[i] = *(volatile uint8_t *)&SPI2->DR;
    }

    NORFLASH_CS(1);

    out = ((rx[1] & 0xFFU) << 16) | ((rx[2] & 0xFFU) << 8) | (rx[3] & 0xFFU);
    return out;
}

volatile uint32_t g_dbg_raw = 0U;

volatile uint32_t g_dbg_crh;
volatile uint32_t g_dbg_cr1;
volatile uint32_t g_dbg_cr2;

uint32_t bsp_store_jedec_bb(void)
{
    GPIO_InitTypeDef g;
    uint32_t v = 0U;
    int i;

    __HAL_RCC_GPIOB_CLK_ENABLE();

    g.Pin = GPIO_PIN_12 | GPIO_PIN_13 | GPIO_PIN_15;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOB, &g);

    g.Pin = GPIO_PIN_14;
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOB, &g);

    bb_cs(1);
    bb_sck(0);
    bb_short_delay();

    /* 0xAB = release from power-down, then give the chip 2 ms to wake up. */
    bb_cs(0);
    (void)bb_xfer(0xABU);
    bb_cs(1);
    HAL_Delay(2);

    bb_cs(0);
    (void)bb_xfer(0x9FU);
    for (i = 0; i < 4; i++)
    {
        v = (v << 8) | (uint32_t)bb_xfer(0xFFU);
    }
    bb_cs(1);

    return v;
}

/* Packed register/boot-sector view used to tell "chip ignores commands" apart
 * from "chip is fine but the file system never landed":
 *   bits 31..24 SR1 before write-enable   25..16 SR1 after write-enable
 *   bits 15..8  first byte at address 0   7..0   second byte at address 0 */
uint32_t bsp_store_diag(void)
{
    uint32_t v;
    uint8_t sr_before;
    uint8_t sr_after;
    uint8_t buf[4];

    sr_before = norflash_read_sr(1);
    norflash_write_enable();
    sr_after = norflash_read_sr(1);

    buf[0] = 0xFFU;
    buf[1] = 0xFFU;
    norflash_read(buf, 0U, 2U);

    v = ((uint32_t)sr_before << 24) | ((uint32_t)sr_after << 16) |
        ((uint32_t)buf[0] << 8) | (uint32_t)buf[1];
    return v;
}

/* Directory dump for debugging: what does FatFs itself see in the root? */
uint32_t bsp_store_list_root(void)
{
    DIR     dir;
    FILINFO fi;
    FRESULT fr;
    uint32_t n = 0U;
    uint32_t i = 0U;

    g_store_first_name[0] = 0;
    g_store_entries = 0U;

    fr = f_opendir(&dir, "0:/");
    g_store_last_fr = (uint32_t)fr;
    if (fr != FR_OK)
    {
        return 0x100U + (uint32_t)fr;
    }

    for (;;)
    {
        fr = f_readdir(&dir, &fi);
        if ((fr != FR_OK) || (fi.fname[0] == 0))
        {
            break;
        }

        if (n == 0U)
        {
            for (i = 0U; (i < 13U) && (fi.fname[i] != 0); i++)
            {
                g_store_first_name[i] = fi.fname[i];
            }
            g_store_first_name[i] = 0;
        }
        n++;
        if (n > 200U)
        {
            break;
        }
    }

    (void)f_closedir(&dir);

    g_store_entries = n;
    g_store_last_fr = (uint32_t)fr;

    return 0U;
}
