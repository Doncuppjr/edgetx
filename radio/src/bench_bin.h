#pragma once
#include <stdint.h>
#include "stm32_hal_ll.h"

#define BENCH_FILE "/FIRMWARE/BENCH.UPD"
constexpr uint32_t BIN_CHECK = 0x43484b31;
constexpr uint32_t BIN_WRITE = 0x57525431;
inline void benchUnlock()
{
  SET_BIT(RCC->APB1ENR, RCC_APB1ENR_PWREN);
  (void)RCC->APB1ENR;
  SET_BIT(PWR->CR, PWR_CR_DBP);
  (void)PWR->CR;
}
inline uint32_t benchCrc(uint32_t crc, const uint8_t* p, unsigned n)
{
  while (n--) {
    crc ^= *p++;
    for (int bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xedb88320u);
  }
  return crc;
}
