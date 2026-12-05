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

#include <stdio.h>
#include "edgetx.h"
#include "hal/bluetooth_usb_handshake.h"
#include "io/frsky_firmware_update.h"
#include "bluetooth_driver.h"
#include "bluetooth_update_caps.h"
#include "os/sleep.h"
#include "trainer.h"
#if defined(BLUETOOTH_USB_UPDATE)
#include "hal/usb_driver.h"
#include "serial.h"
#endif

#if defined(LOG_BLUETOOTH)
extern FIL g_bluetoothFile;
#endif

#if defined(PCBX9E)
#define BLUETOOTH_COMMAND_NAME         "TTM:REN-"
#define BLUETOOTH_ANSWER_NAME          "TTM:REN"
#define BLUETOOTH_COMMAND_BAUD_115200  "TTM:BPS-115200"
#else
#define BLUETOOTH_COMMAND_NAME         "AT+NAME"
#define BLUETOOTH_ANSWER_NAME          "OK+"
#define BLUETOOTH_COMMAND_BAUD_115200  "AT+BAUD115200"
#endif

#if defined(_MSC_VER)
  #define SWAP32(val)      (_byteswap_ulong(val))
#elif defined(__GNUC__ )
  #define SWAP32(val)      (__builtin_bswap32(val))
#endif

Bluetooth bluetooth;

void Bluetooth::write(const uint8_t * data, uint8_t length)
{
  BLUETOOTH_TRACE_VERBOSE("BT>");
  for (int i = 0; i < length; i++) {
    BLUETOOTH_TRACE_VERBOSE(" %02X", data[i]);
  }
  BLUETOOTH_TRACE_VERBOSE(CRLF);
  bluetoothWrite(data, length);
}

static const char _bt_crlf[] = "\r\n";

void Bluetooth::writeString(const char * str)
{
  BLUETOOTH_TRACE("BT> %s" CRLF, str);
  bluetoothWrite(str, strlen(str));
  bluetoothWrite(_bt_crlf, sizeof(_bt_crlf) - 1);
}

char * Bluetooth::readline(bool error_reset)
{
  uint8_t byte;

  while (true) {
    if (!bluetoothRead(&byte)) {
#if defined(PCBX9E)
      // X9E BT module can get unresponsive
      BLUETOOTH_TRACE("NO RESPONSE FROM BT MODULE" CRLF);
#endif
      return nullptr;
    }

    BLUETOOTH_TRACE_VERBOSE("%02X ", byte);

#if 0
    if (error_reset && byte == 'R' && bufferIndex == 4 && memcmp(buffer, "ERRO", 4)) {
#if defined(PCBX9E)  // X9E enter BT reset loop if following code is implemented
      BLUETOOTH_TRACE("BT Error..." CRLF);
#else
      BLUETOOTH_TRACE("BT Reset..." CRLF);
      bufferIndex = 0;
      bluetoothDisable();
      state = BLUETOOTH_STATE_OFF;
      wakeupTime = get_tmr10ms() + 100; /* 1s */
#endif
      return nullptr;
    }
    else
#endif

    if (byte == '\n') {
      if (bufferIndex > 2 && buffer[bufferIndex-1] == '\r') {
        buffer[bufferIndex-1] = '\0';
        bufferIndex = 0;
        BLUETOOTH_TRACE("BT< %s" CRLF, buffer);
        if (error_reset && !strcmp((char *)buffer, "ERROR")) {
#if defined(PCBX9E) // X9E enter BT reset loop if following code is implemented
          BLUETOOTH_TRACE("BT Error..." CRLF);
#else
          BLUETOOTH_TRACE("BT Reset..." CRLF);
          // A successful AT role handshake grants ONE subsequent ERROR
          // recovery per enabled session; ignore repeated late errors.
          // This guard does not limit ordinary connection/disconnection.
          if (initEverCompleted) {
            if (postInitRecoveryUsed) return nullptr;
            initAttemptCount = 0;
            postInitRecoveryUsed = true;
          }
          bluetoothDisable();
          state = BLUETOOTH_STATE_OFF;
          wakeupTime = get_tmr10ms() + 100; /* 1s */
#endif
          return nullptr;
        }
        else {
          if (!memcmp(buffer, "Central:", 8))
            strcpy(localAddr, (char *) buffer + 8);
          else if (!memcmp(buffer, "Peripheral:", 11))
            strcpy(localAddr, (char *) buffer + 11);
          return (char *) buffer;
        }
      }
      else {
        bufferIndex = 0;
      }
    }
    else {
      buffer[bufferIndex++] = byte;
      bufferIndex &= (BLUETOOTH_LINE_LENGTH-1);
    }
  }
}

void Bluetooth::processTrainerFrame(const uint8_t * buffer)
{
  for (uint8_t channel=0, i=1; channel<BLUETOOTH_TRAINER_CHANNELS; channel+=2, i+=3) {
    // +-500 != 512, but close enough.
    trainerInput[channel] = buffer[i] + ((buffer[i+1] & 0xf0) << 4) - 1500;
    trainerInput[channel+1] = ((buffer[i+1] & 0x0f) << 4) + ((buffer[i+2] & 0xf0) >> 4) + ((buffer[i+2] & 0x0f) << 8) - 1500;
  }

  recordTrainerFrame();
}

#if defined(UART4_POSE_AUDIO_BENCH)
void Bluetooth::processPoseFrame(const uint8_t* buffer)
{
  int16_t channels[3];
  for (unsigned axis = 0; axis < 3; ++axis) {
    const int16_t angle = uint16_t(buffer[2 + 2 * axis]) |
                          (uint16_t(buffer[3 + 2 * axis]) << 8);
    if (angle < -18000 || angle > 18000) {
#if defined(DEBUG_TRAINER_TIMING)
      ++poseRange;
      if (buffer[8]) poseRxTrace[buffer[8]] |= 8;
#endif
      return;
    }
    channels[axis] = (1500 * 18000 + int32_t(angle) * 512) / 18000 - 1500;
  }
  for (unsigned axis = 0; axis < 3; ++axis) trainerInput[axis] = channels[axis];
  for (unsigned channel = 3; channel < BLUETOOTH_TRAINER_CHANNELS; ++channel)
    trainerInput[channel] = 0;
#if defined(DEBUG_TRAINER_TIMING)
  ++poseDecoded;
  if (buffer[8]) {
    poseRxTrace[buffer[8]] |= 1;
    trainerInput[7] = 1000 + buffer[8] - 1500;
  }
#endif
  recordTrainerFrame();
}
#endif

