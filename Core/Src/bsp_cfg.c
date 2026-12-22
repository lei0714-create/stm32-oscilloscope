/**
 * @file    bsp_cfg.c
 * @brief   Settings record kept in the 4 KB sector at 0x20000 (sector 32).
 *
 * FatFs only uses the first 128 KB (256 x 512 bytes) for the volume, so the
 * next 4 KB sector is free. Only a handful of bytes are needed, but a NOR
 * erase always takes a full 4 KB sector, which is why a raw sector is used
 * instead of a file: no FatFs dependency, and the record can still be read
 * even if the file system failed to mount.
 */
#include "bsp_cfg.h"
#include "norflash.h"
#include "bsp_dac.h"
#include "bsp_adc.h"

#include <string.h>

#define CFG_MAGIC        0x53434647U   /* "SCFG" */
#define CFG_VERSION      1U
#define CFG_SECTOR       32U           /* 4 KB sector number */
#define CFG_ADDR         (CFG_SECTOR * 4096U)

typedef struct
{
    uint32_t magic;
    uint32_t version;
    uint32_t dac_wave;
    uint32_t dac_freq;
    uint32_t trig_manual;   /* 0 = auto level, 1 = manual level */
    uint32_t trig_level;    /* ADC code 0..4095 when manual */
    uint32_t trig_edge;     /* 0 = rising, 1 = falling */
    uint32_t sum;           /* sum of the seven fields above */
} scope_cfg_t;

static uint32_t cfg_sum(const scope_cfg_t *c)
{
    return c->magic + c->version + c->dac_wave + c->dac_freq +
           c->trig_manual + c->trig_level + c->trig_edge;
}

uint32_t bsp_cfg_load(void)
{
    scope_cfg_t c;

    norflash_read((uint8_t *)&c, CFG_ADDR, (uint16_t)sizeof(c));

    if ((c.magic != CFG_MAGIC) || (c.version != CFG_VERSION) ||
        (c.sum != cfg_sum(&c)))
    {
        return 0U;
    }
    if (c.dac_wave >= DAC_WAVE_COUNT)
    {
        return 0U;
    }
    if ((c.dac_freq < 100U) || (c.dac_freq > 8000U))
    {
        return 0U;
    }
    if ((c.trig_manual != 0U) && (c.trig_level > 4095U))
    {
        return 0U;
    }

    bsp_dac_set_wave((uint8_t)c.dac_wave);
    bsp_dac_set_freq(c.dac_freq);

    if (c.trig_manual != 0U)
    {
        scope_trig_set_level(c.trig_level);
    }
    else
    {
        scope_trig_set_auto();
    }
    scope_trig_set_edge((c.trig_edge != 0U) ? 1U : 0U);

    return 1U;
}

uint32_t bsp_cfg_save(void)
{
    scope_cfg_t c;
    scope_cfg_t back;

    c.magic       = CFG_MAGIC;
    c.version     = CFG_VERSION;
    c.dac_wave    = (uint32_t)bsp_dac_get_wave();
    c.dac_freq    = bsp_dac_get_freq();
    c.trig_edge   = (scope_trig_get_edge() != 0U) ? 1U : 0U;

    if (scope_trig_get_level() == 0xFFFFFFFFU)
    {
        c.trig_manual = 0U;
        c.trig_level  = 0U;
    }
    else
    {
        c.trig_manual = 1U;
        c.trig_level  = scope_trig_get_level();
    }

    c.sum = cfg_sum(&c);

    /* 整扇区擦除后写入，写完再读回校验；失败也不影响正在显示的内容。 */
    norflash_erase_sector(CFG_SECTOR);
    norflash_write((uint8_t *)&c, CFG_ADDR, (uint16_t)sizeof(c));

    norflash_read((uint8_t *)&back, CFG_ADDR, (uint16_t)sizeof(back));
    if ((back.magic != c.magic) || (back.sum != c.sum) ||
        (back.dac_freq != c.dac_freq) || (back.dac_wave != c.dac_wave))
    {
        return 1U;
    }

    return 0U;
}
