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


#include "diskio_sdio.h"
#include "hal/gpio.h"

#include "stm32_dma.h"
#include "stm32_hal.h"
#include "stm32_hal_ll.h"
#include "stm32_gpio_driver.h"
#include "stm32_gpio.h"

#include "hal.h"

#if !defined(BOOT)
#include "os/task.h"
#endif

#if defined(STORAGE_USE_SDIO)

// #include "delays_driver.h"
#include "debug.h"

#include <atomic>
#include <string.h>

#if defined(FREE_RTOS) && defined(SDMMC1)
#include "os/task_freertos.h"
#endif

#if !defined(SD_SDIO_PIN_D0)
#  define SD_SDIO_PIN_D0 GPIO_PIN(GPIOC, 8)
#  if defined(STM32H7RS)
#    define SD_SDIO_AF_D0  GPIO_AF11
#  else
#    define SD_SDIO_AF_D0  GPIO_AF12
#  endif
#endif

#if !defined(SD_SDIO_PIN_D1)
#  define SD_SDIO_PIN_D1 GPIO_PIN(GPIOC, 9)
#  if defined(STM32H7RS)
#    define SD_SDIO_AF_D1  GPIO_AF11
#  else
#    define SD_SDIO_AF_D1  GPIO_AF12
#  endif
#endif

#if !defined(SD_SDIO_PIN_D2)
#  define SD_SDIO_PIN_D2 GPIO_PIN(GPIOC, 10)
#  define SD_SDIO_AF_D2  GPIO_AF12
#endif

#if !defined(SD_SDIO_PIN_D3)
#  define SD_SDIO_PIN_D3 GPIO_PIN(GPIOC, 11)
#  if defined(STM32H7RS)
#    define SD_SDIO_AF_D3  GPIO_AF11
#  else
#    define SD_SDIO_AF_D3  GPIO_AF12
#  endif
#endif

#if !defined(SD_SDIO_PIN_CMD)
#  define SD_SDIO_PIN_CMD GPIO_PIN(GPIOD, 2)
#  if defined(STM32H7RS)
#    define SD_SDIO_AF_CMD  GPIO_AF11
#  else
#    define SD_SDIO_AF_CMD  GPIO_AF12
#  endif
#endif

#if !defined(SD_SDIO_PIN_CLK)
#  define SD_SDIO_PIN_CLK GPIO_PIN(GPIOC, 12)
#  if defined(STM32H7RS)
#    define SD_SDIO_AF_CLK  GPIO_AF11
#  else
#    define SD_SDIO_AF_CLK  GPIO_AF12
#  endif
#endif


#if defined(SDMMC1)
#  define SD_SDIO_TypeDef SDMMC_TypeDef
#  define SD_SDIO_CLOCK_EDGE_RISING SDMMC_CLOCK_EDGE_RISING
#  define SD_SDIO_CLOCK_POWER_SAVE_DISABLE SDMMC_CLOCK_POWER_SAVE_DISABLE
#  define SD_SDIO_BUS_WIDE_1B SDMMC_BUS_WIDE_1B
#  define SD_SDIO_BUS_WIDE_4B SDMMC_BUS_WIDE_4B
#  define SD_SDIO_HARDWARE_FLOW_CONTROL_DISABLE SDMMC_HARDWARE_FLOW_CONTROL_DISABLE
#  define SD_SDIO_IRQn SDMMC1_IRQn
#else
#  if !defined(SD_SDIO)
#    define SD_SDIO SDIO
#  endif
#  define _SD_SDIO_CLK_ENABLE()  __HAL_RCC_SDIO_CLK_ENABLE()
#  define _SD_SDIO_CLK_DISABLE()  __HAL_RCC_SDIO_CLK_DISABLE()
#  define SD_SDIO_IRQHandler SDIO_IRQHandler
#  define SD_SDIO_IRQn       SDIO_IRQn
#  define SD_SDIO_TypeDef    SDIO_TypeDef
#  define SD_SDIO_CLOCK_EDGE_RISING SDIO_CLOCK_EDGE_RISING
#  define SD_SDIO_CLOCK_POWER_SAVE_DISABLE SDIO_CLOCK_POWER_SAVE_DISABLE
#  define SD_SDIO_CLOCK_BYPASS_DISABLE SDIO_CLOCK_BYPASS_DISABLE
#  define SD_SDIO_BUS_WIDE_1B SDIO_BUS_WIDE_1B
#  define SD_SDIO_BUS_WIDE_4B SDIO_BUS_WIDE_4B
#  define SD_SDIO_HARDWARE_FLOW_CONTROL_DISABLE SDIO_HARDWARE_FLOW_CONTROL_DISABLE
#endif

