/**
  ******************************************************************************
  * @file    bsp_adc.c
  * @brief   TIM3-triggered ADC1 + DMA front end for the scope.
  *
  *  PA1 (ADC1_IN1) is sampled at a fixed rate by TIM3's TRGO, and DMA
  *  moves the conversions into g_adc_buf[] in a circular fashion. Every
  *  completed transfer raises g_adc_done_count, which the display task
  *  polls before taking a consistent snapshot.
  ******************************************************************************
  */

#include "bsp_adc.h"

ADC_HandleTypeDef hadc1;
DMA_HandleTypeDef hdma_adc1;
TIM_HandleTypeDef htim3;

uint16_t g_adc_buf[SCOPE_BUF_LEN];
volatile uint32_t g_adc_done_count;

static uint32_t s_fs_hz = 100000U;
static uint32_t s_smp_time = ADC_SAMPLETIME_7CYCLES_5;

/* -------------------------------------------------------------------------- */
uint32_t scope_isqrt(uint32_t x)
{
    uint32_t res = 0U;
    uint32_t bit = 1U << 30;

    while (bit > x)
    {
        bit >>= 2;
    }
    while (bit != 0U)
    {
        if (x >= (res + bit))
        {
            x -= res + bit;
            res = (res >> 1) + bit;
        }
        else
        {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

/* -------------------------------------------------------------------------- */
static void bsp_adc_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();

    gpio.Pin  = GPIO_PIN_1;
    gpio.Mode = GPIO_MODE_ANALOG;
    HAL_GPIO_Init(GPIOA, &gpio);
}

static void bsp_adc_dma_init(void)
{
    __HAL_RCC_DMA1_CLK_ENABLE();

    hdma_adc1.Instance                 = DMA1_Channel1;
    hdma_adc1.Init.Direction           = DMA_PERIPH_TO_MEMORY;
    hdma_adc1.Init.PeriphInc           = DMA_PINC_DISABLE;
    hdma_adc1.Init.MemInc              = DMA_MINC_ENABLE;
    hdma_adc1.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_adc1.Init.MemDataAlignment    = DMA_MDATAALIGN_HALFWORD;
    hdma_adc1.Init.Mode                = DMA_CIRCULAR;
    hdma_adc1.Init.Priority            = DMA_PRIORITY_HIGH;
    HAL_DMA_Init(&hdma_adc1);

    __HAL_LINKDMA(&hadc1, DMA_Handle, hdma_adc1);

    HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);
}

static void bsp_adc_tim3_init(uint32_t sample_rate_hz)
{
    TIM_ClockConfigTypeDef clk = {0};
    TIM_MasterConfigTypeDef mst = {0};
    uint32_t arr;

    __HAL_RCC_TIM3_CLK_ENABLE();

    /* TIM3 counts at 1 MHz, one update event per sample. */
    htim3.Instance               = TIM3;
    htim3.Init.Prescaler         = 72U - 1U;
    htim3.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim3.Init.Period            = 1U;
    htim3.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;

    arr = (1000000U / sample_rate_hz);
    if (arr < 1U)
    {
        arr = 1U;
    }
    htim3.Init.Period = arr - 1U;

    HAL_TIM_Base_Init(&htim3);

    clk.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
    HAL_TIM_ConfigClockSource(&htim3, &clk);

    mst.MasterOutputTrigger = TIM_TRGO_UPDATE;
    mst.MasterSlaveMode     = TIM_MASTERSLAVEMODE_DISABLE;
    HAL_TIMEx_MasterConfigSynchronization(&htim3, &mst);
}

void bsp_adc_init(uint32_t sample_rate_hz)
{
    ADC_ChannelConfTypeDef ch = {0};

    s_fs_hz = sample_rate_hz;

    bsp_adc_gpio_init();
    __HAL_RCC_ADC1_CLK_ENABLE();

    hadc1.Instance                   = ADC1;
    hadc1.Init.ScanConvMode          = DISABLE;
    hadc1.Init.ContinuousConvMode    = DISABLE;
    hadc1.Init.DiscontinuousConvMode = DISABLE;
    hadc1.Init.ExternalTrigConv      = ADC_EXTERNALTRIGCONV_T3_TRGO;
    hadc1.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
    hadc1.Init.NbrOfConversion       = 1;
    HAL_ADC_Init(&hadc1);

    ch.Channel      = ADC_CHANNEL_1;
    ch.Rank         = ADC_REGULAR_RANK_1;
    ch.SamplingTime = ADC_SAMPLETIME_7CYCLES_5;
    s_smp_time = ADC_SAMPLETIME_7CYCLES_5;
    HAL_ADC_ConfigChannel(&hadc1, &ch);

    bsp_adc_dma_init();
    bsp_adc_tim3_init(sample_rate_hz);

    (void)HAL_ADCEx_Calibration_Start(&hadc1);
}

uint32_t bsp_adc_get_rate(void)
{
    return s_fs_hz;
}

void bsp_adc_set_rate(uint32_t hz)
{
    ADC_ChannelConfTypeDef ch = {0};
    uint32_t psc = 0U;
    uint32_t ticks;
    uint32_t arr;
    uint32_t st;

    if (hz < 100U)
    {
        hz = 100U;
    }
    /* 12 MHz ADCCLK + 1.5 周期采样 = 14 个 ADC 周期 = 1.167 us，
     * 也就是最高约 857 kSPS；再高 ADC 就跟不上触发，会出现丢点。
     * 所以上限卡 800 kHz，留一点余量。 */
    if (hz > 800000U)
    {
        hz = 800000U;
    }
    if (hz == s_fs_hz)
    {
        return;
    }

    (void)HAL_TIM_Base_Stop(&htim3);

    /* 以前 TIM3 固定 1 MHz 计数，ARR = 1e6/hz，最高只能到 500 kHz。
     * 现在按需要的档位动态选预分频：高档位 72 MHz 直数（1 个计数 = 13.9 ns），
     * 低档位分频，保证 ARR 落在 16 位范围（<= 65535）内。 */
    ticks = 72000000U / hz;
    while ((ticks / (psc + 1U)) > 65536U)
    {
        psc++;
    }
    if (ticks <= psc)
    {
        ticks = psc + 1U;
    }
    arr = (ticks / (psc + 1U)) - 1U;

    __HAL_TIM_SET_PRESCALER(&htim3, psc);
    __HAL_TIM_SET_AUTORELOAD(&htim3, arr);

    /* 实际采样率按寄存器回算（整数分频未必正好等于 hz） */
    s_fs_hz = 72000000U / ((psc + 1U) * (arr + 1U));

    /* 12 MHz ADCCLK 下：7.5 周期采样总计 20 周期 ≈ 1.67 us，
     * 只够跑到约 500 kSPS；超过 200 kSPS 换 1.5 周期（14 周期 ≈ 1.17 us）。 */
    st = (s_fs_hz >= 200000U) ? ADC_SAMPLETIME_1CYCLE_5 : ADC_SAMPLETIME_7CYCLES_5;
    if (st != s_smp_time)
    {
        (void)HAL_ADC_Stop_DMA(&hadc1);
        ch.Channel      = ADC_CHANNEL_1;
        ch.Rank         = ADC_REGULAR_RANK_1;
        ch.SamplingTime = st;
        (void)HAL_ADC_ConfigChannel(&hadc1, &ch);
        s_smp_time = st;
        (void)HAL_ADC_Start_DMA(&hadc1, (uint32_t *)g_adc_buf, SCOPE_BUF_LEN);
    }

    s_fs_hz = hz;
    g_adc_done_count = 0U;
    (void)HAL_TIM_Base_Start(&htim3);
}

void bsp_adc_start(void)
{
    g_adc_done_count = 0U;
    (void)HAL_ADC_Start_DMA(&hadc1, (uint32_t *)g_adc_buf, SCOPE_BUF_LEN);
    (void)HAL_TIM_Base_Start(&htim3);
}

void bsp_adc_stop(void)
{
    (void)HAL_TIM_Base_Stop(&htim3);
    (void)HAL_ADC_Stop_DMA(&hadc1);
}

/* -------------------------------------------------------------------------- */
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
    if (hadc->Instance == ADC1)
    {
        g_adc_done_count++;
    }
}

