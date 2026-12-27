/*
 * Copyright (C) EdgeTX
 *
 * Based on code named
 *   opentx - https://github.com/opentx/opentx
 *   th9x - http://code.google.com/p/th9x
 *   er9x - http://code.google.com/p/er9x
 *   gruvin9x - http://code.google.com/p/gruvin9x
 *
 * License GPLv2: http://www.gnu.org/licenses/gpl-2.0.html
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include "hal/abnormal_reboot.h"

#include "stm32_hal_ll.h"

#define __REBOOT_DATA __attribute__((section(".rebootdata"), aligned(4)))

// This variable is define at a fixed memory location
// and is used in bootloader and firmware to pass
// commands across reboot.
uint32_t _reboot_cmd __REBOOT_DATA;

constexpr uint32_t _SOFTRESET_REQUEST = 0xCAFEDEAD;
constexpr uint32_t _SHUTDOWN_REQUEST = 0xDEADBEEF;

constexpr uint32_t _REBOOT_CAUSE_DEFAULT = 0xFFFFFFFF;

static uint32_t _reboot_cause = _REBOOT_CAUSE_DEFAULT;

#if defined(DEBUG)
uint32_t _dbg_csr = 0xFFFFFFFF;
#endif

void _init_reboot_cause()
{
  if (_reboot_cause != _REBOOT_CAUSE_DEFAULT) return;

#if defined(DEBUG)
  _dbg_csr = LL_RCC_ReadReg(CSR);
#endif
  
#ifdef STM32H7
  if (LL_RCC_IsActiveFlag_IWDG1RST()) {
#else
  if (LL_RCC_IsActiveFlag_IWDGRST()) {
#endif
    _reboot_cause = ARC_Watchdog;
  } else if (LL_RCC_IsActiveFlag_SFTRST()) {
    _reboot_cause = ARC_Software;
  } else {
    _reboot_cause = ARC_None;
  }

#if !defined(BOOT)
  LL_RCC_ClearResetFlags();
#endif
}

void abnormalRebootEnableDetection()
{
  _init_reboot_cause();
  _reboot_cmd = 0;
}

void abnormalRebootRequestSoftReset()
{
  _reboot_cmd = _SOFTRESET_REQUEST;
}


uint32_t abnormalRebootGetCause()
{
  _init_reboot_cause();
  return _reboot_cause;
}

uint32_t abnormalRebootGetCmd()
{
  return _reboot_cmd;
}

#if defined(PCBTX16SMK3) && defined(UART4_POSE_AUDIO_BENCH)
// The application starts with MSP at the end of DTCM, where the legacy
// reboot word lives. Use a dedicated backup register for both bench handoffs.
uint32_t abnormalRebootBenchCommand()
{
  return RTC->BKP5R;
}

void abnormalRebootSetCmd(uint32_t command)
{
  SET_BIT(PWR->CR1, PWR_CR1_DBP);
  RTC->BKP5R = command;
  __DSB();
}

uint32_t abnormalRebootTakeBenchCommand()
{
  const auto command = abnormalRebootBenchCommand();
  abnormalRebootSetCmd(0);
  return command;
}
#endif

void abnormalRebootResetCmd()
{
  _reboot_cmd = 0;
}

#if defined(BENCH_ROM_DFU) && !defined(BOOT)
#include "board.h"
// The stock loader jumps to the application on soft resets. Consume once,
// before starting the scheduler or any USB or RF peripherals.
void benchCheckRomDfu()
{
  SET_BIT(RCC->APB1ENR, RCC_APB1ENR_PWREN); (void)RCC->APB1ENR;
  if (RTC->BKP5R != 0x31465544u) return;
  SET_BIT(PWR->CR, PWR_CR_DBP);
  (void)PWR->CR;
  RTC->BKP5R = 0;
  __DSB();
  if (RTC->BKP5R || !LL_RCC_IsActiveFlag_SFTRST()) return;
  // boardInit normally asserts the soft power latch on a warm reset.
  // Keep the radio powered for the whole ROM session, with RF off.
  pwrInit();
  pwrOn();
  __disable_irq();
  IWDG->KR = 0x5555;
  IWDG->PR = 6;
  IWDG->RLR = 4095;
  while (IWDG->SR) {}
  IWDG->KR = 0xaaaa;
  SysTick->CTRL = 0;
  for (unsigned i = 0; i < 8; ++i) {
    NVIC->ICER[i] = 0xffffffff;
    NVIC->ICPR[i] = 0xffffffff;
  }
  SET_BIT(RCC->CR, RCC_CR_HSION);
  while (!(RCC->CR & RCC_CR_HSIRDY)) {}
  CLEAR_BIT(RCC->CFGR, RCC_CFGR_SW);
  while (RCC->CFGR & RCC_CFGR_SWS) {}
  RCC->CFGR = 0;
  CLEAR_BIT(RCC->CR, RCC_CR_PLLON | RCC_CR_PLLI2SON | RCC_CR_CSSON);
  while (RCC->CR & (RCC_CR_PLLRDY | RCC_CR_PLLI2SRDY)) {}
  CLEAR_BIT(RCC->CR, RCC_CR_HSEON);
  while (RCC->CR & RCC_CR_HSERDY) {}
  RCC->PLLCFGR = 0x24003010u;  // F407 reset value
  RCC->CIR = 0x00ff0000u;
  SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;
  SET_BIT(RCC->APB2ENR, RCC_APB2ENR_SYSCFGEN); (void)RCC->APB2ENR;
  SYSCFG->MEMRMP = 1;
  SCB->VTOR = 0x1fff0000;
  __DSB();
  __ISB();
  asm volatile("ldr r0, =0x1fff0000\n ldr r1, [r0, #4]\n ldr r0, [r0]\n msr msp, r0\n cpsie i\n bx r1" ::: "r0","r1","memory");
  __builtin_unreachable();
}
#endif