struct {
  SD_SDIO_TypeDef* periph = SD_SDIO;
  gpio_t  D0 = SD_SDIO_PIN_D0;
  gpio_t  D1 = SD_SDIO_PIN_D1;
  gpio_t  D2 = SD_SDIO_PIN_D2;
  gpio_t  D3 = SD_SDIO_PIN_D3;
  gpio_t  CMD = SD_SDIO_PIN_CMD;
  gpio_t  CLK = SD_SDIO_PIN_CLK;
  gpio_af_t  AF_D0 = SD_SDIO_AF_D0;
  gpio_af_t  AF_D1 = SD_SDIO_AF_D1;
  gpio_af_t  AF_D2 = SD_SDIO_AF_D2;
  gpio_af_t  AF_D3 = SD_SDIO_AF_D3;
  gpio_af_t  AF_CMD = SD_SDIO_AF_CMD;
  gpio_af_t  AF_CLK = SD_SDIO_AF_CLK;
  IRQn_Type  IRQn = SD_SDIO_IRQn;
  uint32_t SD_CLK_DIV = SD_SDIO_TRANSFER_CLK_DIV;
} currentSD;

#if FF_MAX_SS != FF_MIN_SS
#error "Variable sector size is not supported"
#endif

#define BLOCK_SIZE FF_MAX_SS
#if defined(RADIO_PA01)
  #define SD_TIMEOUT 1000 /* 1000ms */
#else
  #define SD_TIMEOUT 300 /* 300ms */
#endif
#if defined(STM32F4)
extern uint32_t _sram;
extern uint32_t _heap_start;
#if defined(SDRAM)
#define _IS_DMA_BUFFER(addr)                                                   \
  (((((intptr_t)(addr)) & 0xFF000000) == (((intptr_t)&_sram) & 0xFF000000)) || \
   ((((intptr_t)(addr)) & 0xFC000000) ==                                       \
    (((intptr_t)&_heap_start) & 0xFC000000)))
#else
#define _IS_DMA_BUFFER(addr) \
  ((((intptr_t)(addr)) & 0xFF000000) == (((intptr_t)&_sram) & 0xFF000000))
#endif
#elif defined(STM32H7)
// STM32H750: SDRAM excluded on purpose — DMA into SDRAM can cause
// SDMMC FIFO overruns, so SDRAM buffers are bounced through scratch.
extern uint32_t _sram;
extern uint32_t _s_dram;
#define _IS_DMA_BUFFER(addr)                                                   \
  (((((intptr_t)(addr)) & 0xFF000000) == (((intptr_t)&_sram) & 0xFF000000)) || \
   ((((intptr_t)(addr)) & 0xFFF60000) ==                                       \
    (((intptr_t)&_s_dram) & 0xFFF60000)))
#elif defined(STM32H7RS)
extern uint32_t _sram;
extern uint32_t _s_dram;
extern uint32_t _heap_start;
#define _IS_DMA_BUFFER(addr)                                                   \
  (((((intptr_t)(addr)) & 0xFF000000) == (((intptr_t)&_sram) & 0xFF000000)) || \
   ((((intptr_t)(addr)) & 0xFFF60000) ==                                       \
    (((intptr_t)&_s_dram) & 0xFFF60000)) ||                                    \
   ((((intptr_t)(addr)) & 0xFC000000) ==                                       \
    (((intptr_t)&_heap_start) & 0xFC000000)))
#else
#define _IS_DMA_BUFFER(addr) (true)
#endif

#define _IS_ALIGNED(addr) (((intptr_t)(addr) & 3U) == 0U)

// HAL state
static SD_HandleTypeDef sdio;
#if defined(SD_SDIO_DMA)
#if defined(STM32H7) || defined(STM32H7RS) || defined(STM32H5)
static_assert(false,"H7/H5 use dedicated DMA controler");
#else
static DMA_HandleTypeDef sdioTxDma;
#endif
#endif

