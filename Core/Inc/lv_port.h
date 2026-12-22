#ifndef __LV_PORT_H
#define __LV_PORT_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lvgl.h"

/* Initialize LVGL core and register the display driver.
 * Must be called after lcd_init() and before any lv_xxx() widget call. */
void lv_port_init(void);

#ifdef __cplusplus
}
#endif

#endif
