/**
  ******************************************************************************
  * @file    gpio.h
  * @brief   This file contains all the function prototypes for
  *          the gpio.c file
  ******************************************************************************
  * @attention
  *
  * <h2><center>&copy; Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.</center></h2>
  *
  * This software component is licensed by ST under Ultimate Liberty license
  * SLA0044, the "License"; You may not use this file except in compliance with
  * the License. You may obtain a copy of the License at:
  *                             www.st.com/SLA0044
  *
  ******************************************************************************
  */
/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __GPIO_H__
#define __GPIO_H__

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* USER CODE BEGIN Private defines */
/* [改动-第15章按键实验] 板载按键读取宏：KEY0/1/2低有效，WK_UP高有效 */
#define KEY0          HAL_GPIO_ReadPin(GPIOE, GPIO_PIN_4)   /* KEY0  -> PE4 */
#define KEY1          HAL_GPIO_ReadPin(GPIOE, GPIO_PIN_3)   /* KEY1  -> PE3 */
#define KEY2          HAL_GPIO_ReadPin(GPIOE, GPIO_PIN_2)   /* KEY2  -> PE2 */
#define WK_UP         HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_0)   /* WK_UP -> PA0 */

/* [改动-第15章按键实验] 键值定义，与开发指南第十五章一致 */
#define KEY0_PRES     1
#define KEY1_PRES     2
#define KEY2_PRES     3
#define WKUP_PRES     4

/* [改动-第15章按键实验] LED操作宏：DS0=PB5 DS1=PE5，低电平点亮(x=0亮 x=1灭) */
#define LED0(x)       HAL_GPIO_WritePin(GPIOB, GPIO_PIN_5, (x) ? GPIO_PIN_SET : GPIO_PIN_RESET)
#define LED1(x)       HAL_GPIO_WritePin(GPIOE, GPIO_PIN_5, (x) ? GPIO_PIN_SET : GPIO_PIN_RESET)
#define LED0_TOGGLE() HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_5)
#define LED1_TOGGLE() HAL_GPIO_TogglePin(GPIOE, GPIO_PIN_5)

/* [改动-第15章按键实验] 蜂鸣器操作宏：BEEP=PB8，高电平响 */
#define BEEP(x)       HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, (x) ? GPIO_PIN_SET : GPIO_PIN_RESET)
#define BEEP_TOGGLE() HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_8)
/* USER CODE END Private defines */

void MX_GPIO_Init(void);

/* USER CODE BEGIN Prototypes */
/* [改动-第15章按键实验] 按键扫描：mode=0不支持连按，mode=1支持连按；返回键值0表示无键按下 */
uint8_t key_scan(uint8_t mode);
/* USER CODE END Prototypes */

#ifdef __cplusplus
}
#endif
#endif /*__ GPIO_H__ */

/************************ (C) COPYRIGHT STMicroelectronics *****END OF FILE****/