// Disk status
enum class DmaResult : uint32_t { Waiting, ReadDone, WriteDone, Error };
static volatile DmaResult dmaResult;

#if defined(FREE_RTOS) && defined(SDMMC1)
static StaticSemaphore_t dmaDoneStorage;
static SemaphoreHandle_t dmaDone;
static volatile bool dmaTaskWaiting;

static bool sdio_can_block()
{
  return __get_IPSR() == 0 && __get_BASEPRI() == 0 && __get_PRIMASK() == 0 &&
         xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
}
#endif

static void sdio_dma_begin()
{
#if defined(FREE_RTOS) && defined(SDMMC1)
  const bool canBlock = sdio_can_block();
  if (canBlock) {
    if (!dmaDone) dmaDone = xSemaphoreCreateBinaryStatic(&dmaDoneStorage);
    xSemaphoreTake(dmaDone, 0);
  }
#endif
  dmaResult = DmaResult::Waiting;
#if defined(FREE_RTOS) && defined(SDMMC1)
  dmaTaskWaiting = canBlock;
#endif
}

static void sdio_dma_complete(DmaResult result)
{
  if (dmaResult == DmaResult::Error) return;
  dmaResult = result;
#if defined(FREE_RTOS) && defined(SDMMC1)
  if (dmaTaskWaiting) {
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR(dmaDone, &wake);
    portYIELD_FROM_ISR(wake);
  }
#endif
}
static bool recoveryPending = false;
static bool recoveryCardChanged = false;
static std::atomic<bool> mediaNeedsInit{false};
static DSTATUS sdio_status(BYTE lun);
static void sdio_reset_controller();
static uint32_t recoveryCid[4];


static void _sd_sdio_clk_enable(SD_SDIO_TypeDef* periph)
{
#if defined(SDMMC1)
  if (periph == SDMMC1) {
    __HAL_RCC_SDMMC1_CLK_ENABLE();
#if defined(SDMMC2)
  } else if(periph == SDMMC2) {
    __HAL_RCC_SDMMC2_CLK_ENABLE();
#endif
  }
#else
  (void)periph;
  __HAL_RCC_SDIO_CLK_ENABLE();
#endif
}