void Bluetooth::recordTrainerFrame()
{
  trainerResetTimer();
  const uint32_t now = get_tmr10ms();
  if (now - trainerDiagnostics.lastFrame > 100) {
    for (auto& record : trainerDiagnostics.records)
      record.received = false;
  }
  trainerDiagnostics.lastFrame = now;
  ++trainerDiagnostics.frames;
#if defined(DEBUG_TRAINER_TIMING)
  const uint16_t ch8 = uint16_t(int(trainerInput[7]) + 1500);
  if (ch8 >= 1001 && ch8 <= 1255 && ch8 != latPrevious) {
    const uint32_t write = latWriteCount;
    latRing[write % LAT_RING_SIZE] = {timersGetUsTick(), uint16_t(ch8-1000), 0, 0};
    latWriteCount = write + 1;
  }
  latPrevious = ch8;
#endif
}

#if defined(DEBUG_TRAINER_TIMING)
void Bluetooth::startMixerProbe()
{
  mixerProbeActive = false;
  memset(mixerProbeBins, 0, sizeof(mixerProbeBins));
  mixerProbePasses = 0;
  mixerProbeMinUs = 0;
  mixerProbeMaxUs = 0;
  mixerProbeFirstEvent = latWriteCount;
  mixerProbeNextEvent = mixerProbeFirstEvent;
  mixerProbeActive = true;
}

void Bluetooth::recordMixerPass(uint32_t timestampUs)
{
  if (mixerProbePasses++ != 0) {
    const uint32_t period = timestampUs - mixerProbePreviousUs;
    const uint32_t bin = std::min(period / MIXER_BIN_WIDTH_US, MIXER_BIN_COUNT - 1);
    mixerProbeBins[bin]++;
    if (mixerProbeMinUs == 0 || period < mixerProbeMinUs) mixerProbeMinUs = period;
    if (period > mixerProbeMaxUs) mixerProbeMaxUs = period;
  }
  mixerProbePreviousUs = timestampUs;
  const uint32_t count = latWriteCount;
  if (count - mixerProbeNextEvent > LAT_RING_SIZE)
    mixerProbeNextEvent = count - LAT_RING_SIZE;
  for (; mixerProbeNextEvent != count; ++mixerProbeNextEvent) {
    auto& event = latRing[mixerProbeNextEvent % LAT_RING_SIZE];
    event.mixerWaitPlusOneUs = timestampUs - event.timestampUs + 1;
  }
}

#endif

void Bluetooth::appendTrainerByte(uint8_t data)
{
  if (bufferIndex < BLUETOOTH_LINE_LENGTH) {
    buffer[bufferIndex++] = data;
    // we check for "DisConnected", but the first byte could be altered (if received in state STATE_DATA_XOR)
    if (data == '\n') {
      if (bufferIndex >= 13) {      
        if (!strncmp((char *)&buffer[bufferIndex-13], "isConnected", 11)) {
          BLUETOOTH_TRACE("BT< DisConnected" CRLF);
          state = BLUETOOTH_STATE_DISCONNECTED;
          bufferIndex = 0;
          wakeupTime += 200; // 1s
        }
      }
    }
  }
}

void Bluetooth::processTrainerByte(uint8_t data)
{
  static uint8_t dataState = STATE_DATA_IDLE;

#if defined(UART4_POSE_AUDIO_BENCH) && defined(DEBUG_TRAINER_TIMING)
  if (data == START_STOP &&
      (dataState == STATE_DATA_IN_FRAME || dataState == STATE_DATA_XOR) &&
      bufferIndex >= 2 && bufferIndex < BLUETOOTH_PACKET_SIZE &&
      buffer[0] == 0x92 && buffer[1] == 1) {
    ++poseShort;
    if (bufferIndex >= 9 && buffer[8]) poseRxTrace[buffer[8]] |= 2;
  }
#endif

  switch (dataState) {
    case STATE_DATA_START:
      if (data == START_STOP) {
        dataState = STATE_DATA_IN_FRAME;
        bufferIndex = 0;
      }
      else {
        appendTrainerByte(data);
      }
      break;

    case STATE_DATA_IN_FRAME:
      if (data == BYTE_STUFF) {
        dataState = STATE_DATA_XOR; // XOR next byte
      }
      else if (data == START_STOP) {
        dataState = STATE_DATA_IN_FRAME;
        bufferIndex = 0;
      }
      else {
        appendTrainerByte(data);
      }
      break;

    case STATE_DATA_XOR:
      switch (data) {
        case BYTE_STUFF ^ STUFF_MASK:
        case START_STOP ^ STUFF_MASK:
          // Expected content, save the data
          appendTrainerByte(data ^ STUFF_MASK);
          dataState = STATE_DATA_IN_FRAME;
          break;
        case START_STOP:  // Illegal situation, as we have START_STOP, try to start from the beginning
          bufferIndex = 0;
          dataState = STATE_DATA_IN_FRAME;
          break;
        default:  
          // Illegal situation, start looking for a new START_STOP byte
          dataState = STATE_DATA_START;
          break;
      }
      break;

    case STATE_DATA_IDLE:
      if (data == START_STOP) {
        bufferIndex = 0;
        dataState = STATE_DATA_START;
      }
      else {
        appendTrainerByte(data);
      }
      break;
  }

  if (bufferIndex >= BLUETOOTH_PACKET_SIZE) {
    uint8_t crc = 0x00;
    for (int i = 0; i < BLUETOOTH_PACKET_SIZE - 1; i++) {
      crc ^= buffer[i];
    }
    if (crc == buffer[BLUETOOTH_PACKET_SIZE - 1]) {
      if (buffer[0] == TRAINER_FRAME) {
#if defined(UART4_POSE_AUDIO_BENCH)
        if (g_eeGeneral.bluetoothInput != BT_INPUT_TRACKER)
#endif
          processTrainerFrame(buffer);
#if defined(UART4_POSE_AUDIO_BENCH)
      } else if (buffer[0] == 0x92 && buffer[1] == 1 &&
                 g_eeGeneral.bluetoothInput != BT_INPUT_TRAINER) {
        processPoseFrame(buffer);
#endif
      } else if (buffer[0] == 0x91 && buffer[1] == 1 &&
                 buffer[2] < TrainerDiagnostics::RECORD_COUNT) {
        const auto read32 = [](const uint8_t* bytes) {
          return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) |
                 (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
        };
        trainerDiagnostics.records[buffer[2]] = {
            read32(buffer + 3), read32(buffer + 7), get_tmr10ms(), buffer[11], true};
#if defined(UART4_POSE_AUDIO_BENCH)
        if (buffer[2] == 7)
          bluetoothBenchAudioReceiverReady((buffer[11] & 0x81) == 0x81);
#endif
      }
    } else {
      ++trainerDiagnostics.checksumErrors;
#if defined(UART4_POSE_AUDIO_BENCH) && defined(DEBUG_TRAINER_TIMING)
      if (buffer[0] == 0x92 && buffer[1] == 1) {
        ++poseCrc;
        if (buffer[8]) poseRxTrace[buffer[8]] |= 4;
      }
#endif
    }
    dataState = STATE_DATA_IDLE;
  }
}

