/**
  ******************************************************************************
  * @file    lv_port.c
  * @brief   LVGL 8.1.1 port for the ALIENTEK 4.3" FSMC 8080 panel.
  *
  * The LCD driver writes pixels through lcd_set_window() + lcd_wr_data(),
  * so the flush callback simply streams the drawn buffer straight into
  * the panel GRAM. No DMA and no external SRAM are used: the draw buffer
  * lives in internal RAM and covers 10 lines of the panel width.
  ******************************************************************************
  */

#include "lv_port.h"
#include "lcd.h"

#define LV_DISP_BUF_LINES   4U

static lv_disp_draw_buf_t s_draw_buf;
static lv_color_t s_buf[800U * LV_DISP_BUF_LINES];

static void disp_flush(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_p)
{
    uint16_t w = (uint16_t)(area->x2 - area->x1 + 1);
    uint16_t h = (uint16_t)(area->y2 - area->y1 + 1);
    uint32_t n = (uint32_t)w * (uint32_t)h;
    uint32_t i;

    lcd_set_window((uint16_t)area->x1, (uint16_t)area->y1, w, h);
    lcd_write_ram_prepare();

    for (i = 0U; i < n; i++)
    {
        lcd_wr_data(color_p[i].full);
    }

    lv_disp_flush_ready(drv);
}

void lv_port_init(void)
{
    static lv_disp_drv_t disp_drv;

    lv_init();

    lv_disp_draw_buf_init(&s_draw_buf, s_buf, NULL, 800U * LV_DISP_BUF_LINES);

    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res  = lcddev.width;
    disp_drv.ver_res  = lcddev.height;
    disp_drv.flush_cb = disp_flush;
    disp_drv.draw_buf = &s_draw_buf;
    lv_disp_drv_register(&disp_drv);
}