static void sdio_low_level_init(void)
{
  _sd_sdio_clk_enable(currentSD.periph);

  // data pins
  gpio_init(currentSD.D0, GPIO_IN_PU, GPIO_PIN_SPEED_VERY_HIGH);
  gpio_set_af(currentSD.D0, currentSD.AF_D0);

  gpio_init(currentSD.D1, GPIO_IN_PU, GPIO_PIN_SPEED_VERY_HIGH);
  gpio_set_af(currentSD.D1, currentSD.AF_D1);

  gpio_init(currentSD.D2, GPIO_IN_PU, GPIO_PIN_SPEED_VERY_HIGH);
  gpio_set_af(currentSD.D2, currentSD.AF_D2);

  gpio_init(currentSD.D3, GPIO_IN_PU, GPIO_PIN_SPEED_VERY_HIGH);
  gpio_set_af(currentSD.D3, currentSD.AF_D3);

  gpio_init(currentSD.CMD, GPIO_IN_PU, GPIO_PIN_SPEED_VERY_HIGH);
  gpio_set_af(currentSD.CMD, currentSD.AF_CMD);

  gpio_init(currentSD.CLK, GPIO_IN_PU, GPIO_PIN_SPEED_VERY_HIGH);
  gpio_set_af(currentSD.CLK, currentSD.AF_CLK);

#if defined(SD_SDIO_HAS_TRANSCEIVER)
  gpio_init_af(SD_SDIO_PIN_CKIN, SD_SDIO_AF_CKIN, GPIO_PIN_SPEED_HIGH);
  gpio_init_af(SD_SDIO_PIN_CDIR, SD_SDIO_AF_CDIR, GPIO_PIN_SPEED_HIGH);
  gpio_init_af(SD_SDIO_PIN_D0DIR, SD_SDIO_AF_D0DIR, GPIO_PIN_SPEED_HIGH);
  gpio_init_af(SD_SDIO_PIN_D123DIR, SD_SDIO_AF_D123DIR, GPIO_PIN_SPEED_HIGH);
#endif

  // SDIO Interrupt ENABLE
#if defined(FREE_RTOS) && defined(SDMMC1)
  // This IRQ wakes the SD task and must still preempt USB MSC callbacks.
  NVIC_SetPriority(currentSD.IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY);
#else
  NVIC_SetPriority(currentSD.IRQn, 0);
#endif
  NVIC_EnableIRQ(currentSD.IRQn);

#if defined(SD_SDIO_DMA)
  // Init SDIO DMA instance
  sdioTxDma.Instance = SD_SDIO_DMA_STREAM;
  sdioTxDma.Init.Channel = SD_SDIO_DMA_CHANNEL;
  sdioTxDma.Init.PeriphInc = DMA_PINC_DISABLE;
  sdioTxDma.Init.MemInc = DMA_MINC_ENABLE;
  sdioTxDma.Init.PeriphDataAlignment = DMA_PDATAALIGN_WORD;
  sdioTxDma.Init.MemDataAlignment = DMA_MDATAALIGN_WORD;
  sdioTxDma.Init.Mode = DMA_PFCTRL;
  sdioTxDma.Init.Priority = DMA_PRIORITY_VERY_HIGH;
  sdioTxDma.Init.FIFOMode = DMA_FIFOMODE_ENABLE;
  sdioTxDma.Init.FIFOThreshold = DMA_FIFO_THRESHOLD_FULL;
  sdioTxDma.Init.MemBurst = DMA_MBURST_INC4;
  sdioTxDma.Init.PeriphBurst = DMA_PBURST_INC4;

  stm32_dma_enable_clock(SD_SDIO_DMA);
  HAL_DMA_Init(&sdioTxDma);

  __HAL_LINKDMA(&sdio, hdmatx, sdioTxDma);
  __HAL_LINKDMA(&sdio, hdmarx, sdioTxDma);

  // DMA2 STREAMx Interrupt ENABLE
  NVIC_SetPriority(SD_SDIO_DMA_IRQn, 0);
  NVIC_EnableIRQ(SD_SDIO_DMA_IRQn);
#endif
}

HAL_SD_CardInfoTypeDef cardInfo;
static DSTATUS sdio_initialize_card()
{  /* SDIO Peripheral Low Level Init */
  sdio_low_level_init();

  /*!< Configure the SDIO peripheral */
  /*!< SDIO_CK = SDIOCLK / (SDIO_TRANSFER_CLK_DIV + 2) */
  /*!< on STM32F4xx devices, SDIOCLK is fixed to 48MHz */

  sdio.Instance = currentSD.periph;
  sdio.Init.ClockEdge = SD_SDIO_CLOCK_EDGE_RISING;
  sdio.Init.ClockPowerSave = SD_SDIO_CLOCK_POWER_SAVE_DISABLE;
  sdio.Init.BusWide = SD_SDIO_BUS_WIDE_1B;
  sdio.Init.HardwareFlowControl = SD_SDIO_HARDWARE_FLOW_CONTROL_DISABLE;
#if ( USE_SD_TRANSCEIVER > 0U )
  sdio.Init.TranceiverPresent = SDMMC_TRANSCEIVER_PRESENT;
#endif
#if defined(SD_SDIO_CLOCK_BYPASS_DISABLE)
  sdio.Init.ClockBypass = SD_SDIO_CLOCK_BYPASS_DISABLE;
#endif
  sdio.Init.ClockDiv = currentSD.SD_CLK_DIV;

  HAL_StatusTypeDef halStatus = HAL_SD_Init(&sdio);
  if (halStatus != HAL_OK) {
    TRACE("HAL_SD_Init() status=%d", halStatus);
    /*!< CMD Response TimeOut (wait for CMDSENT flag) */
    return STA_NOINIT;
  }

  HAL_StatusTypeDef es = HAL_SD_GetCardInfo(&sdio, &cardInfo);
  if(es != HAL_OK) {
    return STA_NOINIT;
  }

  halStatus = HAL_SD_ConfigWideBusOperation(&sdio, SD_SDIO_BUS_WIDE_4B);
  if (halStatus != HAL_OK) {
    TRACE("HAL_SD_ConfigWideBusOperation() status=%d", halStatus);
  } else {
    TRACE("SD Bus width successfully set to 4 bits");
  }

  TRACE("SD card info:");
  TRACE("type: %u", (uint32_t)(cardInfo.CardType));
  TRACE("class: %u", (uint32_t)(cardInfo.Class));
  TRACE("block nbr size: %u", (uint32_t)(cardInfo.BlockNbr));
  TRACE("block size: %u", (uint32_t)(cardInfo.BlockSize));

  return RES_OK;
}

