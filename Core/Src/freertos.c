/**
  ******************************************************************************
  * @file    freertos.c
  * @brief   Scope application: LVGL UI plus the ADC acquisition loop.
  *
  *  One task owns both the pipeline and the GUI, which keeps this milestone
  *  simple: copy the DMA buffer, run the measurement pass, push the numbers
  *  and the decimated waveform into LVGL, then service lv_timer_handler().
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"

/* Number of bars shown on the spectrum page. */
#include "task.h"
#include "cmsis_os.h"
#include "main.h"
#include "lcd.h"
#include "lvgl.h"
#include "lv_port.h"
#include "bsp_adc.h"
#include "bsp_dac.h"
#include "bsp_info.h"
#include "bsp_fft.h"
#include "bsp_store.h"
#include "bsp_cfg.h"
#include "flash_diskio.h"
#include "norflash.h"
#include "gpio.h"

#include <string.h>

/* Definitions ---------------------------------------------------------------*/
#define UI_BG_COLOR      0x0B1117u
#define UI_PANEL_COLOR   0x16212Bu
#define UI_CURVE_COLOR   0x28E0B0u
#define UI_GRID_COLOR    0x24303Cu
#define UI_TEXT_COLOR    0xD8E2EAu

#define CHART_W          740
#define CHART_H          250

#define SCOPE_SAMPLE_HZ  100000U

/* Static objects ------------------------------------------------------------*/
static lv_obj_t *s_chart;
static lv_obj_t *s_chart_spec;
static lv_chart_series_t *s_ser_spec;
static uint8_t   s_page;        /* 0 = time domain, 1 = spectrum */
static uint8_t   s_setup_mode;  /* 1 = 触发设置态（KEY1/KEY2 调电平、KEY0 切边沿） */
static uint16_t  s_spec_mag[SPECTRUM_BARS];
static lv_chart_series_t *s_ser_wave;
static lv_obj_t *s_lbl_vpp;
static lv_obj_t *s_lbl_rms;
static lv_obj_t *s_lbl_freq;
static lv_obj_t *s_lbl_duty;
static lv_obj_t *s_lbl_dac;
static lv_obj_t *s_lbl_acq;
static lv_obj_t *s_lbl_store;
static lv_obj_t *s_lbl_hw;
static lv_obj_t *s_lbl_trig;

static uint16_t s_snapshot[SCOPE_BUF_LEN];
static uint8_t  s_replay_hold;   /* 1 = KEY2 回放后冻结实时刷新，再按 KEY2 恢复 */

/* Function prototypes -------------------------------------------------------*/
void MX_FREERTOS_Init(void);
void StartTask(void const *argument);
static void ui_build(void);
static void ui_trig_label(void);
static void ui_page_title(void);
/* 自动时基可用的采样率档位（从高到低）。1 MHz 不用：12 MHz ADCCLK 下
 * 1.5 周期采样也要 14 个 ADC 周期 ≈ 1.17 us，追不上 1 us 的触发间隔。 */
static const uint32_t s_timebase[] = {800000U, 500000U, 200000U, 100000U, 10000U, 1000U, 100U};
#define TIMEBASE_COUNT   (sizeof(s_timebase) / sizeof(s_timebase[0]))

/* KEY0 长按轮换的 DAC 频率。上限 8 kHz：64 点表按 64 kHz 更新，
 * 8 kHz 时一个周期只剩 8 个点，再高 sine 就成锯齿了。 */
static const uint32_t s_dac_freq[] = {500U, 1000U, 2000U, 4000U, 8000U};
#define DAC_FREQ_COUNT   (sizeof(s_dac_freq) / sizeof(s_dac_freq[0]))

/* 右上角采样率标签：>= 1 kHz 用 kHz（四舍五入取整），否则直接写 Hz，
 * 避免 100 Hz 档显示成 "0kHz"。 */
static void ui_acq_label(uint32_t hz)
{
  if (hz >= 1000U)
  {
    lv_label_set_text_fmt(s_lbl_acq, "PA1 / %ukHz / DMA / TRIG",
                          (unsigned)((hz + 500U) / 1000U));
  }
  else
  {
    lv_label_set_text_fmt(s_lbl_acq, "PA1 / %uHz / DMA / TRIG", (unsigned)hz);
  }
}


