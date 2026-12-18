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

#include <stdint.h>
#include "popups.h"

#if defined(USB_SERIAL) && !defined(SIMU) && !defined(PCBX9E)
#define BLUETOOTH_USB_UPDATE
#endif


enum BluetoothStates {
#if defined(PCBX9E)
  BLUETOOTH_INIT,
  BLUETOOTH_WAIT_TTM,
  BLUETOOTH_WAIT_BAUDRATE_CHANGE,
#endif
  BLUETOOTH_STATE_OFF,
  BLUETOOTH_STATE_FACTORY_BAUDRATE_INIT,
  BLUETOOTH_STATE_BAUDRATE_SENT,
  BLUETOOTH_STATE_BAUDRATE_PROBE,
  BLUETOOTH_STATE_BAUDRATE_INIT,
  BLUETOOTH_STATE_NAME_SENT,
  BLUETOOTH_STATE_POWER_SENT,
  BLUETOOTH_STATE_ROLE_SENT,
  BLUETOOTH_STATE_IDLE,
  BLUETOOTH_STATE_DISCOVER_REQUESTED,
  BLUETOOTH_STATE_DISCOVER_SENT,
  BLUETOOTH_STATE_DISCOVER_START,
  BLUETOOTH_STATE_DISCOVER_END,
  BLUETOOTH_STATE_BIND_REQUESTED,
  BLUETOOTH_STATE_CONNECT_SENT,
  BLUETOOTH_STATE_CONNECTED,
  BLUETOOTH_STATE_DISCONNECTED,
  BLUETOOTH_STATE_CLEAR_REQUESTED,
  BLUETOOTH_STATE_FLASH_FIRMWARE,
  BLUETOOTH_STATE_OTA_WAIT_ACK,
  BLUETOOTH_STATE_USB_ACTIVE,
  BLUETOOTH_STATE_OTA_ACTIVE
};

#define LEN_BLUETOOTH_ADDR              16
#define MAX_BLUETOOTH_DISTANT_ADDR      6
#define BLUETOOTH_PACKET_SIZE           14
#define BLUETOOTH_LINE_LENGTH           64
#define BLUETOOTH_TRAINER_CHANNELS      8

#if defined(LOG_BLUETOOTH)
  #define BLUETOOTH_TRACE(...)  \
    f_printf(&g_bluetoothFile, __VA_ARGS__); \
    TRACE_NOCRLF(__VA_ARGS__);
#else
#if defined(DEBUG_BLUETOOTH)
  #define BLUETOOTH_TRACE(...)  TRACE_NOCRLF(__VA_ARGS__);
  #define BLUETOOTH_TRACE_TIMESTAMP(f_, ...)  debugPrintf((TRACE_TIME_FORMAT f_), TRACE_TIME_VALUE, ##__VA_ARGS__)
#if defined(DEBUG_BLUETOOTH_VERBOSE)
  #define BLUETOOTH_TRACE_VERBOSE(...) TRACE_NOCRLF(__VA_ARGS__);
#else
  #define BLUETOOTH_TRACE_VERBOSE(...)
#endif
#else
  #define BLUETOOTH_TRACE(...)
  #define BLUETOOTH_TIMESTAMP(f_, ...)
  #define BLUETOOTH_TRACE_VERBOSE(...)
#endif
#endif

struct TrainerDiagnostics {
    struct Record {
      uint32_t first;
      uint32_t second;
      uint32_t updated;
      uint8_t auxiliary;
      bool received;
    };
#if defined(UART4_POSE_AUDIO_BENCH)
    static constexpr unsigned RECORD_COUNT = 9;
#else
    static constexpr unsigned RECORD_COUNT = 6;
#endif
    Record records[RECORD_COUNT] = {};
    uint32_t frames = 0;
    uint32_t checksumErrors = 0;
    uint32_t lastFrame = 0;
};

#if defined(UART4_POSE_AUDIO_BENCH)
enum BluetoothInput : uint8_t {
    BT_INPUT_AUTO, BT_INPUT_TRAINER, BT_INPUT_TRACKER, BT_INPUT_TRACKER_AND_TRAINER
};
enum BluetoothUartBaud : uint8_t { BT_BAUD_AUTO, BT_BAUD_115200 };
#endif

class Bluetooth
{
  public:
#if defined(DEBUG_TRAINER_TIMING)
    static constexpr uint32_t LAT_RING_SIZE = 256;
    struct LatEvent {
      uint32_t timestampUs;
      uint16_t sequence;
      uint16_t reserved;
      uint32_t mixerWaitPlusOneUs;
    };
    LatEvent latRing[LAT_RING_SIZE] = {};
#if defined(UART4_POSE_AUDIO_BENCH)
    uint32_t poseShort = 0;
    uint32_t poseRange = 0;
    uint32_t poseCrc = 0;
    uint32_t poseDecoded = 0;
    uint8_t poseRxTrace[256] = {};
#endif
    volatile uint32_t latWriteCount = 0;
    static constexpr uint32_t MIXER_BIN_WIDTH_US = 10;
    static constexpr uint32_t MIXER_BIN_COUNT = 512;
    bool mixerProbeActive = false;
    uint32_t mixerProbeBins[MIXER_BIN_COUNT] = {};
    uint32_t mixerProbePasses = 0;
    uint32_t mixerProbePreviousUs = 0;
    uint32_t mixerProbeMinUs = 0;
    uint32_t mixerProbeMaxUs = 0;
    uint32_t mixerProbeFirstEvent = 0;
    uint32_t mixerProbeNextEvent = 0;
    void startMixerProbe();
    void recordMixerPass(uint32_t timestampUs);