static DSTATUS sdio_initialize(BYTE lun)
{
  recoveryPending = false;
  recoveryCardChanged = false;
  const auto status = sdio_status(lun);
  if (status & STA_NODISK) return STA_NODISK | STA_NOINIT;
  if ((status & STA_NOINIT) && sdio.Instance) sdio_reset_controller();
#if defined(SD2_PRESENT_GPIO)
  /* Define active SD */
  // SD_SDIO2_ONLY: no internal SDMMC1 to fall back to, always use the reader
#if !defined(SD_SDIO2_ONLY)
  if (gpio_read(SD2_PRESENT_GPIO) == 0)
#endif
  {
    currentSD.periph = SDMMC2;
    currentSD.D0 = SD2_SDIO_PIN_D0;
    currentSD.AF_D0 = SD2_SDIO_AF_D0;
    currentSD.D1 = SD2_SDIO_PIN_D1;
    currentSD.AF_D1 = SD2_SDIO_AF_D1;
    currentSD.D2 = SD2_SDIO_PIN_D2;
    currentSD.AF_D2 = SD2_SDIO_AF_D2;
    currentSD.D3 = SD2_SDIO_PIN_D3;
    currentSD.AF_D3 = SD2_SDIO_AF_D3;
    currentSD.CMD = SD2_SDIO_PIN_CMD;
    currentSD.AF_CMD = SD2_SDIO_AF_CMD;
    currentSD.CLK = SD2_SDIO_PIN_CLK;
    currentSD.AF_CLK = SD2_SDIO_AF_CLK;
    currentSD.IRQn = SDMMC2_IRQn;
    currentSD.SD_CLK_DIV = SD2_SDIO_TRANSFER_CLK_DIV;
  }
#endif

  const auto result = sdio_initialize_card();
  if (result == RES_OK) mediaNeedsInit.store(false);
  return result;
}

// DMA scratch buffer used in case the input buffer is not aligned.
// On STM32H750 it also handles SDRAM-targeted reads: the SDMMC FIFO
// overruns when DMA writes directly to the comparatively slow SDRAM,
// so those reads are bounced through internal SRAM in 8 KB chunks.
#if defined(STM32H7)
#define SCRATCH_SECTORS 16
#else
#define SCRATCH_SECTORS 1
#endif
static uint8_t scratch[SCRATCH_SECTORS * BLOCK_SIZE] __DMA;

typedef enum
{
  SD_TRANSFER_OK  = 0,
  SD_TRANSFER_BUSY = 1,
  SD_TRANSFER_ERROR
} SDTransferState;

static SDTransferState sdio_check_card_state(uint32_t remainingMs)
{
#if defined(SDMMC1)
  // The HAL status command can wait for seconds inside a single poll.
  SDMMC_CmdInitTypeDef cmd = {};
  cmd.Argument = sdio.SdCard.RelCardAdd << 16U;
  cmd.CmdIndex = SDMMC_CMD_SEND_STATUS;
  cmd.Response = SDMMC_RESPONSE_SHORT;
  cmd.WaitForInterrupt = SDMMC_WAIT_NO;
  cmd.CPSM = SDMMC_CPSM_ENABLE;
  const uint32_t commandTimeout = remainingMs < 5 ? remainingMs : 5;
  if (SDMMC_SendCommand(sdio.Instance, &cmd) != HAL_OK ||
      SDMMC_GetCmdResp1(sdio.Instance, SDMMC_CMD_SEND_STATUS, commandTimeout) != 0)
    return SD_TRANSFER_ERROR;
  const auto cardstate = (SDMMC_GetResponse(sdio.Instance, SDMMC_RESP1) >> 9U) & 0x0FU;
#else
  (void)remainingMs;
  const auto cardstate = HAL_SD_GetCardState(&sdio);
#endif
  if (cardstate == HAL_SD_CARD_TRANSFER) return SD_TRANSFER_OK;
  if (cardstate == 0 || cardstate == HAL_SD_CARD_ERROR ||
      cardstate == HAL_SD_CARD_DISCONNECTED) return SD_TRANSFER_ERROR;
  return SD_TRANSFER_BUSY;
}