/* 触发电平行：自动时显示 AUTO，手动时显示设定电压；进入设置态变琥珀色提示 */
static void ui_trig_label(void)
{
  uint32_t code = scope_trig_get_level();
  uint32_t mv;
  const char *edge = (scope_trig_get_edge() == 0U) ? "RISE" : "FALL";

  if (s_setup_mode != 0U)
  {
    lv_obj_set_style_text_color(s_lbl_trig, lv_color_hex(0xFFC048u), LV_PART_MAIN);
  }
  else
  {
    lv_obj_set_style_text_color(s_lbl_trig, lv_color_hex(0x7A8896u), LV_PART_MAIN);
  }

  if (code == 0xFFFFFFFFU)
  {
    lv_label_set_text_fmt(s_lbl_trig, "TRIG AUTO %s", edge);
  }
  else
  {
    mv = (code * 3300U) / 4095U;      /* ADC 码值 → 毫伏（VDDA = 3.3 V） */
    lv_label_set_text_fmt(s_lbl_trig, "TRIG %u.%02uV %s",
                          (unsigned)(mv / 1000U), (unsigned)((mv % 1000U) / 10U), edge);
  }
}

static void ui_dac_label(uint8_t wave)
{
  uint32_t f = bsp_dac_get_freq();

  if (f >= 1000U)
  {
    lv_label_set_text_fmt(s_lbl_dac, "DAC PA4 | %s %u.%ukHz",
                          bsp_dac_wave_name(wave),
                          (unsigned)(f / 1000U), (unsigned)((f % 1000U) / 100U));
  }
  else
  {
    lv_label_set_text_fmt(s_lbl_dac, "DAC PA4 | %s %uHz",
                          bsp_dac_wave_name(wave), (unsigned)f);
  }
}

/* 页标题（s_lbl_dac 与 DAC 标签共用一行）：频谱页上限随采样率跟随 Nyquist */
static void ui_page_title(void)
{
  if (s_page == 0U)
  {
    lv_label_set_text(s_lbl_dac, "TIME DOMAIN");
  }
  else
  {
    uint32_t nyq = (bsp_adc_get_rate() / 2U + 500U) / 1000U;

    lv_label_set_text_fmt(s_lbl_dac, "SPECTRUM 0-%ukHz", (unsigned)nyq);
  }
}

/* 目标：一个屏窗口里放 5 个周期，落在 3~8 之间都算舒服 */
static uint32_t timebase_pick(uint32_t freq_hz)
{
  uint32_t i;
  uint32_t best = s_timebase[0];
  uint32_t best_err = 0xFFFFFFFFU;

  if (freq_hz == 0U)
  {
    return best;
  }

  for (i = 0U; i < TIMEBASE_COUNT; i++)
  {
    uint32_t cyc;
    uint32_t err;

    cyc = (freq_hz * SCOPE_BUF_LEN) / s_timebase[i];
    if (cyc == 0U)
    {
      err = 0xF000U;                 /* 一个周期都装不下，排最后 */
    }
    else
    {
      err = (cyc > 5U) ? (cyc - 5U) : (5U - cyc);
    }

    if (err < best_err)
    {
      best_err = err;
      best = s_timebase[i];
    }
  }

  return best;
}

#define SCOPE_TRIG_PRE 48U          /* 触发点前留 48 点（约 4.7% 预触发） */
static uint32_t g_trig_level = 0xFFFFFFFFU;
static uint32_t g_trig_hit = 0U;
static void ui_update(const ScopeMeas_t *m);
static void ui_wave(const uint16_t *buf);

/**
  * @brief  FreeRTOS init, called from main() before the kernel starts.
  */
void MX_FREERTOS_Init(void)
{
  osThreadDef(scope_task, StartTask, osPriorityNormal, 0, 1024);
  osThreadCreate(osThread(scope_task), NULL);
}

/**
  * @brief  Acquisition + GUI loop.
  */
