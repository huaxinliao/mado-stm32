/**
  ******************************************************************************
  * @file    BSP/Src/stm32f4xx_it.c
  * @author  MCD Application Team
  * @brief   Interrupt service routines used by the mado demo.
  *          Any IRQ that is enabled must have a handler here; otherwise the
  *          startup file routes it to Default_Handler (an infinite loop).
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2017 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "stm32f4xx_it.h"

extern void BSP_SDRAM_DMA_IRQHandler(void);

/******************************************************************************/
/*            Cortex-M4 Processor Exceptions Handlers                         */
/******************************************************************************/

void NMI_Handler(void)
{
}

/* Fault handlers: halt here so the debugger shows which fault occurred. */
void HardFault_Handler(void)
{
  while (1)
  {
  }
}

void MemManage_Handler(void)
{
  while (1)
  {
  }
}

void BusFault_Handler(void)
{
  while (1)
  {
  }
}

void UsageFault_Handler(void)
{
  while (1)
  {
  }
}

void SVC_Handler(void)
{
}

void DebugMon_Handler(void)
{
}

void PendSV_Handler(void)
{
}

/* 1 ms time base for HAL_GetTick() / HAL_Delay() */
void SysTick_Handler(void)
{
  HAL_IncTick();
}

/******************************************************************************/
/*                 STM32F4xx Peripherals Interrupt Handlers                   */
/*  For the available handler names, refer to the startup file                */
/*  (startup_stm32f469nihx.s).                                                */
/******************************************************************************/

/* SDRAM DMA (DMA2 Stream 0), enabled by BSP_SDRAM_Init() */
void SDRAM_DMAx_IRQHandler(void)
{
  BSP_SDRAM_DMA_IRQHandler();
}

/* LCD: DMA2D, LTDC and DSI interrupts are enabled by BSP_LCD_Init() */
void DMA2D_IRQHandler(void)
{
  BSP_LCD_DMA2D_IRQHandler();
}

void LTDC_IRQHandler(void)
{
  BSP_LCD_LTDC_IRQHandler();
}

void LTDC_ER_IRQHandler(void)
{
  BSP_LCD_LTDC_ER_IRQHandler();
}

void DSI_IRQHandler(void)
{
  BSP_LCD_DSI_IRQHandler();
}
