/**
 * @file    bsp_info.c
 * @brief   Identify the on-board SPI flash without the HAL SPI driver.
 *
 * The pins are the 战舰 board wiring: CS = PB12, SCK = PB13, MISO = PB14,
 * MOSI = PB15. Speed is irrelevant here, one transaction costs a few dozen
 * microseconds, so plain GPIO toggling keeps the build small.
 */
#include "bsp_info.h"
#include "spi.h"

#define FLASH_CS_PIN    GPIO_PIN_12
#define FLASH_SCK_PIN   GPIO_PIN_13
#define FLASH_MISO_PIN  GPIO_PIN_14
#define FLASH_MOSI_PIN  GPIO_PIN_15

/* The bit-banged clock was fast enough to outrun the flash on some parts:
 * the JEDEC answer came back as different garbage on every boot. A handful
 * of noisy loops costs nothing here and makes the read reliable. */
static void flash_delay(void)
{
    volatile uint32_t i = 6U;
    while (i-- != 0U)
    {
    }
}

static void flash_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOB_CLK_ENABLE();

    gpio.Pin   = FLASH_CS_PIN | FLASH_SCK_PIN | FLASH_MOSI_PIN;
    gpio.Mode  = GPIO_MODE_OUTPUT_PP;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOB, &gpio);

    gpio.Pin  = FLASH_MISO_PIN;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOB, &gpio);

    /* Idle state for mode 0: clock low, chip select high. */
    GPIOB->BRR  = FLASH_SCK_PIN;
    GPIOB->BSRR = FLASH_CS_PIN;
}

/* One full clock, returns the bit sampled on MISO. Data is set up while the
 * clock is low and sampled on the rising edge, which is SPI mode 0. */
static uint8_t flash_xfer(uint8_t out)
{
    uint8_t in = 0U;
    uint8_t i;

    for (i = 0U; i < 8U; i++)
    {
        if ((out & 0x80U) != 0U)
        {
            GPIOB->BSRR = FLASH_MOSI_PIN;
        }
        else
        {
            GPIOB->BRR = FLASH_MOSI_PIN;
        }
        out = (uint8_t)(out << 1);

        flash_delay();

        GPIOB->BSRR = FLASH_SCK_PIN;
        flash_delay();

        in = (uint8_t)(in << 1);
        if ((GPIOB->IDR & FLASH_MISO_PIN) != 0U)
        {
            in |= 1U;
        }

        GPIOB->BRR = FLASH_SCK_PIN;
        flash_delay();
    }

    return in;
}

uint32_t bsp_flash_jedec_id(void)
{
    uint32_t id;

    flash_gpio_init();

    GPIOB->BRR = FLASH_CS_PIN;
    __NOP();

    (void)flash_xfer(0x9FU);                    /* JEDEC id command */

    id  = (uint32_t)flash_xfer(0x00U) << 16;    /* manufacturer */
    id |= (uint32_t)flash_xfer(0x00U) << 8;     /* memory type */
    id |= (uint32_t)flash_xfer(0x00U);          /* capacity */

    GPIOB->BSRR = FLASH_CS_PIN;

    /* The bit-bang above left PB12..PB15 as plain GPIO. Put them back to
     * SPI2 alternate function, otherwise every later HAL_SPI transfer
     * drives nothing and FatFs reads back garbage (symptom: save reports
     * success, KEY2 load returns FR_NO_FILE). */
    spi2_pin_restore();

    return id;
}

const char *bsp_flash_name(uint32_t id)
{
    switch (id)
    {
        case 0xEF13U:   return "W25Q80";
        case 0xEF14U:   return "W25Q16";
        case 0xEF15U:   return "W25Q32";
        case 0xEF16U:   return "W25Q64";
        case 0xEF17U:   return "W25Q128";
        case 0xEF18U:   return "W25Q256";
        case 0x5216U:   return "NM25Q64";
        case 0x5217U:   return "NM25Q128";
        case 0x6816U:   return "BY25Q64";
        case 0x6817U:   return "BY25Q128";
        case 0x522118U: return "NM25Q128";
        case 0xEF4018U: return "W25Q128";
        case 0xEF4019U: return "W25Q256";
        case 0xC84018U: return "GD25Q128";
        default:        return "UNKNOWN";
    }
}