void StartTask(void const *argument)
{
  ScopeMeas_t meas = {0};
  uint32_t last_seq = 0U;
  uint32_t tick = 0U;
  uint8_t  wave = DAC_WAVE_SINE;
  uint8_t  keyval = 0U;
  uint32_t freq_idx = 0U;

  (void)argument;

  lcd_display_dir(1);
  /* NT35510 keeps coming up in portrait even after lcd_display_dir(1);
   * push MADCTL (0x3600) again with MV set so the panel scans 800x480. */
  lcd_write_reg(0x3600, 0x00A0);
  lcd_clear(BLACK);

  lv_port_init();
  ui_build();
  {
    uint32_t flash_id = bsp_flash_jedec_id();
    lv_label_set_text_fmt(s_lbl_hw, "LCD %04X %ux%u | %s",
                          (unsigned)(lcddev.id & 0xFFFFu),
                          (unsigned)lcddev.width, (unsigned)lcddev.height,
                          bsp_flash_name(flash_id));
  }
  ui_trig_label();
  lv_timer_handler();

  bsp_adc_init(SCOPE_SAMPLE_HZ);
  bsp_adc_start();

  bsp_dac_init();
  {
    /* 从 SPI Flash 扇区 32 恢复上次保存的 DAC 波形/频率与触发设置 */
    if (bsp_cfg_load() != 0U)
    {
      uint32_t fi;
      uint32_t f = bsp_dac_get_freq();

      wave = bsp_dac_get_wave();
      for (fi = 0U; fi < DAC_FREQ_COUNT; fi++)
      {
        if (s_dac_freq[fi] == f)
        {
          freq_idx = fi;
          break;
        }
      }
      ui_dac_label(wave);
    }
    ui_trig_label();
  }

  bsp_fft_init();

  uint32_t store_shown = 0U;
  uint32_t tb_last_ms = 0U;
  uint32_t tb_settle_ms = 0U;
  uint32_t fs_hz = SCOPE_SAMPLE_HZ;
  uint32_t key0_down_ms = 0U;
  uint32_t wkup_down_ms = 0U;
  uint32_t setup_last_ms = 0U;

  for (;;)
  {
    if (!store_shown)
    {
      store_shown = 1U;
      if (g_store_res == 0U)
      {
        lv_label_set_text_fmt(s_lbl_store, "FS ok %uK", (unsigned)g_store_kb);
      }
      else
      {
        lv_label_set_text_fmt(s_lbl_store, "FS err %03X id %04X",
                              (unsigned)g_store_res,
                              (unsigned)g_norflash_type);
      }
    }

    if ((s_replay_hold == 0U) && (g_adc_done_count != last_seq))
    {
      last_seq = g_adc_done_count;

      /* Take a copy so the analysis never races the DMA writer. */
      memcpy(s_snapshot, g_adc_buf, sizeof(s_snapshot));

      /* 触发：把上升沿对齐到窗口前部，波形就不会在屏上横向漂移。
       * 触发电平每帧按 min/max 中点自适应，换信号源不用手调。 */
      if (scope_trig_get_level() == 0xFFFFFFFFU)
      {
        g_trig_level = scope_auto_level(s_snapshot, SCOPE_BUF_LEN);
      }
      else
      {
        g_trig_level = scope_trig_get_level();
      }
      g_trig_hit = scope_trigger_align(s_snapshot, SCOPE_BUF_LEN,
                                       g_trig_level, SCOPE_TRIG_PRE);

      scope_analyse(s_snapshot, SCOPE_BUF_LEN, &meas);

      /* ---- 自动时基 ---------------------------------------------------
       * 以前按"每 45 帧"评估，可一圈要 30~50 ms（LVGL 刷屏占大头），
       * 等于 1.5~2 秒才判一次，用户感觉延迟很大。改成按真实时间：
       * 每 250 ms 评估一次，而且换挡后静默 600 ms，等 DMA 把新速率的
       * 采样填满整窗再判断，避免用旧数据连跳两档。 */
      fs_hz = bsp_adc_get_rate();
      {
        uint32_t now_ms = HAL_GetTick();

        if ((now_ms - tb_last_ms) >= (tb_settle_ms != 0U ? tb_settle_ms : 250U))
        {
          uint32_t cyc = (meas.freq_hz > 0U) ? ((meas.freq_hz * SCOPE_BUF_LEN) / fs_hz) : 0U;

          tb_settle_ms = 0U;
          tb_last_ms = now_ms;

          if ((meas.freq_hz > 0U) && ((cyc < 3U) || (cyc > 8U)))
          {
            uint32_t want = timebase_pick(meas.freq_hz);

            if (want != fs_hz)
            {
              bsp_adc_set_rate(want);
              fs_hz = bsp_adc_get_rate();
              ui_acq_label(fs_hz);
              if (s_page == 1U)
              {
                ui_page_title();
              }
              tb_settle_ms = 600U;      /* 新速率至少跑满一窗再判 */
              tb_last_ms = now_ms;
            }
          }
        }
      }

      ui_wave(s_snapshot);
      ui_update(&meas);
    }

    /* KEY0 一个键两种用途，用"按下到松开的毫秒数"区分（不要用循环次数：
     * 主循环一圈的耗时会被 LVGL 刷新拉长，次数和真实时间对不上）：
     *   < 1.2 s  → 轮换波形：正弦 / 方波 / 三角
     *   >= 3.8 s → 轮换 DAC 频率：500 / 1k / 2k / 4k / 8k Hz
     *   中间地带不动作，防止想切波形却误触频率。 */
    tick++;
    keyval = key_scan(0);

    if (KEY0 == 0U)
    {
      if (key0_down_ms == 0U)
      {
        key0_down_ms = HAL_GetTick();
        if (key0_down_ms == 0U)
        {
          key0_down_ms = 1U;                 /* 0 是"没按下"的哨兵值 */
        }
      }
    }
    else if (key0_down_ms != 0U)
    {
      uint32_t held = HAL_GetTick() - key0_down_ms;

      key0_down_ms = 0U;

      if (held >= 3800U)
      {
        freq_idx = (freq_idx + 1U) % DAC_FREQ_COUNT;
        bsp_dac_set_freq(s_dac_freq[freq_idx]);
        ui_dac_label(wave);
        (void)bsp_cfg_save();
      }
      else if ((s_setup_mode != 0U) && (held >= 1200U))
      {
        /* 设置态里长按 KEY0 约 1.2 s：触发电平回到 AUTO */
        scope_trig_set_auto();
        ui_trig_label();
        setup_last_ms = HAL_GetTick();
        (void)bsp_cfg_save();
      }
      else if (held >= 40U)
      {
        if (s_setup_mode != 0U)
        {
          scope_trig_toggle_edge();
          ui_trig_label();
          setup_last_ms = HAL_GetTick();
          (void)bsp_cfg_save();
        }
        else
        {
          wave++;
          if (wave >= DAC_WAVE_COUNT)
          {
            wave = 0U;
          }
          bsp_dac_set_wave(wave);
          ui_dac_label(wave);
          (void)bsp_cfg_save();
        }
      }
    }

    /* 触发设置态下，KEY1/KEY2 临时改作"电平 -/+"，每步 205 码 ≈ 165 mV */
    if (s_setup_mode != 0U)
    {
      if ((keyval == KEY1_PRES) || (keyval == KEY2_PRES))
      {
        uint32_t code = scope_trig_get_level();

        if (code == 0xFFFFFFFFU)
        {
          code = 2048U;                       /* 从自动切手动，先给个中值 */
        }

        if (keyval == KEY1_PRES)
        {
          code = (code > 205U) ? (code - 205U) : 0U;
        }
        else
        {
          code = ((code + 205U) < 4095U) ? (code + 205U) : 4095U;
        }

        scope_trig_set_level(code);
        ui_trig_label();
        setup_last_ms = HAL_GetTick();
        (void)bsp_cfg_save();
      }
    }
    /* KEY1 parks the current frame on flash, KEY2 pulls it back and replays. */
    else if (keyval == KEY1_PRES)
    {
      uint32_t sr = bsp_store_save(s_snapshot, (uint16_t)SCOPE_BUF_LEN);
      if (sr == 0U)
      {
        lv_label_set_text_fmt(s_lbl_store, "SAVE %uB  %uKB free",
                              (unsigned)(SCOPE_BUF_LEN * 2U),
                              (unsigned)bsp_store_free_kb());
      }
      else
      {
        (void)bsp_store_list_root();
        lv_label_set_text_fmt(s_lbl_store, "SAVE err %04X @%05X",
                              (unsigned)sr,
                              (unsigned)(g_flash_fail_addr >> 9));
      }
    }
    else if (keyval == KEY2_PRES)
    {
      if (s_replay_hold != 0U)
      {
        /* 再按一次 KEY2：退出回放冻结，恢复实时采集刷新 */
        s_replay_hold = 0U;
        lv_label_set_text(s_lbl_store, "LIVE");
      }
      else
      {
        uint32_t sr = bsp_store_load(s_snapshot, (uint16_t)SCOPE_BUF_LEN);
        if (sr == 0U)
        {
          scope_analyse(s_snapshot, SCOPE_BUF_LEN, &meas);
          ui_wave(s_snapshot);
          ui_update(&meas);
          s_replay_hold = 1U;    /* 冻结实时刷新，否则下一帧就把回放盖掉 */
          lv_label_set_text(s_lbl_store, "LOAD ok  HOLD");
        }
        else
        {
          lv_label_set_text_fmt(s_lbl_store, "LOAD err %04X", (unsigned)sr);
        }
      }
    }

    /* WK_UP 一键两用：短按翻页（时域/频谱），长按 ≥0.8 s 进出"触发设置"态。
     * 设置态里：KEY1/KEY2 调触发电平，KEY0 短按切上升/下降沿，
     * 12 秒没动就自动退出，避免一直占着按键。 */
    if (WK_UP == 1U)
    {
      if (wkup_down_ms == 0U)
      {
        wkup_down_ms = HAL_GetTick();
        if (wkup_down_ms == 0U)
        {
          wkup_down_ms = 1U;
        }
      }
    }
    else if (wkup_down_ms != 0U)
    {
      uint32_t held = HAL_GetTick() - wkup_down_ms;

      wkup_down_ms = 0U;

      if (held >= 800U)
      {
        s_setup_mode ^= 1U;
        setup_last_ms = HAL_GetTick();
        ui_trig_label();
      }
      else if (held >= 40U)
      {
        if (s_setup_mode != 0U)
        {
          s_setup_mode = 0U;                  /* 设置态下短按一下也算退出 */
          ui_trig_label();
        }
        else
        {
          s_page ^= 1U;
          if (s_page == 0U)
          {
            lv_obj_clear_flag(s_chart, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_chart_spec, LV_OBJ_FLAG_HIDDEN);
          }
          else
          {
            lv_obj_add_flag(s_chart, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(s_chart_spec, LV_OBJ_FLAG_HIDDEN);
          }
          ui_page_title();
        }
      }
    }

    /* 设置态 12 秒无操作自动退出 */
    if ((s_setup_mode != 0U) && ((HAL_GetTick() - setup_last_ms) > 12000U))
    {
      s_setup_mode = 0U;
      ui_trig_label();
    }

    if ((s_page == 1U) && ((tick % 20U) == 0U))
    {
      uint16_t peak_bin = 0U;
      uint32_t peak = bsp_fft_run(s_snapshot, SPECTRUM_BARS, s_spec_mag, &peak_bin);
      uint32_t freq = (peak * bsp_adc_get_rate()) / 1024U;
      uint32_t i;

      (void)peak_bin;
      for (i = 0U; i < SPECTRUM_BARS; i++)
      {
        s_ser_spec->y_points[i] = (lv_coord_t)s_spec_mag[i];
      }
      lv_chart_refresh(s_chart_spec);

      lv_label_set_text_fmt(s_lbl_freq, "Fp   %u Hz", (unsigned)freq);
      lv_label_set_text_fmt(s_lbl_vpp, "N    1024");
      {
        uint32_t fs = bsp_adc_get_rate();

        if (fs >= 1000U)
        {
          lv_label_set_text_fmt(s_lbl_rms, "Fs   %u kHz", (unsigned)((fs + 500U) / 1000U));
        }
        else
        {
          lv_label_set_text_fmt(s_lbl_rms, "Fs   %u Hz", (unsigned)fs);
        }
      }
      lv_label_set_text_fmt(s_lbl_duty, "df   %u Hz", (unsigned)(bsp_adc_get_rate() / 1024U));
    }

    lv_timer_handler();
    osDelay(10);
  }
}

/**
  * @brief  Build the widgets once.
  */
static void ui_build(void)
{
  lv_obj_t *scr = lv_scr_act();
  lv_obj_t *title;

  lv_obj_set_style_bg_color(scr, lv_color_hex(UI_BG_COLOR), LV_PART_MAIN);

  title = lv_label_create(scr);
  lv_label_set_text(title, "STM32 SCOPE");
  lv_obj_set_style_text_color(title, lv_color_hex(UI_CURVE_COLOR), LV_PART_MAIN);
  lv_obj_align(title, LV_ALIGN_TOP_LEFT, 30, 12);

  s_lbl_acq = lv_label_create(scr);
  lv_label_set_text(s_lbl_acq, "PA1 / 100kHz / DMA / TRIG");
  lv_obj_set_style_text_color(s_lbl_acq, lv_color_hex(0x7A8896u), LV_PART_MAIN);
  lv_obj_align(s_lbl_acq, LV_ALIGN_TOP_RIGHT, -30, 12);

  s_lbl_hw = lv_label_create(scr);
  lv_label_set_text(s_lbl_hw, "hw");
  lv_obj_set_style_text_color(s_lbl_hw, lv_color_hex(0x5A6672u), LV_PART_MAIN);
  lv_obj_align(s_lbl_hw, LV_ALIGN_TOP_RIGHT, -30, 34);

  s_lbl_dac = lv_label_create(scr);
  lv_label_set_text(s_lbl_dac, "DAC PA4 | SINE 500Hz");
  lv_obj_set_style_text_color(s_lbl_dac, lv_color_hex(0x7A8896u), LV_PART_MAIN);
  lv_obj_align(s_lbl_dac, LV_ALIGN_TOP_MID, 0, 12);

  s_lbl_store = lv_label_create(scr);
  lv_label_set_text(s_lbl_store, "FS  init");
  lv_obj_set_style_text_color(s_lbl_store, lv_color_hex(0x5A6672u), LV_PART_MAIN);
  lv_obj_align(s_lbl_store, LV_ALIGN_BOTTOM_LEFT, 30, -10);

  s_lbl_trig = lv_label_create(scr);
  lv_label_set_text(s_lbl_trig, "TRIG AUTO RISE");
  lv_obj_set_style_text_color(s_lbl_trig, lv_color_hex(0x7A8896u), LV_PART_MAIN);
  lv_obj_align(s_lbl_trig, LV_ALIGN_TOP_LEFT, 30, 34);

  s_chart = lv_chart_create(scr);
  lv_obj_set_size(s_chart, CHART_W, CHART_H);
  lv_obj_align(s_chart, LV_ALIGN_TOP_MID, 0, 50);
  lv_obj_set_style_bg_color(s_chart, lv_color_hex(UI_PANEL_COLOR), LV_PART_MAIN);
  lv_obj_set_style_border_color(s_chart, lv_color_hex(UI_GRID_COLOR), LV_PART_MAIN);
  lv_obj_set_style_border_width(s_chart, 1, LV_PART_MAIN);
  lv_obj_set_style_line_color(s_chart, lv_color_hex(UI_GRID_COLOR), LV_PART_MAIN);
  lv_chart_set_type(s_chart, LV_CHART_TYPE_LINE);
  lv_chart_set_point_count(s_chart, SCOPE_DISP_POINTS);
  lv_chart_set_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 4095);
  lv_chart_set_div_line_count(s_chart, 5, 8);
  s_ser_wave = lv_chart_add_series(s_chart, lv_color_hex(UI_CURVE_COLOR),
                                   LV_CHART_AXIS_PRIMARY_Y);

  s_lbl_vpp = lv_label_create(scr);
  lv_label_set_text(s_lbl_vpp, "Vpp  --.-- V");
  lv_obj_set_style_text_color(s_lbl_vpp, lv_color_hex(UI_TEXT_COLOR), LV_PART_MAIN);
  lv_obj_align(s_lbl_vpp, LV_ALIGN_BOTTOM_LEFT, 30, -34);

  s_lbl_rms = lv_label_create(scr);
  lv_label_set_text(s_lbl_rms, "RMS  --.-- V");
  lv_obj_set_style_text_color(s_lbl_rms, lv_color_hex(UI_TEXT_COLOR), LV_PART_MAIN);
  lv_obj_align(s_lbl_rms, LV_ALIGN_BOTTOM_LEFT, 220, -34);

  s_lbl_freq = lv_label_create(scr);
  lv_label_set_text(s_lbl_freq, "F    ---- Hz");
  lv_obj_set_style_text_color(s_lbl_freq, lv_color_hex(UI_TEXT_COLOR), LV_PART_MAIN);
  lv_obj_align(s_lbl_freq, LV_ALIGN_BOTTOM_LEFT, 400, -34);

  /* Spectrum page: same rectangle as the scope chart, hidden until WK_UP. */
  s_chart_spec = lv_chart_create(scr);
  lv_obj_set_size(s_chart_spec, CHART_W, CHART_H);
  lv_obj_align(s_chart_spec, LV_ALIGN_TOP_MID, 0, 50);
  lv_obj_set_style_bg_color(s_chart_spec, lv_color_hex(UI_PANEL_COLOR), LV_PART_MAIN);
  lv_obj_set_style_border_color(s_chart_spec, lv_color_hex(UI_GRID_COLOR), LV_PART_MAIN);
  lv_obj_set_style_border_width(s_chart_spec, 1, LV_PART_MAIN);
  lv_obj_set_style_line_color(s_chart_spec, lv_color_hex(UI_GRID_COLOR), LV_PART_MAIN);
  lv_chart_set_type(s_chart_spec, LV_CHART_TYPE_BAR);
  lv_chart_set_point_count(s_chart_spec, SPECTRUM_BARS);
  lv_chart_set_range(s_chart_spec, LV_CHART_AXIS_PRIMARY_Y, 0, 1100);
  lv_chart_set_div_line_count(s_chart_spec, 4, 8);
  s_ser_spec = lv_chart_add_series(s_chart_spec, lv_color_hex(UI_CURVE_COLOR),
                                   LV_CHART_AXIS_PRIMARY_Y);
  lv_obj_add_flag(s_chart_spec, LV_OBJ_FLAG_HIDDEN);

  s_lbl_duty = lv_label_create(scr);
  lv_label_set_text(s_lbl_duty, "Duty  --%");
  lv_obj_set_style_text_color(s_lbl_duty, lv_color_hex(UI_TEXT_COLOR), LV_PART_MAIN);
  lv_obj_align(s_lbl_duty, LV_ALIGN_BOTTOM_LEFT, 580, -34);
}

