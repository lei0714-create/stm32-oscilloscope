#ifndef __LV_TICK_SOURCE_H
#define __LV_TICK_SOURCE_H

/* Wrapper so that lv_conf.h's LV_TICK_CUSTOM_INCLUDE can pull in
 * both FreeRTOS.h and task.h with the right ordering. */
#include "FreeRTOS.h"
#include "task.h"

#endif