static DRESULT sdio_wait_ready()
{
  const uint32_t start = HAL_GetTick();
#if defined(FREE_RTOS) && defined(SDMMC1)
  const bool canBlock = sdio_can_block();
#endif
  for (;;) {
    const uint32_t elapsed = HAL_GetTick() - start;
    if (elapsed >= SD_TIMEOUT) return RES_ERROR;
    const auto state = sdio_check_card_state(SD_TIMEOUT - elapsed);
    if (state != SD_TRANSFER_BUSY) {
      return state == SD_TRANSFER_OK && HAL_GetTick() - start < SD_TIMEOUT
                 ? RES_OK : RES_ERROR;
    }
#if defined(FREE_RTOS) && defined(SDMMC1)
    if (canBlock) vTaskDelay(1);
#endif
  }
}

static DSTATUS sdio_status(BYTE lun)
{
  DSTATUS stat = RES_OK;

#if defined(SD_SDIO2_ONLY)
  // Single SDMMC2 reader: card-detect is just the present pin
  if (gpio_read(SD2_PRESENT_GPIO)) {
    stat |= STA_NODISK;
  }
#elif defined(SD2_PRESENT_GPIO)
  if (currentSD.periph == SDMMC2 && gpio_read(SD2_PRESENT_GPIO)) {
    stat |= STA_NODISK;
  }
#elif defined(SD_PRESENT_GPIO)
  if (gpio_read(SD_PRESENT_GPIO)) {
    stat |= STA_NODISK;
  }
#endif

  // FatFs must invalidate open handles and reread the volume after reinsertion.
  if (stat & STA_NODISK) mediaNeedsInit.store(true);
  if (mediaNeedsInit.load()) stat |= STA_NOINIT;
  return stat;
}

static void sdio_reset_controller()
{
#if defined(FREE_RTOS) && defined(SDMMC1)
  dmaTaskWaiting = false;
#endif
  NVIC_DisableIRQ(currentSD.IRQn);
#if defined(SDMMC1)
  // HAL_SD_Abort can wait for the card using the peripheral's data timeout.
  // Reset the integrated DMA so it cannot touch the caller's buffer again.
#if defined(SDMMC2)
  if (currentSD.periph == SDMMC2) {
    __HAL_RCC_SDMMC2_FORCE_RESET();
    __HAL_RCC_SDMMC2_RELEASE_RESET();
  } else
#endif
  {
    __HAL_RCC_SDMMC1_FORCE_RESET();
    __HAL_RCC_SDMMC1_RELEASE_RESET();
  }
  sdio.State = HAL_SD_STATE_RESET;
#else
  HAL_SD_Abort(&sdio);
  __HAL_RCC_SDIO_FORCE_RESET();
  __HAL_RCC_SDIO_RELEASE_RESET();
  sdio.State = HAL_SD_STATE_RESET;
#if defined(SD_SDIO_DMA)
  NVIC_ClearPendingIRQ(SD_SDIO_DMA_IRQn);
#endif
#endif
  __DSB();
  NVIC_ClearPendingIRQ(currentSD.IRQn);
}

static void sdio_cancel_dma()
{
  memcpy(recoveryCid, sdio.CID, sizeof(recoveryCid));
  recoveryPending = true;
  sdio_reset_controller();
}

static DRESULT sdio_prepare(BYTE lun)
{
  if (sdio_status(lun) & STA_NOINIT || recoveryCardChanged) return RES_NOTRDY;
  if (recoveryPending) {
    // Recover the active controller without switching slots under a mounted FS.
    if (sdio_initialize_card() != RES_OK) return RES_NOTRDY;
    recoveryPending = false;
    recoveryCardChanged = memcmp(recoveryCid, sdio.CID, sizeof(recoveryCid)) != 0;
    if (recoveryCardChanged) {
      mediaNeedsInit.store(true);
      return RES_NOTRDY;
    }
  }
  return sdio_wait_ready();
}