void DMA1_Channel1_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_adc1);
}

/* -------------------------------------------------------------------------- */
/*  Measurement pass: peak/RMS/mean are straightforward, the time-domain
 *  numbers come from hysteresis crossings around the mid level so that
 *  noise does not fake extra edges on a slow signal.
 */
void scope_analyse(const uint16_t *buf, uint32_t len, ScopeMeas_t *out)
{
    uint32_t i;
    uint32_t vmin = 4095U;
    uint32_t vmax = 0U;
    uint64_t acc = 0U;
    uint64_t sq  = 0U;
    uint32_t mid;
    uint32_t band;
    uint32_t first_edge = 0U;
    uint32_t last_edge  = 0U;
    uint32_t edges = 0U;
    uint32_t first_x_q8 = 0U;     /* 第一个上升沿的"小数下标"（Q8） */
    uint32_t last_x_q8  = 0U;
    uint32_t last_neg   = 0U;     /* 最近一个 d < 0 的样本下标 */
    uint32_t last_pos   = 0U;     /* 最近一个 d > 0 的样本下标 */
    uint32_t have_neg   = 0U;
    uint32_t have_pos   = 0U;
    uint32_t second_x_q8 = 0U;    /* 第二条上升沿，用来算一个完整周期 */
    uint32_t fall_x_q8  = 0U;     /* 首个上升沿之后的下降沿 */
    uint32_t have_fall  = 0U;
    int32_t  prev_d     = 0;
    uint32_t above = 0U;
    int32_t  armed = 1;
    uint32_t span;
    uint32_t cycles;

    if ((buf == NULL) || (out == NULL) || (len < 8U))
    {
        return;
    }

    for (i = 0U; i < len; i++)
    {
        uint32_t v = buf[i];
        if (v < vmin) { vmin = v; }
        if (v > vmax) { vmax = v; }
        acc += v;
    }

    mid  = (uint32_t)(acc / len);
    band = (vmax - vmin) / 8U;
    if (band < 8U)
    {
        band = 8U;
    }

    for (i = 0U; i < len; i++)
    {
        uint32_t v = buf[i];
        int32_t d = (int32_t)v - (int32_t)mid;
        uint32_t x_q8;

        /* 上升沿：用迟滞（±band）判定"真的翻上去了"，但时间戳不是取
         * 越过 +band 的那个样本，而是回看最近一个 d<0 的样本，在它与
         * 下一个样本之间按直线插值出真正穿过 mid 的位置（Q8 小数下标）。
         * 这样时间分辨率从"1 个采样点"细化到 1/256 个采样点。 */
        if ((d > (int32_t)band) && armed)
        {
            x_q8 = i << 8;

            if (have_neg && (last_neg + 1U < len))
            {
                int32_t v0 = (int32_t)buf[last_neg] - (int32_t)mid;
                int32_t v1 = (int32_t)buf[last_neg + 1U] - (int32_t)mid;

                if ((v1 > v0) && (v0 < 0))
                {
                    uint32_t den = (uint32_t)(v1 - v0);
                    uint32_t num = (uint32_t)(-v0);

                    x_q8 = (last_neg << 8) + ((num << 8) / den);
                }
            }

            if (edges == 0U)
            {
                first_edge = i;
                first_x_q8 = x_q8;
            }
            last_edge = i;
            last_x_q8 = x_q8;
            if (edges == 1U)
            {
                second_x_q8 = x_q8;
            }
            edges++;
            armed = 0;
        }
        else if (d < -(int32_t)band)
        {
            armed = 1;
        }

        /* 下降沿（d 由正转负）：同样插值出穿过中点的位置。
         * 只在"已经抓到第一条上升沿、还没抓过下降沿"时记一次，
         * 用来算第一个高电平的时长。 */
        if ((prev_d > 0) && (d <= 0) && (edges >= 1U) && (have_fall == 0U) && have_pos)
        {
            int32_t v0 = (int32_t)buf[last_pos] - (int32_t)mid;
            int32_t v1 = (int32_t)buf[last_pos + 1U] - (int32_t)mid;

            if ((v1 < v0) && (v0 > 0))
            {
                uint32_t den = (uint32_t)(v0 - v1);
                uint32_t num = (uint32_t)v0;

                fall_x_q8 = (last_pos << 8) + ((num << 8) / den);
                have_fall = 1U;
            }
        }

        if (d < 0)
        {
            last_neg = i;
            have_neg = 1U;
        }
        else if (d > 0)
        {
            last_pos = i;
            have_pos = 1U;
        }

        if (d > 0) { above++; }

        sq += (uint64_t)(d * d);
        prev_d = d;
    }

    (void)prev_d;

    out->vpp_mv     = (uint16_t)(((vmax - vmin) * SCOPE_VREF_MV) / SCOPE_FULL_SCALE);
    out->mean_mv    = (uint16_t)((mid * SCOPE_VREF_MV) / SCOPE_FULL_SCALE);
    out->rms_mv     = (uint16_t)((scope_isqrt((uint32_t)(sq / len)) * SCOPE_VREF_MV) / SCOPE_FULL_SCALE);

    out->freq_hz    = 0U;
    out->duty_pct_x10 = 0U;

    if ((edges >= 2U) && (last_x_q8 > first_x_q8))
    {
        /* 跨度是 Q8 的样本数：span_q8 / 256 = 样本数，乘采样率就是频率。
         * 1024 点窗口里 5 个周期时，插值能把频率误差从 ~1% 压到 ~0.1%。 */
        uint32_t span_q8 = last_x_q8 - first_x_q8;

        cycles = edges - 1U;
        out->freq_hz = (uint32_t)(((uint64_t)cycles * (uint64_t)s_fs_hz * 256ULL) / span_q8);

        /* 占空比：第一个高电平时长 / 一个完整周期时长，两段都用插值后的
         * Q8 下标，所以方波也能做到 0.1% 量级（原来是数高于中点的样本，
         * 误差随周期数成正比）。 */
        if ((have_fall != 0U) && (second_x_q8 > first_x_q8) &&
            (fall_x_q8 > first_x_q8) && (fall_x_q8 < second_x_q8))
        {
            out->duty_pct_x10 = (uint16_t)(((uint64_t)(fall_x_q8 - first_x_q8) * 1000ULL) /
                                           (uint64_t)(second_x_q8 - first_x_q8));
        }
        else
        {
            out->duty_pct_x10 = (uint16_t)((above * 1000U) / len);
        }
    }
}