/**
  * @brief  Push the decimated waveform into the chart's point array.
  */
static void ui_wave(const uint16_t *buf)
{
  uint32_t i;
  lv_coord_t *pts = s_ser_wave->y_points;

  for (i = 0U; i < SCOPE_DISP_POINTS; i++)
  {
    pts[i] = (lv_coord_t)buf[i * SCOPE_DECIM];
  }
  lv_chart_refresh(s_chart);
}

/**
  * @brief  Refresh the four measurement labels.
  */
static void ui_update(const ScopeMeas_t *m)
{
  lv_label_set_text_fmt(s_lbl_vpp, "Vpp  %u.%02u V",
                        (unsigned)(m->vpp_mv / 1000U),
                        (unsigned)((m->vpp_mv % 1000U) / 10U));

  lv_label_set_text_fmt(s_lbl_rms, "RMS  %u.%02u V",
                        (unsigned)(m->rms_mv / 1000U),
                        (unsigned)((m->rms_mv % 1000U) / 10U));

  lv_label_set_text_fmt(s_lbl_freq, "F    %u Hz", (unsigned)m->freq_hz);

  lv_label_set_text_fmt(s_lbl_duty, "Duty  %u.%u%%",
                        (unsigned)(m->duty_pct_x10 / 10U),
                        (unsigned)(m->duty_pct_x10 % 10U));
}