static DRESULT sdio_wait_dma(DmaResult expected)
{
  const uint32_t start = HAL_GetTick();
#if defined(FREE_RTOS) && defined(SDMMC1)
  if (dmaTaskWaiting) {
    if (dmaResult == DmaResult::Waiting)
      xSemaphoreTake(dmaDone, pdMS_TO_TICKS(SD_TIMEOUT));
    dmaTaskWaiting = false;
  } else
#endif
  {
    // USB callbacks and the bootloader cannot block on a task semaphore.
    while (dmaResult == DmaResult::Waiting && HAL_GetTick() - start < SD_TIMEOUT) {}
  }
  if (dmaResult == expected && HAL_GetTick() - start < SD_TIMEOUT) return RES_OK;
  sdio_cancel_dma();
  return RES_ERROR;
}

// Keep the SD command and response in one task slice. DMA completion and
// interrupts still run while task switches are suspended.
static HAL_StatusTypeDef sdio_start_read_dma(BYTE* buff, DWORD sector, UINT count)
{
#if !defined(BOOT)
  scheduler_suspend();
#endif
  HAL_StatusTypeDef result = HAL_SD_ReadBlocks_DMA(&sdio, buff, sector, count);
#if !defined(BOOT)
  scheduler_resume();
#endif
  return result;
}

static DRESULT _read_dma(BYTE* buff, DWORD sector, UINT count)
{
  sdio_dma_begin();
#if __CORTEX_M >= 0x07 && !defined(STM32H5)
  SCB_CleanInvalidateDCache_by_Addr(buff, count * 512);
#endif
  if (sdio_start_read_dma(buff, sector, count) != HAL_OK) {
    TRACE("SD ReadBlocks failed (s:%u/c:%u)", sector, (uint32_t)count);
    sdio_cancel_dma();
    return RES_ERROR;
  }
  return sdio_wait_dma(DmaResult::ReadDone);
}

static DRESULT sdio_read(BYTE lun, BYTE * buff, DWORD sector, UINT count)
{
  DRESULT res = RES_OK;

  res = sdio_prepare(lun);
  if (res != RES_OK) return res;

  if (!_IS_DMA_BUFFER(buff) || !_IS_ALIGNED(buff)) {
    while (count) {
      UINT chunk = (count > SCRATCH_SECTORS) ? SCRATCH_SECTORS : count;
      res = _read_dma(scratch, sector, chunk);
      if (res != RES_OK) break;
      memcpy(buff, scratch, chunk * BLOCK_SIZE);
      buff   += chunk * BLOCK_SIZE;
      sector += chunk;
      count  -= chunk;
      res = sdio_wait_ready();
      if (res != RES_OK) break;
    }
    return res;
  }

  res = _read_dma(buff, sector, count);
  if (res != RES_OK) return res;

  if (sdio_wait_ready() != RES_OK) {
    TRACE("SD getstatus timeout, s:%u c:%u", sector, (uint32_t)count);
    return RES_ERROR;
  }

  return RES_OK;
}

static DRESULT _write_dma(const BYTE *buff, DWORD sector, UINT count)
{
#if __CORTEX_M >= 0x07 && !defined(STM32H5)
  SCB_CleanDCache_by_Addr((void *)buff, count * 512);
#endif
  sdio_dma_begin();
  if (HAL_SD_WriteBlocks_DMA(&sdio, (uint8_t*)buff, sector, count) != HAL_OK) {
    sdio_cancel_dma();
    return RES_ERROR;
  }
  return sdio_wait_dma(DmaResult::WriteDone);
}

static DRESULT sdio_write(BYTE lun, const BYTE *buff, DWORD sector, UINT count)
{
  DRESULT res = RES_OK;

  res = sdio_prepare(lun);
  if (res != RES_OK) return res;

  if (!_IS_DMA_BUFFER(buff) || !_IS_ALIGNED(buff)) {
    while (count--) {
      memcpy(scratch, buff, BLOCK_SIZE);
      res = _write_dma((BYTE *)scratch, sector++, 1);
      if (res != RES_OK) break;
      buff += BLOCK_SIZE;

      if (sdio_wait_ready() != RES_OK) {
        return RES_ERROR;
      }
    }
    return res;
  }

  res = _write_dma(buff, sector, count);
  if (res != RES_OK) return res;

  if (sdio_wait_ready() != RES_OK) {
    TRACE("SD getstatus timeout, s:%u c: %u", sector, (uint32_t)count);
    return RES_ERROR;
  }

  return RES_OK;
}