    uint16_t latPrevious = 1500;
#endif
    TrainerDiagnostics trainerDiagnostics;
#if defined(PCBTX16SMK3) && defined(UART4_POSE_AUDIO_BENCH)
    bool headTrackingValid() const;
    int16_t headTrackingValue(unsigned axis) const { return headTrackingAxes[axis]; }
#endif
    void writeString(const char * str);
    char * readline(bool error_reset = true);
    void write(const uint8_t * data, uint8_t length);

    void forwardTelemetry(const uint8_t * packet);
    void wakeup();
#if !defined(PCBX9E)
    void receiveTrainerBeforeMixer();
#if defined(UART4_POSE_AUDIO_BENCH) && defined(BLUETOOTH) && !defined(SIMU)
    void sendRioAfterMixer();
#endif
#endif
    enum UpdateMethod : uint8_t { UPDATE_NONE=0, UPDATE_WIFI=1, UPDATE_BLE=2, UPDATE_UART=4, UPDATE_NRF_BLE=16 };
    void requestOta(UpdateMethod method=UPDATE_WIFI);
    uint8_t updateCapabilities = 0;
    UpdateMethod updateMethod = UPDATE_NONE;
    char updatePin[7] = {};
    char updateDfuAddress[13] = {};
    bool updateFailed = false;
    void cancelOta();
    void requestOtaCancel() { otaCancelRequested = true; }
    volatile bool otaCancelRequested = false;
    enum UsbPhase : uint8_t { USB_NONE, USB_WAITING, USB_RUNNING,
                              USB_RECOVERY, USB_RESTARTING, USB_RESTORED, USB_RESTART_FAILED };
    UsbPhase usbPhase = USB_NONE;
    bool usbHostSeen = false;
    bool usbRoleAckSeen = false;
    uint32_t usbTransferred = 0;

    bool otaRequested = false;
    uint32_t otaRequestTime = 0;
    const char * flashFirmware(const char * filename, ProgressHandler progressHandler);

    volatile uint8_t state;
    char localAddr[LEN_BLUETOOTH_ADDR+1];
    char distantAddr[LEN_BLUETOOTH_ADDR+1];

  protected:
    void pushByte(uint8_t byte);
    uint8_t read(uint8_t * data, uint8_t size, uint32_t timeout=1000/*ms*/);
    void appendTrainerByte(uint8_t data);
    void processTrainerFrame(const uint8_t * buffer);
    void recordTrainerFrame();
#if defined(UART4_POSE_AUDIO_BENCH)
    void processPoseFrame(const uint8_t* buffer);
    bool benchBaudAttempt = false;
    bool startupCapsQueried = false;
    uint32_t startupBaud = 0;
#if defined(PCBTX16SMK3)
    int16_t headTrackingAxes[3] = {};
    uint32_t headTrackingLastFrame = 0;
    bool headTrackingSeen = false;
#endif
#endif
    void processTrainerByte(uint8_t data);
    void sendTrainer();
    void receiveTrainer();

    uint8_t bootloaderChecksum(uint8_t command, const uint8_t * data, uint8_t size);
    void bootloaderSendCommand(uint8_t command, const void *data = nullptr, uint8_t size = 0);
    void bootloaderSendCommandResponse(uint8_t response);
    const char * bootloaderWaitCommandResponse(uint32_t timeout=1000/*ms*/);
    const char * bootloaderWaitResponseData(uint8_t *data, uint8_t size);
    const char * bootloaderSetAutoBaud();
    const char * bootloaderReadStatus(uint8_t &status);
    const char * bootloaderCheckStatus();
    const char * bootloaderSendData(const uint8_t * data, uint8_t size);
    const char * bootloaderEraseFlash(uint32_t start, uint32_t size);
    const char * bootloaderStartWriteFlash(uint32_t start, uint32_t size);
    const char * bootloaderWriteFlash(const uint8_t * data, uint32_t size);
    const char * doFlashFirmware(const char * filename, ProgressHandler progressHandler);

    uint8_t buffer[BLUETOOTH_LINE_LENGTH+1];
    uint8_t bufferIndex = 0;
    tmr10ms_t wakeupTime = 0;
    // Nonblocking, bounded AT initialization.
    tmr10ms_t initStateEntered = 0;
    uint8_t initObservedState = 0xff;
    uint8_t initAttemptCount = 0;
    bool initEverCompleted = false;
    // Separate guard against repeated late ERROR-triggered resets.
    bool postInitRecoveryUsed = false;
    bool initResetHold = false;
    bool initExhausted = false;
    bool initUserOffSeen = false;
    uint8_t activeBluetoothMode = 0xff;
#if defined(UART4_POSE_AUDIO_BENCH)
    uint8_t activeBluetoothBaud = BT_BAUD_AUTO;
    bool activeBluetoothCentral = false;
    bool activeBluetoothIndependent = false;
#endif
    uint8_t crc;
};

extern Bluetooth bluetooth;