void Bluetooth::pushByte(uint8_t byte)
{
  crc ^= byte;
  if (byte == START_STOP || byte == BYTE_STUFF) {
    buffer[bufferIndex++] = BYTE_STUFF;
    byte ^= STUFF_MASK;
  }
  buffer[bufferIndex++] = byte;
}

void Bluetooth::sendTrainer()
{
  int16_t PPM_range = g_model.extendedLimits ? 640*2 : 512*2;

  int firstCh = g_model.trainerData.channelsStart;
  int lastCh = firstCh + BLUETOOTH_TRAINER_CHANNELS;

  uint8_t * cur = buffer;
  bufferIndex = 0;
  crc = 0x00;

  buffer[bufferIndex++] = START_STOP; // start byte
  pushByte(TRAINER_FRAME);
  for (int channel=firstCh; channel<lastCh; channel+=2, cur+=3) {
    uint16_t channelValue1 = PPM_CH_CENTER(channel) + limit((int16_t)-PPM_range, channelOutputs[channel], (int16_t)PPM_range) / 2;
    uint16_t channelValue2 = PPM_CH_CENTER(channel+1) + limit((int16_t)-PPM_range, channelOutputs[channel+1], (int16_t)PPM_range) / 2;
    pushByte(channelValue1 & 0x00ff);
    pushByte(((channelValue1 & 0x0f00) >> 4) + ((channelValue2 & 0x00f0) >> 4));
    pushByte(((channelValue2 & 0x000f) << 4) + ((channelValue2 & 0x0f00) >> 8));
  }
  pushByte(crc);
  buffer[bufferIndex++] = START_STOP; // end byte

  write(buffer, bufferIndex);

  // If not in verbose mode output one buffer per line
  #if defined(DEBUG_BLUETOOTH) && !defined(DEBUG_BLUETOOTH_VERBOSE)
    BLUETOOTH_TRACE_TIMESTAMP();
    for(int i=0; i < bufferIndex; i++) {
      BLUETOOTH_TRACE(" %02X", buffer[i]);
    }
    BLUETOOTH_TRACE(CRLF);
  #endif

  bufferIndex = 0;
}

void Bluetooth::forwardTelemetry(const uint8_t * packet)
{
  // Do not interleave live Telemetry with AT negotiation or module updating.
  if (otaRequested || state == BLUETOOTH_STATE_OTA_WAIT_ACK ||
      state == BLUETOOTH_STATE_OTA_ACTIVE ||
      state == BLUETOOTH_STATE_USB_ACTIVE || usbPhase == USB_RESTARTING ||
      usbPhase == USB_RESTART_FAILED) return;
  crc = 0x00;

  buffer[bufferIndex++] = START_STOP; // start byte
  for (uint8_t i=0; i<sizeof(SportTelemetryPacket); i++) {
    pushByte(packet[i]);
  }
  pushByte(crc);
  buffer[bufferIndex++] = START_STOP; // end byte

  if (bufferIndex >= 2*FRSKY_SPORT_PACKET_SIZE) {
    write(buffer, bufferIndex);
    bufferIndex = 0;
  }

  // If not in verbose mode output one buffer per line
  #if defined(DEBUG_BLUETOOTH) && !defined(DEBUG_BLUETOOTH_VERBOSE)
    BLUETOOTH_TRACE_TIMESTAMP();
    for(int i=0; i < bufferIndex; i++) {
      BLUETOOTH_TRACE(" %02X", buffer[i]);
    }
    BLUETOOTH_TRACE(CRLF);
  #endif
}

void Bluetooth::receiveTrainer()
{
  uint8_t byte;

  while (true) {
    if (!bluetoothRead(&byte)) {
      return;
    }

#if defined(DEBUG_BLUETOOTH)
    static uint8_t lastb=0;
    BLUETOOTH_TRACE("%02X ", byte);
    if(byte == START_STOP && lastb != START_STOP) {
      BLUETOOTH_TRACE(CRLF);
      BLUETOOTH_TRACE_TIMESTAMP();
    }
    lastb = byte;
#endif

    processTrainerByte(byte);
  }
}

#if defined(PCBX9E)
void Bluetooth::wakeup(void)
{
#if !defined(SIMU)
  if (!g_eeGeneral.bluetoothMode) {
    if (state != BLUETOOTH_INIT) {
      bluetoothDisable();
      state = BLUETOOTH_INIT;
    }
  }
  else {
    static tmr10ms_t waitEnd = 0;
    if (state != BLUETOOTH_STATE_IDLE) {
      if (state == BLUETOOTH_INIT) {
        bluetoothInit(BLUETOOTH_DEFAULT_BAUDRATE, true);
        char command[32];
        char * cur = strAppend(command, BLUETOOTH_COMMAND_NAME);
        uint8_t len = ZLEN(g_eeGeneral.bluetoothName);
        if (len > 0) {
          for (int i = 0; i < len; i++) {
            *cur++ = char2lower(g_eeGeneral.bluetoothName[i]);
          }
          *cur = '\0';
        }
        else {
          cur = strAppend(cur, FLAVOUR);
        }
        writeString(command);
        state = BLUETOOTH_WAIT_TTM;
        waitEnd = get_tmr10ms() + 25; // 250ms
      }
      else if (state == BLUETOOTH_WAIT_TTM) {
        if (get_tmr10ms() > waitEnd) {
          char * line = readline();
          if (strncmp(line, "OK+", 3)) {
            state = BLUETOOTH_STATE_IDLE;
          }
          else {
            updateCapabilities = 0;
    bluetoothInit(BLUETOOTH_FACTORY_BAUDRATE, true);
            writeString("TTM:BPS-115200");
            state = BLUETOOTH_WAIT_BAUDRATE_CHANGE;
            waitEnd = get_tmr10ms() + 250; // 2.5s
          }
        }
      }
      else if (state == BLUETOOTH_WAIT_BAUDRATE_CHANGE) {
        if (get_tmr10ms() > waitEnd) {
          state = BLUETOOTH_INIT;
        }
      }
    }
    else if (IS_BLUETOOTH_TRAINER()){
      state = BLUETOOTH_STATE_CONNECTED;
      sendTrainer();
    }
  }
#endif
}
#else // PCBX9E
// Startup-only limits. Four attempts per initialization, then remain
// quiescent until an explicit user mode transition or bounded recovery.
// All timings in 10ms ticks, no blocking sleep/poll.
static constexpr tmr10ms_t BT_INIT_RESET_HOLD = 15; // 150ms
static constexpr tmr10ms_t BT_INIT_STAGE_TIMEOUT = 400; // 4 seconds
static constexpr uint8_t BT_INIT_MAX_ATTEMPTS = 4;