/* 把数组左旋 shift 个点：new[k] = old[(shift + k) % len]，用三次反转实现，
 * 不占额外 RAM（本工程 RAM 已经很紧，不能再来 2 KB 的临时缓冲）。 */
static void scope_reverse(uint16_t *p, uint32_t n)
{
    uint32_t i;
    uint16_t t;

    for (i = 0U; i < (n / 2U); i++)
    {
        t = p[i];
        p[i] = p[n - 1U - i];
        p[n - 1U - i] = t;
    }
}

static void scope_rotate_left(uint16_t *p, uint32_t len, uint32_t shift)
{
    if ((shift == 0U) || (shift >= len))
    {
        return;
    }

    scope_reverse(p, shift);            /* A B -> B^R A^R 手法 */
    scope_reverse(&p[shift], len - shift);
    scope_reverse(p, len);
}

uint32_t scope_auto_level(const uint16_t *buf, uint32_t len)
{
    uint32_t i;
    uint32_t mn = SCOPE_FULL_SCALE;
    uint32_t mx = 0U;

    for (i = 0U; i < len; i++)
    {
        if (buf[i] < mn)
        {
            mn = buf[i];
        }
        if (buf[i] > mx)
        {
            mx = buf[i];
        }
    }

    /* 信号太小时不触发，免得把噪声当边沿 */
    if ((mx - mn) < 40U)
    {
        return 0xFFFFFFFFU;
    }

    return (mn + mx) / 2U;
}

