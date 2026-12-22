/**
  ******************************************************************************
  * @file    bsp_dac.c
  * @brief   DAC1 (PA4) signal generator: TIM6-triggered DMA streams a 64 point
  *          lookup table to the converter, so the output frequency is simply
  *          table rate / 64.
  *
  *  Jumper PA4 to PA1 and the scope front end sees a clean, known waveform,
  *  which makes the frequency and RMS measurements verifiable without any
  *  external signal source.
  ******************************************************************************
  */

#include "bsp_dac.h"
#include <string.h>

DAC_HandleTypeDef hdac;
DMA_HandleTypeDef hdma_dac1;
TIM_HandleTypeDef htim6;

static const char *const s_wave_names[DAC_WAVE_COUNT] =
{
    "SINE", "SQUARE", "TRIANGLE"
};

/* 64 points per period, 12 bit, centred on mid scale for the AC shapes. */
static uint16_t s_tab_sine[DAC_TABLE_LEN];
static uint16_t s_tab_square[DAC_TABLE_LEN];
static uint16_t s_tab_tri[DAC_TABLE_LEN];

static uint8_t  s_cur_wave = DAC_WAVE_SINE;
static uint32_t s_cur_freq = 500U;

/* 定时器改成一个固定的更新率，输出频率靠"相位累加器"跨表步进得到。
 * 好处是任何频率都只改一个增量，不用停/启定时器，也不会有停表瞬间的爆音。 */
#define DAC_ISR_HZ      64000U
#define DAC_FREQ_MAX    8000U
static uint32_t s_phase = 0U;      /* 16.16：高位是表下标 */
static uint32_t s_inc   = 32768U;  /* 每 tick 前进多少（16.16），默认 500 Hz */

/* Captured for the on-screen diagnostics. */
uint32_t g_dac_dma_status = 0xFFU;
uint32_t g_dac_tim_status = 0xFFU;

/* -------------------------------------------------------------------------- */
static void dac_build_tables(void)
{
    uint32_t i;

    for (i = 0U; i < DAC_TABLE_LEN; i++)
    {
        /* Square: first half high, second half low. */
        s_tab_square[i] = (i < (DAC_TABLE_LEN / 2U)) ? 4095U : 0U;

        /* Triangle: rise to full scale in the first half, fall back in the
         * second half, so one period spans the whole table. */
        if (i < (DAC_TABLE_LEN / 2U))
        {
            s_tab_tri[i] = (uint16_t)((i * 4095U) / (DAC_TABLE_LEN / 2U));
        }
        else
        {
            s_tab_tri[i] = (uint16_t)(4095U - (((i - (DAC_TABLE_LEN / 2U)) * 4095U) / (DAC_TABLE_LEN / 2U)));
        }
    }

    /* Sine via a fixed 32 entry quarter table expanded with symmetry keeps
     * the image small and avoids any floating point at run time. */
    {
        static const uint16_t quarter[16] =
        {
            2048, 2249, 2447, 2642, 2831, 3013, 3185, 3347,
            3495, 3630, 3750, 3853, 3939, 4007, 4055, 4085
        };
        const uint16_t mid = 2048U;

        for (i = 0U; i < DAC_TABLE_LEN; i++)
        {
            uint32_t idx = i & 15U;
            int32_t  v;

            if (i < 16U)             /* 0..90 deg, rising */
            {
                v = (int32_t)quarter[idx] - (int32_t)mid;
            }
            else if (i < 32U)        /* 90..180, falling */
            {
                v = (int32_t)quarter[15U - idx] - (int32_t)mid;
            }
            else if (i < 48U)        /* 180..270, negative falling */
            {
                v = -((int32_t)quarter[idx] - (int32_t)mid);
            }
            else                     /* 270..360 */
            {
                v = -((int32_t)quarter[15U - idx] - (int32_t)mid);
            }

            s_tab_sine[i] = (uint16_t)((int32_t)mid + v);
        }
    }
}

static const uint16_t *wave_table(uint8_t wave)
{
    switch (wave)
    {
        case DAC_WAVE_SQUARE:   return s_tab_square;
        case DAC_WAVE_TRIANGLE: return s_tab_tri;
        default:                return s_tab_sine;
    }
}

