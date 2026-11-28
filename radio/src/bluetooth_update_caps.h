#pragma once
#include <stdint.h>
#include <string.h>

// Passive announcement only; never probe legacy CC2540 modules.
inline uint8_t bluetoothParseUpdateCaps(const char* line) {
  if (!line || strncmp(line, "OK+CAPS:1,", 10)) return 0;
  uint8_t caps = 0;
  const char* token = line + 10;
  while (*token) {
    size_t len = strcspn(token, ",");
    if (len == 11 && !strncmp(token, "UPDATE_WIFI", len)) caps |= 1;
    if (len == 10 && !strncmp(token, "UPDATE_BLE", len)) caps |= 2;
    if (len == 11 && !strncmp(token, "UPDATE_UART", len)) caps |= 4;
    if (len == 17 && !strncmp(token, "UPDATE_UART460800", len)) caps |= 8;
    if (len == 14 && !strncmp(token, "UPDATE_NRF_BLE", len)) caps |= 16;
    token += len;
    if (*token == ',') ++token;
  }
  return caps;
}

inline const char* bluetoothNordicDfuAddress(const char* line)
{
  static constexpr char prefix[] = "OK+UPDATE:NRFBLE,";
  if (!line || strncmp(line, prefix, sizeof(prefix) - 1)) return nullptr;
  const char* address = line + sizeof(prefix) - 1;
  if (strlen(address) != 12 ||
      strspn(address, "0123456789ABCDEF") != 12) return nullptr;
  return address;
}