void Bluetooth::requestOta(UpdateMethod method)
{
  if (state == BLUETOOTH_STATE_USB_ACTIVE) return;
  if (g_eeGeneral.bluetoothMode == BLUETOOTH_OFF) return;
  // Generic AT+OTA extension; complete normal AT setup first, before
  // the module enters a binary streaming Trainer or Telemetry role.
  if (!(updateCapabilities & method)) return;
  otaCancelRequested = false;
  updateMethod = method;
  usbPhase = USB_NONE;
#if defined(BLUETOOTH_USB_UPDATE)
  if (method == UPDATE_UART) {
    // Physical menu selection authorizes this session and selects CDC;
    // this does not depend on CLI being present.
    // Preserve an existing CDC connection: restarting it unnecessarily
    // disconnects the host and races its re-enumeration. If switching away
    // from another USB class, stop it once and let handleUsbConnection()
    // perform serialInit()/usbStart() on the normal USB task path.
    if (usbStarted() && getSelectedUsbMode() != USB_SERIAL_MODE)
      usbStop();
    setSelectedUsbMode(USB_SERIAL_MODE);
  }
#endif
  updatePin[0] = 0;
  updateDfuAddress[0] = 0;
  updateFailed = false;
  otaRequested = true;
  initAttemptCount = 0;
  initExhausted = false;
  initEverCompleted = false;
  postInitRecoveryUsed = false;
  initUserOffSeen = false;
  initObservedState = 0xff;
  bluetoothDisable();
  initResetHold = true;
  state = BLUETOOTH_STATE_OFF;
  wakeupTime = get_tmr10ms() + BT_INIT_RESET_HOLD;
}

void Bluetooth::cancelOta()
{
#if defined(BLUETOOTH_USB_UPDATE)
  if (state == BLUETOOTH_STATE_USB_ACTIVE) {
    if (bluetoothUsbRomRequested() && !bluetoothUsbFinishRequested()) {
      // PH11 cannot reset a chip executing ROM. Preserve a retry route;
      // never feed normal AT initialization into a bootloader.
      bluetoothUsbSetRecovery(); usbPhase = USB_RECOVERY; return;
    }
    bluetoothUsbStop();
    usbPhase = USB_NONE;
  }
#endif
  if (!otaRequested &&
      state != BLUETOOTH_STATE_OTA_WAIT_ACK &&
      state != BLUETOOTH_STATE_OTA_ACTIVE &&
      state != BLUETOOTH_STATE_USB_ACTIVE) return;

  otaRequested = false;
  updatePin[0] = 0;
  updateDfuAddress[0] = 0;
  updateMethod = UPDATE_NONE;
  // Pulse the existing module enable line (TX15 PH11) to request exit.
  bluetoothDisable();
  state = BLUETOOTH_STATE_OFF;
  initResetHold = true;
  initUserOffSeen = false;
  initAttemptCount = 0;
  initExhausted = false;
  initEverCompleted = false;
  postInitRecoveryUsed = false;
  initObservedState = 0xff;
  // Allow adapters time to restart before beginning the UART handshake.
  // 1.8s HIGH exceeds ANCHOR's debounce and stays below its 2.5s sleep limit.
  wakeupTime = get_tmr10ms() + 180;
}

void Bluetooth::receiveTrainerBeforeMixer()
{
  if (state == BLUETOOTH_STATE_CONNECTED &&
      g_eeGeneral.bluetoothMode == BLUETOOTH_TRAINER &&
      g_model.trainerData.mode == TRAINER_MODE_MASTER_BLUETOOTH &&
      !otaRequested && !otaCancelRequested && !bluetoothIsWriting()) {
    receiveTrainer();
  }
}

