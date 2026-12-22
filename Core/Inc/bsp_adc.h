#ifndef __BSP_ADC_H
#define __BSP_ADC_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* Number of samples captured per DMA transfer (one screen window). */
#define SCOPE_BUF_LEN        1024U

/* Decimation factor used when drawing: 1024 / 4 = 256 points on screen. */
#define SCOPE_DISP_POINTS    256U
#define SCOPE_DECIM          4U

/* ADC reference is the 3.3 V rail; full scale is 4095 counts. */
#define SCOPE_VREF_MV        3300U
#define SCOPE_FULL_SCALE     4095U

typedef struct
{
    uint16_t vpp_mv;       /* peak-to-peak, millivolt       */
    uint16_t rms_mv;       /* RMS about the mid level       */
    uint16_t mean_mv;      /* DC offset, millivolt          */
    uint32_t freq_hz;      /* estimated fundamental         */
    uint16_t duty_pct_x10; /* duty cycle * 10, so 505 = 50.5% */
} ScopeMeas_t;

extern uint16_t g_adc_buf[SCOPE_BUF_LEN];
extern volatile uint32_t g_adc_done_count;

void bsp_adc_init(uint32_t sample_rate_hz);
void bsp_adc_start(void);
void bsp_adc_stop(void);

/* 运行时换采样率（自动时基用）。会顺带在高速档把采样时间从 7.5 周期
 * 切到 1.5 周期，否则 12 MHz ADCCLK 下转换来不及。 */
void bsp_adc_set_rate(uint32_t hz);
uint32_t bsp_adc_get_rate(void);
void scope_analyse(const uint16_t *buf, uint32_t len, ScopeMeas_t *out);

/* 触发：把上升沿对齐到第 pre 个点，使波形在屏上"站住"不动。
 * 返回 1 表示找到了触发点并对齐，0 表示窗口里没有可用的边沿（自由运行）。 */
uint32_t scope_trigger_align(uint16_t *buf, uint32_t len, uint32_t level, uint32_t pre);

/* 触发设置：自动/手动电平 + 边沿选择 */
void     scope_trig_set_auto(void);
void     scope_trig_set_level(uint32_t code);
uint32_t scope_trig_get_level(void);
void     scope_trig_toggle_edge(void);
uint32_t scope_trig_get_edge(void);
void     scope_trig_set_edge(uint32_t fall);

/* 用 min/max 中点作为触发电平，自动跟随信号幅度。 */
uint32_t scope_auto_level(const uint16_t *buf, uint32_t len);
uint32_t scope_isqrt(uint32_t x);

#ifdef __cplusplus
}
#endif

#endif