/* 触发电平：0xFFFFFFFF = 每帧自动取 min/max 中点；否则是用户设定的 0~4095 码值 */
static uint32_t s_trig_level = 0xFFFFFFFFU;
/* 边沿：0 = 上升沿，1 = 下降沿 */
static uint32_t s_trig_fall = 0U;

void scope_trig_set_auto(void)
{
    s_trig_level = 0xFFFFFFFFU;
}

void scope_trig_set_level(uint32_t code)
{
    s_trig_level = (code > 4095U) ? 4095U : code;
}

uint32_t scope_trig_get_level(void)
{
    return s_trig_level;
}

void scope_trig_toggle_edge(void)
{
    s_trig_fall ^= 1U;
}

void scope_trig_set_edge(uint32_t fall)
{
    s_trig_fall = (fall != 0U) ? 1U : 0U;
}

uint32_t scope_trig_get_edge(void)
{
    return s_trig_fall;
}

uint32_t scope_trigger_align(uint16_t *buf, uint32_t len, uint32_t level, uint32_t pre)
{
    uint32_t i;
    uint32_t shift;

    if ((level == 0xFFFFFFFFU) || (pre == 0U) || (pre >= len))
    {
        return 0U;
    }

    /* 找第一个穿过 level 的点：s_trig_fall = 0 找上升沿，1 找下降沿 */
    for (i = 1U; i < len; i++)
    {
        if (s_trig_fall == 0U)
        {
            if ((buf[i - 1U] < level) && (buf[i] >= level))
            {
                break;
            }
        }
        else
        {
            if ((buf[i - 1U] > level) && (buf[i] <= level))
            {
                break;
            }
        }
    }

    if (i >= len)
    {
        return 0U;
    }

    /* 让触发点落在下标 pre 上 */
    shift = (i + len - pre) % len;
    scope_rotate_left(buf, len, shift);

    return 1U;
}