void Bluetooth::wakeup()
{
  // GUI dismissal must not wait for UART shutdown or the module reset hold.
  if (otaCancelRequested) {
    otaCancelRequested = false;
#if defined(BLUETOOTH_USB_UPDATE)
    bool completing = state == BLUETOOTH_STATE_USB_ACTIVE &&
                      bluetoothUsbFinishRequested();
    if (!completing)
#endif
      cancelOta();
  }
#if defined(BLUETOOTH_USB_UPDATE)
  if (state == BLUETOOTH_STATE_USB_ACTIVE) {
    // handleUsbConnection resets this on cable removal. Keep retries in CDC,
    // even if the user's normal USB default is joystick or mass storage.
    if (!usbStarted()) setSelectedUsbMode(USB_SERIAL_MODE);
    auto now = get_tmr10ms();
    auto stats = bluetoothUsbStats();
    uint32_t total = stats.toHost + stats.toModule;
    if (total != usbTransferred) { usbTransferred = total; otaRequestTime = now; }
    if (bluetoothUsbFinishRequested()) {
      // Host has verified flash contents and requested the module's software
      // restart. Success is not displayed until the normal AT role handshake.
      cancelOta();
      updateMethod = UPDATE_UART; usbPhase = USB_RESTARTING;
      otaRequestTime = now;
      return;
    }
    bool open = bluetoothUsbOpen();
    if (bluetoothUsbSessionStarted()) usbHostSeen = true;
    if (bluetoothUsbRecovery() ||
        (bluetoothUsbRomRequested() &&
         (tmr10ms_t)(now - otaRequestTime) >= 30000)) {
      bluetoothUsbSetRecovery(); usbPhase = USB_RECOVERY;
    } else if (!bluetoothUsbRomRequested() &&
               ((usbHostSeen && !open) ||
                g_eeGeneral.bluetoothMode == BLUETOOTH_OFF ||
                (tmr10ms_t)(now - otaRequestTime) >= 12000)) {
      cancelOta();
    } else {
      usbPhase = bluetoothUsbRomRequested() ? USB_RUNNING : USB_WAITING;
    }
    return;
  }
#endif
  if (usbPhase == USB_RESTARTING &&
      bluetoothUsbRestartTimedOut<tmr10ms_t>(
          get_tmr10ms(),otaRequestTime,initExhausted))
    usbPhase = USB_RESTART_FAILED;

  if (state != BLUETOOTH_STATE_OFF) {
    if (bluetoothIsWriting()) {
      return;
    }
  }

  tmr10ms_t now = get_tmr10ms();

  // Switching Bluetooth OFF is an explicit user rearm. A missing module
  // must not cause repeated module resets or UART traffic while flying.
#if defined(UART4_POSE_AUDIO_BENCH)
  const uint8_t selectedMode = serialBluetoothPort() < 0 ?
      uint8_t(BLUETOOTH_OFF) : g_eeGeneral.bluetoothMode;
  const bool central = selectedMode == BLUETOOTH_TRAINER &&
                       g_model.trainerData.mode != TRAINER_MODE_SLAVE_BLUETOOTH;
  const bool configChanged = activeBluetoothBaud != g_eeGeneral.bluetoothBaudrate ||
                             activeBluetoothCentral != central;
  activeBluetoothBaud = g_eeGeneral.bluetoothBaudrate;
  activeBluetoothCentral = central;
#else
  const uint8_t selectedMode = g_eeGeneral.bluetoothMode;
  const bool configChanged = false;
#endif
  const bool enabledByUser = selectedMode != BLUETOOTH_OFF;
  // Changing between active roles requires a fresh AT+ROLE handshake;
  // otherwise EdgeTX updates its UI while the module stays in its old role.
  const bool roleChangedWhileOn =
      activeBluetoothMode != 0xff &&
      activeBluetoothMode != BLUETOOTH_OFF &&
      enabledByUser && (activeBluetoothMode != selectedMode || configChanged);
  activeBluetoothMode = selectedMode;
  if (roleChangedWhileOn) {
    bluetoothDisable();
    state = BLUETOOTH_STATE_OFF;
    initUserOffSeen = true;
    initAttemptCount = 0;
    initExhausted = false;
    initEverCompleted = false;
    postInitRecoveryUsed = false;
    initResetHold = false;
    initObservedState = 0xff;
    wakeupTime = now + BT_INIT_RESET_HOLD;
    return;
  }
  if (!enabledByUser) {
    updateCapabilities = 0;
    updatePin[0] = 0;
    updateDfuAddress[0] = 0;
    otaRequested = false;
    if (state != BLUETOOTH_STATE_OFF || initResetHold || initExhausted) {
      bluetoothDisable();
      state = BLUETOOTH_STATE_OFF;
    }
    initUserOffSeen = true;
    initAttemptCount = 0;
    initExhausted = false;
    initEverCompleted = false;
    postInitRecoveryUsed = false;
    initResetHold = false;
    initObservedState = 0xff;
    wakeupTime = now + 10;
    return;
  }
  // A real OFF->ON transition restores the startup attempt budget.
  if (initUserOffSeen) {
    initUserOffSeen = false;
    initAttemptCount = 0;
    initExhausted = false;
    initEverCompleted = false;
    postInitRecoveryUsed = false;
    initResetHold = false;
    initObservedState = 0xff;
  }
  if (initExhausted) return;
  if (now < wakeupTime) return;

  wakeupTime = now + 5; /* 50ms default */

  if (state == BLUETOOTH_STATE_FLASH_FIRMWARE) {
    return;
  }
  // After acknowledgement leave the module powered for Wi-Fi OTA.
  // Switching Bluetooth Off explicitly exits the special radio state.
  if (state == BLUETOOTH_STATE_OTA_ACTIVE) {
    if (g_eeGeneral.bluetoothMode != BLUETOOTH_OFF) return;
    otaRequested = false;
    bluetoothDisable();
    state = BLUETOOTH_STATE_OFF;
    return;
  }
  if (state == BLUETOOTH_STATE_OTA_WAIT_ACK) {
    if (g_eeGeneral.bluetoothMode == BLUETOOTH_OFF) {
      otaRequested = false;
      bluetoothDisable();
      state = BLUETOOTH_STATE_OFF;
      return;
    }
    char * line = readline(false);
#if defined(BLUETOOTH_USB_UPDATE)
    if (updateMethod == UPDATE_UART && line &&
        !strcmp(line, (updateCapabilities & 8) ? "OK+UPDATE:UART,460800" : "OK+UPDATE:UART")) {
      if (bluetoothUsbStart((updateCapabilities & 8) ? 460800 : 115200)) {
        otaRequested = false; state = BLUETOOTH_STATE_USB_ACTIVE;
        usbPhase = USB_WAITING; usbHostSeen = false; usbTransferred = 0;
        otaRequestTime = now; return;
      }
      updateFailed = true; cancelOta(); return;
    }
#endif
    if (updateMethod == UPDATE_NRF_BLE) {
      if (const char* address = bluetoothNordicDfuAddress(line)) {
        memcpy(updateDfuAddress, address, sizeof(updateDfuAddress));
        otaRequested = false;
        state = BLUETOOTH_STATE_OTA_ACTIVE;
        return;
      }
    }
    const char *prefix = updateMethod == UPDATE_BLE ? "OK+UPDATE:BLE," : "OK+UPDATE:WIFI,";
    const size_t prefixLen = strlen(prefix);
    bool validPin = (updateMethod == UPDATE_BLE || updateMethod == UPDATE_WIFI) &&
                    line && !strncmp(line,prefix,prefixLen) &&
                    strlen(line+prefixLen)==6 &&
                    strspn(line+prefixLen,"0123456789")==6;
    if (validPin) {
      memcpy(updatePin,line+prefixLen,7);
      otaRequested = false;
      state = BLUETOOTH_STATE_OTA_ACTIVE;
    } else if ((line && !strcmp(line, "ERROR")) ||
               (tmr10ms_t)(now - otaRequestTime) >= 300) {
      updateFailed = true;
      // Unsupported module or no response: fall back to ordinary startup.
      otaRequested = false;
      bluetoothDisable();
      state = BLUETOOTH_STATE_OFF;
      wakeupTime = now + 15;
    }
    return;
  }

  // Only the initial AT configuration is subject to this watchdog.
  // Discovery, pairing, and a connected trainer are never retried here.
  const bool initializing = state >= BLUETOOTH_STATE_FACTORY_BAUDRATE_INIT &&
                            state <= BLUETOOTH_STATE_ROLE_SENT;
  if (initializing) {
    if (initObservedState != state) {
      initObservedState = state;
      initStateEntered = now;
    } else if ((tmr10ms_t)(now - initStateEntered) >= BT_INIT_STAGE_TIMEOUT) {
      if (otaRequested) {
        updateFailed = true; cancelOta(); return;
      }
      bluetoothDisable();
      state = BLUETOOTH_STATE_OFF;
      initObservedState = 0xff;
      if (initAttemptCount >= BT_INIT_MAX_ATTEMPTS) {
        initExhausted = true;
        return;
      }
      // Hold the module disabled before the next, and final, attempt.
      initResetHold = true;
      wakeupTime = now + BT_INIT_RESET_HOLD;
      return;
    }
  } else {
    initObservedState = 0xff;
  }

#if defined(BT_PWR_GPIO)
  if (g_eeGeneral.bluetoothMode == BLUETOOTH_OFF) {
    bluetoothDisable();
    state = BLUETOOTH_STATE_OFF;
    wakeupTime = now + 10; /* 100ms */
    return;
  }
#endif

#if defined(UART4_POSE_AUDIO_BENCH)
  // AUX ownership and module power are radio settings. The model still
  // controls whether received trainer data is consumed by the mixer.
  if (!enabledByUser) {
#else
  if (g_eeGeneral.bluetoothMode == BLUETOOTH_OFF ||
      (g_eeGeneral.bluetoothMode == BLUETOOTH_TRAINER &&
       !IS_BLUETOOTH_TRAINER() && !otaRequested)) {
#endif

    if (state != BLUETOOTH_STATE_OFF) {
      bluetoothDisable();
      state = BLUETOOTH_STATE_OFF;
    }
    wakeupTime = now + 10; /* 100ms */
  }
  else if (state == BLUETOOTH_STATE_OFF) {
    // Even after an MCU-only reboot, establish a real GPIO OFF interval.
    // bluetoothDisable() drives BT_EN_GPIO inactive on radios with that pin.
    if (!initResetHold) {
      bluetoothDisable();
      initResetHold = true;
      wakeupTime = now + BT_INIT_RESET_HOLD;
      return;
    }
    initResetHold = false;
    if (initAttemptCount >= BT_INIT_MAX_ATTEMPTS) {
      initExhausted = true;
      return;
    }
    ++initAttemptCount;
    bluetoothInit(BLUETOOTH_FACTORY_BAUDRATE, true);
    state = BLUETOOTH_STATE_FACTORY_BAUDRATE_INIT;
#if defined(UART4_POSE_AUDIO_BENCH)
    benchBaudAttempt = !otaRequested &&
                       g_eeGeneral.bluetoothBaudrate != BT_BAUD_115200 &&
                       initAttemptCount <= 2 && central;
    // Allow Anchor to boot after its enable signal or AUX power is switched on.
    wakeupTime = now + 50; // 500 ms
    return;
#endif
  }

  if (state == BLUETOOTH_STATE_FACTORY_BAUDRATE_INIT) {
#if defined(UART4_POSE_AUDIO_BENCH)
    writeString(benchBaudAttempt ? "AT+BAUD1M" : "AT+BAUD4");
#else
    writeString("AT+BAUD4");
#endif
    state = BLUETOOTH_STATE_BAUDRATE_SENT;
    wakeupTime = now + 10; /* 100ms */
  }
  else if (state == BLUETOOTH_STATE_BAUDRATE_SENT) {
#if defined(UART4_POSE_AUDIO_BENCH)
    bluetoothInit(benchBaudAttempt ? 1000000 : BLUETOOTH_DEFAULT_BAUDRATE, true);
#else
    bluetoothInit(BLUETOOTH_DEFAULT_BAUDRATE, true);
#endif
    state = BLUETOOTH_STATE_BAUDRATE_INIT;
    readline(false);
    wakeupTime = now + 10; /* 100ms */
  }
  else if (state == BLUETOOTH_STATE_CONNECTED) {
    // The mixer drains master trainer data immediately before calculations.
    if (g_eeGeneral.bluetoothMode != BLUETOOTH_TRAINER ||
        g_model.trainerData.mode != TRAINER_MODE_MASTER_BLUETOOTH) {
      if (g_eeGeneral.bluetoothMode == BLUETOOTH_TRAINER && g_model.trainerData.mode == TRAINER_MODE_SLAVE_BLUETOOTH) {
        sendTrainer();
        wakeupTime = now + 2; /* 20ms */
      }
      char * line = readline(); // also processes legacy ERROR recovery
      // The Telemetry peripheral does not initiate its own reconnect.
      // Return to IDLE so the next client's Connected: message is accepted.
      if (g_eeGeneral.bluetoothMode == BLUETOOTH_TELEMETRY &&
          line != nullptr && !strcmp(line, "DisConnected")) {
        state = BLUETOOTH_STATE_IDLE;
      }
    }
  }
  else {
    char * line = readline();
    // NAME can leave a Central: line queued ahead of the TXPW reply.
    // Accept passive capabilities during ROLE_SENT too; regular legacy
    // initialization need not wait for an extension it never announces.
    if ((state == BLUETOOTH_STATE_POWER_SENT || state == BLUETOOTH_STATE_ROLE_SENT) &&
        line && !strncmp(line, "OK+CAPS:1,", 10)) {
      updateCapabilities = bluetoothParseUpdateCaps(line);
#if !defined(BLUETOOTH_USB_UPDATE)
      updateCapabilities &= ~UPDATE_UART;
#endif
      return;
    }
    if (state == BLUETOOTH_STATE_BAUDRATE_INIT) {
      char command[32];
      char * cur = strAppend(command, BLUETOOTH_COMMAND_NAME);
      uint8_t len = ZLEN(g_eeGeneral.bluetoothName);
      if (len > 0) {
        for (int i = 0; i < len; i++) {
          *cur++ = char2lower(g_eeGeneral.bluetoothName[i]);
        }
        *cur = '\0';
      }
      else {
        cur = strAppend(cur, FLAVOUR);
      }
      writeString(command);
      state = BLUETOOTH_STATE_NAME_SENT;
    } else if (state == BLUETOOTH_STATE_NAME_SENT && (line != nullptr) &&
               (!strncmp(line, "OK+", 3) || !strncmp(line, "Central:", 8) ||
                !strncmp(line, "Peripheral:", 11))) {
      // Each handshake must discover capabilities anew; a legacy module
      // (or downgraded firmware) must not inherit a previous announcement.
      updateCapabilities = 0;
      writeString("AT+TXPW2");
      state = BLUETOOTH_STATE_POWER_SENT;
    } else if (state == BLUETOOTH_STATE_POWER_SENT &&
               (line != nullptr) &&
               (!strncmp(line, "Central:", 8) ||
                !strncmp(line, "Peripheral:", 11))) {
      if (otaRequested) {
        if (!(updateCapabilities & updateMethod)) {
          // This can be NAME's stale Central:. Await the fresh TXPW
          // announcement/identity; the initialization watchdog bounds a
          // legacy/unsupported module without sending any update command.
          return;
        }
        writeString(updateMethod == UPDATE_UART ? ((updateCapabilities & 8) ? "AT+UPDATE=UART,460800" : "AT+UPDATE=UART") :
                    updateMethod == UPDATE_NRF_BLE ? "AT+UPDATE=NRFBLE" :
                    updateMethod == UPDATE_BLE ? "AT+UPDATE=BLE" : "AT+UPDATE=WIFI");
        otaRequestTime = now;
        state = BLUETOOTH_STATE_OTA_WAIT_ACK;
      } else {
#if defined(UART4_POSE_AUDIO_BENCH)
        if (central)
#else
        if (g_eeGeneral.bluetoothMode == BLUETOOTH_TRAINER &&
            g_model.trainerData.mode == TRAINER_MODE_MASTER_BLUETOOTH)
#endif
          writeString("AT+ROLE1");
        else
          writeString("AT+ROLE0");
        usbRoleAckSeen = false;
        state = BLUETOOTH_STATE_ROLE_SENT;
      }
    } else if (state == BLUETOOTH_STATE_ROLE_SENT && line &&
               !strncmp(line, "OK+Role:", 8)) {
      usbRoleAckSeen = true;
    } else if (state == BLUETOOTH_STATE_ROLE_SENT &&
               (line != nullptr) &&
               (!strncmp(line, "Central:", 8) ||
                !strncmp(line, "Peripheral:", 11))) {
      if ((usbPhase == USB_RESTARTING || usbPhase == USB_RESTART_FAILED) &&
          !usbRoleAckSeen) return;
      state = BLUETOOTH_STATE_IDLE;
      if (usbPhase == USB_RESTARTING || usbPhase == USB_RESTART_FAILED)
        usbPhase = USB_RESTORED;
      // Successful AT role setup closes the startup retry window. Keep
      // postInitRecoveryUsed independent, so a late ERROR cannot trigger
      // an unlimited number of additional startup sequences.
      initAttemptCount = 0;
      initExhausted = false;
      initEverCompleted = true;
    } else if (state == BLUETOOTH_STATE_DISCOVER_REQUESTED) {
      writeString("AT+DISC?");
      state = BLUETOOTH_STATE_DISCOVER_SENT;
    } else if (state == BLUETOOTH_STATE_DISCOVER_SENT &&
               (line != nullptr) &&
               !strcmp(line, "OK+DISCS")) {
      state = BLUETOOTH_STATE_DISCOVER_START;
    } else if (state == BLUETOOTH_STATE_DISCOVER_START &&
               (line != nullptr) &&
               !strncmp(line, "OK+DISC:", 8)) {
      if (strlen(line) < 8 + LEN_BLUETOOTH_ADDR &&
          reusableBuffer.moduleSetup.bt.devicesCount <
              MAX_BLUETOOTH_DISTANT_ADDR) {
        strncpy(reusableBuffer.moduleSetup.bt
                    .devices[reusableBuffer.moduleSetup.bt.devicesCount],
                &line[8], LEN_BLUETOOTH_ADDR);
        ++reusableBuffer.moduleSetup.bt.devicesCount;
      }
    }
#if defined(PCBHORUS)
    else if (state == BLUETOOTH_STATE_DISCOVER_START &&
             (line != nullptr) && !strcmp(line, "OK+DISCE")) {
      state = BLUETOOTH_STATE_DISCOVER_END;
    }
#endif
    else if (state == BLUETOOTH_STATE_CLEAR_REQUESTED) {
      char command[] = "AT+CLEAR";
      writeString(command);
      state = BLUETOOTH_STATE_IDLE;
    } else if (state == BLUETOOTH_STATE_BIND_REQUESTED) {
      char command[32];
      strAppend(strAppend(command, "AT+CON"), distantAddr);
      writeString(command);
      state = BLUETOOTH_STATE_CONNECT_SENT;
    } else if ((state == BLUETOOTH_STATE_IDLE ||
                state == BLUETOOTH_STATE_DISCONNECTED ||
                state == BLUETOOTH_STATE_CONNECT_SENT) &&
               (line != nullptr) && !strncmp(line, "Connected:", 10)) {
      strcpy(distantAddr, &line[10]); // TODO quick & dirty
      state = BLUETOOTH_STATE_CONNECTED;
      // A confirmed BLE link is another definitive success condition.
      // Do not reset the one-time post-init recovery budget here.
      initAttemptCount = 0;
      initExhausted = false;
      if (g_model.trainerData.mode == TRAINER_MODE_SLAVE_BLUETOOTH) {
        wakeupTime += 500; // it seems a 5s delay is needed before sending the 1st frame
      }
    } else if (state == BLUETOOTH_STATE_DISCONNECTED && !line) {
      char command[32];
      strAppend(strAppend(command, "AT+CON"), distantAddr);
      writeString(command);
      wakeupTime = now + 200; /* 2s */
    }
  }
}
#endif

uint8_t Bluetooth::bootloaderChecksum(uint8_t command, const uint8_t * data, uint8_t size)
{
  uint8_t sum = command;
  for (uint8_t i = 0; i < size; i++) {
    sum += data[i];
  }
  return sum;
}

uint8_t Bluetooth::read(uint8_t * data, uint8_t size, uint32_t timeout)
{
  watchdogSuspend(timeout / 10);

  uint8_t len = 0;
  while (len < size) {
    uint32_t elapsed = 0;
    uint8_t byte;
    while (!bluetoothRead(&byte)) {
      if (elapsed++ >= timeout) {
        return len;
      }
      sleep_ms(1);
    }
    data[len++] = byte;
  }
  return len;
}

#define BLUETOOTH_ACK   0xCC
#define BLUETOOTH_NACK  0x33

const char * Bluetooth::bootloaderWaitCommandResponse(uint32_t timeout)
{
  uint8_t response[2];
  if (read(response, sizeof(response), timeout) != sizeof(response)) {
    return "Bluetooth timeout";
  }

  if (response[0] != 0x00) {
    return "Bluetooth error";
  }

  if (response[1] == BLUETOOTH_ACK || response[1] == BLUETOOTH_NACK) {
    return nullptr;
  }

  return "Bluetooth error";
}

const char * Bluetooth::bootloaderWaitResponseData(uint8_t *data, uint8_t size)
{
  uint8_t header[2];
  if (read(header, 2) != 2) {
    return "Bluetooth timeout";
  }

  uint8_t len = header[0] - 2;
  uint8_t checksum = header[1];

  if (len > size) {
    return "Bluetooth error";
  }

  if (read(data, len) != len) {
    return "Bluetooth timeout";
  }

  if (bootloaderChecksum(0, data, len) != checksum) {
    return "Bluetooth CRC error";
  }

  return nullptr;
}

const char * Bluetooth::bootloaderSetAutoBaud()
{
  uint8_t packet[2] = {
    0x55,
    0x55
  };
  write(packet, sizeof(packet));
  return bootloaderWaitCommandResponse();
}

void Bluetooth::bootloaderSendCommand(uint8_t command, const void *data, uint8_t size)
{
  uint8_t packet[3] = {
    uint8_t(3 + size),
    bootloaderChecksum(command, (uint8_t *) data, size),
    command
  };
  write(packet, sizeof(packet));
  if (size > 0) {
    write((uint8_t *)data, size);
  }
}

void Bluetooth::bootloaderSendCommandResponse(uint8_t response)
{
  uint8_t packet[2] = {
    0x00,
    response
  };
  write(packet, sizeof(packet));
}

enum {
  CMD_DOWNLOAD = 0x21,
  CMD_GET_STATUS = 0x23,
  CMD_SEND_DATA = 0x24,
  CMD_SECTOR_ERASE = 0x26,
  CMD_GET_CHIP_ID = 0x28,
};

enum {
  CMD_RET_SUCCESS = 0x40,
};

constexpr uint32_t CC26XX_BOOTLOADER_SIZE = 0x00001000;
constexpr uint32_t CC26XX_FIRMWARE_BASE = CC26XX_BOOTLOADER_SIZE;

constexpr uint32_t CC26XX_PAGE_ERASE_SIZE = 0x1000;
constexpr uint32_t CC26XX_MAX_BYTES_PER_TRANSFER = 252;

const char * Bluetooth::bootloaderSendData(const uint8_t * data, uint8_t size)
{
  bootloaderSendCommand(CMD_SEND_DATA, data, size);
  return bootloaderWaitCommandResponse();
}

const char * Bluetooth::bootloaderReadStatus(uint8_t &status)
{
  bootloaderSendCommand(CMD_GET_STATUS);
  const char * result = bootloaderWaitCommandResponse();
  if (result)
    return result;
  result = bootloaderWaitResponseData(&status, 1);
  bootloaderSendCommandResponse(result == nullptr ? BLUETOOTH_ACK : BLUETOOTH_NACK);
  return result;
}

const char * Bluetooth::bootloaderCheckStatus()
{
  uint8_t status;
  const char * result = bootloaderReadStatus(status);
  if (result)
    return result;
  if (status != CMD_RET_SUCCESS)
    return "Wrong status";
  return nullptr;
}

const char * Bluetooth::bootloaderEraseFlash(uint32_t start, uint32_t size)
{
  uint32_t address = start;
  uint32_t end = start + size;
  while (address < end) {
    uint32_t addressBigEndian = SWAP32(address);
    bootloaderSendCommand(CMD_SECTOR_ERASE, &addressBigEndian, sizeof(addressBigEndian));
    const char * result = bootloaderWaitCommandResponse();
    if (result)
      return result;
    result = bootloaderCheckStatus();
    if (result)
      return result;
    address += CC26XX_PAGE_ERASE_SIZE;
  }
  return nullptr;
}

const char * Bluetooth::bootloaderStartWriteFlash(uint32_t start, uint32_t size)
{
  uint32_t cmdArgs[2] = {
    SWAP32(start),
    SWAP32(size),
  };
  bootloaderSendCommand(CMD_DOWNLOAD, cmdArgs, sizeof(cmdArgs));
  const char * result = bootloaderWaitCommandResponse();
  if (result)
    return result;
  result = bootloaderCheckStatus();
  if (result)
    return result;
  return result;
}

const char * Bluetooth::bootloaderWriteFlash(const uint8_t * data, uint32_t size)
{
  while (size > 0) {
    uint32_t len = min<uint32_t>(size, CC26XX_MAX_BYTES_PER_TRANSFER);
    const char * result = bootloaderSendData(data, len);
    if (result)
      return result;
    result = bootloaderCheckStatus();
    if (result)
      return result;
    data += len;
    size -= len;
  }
  return nullptr;
}

const char * Bluetooth::doFlashFirmware(const char * filename, ProgressHandler progressHandler)
{
  const char * result;
  FIL file;
  uint8_t buffer[CC26XX_MAX_BYTES_PER_TRANSFER * 4];
  UINT count;

  // Dummy command
  bootloaderSendCommand(0);
  result = bootloaderWaitCommandResponse(0);
  if (result)
    result = bootloaderSetAutoBaud();
  if (result)
    return result;

  // Get chip ID
  bootloaderSendCommand(CMD_GET_CHIP_ID);
  result = bootloaderWaitCommandResponse();
  if (result)
    return result;
  uint8_t id[4];
  result = bootloaderWaitResponseData(id, 4);
  bootloaderSendCommandResponse(result == nullptr ? BLUETOOTH_ACK : BLUETOOTH_NACK);

  if (f_open(&file, filename, FA_READ) != FR_OK) {
    return "Error opening file";
  }

  FrSkyFirmwareInformation * information = (FrSkyFirmwareInformation *)buffer;
  if (f_read(&file, buffer, sizeof(FrSkyFirmwareInformation), &count) != FR_OK || count != sizeof(FrSkyFirmwareInformation)) {
    f_close(&file);
    return "Format error";
  }

  progressHandler(getBasename(filename), STR_FLASH_ERASE, 0, 0);

  result = bootloaderEraseFlash(CC26XX_FIRMWARE_BASE, information->size);
  if (result) {
    f_close(&file);
    return result;
  }

  uint32_t size = information->size;
  progressHandler(getBasename(filename), STR_FLASH_WRITE, 0, size);

  result = bootloaderStartWriteFlash(CC26XX_FIRMWARE_BASE, size);
  if (result)
    return result;

  uint32_t done = 0;
  while (1) {
    progressHandler(getBasename(filename), STR_FLASH_WRITE, done, size);
    if (f_read(&file, buffer, min<uint32_t>(sizeof(buffer), size - done), &count) != FR_OK) {
      f_close(&file);
      return "Error reading file";
    }
    result = bootloaderWriteFlash(buffer, count);
    if (result)
      return result;
    done += count;
    if (done >= size) {
      f_close(&file);
      return nullptr;
    }
  }
}

const char * Bluetooth::flashFirmware(const char * filename, ProgressHandler progressHandler)
{
#if defined(UART4_POSE_AUDIO_BENCH)
  if (serialBluetoothPort() != SP_AUX3)
    return "This update requires the AUX3 module-enable pin";
#endif
  if (otaRequested || state == BLUETOOTH_STATE_USB_ACTIVE ||
      state == BLUETOOTH_STATE_OTA_WAIT_ACK || state == BLUETOOTH_STATE_OTA_ACTIVE)
    return "Bluetooth UART owned by maintenance";
  progressHandler(getBasename(filename), STR_MODULE_RESET, 0, 0);

  state = BLUETOOTH_STATE_FLASH_FIRMWARE;

  pulsesStop();

  bluetoothInit(BLUETOOTH_BOOTLOADER_BAUDRATE, true); // normal mode
  watchdogSuspend(500 /*5s*/);
  sleep_ms(1000);

  bluetoothInit(BLUETOOTH_BOOTLOADER_BAUDRATE, false); // bootloader mode
  watchdogSuspend(500 /*5s*/);
  sleep_ms(1000);

  const char * result = doFlashFirmware(filename, progressHandler);

  AUDIO_PLAY(AU_SPECIAL_SOUND_BEEP1 );
  BACKLIGHT_ENABLE();

  if (result) {
    POPUP_WARNING(STR_FIRMWARE_UPDATE_ERROR, result);
  }
  else {
    POPUP_INFORMATION(STR_FIRMWARE_UPDATE_SUCCESS);
  }

  progressHandler(getBasename(filename), STR_MODULE_RESET, 0, 0);

  /* wait 1s off */
  watchdogSuspend(500 /*5s*/);
  sleep_ms(1000);

  state = BLUETOOTH_STATE_OFF;
  pulsesStart();

  return result;
}
