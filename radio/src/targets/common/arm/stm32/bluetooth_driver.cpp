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

#include "bluetooth_driver.h"
#include "hal/gpio.h"

#include "stm32_hal_ll.h"
#include "stm32_gpio.h"
#include "stm32_serial_driver.h"

#include "board.h"
#include "debug.h"
#include "timers_driver.h"

#define BT_USART_IRQ_PRIORITY 6

static const stm32_usart_t btUSART = {
  .USARTx = BT_USART,
  .txGPIO = BT_TX_GPIO,
  .rxGPIO = BT_RX_GPIO,
  .IRQn = BT_USART_IRQn,
  .IRQ_Prio = BT_USART_IRQ_PRIORITY,
  .txDMA = nullptr,
  .txDMA_Stream = 0,
  .txDMA_Channel = 0,
  .rxDMA = nullptr,
  .rxDMA_Stream = 0,
  .rxDMA_Channel = 0,
};

DEFINE_STM32_SERIAL_PORT(BTModule, btUSART, BT_RX_FIFO_SIZE, BT_TX_FIFO_SIZE);

#if defined(BLUETOOTH_PROBE)
volatile uint8_t btChipPresent = 0;
#endif

// A passive 4096-byte-event circular log, no USB I/O in the UART path.
// Sequence numbers let CLI detect when older data was overwritten.
static constexpr uint32_t kBtTraceEntries = 4096;
static BluetoothTraceRecord btTrace[kBtTraceEntries];
static volatile uint32_t btTraceCount = 0;
static inline void btTraceAppend(uint8_t direction, uint8_t b)
{
  uint32_t seq = btTraceCount;
  btTrace[seq % kBtTraceEntries] = { (uint32_t)get_tmr10ms(), direction, b };
  btTraceCount = seq + 1;
}
uint32_t bluetoothTraceCount() { return btTraceCount; }
uint32_t bluetoothTraceGet(uint32_t sequence, BluetoothTraceRecord* out)
{
  uint32_t count = btTraceCount;
  if (!out || sequence >= count || count - sequence > kBtTraceEntries) return 0;
  *out = btTrace[sequence % kBtTraceEntries];
  return 1;
}
void bluetoothTraceClear() { btTraceCount = 0; }
void* _bt_usart_ctx = nullptr;

void bluetoothInit(uint32_t baudrate, bool enable)
{
#if defined(BT_EN_GPIO)
  gpio_init(BT_EN_GPIO, GPIO_OUT, GPIO_PIN_SPEED_LOW);
#endif
#if defined(BT_PWR_GPIO)
  gpio_init(BT_PWR_GPIO, GPIO_OUT, GPIO_PIN_SPEED_LOW);
#endif

  etx_serial_init cfg = {
    .baudrate = baudrate,
    .encoding = ETX_Encoding_8N1,
    .direction = ETX_Dir_TX_RX,
    .polarity = ETX_Pol_Normal,
  };

  if (!_bt_usart_ctx) {
    auto hw_def = REF_STM32_SERIAL_PORT(BTModule);
    _bt_usart_ctx = STM32SerialDriver.init(hw_def, &cfg);
  } else {
    STM32SerialDriver.setBaudrate(_bt_usart_ctx, baudrate);
  }

#if defined(BT_EN_GPIO)
  gpio_write(BT_EN_GPIO, !enable);
#endif
#if defined(BT_PWR_GPIO)
  gpio_set(BT_PWR_GPIO);
#endif
}

void bluetoothDisable()
{
#if defined(BT_EN_GPIO)
  // Set the inactive level BEFORE switching to output mode. On an MCU-only
  // reboot the pin may still be an input; merely writing ODR is not enough
  // to reset an already powered Bluetooth module.
  gpio_set(BT_EN_GPIO);
  gpio_init(BT_EN_GPIO, GPIO_OUT, GPIO_PIN_SPEED_LOW);
#endif
#if defined(BT_PWR_GPIO)
  gpio_clear(BT_PWR_GPIO);
#endif
  if (_bt_usart_ctx) {
    STM32SerialDriver.deinit(_bt_usart_ctx);
    _bt_usart_ctx = nullptr;
  }
}

void bluetoothWrite(const void* buffer, uint32_t len)
{
  if (!_bt_usart_ctx) return;
  const uint8_t* p = (const uint8_t*)buffer;
  for (uint32_t i = 0; i < len; ++i) btTraceAppend(1, p[i]);
  STM32SerialDriver.sendBuffer(_bt_usart_ctx, p, len);
}

int bluetoothRead(uint8_t* data)
{
  if (!_bt_usart_ctx) return 0;
  int n = STM32SerialDriver.getByte(_bt_usart_ctx, data);
  if (n > 0) btTraceAppend(0, *data);
  return n;
}

uint8_t bluetoothIsWriting(void)
{
  if (!_bt_usart_ctx)
    return false;

  return !STM32SerialDriver.txCompleted(_bt_usart_ctx);
}
