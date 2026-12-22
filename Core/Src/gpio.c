/**
  ******************************************************************************
  * @file    gpio.c
  * @brief   This file provides code for the configuration
  *          of all used GPIO pins.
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

/* Includes ------------------------------------------------------------------*/
#include "gpio.h"

/* USER CODE BEGIN 0 */
/* [保留-第15章按键实验] 轮询扫描函数，第16章改用外部中断后不再调用，
 * 保留在此用于对比"轮询"与"中断"两种写法，可随时删除。
 */
uint8_t key_scan(uint8_t mode)
{
  static uint8_t key_up = 1;   /* 按键松开标志 */
  uint8_t keyval = 0;

  if (mode) key_up = 1;        /* 支持连按 */

  if (key_up && (KEY0 == 0 || KEY1 == 0 || KEY2 == 0 || WK_UP == 1))
  {
    HAL_Delay(10);             /* 软件消抖，跳过按下抖动期 */
    key_up = 0;
    if (KEY0 == 0)  keyval = KEY0_PRES;
    if (KEY1 == 0)  keyval = KEY1_PRES;
    if (KEY2 == 0)  keyval = KEY2_PRES;
    if (WK_UP == 1) keyval = WKUP_PRES;
  }
  else if (KEY0 == 1 && KEY1 == 1 && KEY2 == 1 && WK_UP == 0)
  {
    key_up = 1;                /* 全部松开，清除按下标志 */
  }

  return keyval;
}
/* USER CODE END 0 */

/*----------------------------------------------------------------------------*/
/* Configure GPIO                                                             */
/*----------------------------------------------------------------------------*/
/* USER CODE BEGIN 1 */

/* USER CODE END 1 */

/** Configure pins as
        * Analog
        * Input
        * Output
        * EVENT_OUT
        * EXTI
*/
void MX_GPIO_Init(void)
{

  GPIO_InitTypeDef GPIO_InitStruct = {0};

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOE, GPIO_PIN_5, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_0, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_5, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, GPIO_PIN_RESET);

  /*Configure GPIO pins : PE2 PE3 PE4 */
  GPIO_InitStruct.Pin = GPIO_PIN_2|GPIO_PIN_3|GPIO_PIN_4;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOE, &GPIO_InitStruct);

  /*Configure GPIO pin : PE5 */
  GPIO_InitStruct.Pin = GPIO_PIN_5;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOE, &GPIO_InitStruct);

  /*Configure GPIO pin : PC0 */
  GPIO_InitStruct.Pin = GPIO_PIN_0;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pin : PA0 */
  GPIO_InitStruct.Pin = GPIO_PIN_0;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLDOWN;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pins : PB5 PB8 */
  GPIO_InitStruct.Pin = GPIO_PIN_5|GPIO_PIN_8;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

}

/* USER CODE BEGIN 2 */
/* [改动-第16章外部中断实验] GPIO外部中断统一回调函数
 * 4个EXTIx_IRQHandler -> HAL_GPIO_EXTI_IRQHandler(清挂起位) -> 本函数
 * 注意：不能在中断里调用HAL_Delay(20)消抖！HAL_Delay依赖SysTick中断，
 * 而SysTick优先级为15(最低)，无法抢占EXTI中断，调用会永久死等导致死机。
 * 正点原子裸机例程的delay_ms是SysTick查询式实现所以可以用，HAL工程不行。
 * 这里改用"时间戳非阻塞消抖"：HAL_GetTick()仅读uwTick变量，20ms内的
 * 重复触发(抖动)直接丢弃，中断服务函数快速返回。
 */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  static uint32_t last_tick = 0;   /* 上一次有效触发的时刻(ms) */
  uint32_t now = HAL_GetTick();

  if ((now - last_tick) < 20)      /* 20ms内再次进入，判定为机械抖动 */
  {
    return;
  }
  last_tick = now;

  switch (GPIO_Pin)
  {
    case GPIO_PIN_4:               /* KEY0(PE4)下降沿：DS0、DS1同时翻转 */
      if (KEY0 == 0)               /* 退出前二次确认电平，滤掉干扰脉冲 */
      {
        LED0_TOGGLE();
        LED1_TOGGLE();
      }
      break;

    case GPIO_PIN_3:               /* KEY1(PE3)下降沿：DS1翻转 */
      if (KEY1 == 0)
      {
        LED1_TOGGLE();
      }
      break;

    case GPIO_PIN_2:               /* KEY2(PE2)下降沿：DS0翻转 */
      if (KEY2 == 0)
      {
        LED0_TOGGLE();
      }
      break;

    case GPIO_PIN_0:               /* WK_UP(PA0)上升沿：蜂鸣器翻转 */
      if (WK_UP == 1)
      {
        BEEP_TOGGLE();
      }
      break;

    default:
      break;
  }
}
/* USER CODE END 2 */

/************************ (C) COPYRIGHT STMicroelectronics *****END OF FILE****/
