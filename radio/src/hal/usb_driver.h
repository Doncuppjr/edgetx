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

#pragma once

#include "hal/serial_port.h"
#include "definitions.h"

#include <stdbool.h>
#include <stdint.h>

// USB driver
enum usbMode {
  USB_UNSELECTED_MODE,
  USB_JOYSTICK_MODE,
  USB_MASS_STORAGE_MODE,
  USB_SERIAL_MODE,
  USB_DFU_MODE,
#if defined(USB_SERIAL)
  USB_MAX_MODE=USB_SERIAL_MODE,
#else
  USB_MAX_MODE=USB_MASS_STORAGE_MODE,
#endif
};

// Control line state bits
#define CTRL_LINE_STATE_DTR (1 << 0)
#define CTRL_LINE_STATE_RTS (1 << 1)

int  usbPlugged();
void usbInit();
void usbStart();
void usbStop();
#if ((((defined(PCBTX16SMK3) && defined(UART4_POSE_AUDIO_BENCH)) || defined(BENCH_TX15_UF2))) || defined(BENCH_NATIVE_BIN))
void usbDisconnectForReset();
#endif
bool usbStarted();
bool usbPluggedInStorageMode();
bool usbPluggedInJoystickMode();
bool usbPluggedInVCPMode();

EXTERN_C(int getSelectedUsbMode());
void setSelectedUsbMode(int mode);

// USB CDC
uint32_t usbSerialFreeSpace();
uint32_t usbSerialDroppedCount();
void usbSerialSetLowLatency(bool enable);
// Number of times the host dropped DTR (closed the port), sent a break
uint32_t usbSerialHangupCount();
uint32_t usbSerialBreakCount();
extern const etx_serial_port_t UsbSerialPort;

// USB HID
#if defined(USBJ_EX)
void usbJoystickRestart();
#endif
void usbJoystickUpdate();

// USB DFU
int usbRegisterDFUMedia(const void* dfu_media);

// Exclusive CDC maintenance owner. Ordinary CLI callbacks remain installed,
// but are bypassed until End. OUT is NAKed while its packet is being drained.
void usbSerialMaintenanceBegin(void (*poll)());
void usbSerialMaintenanceEnd();
bool usbSerialMaintenanceOpen();
bool usbSerialMaintenanceRts();
uint32_t usbSerialMaintenanceConnectionEpoch();
bool usbSerialMaintenanceConfigured();
bool usbSerialMaintenancePeek(uint8_t* byte);
void usbSerialMaintenanceConsume();
bool usbSerialMaintenanceWrite(uint8_t byte);
// Called only after queued IN bytes have completed on USB. Discard cancels it.
void usbSerialMaintenanceFlush(void (*complete)());
void usbSerialMaintenanceDiscard();
uint32_t usbSerialMaintenancePending();

uint32_t usbSerialMaintenanceAgeCycles();