/* -------------------------------------------------------------------------- */
static void dac_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();

    gpio.Pin  = GPIO_PIN_4;
    gpio.Mode = GPIO_MODE_ANALOG;
    HAL_GPIO_Init(GPIOA, &gpio);
}

static void dac_tim6_init(void)
{
    __HAL_RCC_TIM6_CLK_ENABLE();

    htim6.Instance               = TIM6;
    htim6.Init.Prescaler         = 0U;
    htim6.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim6.Init.Period = (72000000U / DAC_ISR_HZ) - 1U;      /* 72 MHz / 2250 = 32 kHz */
    htim6.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim6.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    HAL_TIM_Base_Init(&htim6);

    /* No TRGO any more: the update interrupt itself feeds the DAC. Every
     * timer-triggered path (TIM6 TRGO and TIM3 TRGO) was proven dead here. */
    HAL_NVIC_SetPriority(TIM6_IRQn, 6U, 0U);
    HAL_NVIC_EnableIRQ(TIM6_IRQn);
}

/* -------------------------------------------------------------------------- */
void bsp_dac_init(void)
{
    DAC_ChannelConfTypeDef ch = {0};

    dac_build_tables();
    dac_gpio_init();
    __HAL_RCC_DAC_CLK_ENABLE();

    hdac.Instance = DAC;
    HAL_DAC_Init(&hdac);

    /* No hardware trigger: the update ISR writes DHR12R1 directly, which is
     * the only path on this board that was actually observed to move the
     * output. */
    ch.DAC_Trigger      = DAC_TRIGGER_NONE;
    ch.DAC_OutputBuffer = DAC_OUTPUTBUFFER_ENABLE;
    HAL_DAC_ConfigChannel(&hdac, &ch, DAC_CHANNEL_1);

    dac_tim6_init();

    /* Keep TEN1/DMAEN1 clear so a DHR write lands immediately. */
    MODIFY_REG(DAC->CR, (DAC_CR_TEN1 | DAC_CR_DMAEN1), 0U);
    DAC->CR |= DAC_CR_EN1;

    /* Start with interrupt enabled: HAL_TIM_Base_Start() alone leaves UIE
     * clear, so the update flag never reaches the sample ISR. */
    g_dac_tim_status = (uint32_t)HAL_TIM_Base_Start_IT(&htim6);
    g_dac_dma_status = 0U;
    s_phase = 0U;
    bsp_dac_set_freq(s_cur_freq);   /* 把初始频率换算成相位增量 */
}

/* Called from TIM6_IRQHandler at 64 x the output frequency. */
void dac_sample_isr(void)
{
    if ((TIM6->SR & TIM_SR_UIF) != 0U)
    {
        TIM6->SR = ~TIM_SR_UIF;

        DAC->DHR12R1 = wave_table(s_cur_wave)[(s_phase >> 16) & (DAC_TABLE_LEN - 1U)];
        s_phase += s_inc;
    }
}

void bsp_dac_set_freq(uint32_t freq_hz)
{
    if ((freq_hz == 0U) || (freq_hz > DAC_FREQ_MAX))
    {
        return;
    }

    /* 一个周期 64 个点，每秒 64 kHz 个点：频率 = 增量(表步) / 64 * 64 kHz */
    s_cur_freq = freq_hz;
    s_inc = (freq_hz * DAC_TABLE_LEN * 65536U) / DAC_ISR_HZ;
}

uint32_t bsp_dac_get_freq(void)
{
    return s_cur_freq;
}

uint8_t bsp_dac_get_wave(void)
{
    return s_cur_wave;
}

void bsp_dac_set_wave(uint8_t wave)
{
    if (wave >= DAC_WAVE_COUNT)
    {
        return;
    }
    /* The generation no longer goes through DMA: the TIM6 ISR reads
     * wave_table(s_cur_wave) on every tick, so swapping the index is enough.
     * Calling HAL_DAC_Stop_DMA here dereferenced an uninitialised DMA handle
     * and hung the board the moment KEY0 was pressed. */
    s_cur_wave = wave;
}

const char *bsp_dac_wave_name(uint8_t wave)
{
    if (wave >= DAC_WAVE_COUNT)
    {
        return "?";
    }
    return s_wave_names[wave];
}