static DRESULT sdio_get_sector_count(DWORD* sectors)
{
  HAL_SD_CardInfoTypeDef cardInfo;
  if(HAL_SD_GetCardInfo(&sdio, &cardInfo) != HAL_OK) {
    return RES_ERROR;
  }

  *sectors = cardInfo.LogBlockNbr;
  return RES_OK;
}

static DRESULT sdio_get_sector_size(DWORD* sector_size)
{
  HAL_SD_CardInfoTypeDef cardInfo;
  if(HAL_SD_GetCardInfo(&sdio, &cardInfo) != HAL_OK) {
    return RES_ERROR;
  }

  *sector_size = cardInfo.LogBlockSize;
  return RES_OK;
}

static DRESULT sdio_get_block_size(DWORD* block_size)
{
  DWORD sector_size;
  DRESULT res = sdio_get_sector_size(&sector_size);
  if (res == RES_OK) {
    *block_size = sector_size / BLOCK_SIZE;
  }
  return res;
}

DRESULT sdio_ioctl(BYTE lun, BYTE ctrl, void *buff)
{
  DRESULT res = RES_OK;
  switch (ctrl) {
    case GET_SECTOR_COUNT : /* Get number of sectors on the disk (DWORD) */
      res = sdio_get_sector_count((DWORD*)buff);
      break;

    case GET_SECTOR_SIZE :  /* Get R/W sector size (WORD) */
      res = sdio_get_sector_size((DWORD*)buff);
      break;

    case GET_BLOCK_SIZE :   /* Get erase block size in unit of sector (DWORD) */
      res = sdio_get_block_size((DWORD*)buff);
      break;

    case CTRL_SYNC:
      if (sdio_status(lun) & STA_NOINIT) return RES_NOTRDY;
      res = recoveryPending || recoveryCardChanged ? RES_ERROR : sdio_wait_ready();
      break;

    default:
      break;
  }

  return res;
}
const diskio_driver_t sdio_diskio_driver = {
  .initialize = sdio_initialize,
  .status = sdio_status,
  .read = sdio_read,
  .write = sdio_write,
  .ioctl = sdio_ioctl,
};
/**
* @brief Tx Transfer completed callbacks
* @param hsd: SD handle
* @retval None
*/

extern "C" void HAL_SD_ErrorCallback(SD_HandleTypeDef *hsd)
{
  UNUSED(hsd);
  sdio_dma_complete(DmaResult::Error);
}

extern "C" void HAL_SD_TxCpltCallback(SD_HandleTypeDef *hsd)
{
  UNUSED(hsd);
  sdio_dma_complete(DmaResult::WriteDone);
}

/**
* @brief Rx Transfer completed callbacks
* @param hsd: SD handle
* @retval None
*/

extern "C" void HAL_SD_RxCpltCallback(SD_HandleTypeDef *hsd)
{
  UNUSED(hsd);
  sdio_dma_complete(DmaResult::ReadDone);
}

#if defined(SDMMC1)
#if defined(SDMMC1)
extern "C" void SDMMC1_IRQHandler(void)
{
  DEBUG_INTERRUPT(INT_SDIO);
  HAL_SD_IRQHandler(&sdio);
}
#endif
#if defined(SDMMC2) && defined(SD2_PRESENT_GPIO)
extern "C" void SDMMC2_IRQHandler(void)
{
  DEBUG_INTERRUPT(INT_SDIO);
  HAL_SD_IRQHandler(&sdio);
}
#endif
#else
extern "C" void SD_SDIO_IRQHandler(void)
{
  DEBUG_INTERRUPT(INT_SDIO);
  HAL_SD_IRQHandler(&sdio);
}
#endif
#if defined(SD_SDIO_DMA)
extern "C" void SD_SDIO_DMA_IRQHANDLER(void)
{
  DEBUG_INTERRUPT(INT_SDIO_DMA);
  HAL_DMA_IRQHandler(&sdioTxDma);
}
#endif

#endif
