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

#include "hal/serial_driver.h"

// BT driver
#define BLUETOOTH_BOOTLOADER_BAUDRATE   230400
#define BLUETOOTH_DEFAULT_BAUDRATE      115200
#if defined(PCBX9E)
#define BLUETOOTH_FACTORY_BAUDRATE      9600
#else
#define BLUETOOTH_FACTORY_BAUDRATE      57600
#endif
#if defined(UART4_POSE_AUDIO_BENCH)
#define BT_TX_FIFO_SIZE    2048
void bluetoothPcmService();
bool bluetoothBenchAudioTrace(uint16_t sequence, uint32_t &captureUs, uint32_t &uartUs);
void bluetoothMirrorPcm(const int16_t* samples, uint16_t count);
enum class BluetoothAudioMode { Off, On, Auto };

void bluetoothBenchAudioEnable(BluetoothAudioMode mode);
void bluetoothBenchAudioReceiverReady(bool ready);
void bluetoothBenchSpeakerStatus(unsigned &mode, bool &ready, bool &off);
struct HeadphonesStatus {
  uint8_t flags;
  uint8_t address[6];
  uint8_t addressType;
  uint8_t volume;
  bool ready;
  bool speakerOff;
};
HeadphonesStatus bluetoothHeadphonesStatus();
void bluetoothHeadphonesWakeup();
void bluetoothHeadphonesProfileStatus(int& result, unsigned& stage, int& slot);
bool bluetoothHeadphonesCommand(unsigned command);
bool bluetoothHeadphonesVolume(unsigned volume);
bool bluetoothHeadphonesTestCue();
uint32_t bluetoothBenchAudioSent();
uint32_t bluetoothBenchAudioDropped();
void bluetoothBenchRxDiagnostics(uint32_t (&values)[4]);
bool bluetoothBenchRxFifo(bool enabled);
void bluetoothBenchAudioPacing(uint32_t (&result)[7]);
uint32_t bluetoothStartupBaudLimit();
uint32_t bluetoothBenchBaud();
#else
#define BT_TX_FIFO_SIZE    64
#endif
#define BT_RX_FIFO_SIZE    256

void bluetoothInit(uint32_t baudrate, bool enable);
void bluetoothWrite(const void* buffer, uint32_t length);
#if defined(INTERNAL_GPS) && defined(UART4_POSE_AUDIO_BENCH) && !defined(SIMU)
void bluetoothPrepareRioGps();
#endif
#if defined(UART4_POSE_AUDIO_BENCH) && defined(BLUETOOTH) && !defined(SIMU)
bool bluetoothRioMonitorWanted();
void bluetoothRioMonitorInit();
void bluetoothPrepareRioFlight();
void bluetoothObserveRioCrossfireGps(int32_t lat, int32_t lon, uint8_t satellites);
void bluetoothPrepareRioModel();
void bluetoothPrepareRioBrowse();
bool bluetoothTakeRioBrowseRequest(uint32_t& request);
bool bluetoothTakeRioInputEdit(uint8_t (&request)[7]);
bool bluetoothRioFreshFormat();
bool bluetoothTakeRioClock(uint8_t& token, uint32_t& received);
bool bluetoothQueueRioLive(const uint8_t (&packet)[20]);
bool bluetoothQueueRioBrowse(const uint8_t (&packet)[20]);
void bluetoothRioMonitorSet(bool enabled);
unsigned bluetoothRioMonitorRate();
bool bluetoothRioMonitorRateSet(unsigned hz);
uint32_t bluetoothRioMonitorSent();
bool bluetoothTryWriteRio(const char* frame, unsigned length);
#endif
int bluetoothRead(uint8_t* data);
uint8_t bluetoothIsWriting();
void bluetoothDisable();

#if defined(PCBX9LITES) || defined(PCBX7ACCESS)
  #define IS_BLUETOOTH_CHIP_PRESENT()     (true)
#elif defined(PCBX9LITE)
  #define IS_BLUETOOTH_CHIP_PRESENT()     (false)
#elif defined(BLUETOOTH_PROBE) && !defined(SIMU)
  extern volatile uint8_t btChipPresent;
  #define IS_BLUETOOTH_CHIP_PRESENT()     (btChipPresent)
#else
  #define IS_BLUETOOTH_CHIP_PRESENT()     (true)
#endif

#if defined(USB_SERIAL)
struct BluetoothUsbStats {
  uint32_t toModule, toHost, rxHighWater, txHighWater, usbPendingHighWater;
  uint32_t overruns, uartErrors, serviceGapMaxUs, hostQueueMaxUs, moduleQueueMaxUs;
};
bool bluetoothUsbStart(uint32_t dfuBaud = 115200);
void bluetoothUsbStop();
bool bluetoothUsbOpen();
bool bluetoothUsbSessionStarted();
bool bluetoothUsbRomRequested();
bool bluetoothUsbFinishRequested();
bool bluetoothUsbRecovery();
void bluetoothUsbSetRecovery();
BluetoothUsbStats bluetoothUsbStats();
#endif
