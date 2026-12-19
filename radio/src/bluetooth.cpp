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
#if defined(INTERNAL_GPS) && defined(UART4_POSE_AUDIO_BENCH) && !defined(SIMU)
#include "gps_ubx.h"
#endif
#if defined(UART4_POSE_AUDIO_BENCH) && defined(BLUETOOTH) && !defined(SIMU)
#include <atomic>
#include <algorithm>
#include "os/time.h"
#include "os/timer.h"
#include "pulses/modules_helpers.h"
#endif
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

#if defined(UART4_POSE_AUDIO_BENCH) && defined(BLUETOOTH) && !defined(SIMU)
static std::atomic<uint32_t> rioMonitorLease{0};
static std::atomic<uint32_t> ueMonitorLease{0};

static bool receiveRioMonitorRequest(const uint8_t* line, unsigned length)
{
  if (length != 5 || (line[4] != '0' && line[4] != '1')) return false;
  auto* lease = !memcmp(line, "RIO:", 4) ? &rioMonitorLease :
                !memcmp(line, "UEC:", 4) ? &ueMonitorLease : nullptr;
  if (!lease) return false;
  // Leases expire even if Anchor loses power before it can stop the stream.
  lease->store(line[4] == '1' ? time_get_ms() + 3000 : 0, std::memory_order_relaxed);
  return true;
}

static std::atomic<uint32_t> rioBrowseRequest{0};
static std::atomic<uint32_t> rioFreshLease{0};
static uint32_t rioClockReceive = 0;
static std::atomic<unsigned> rioClockPending{0};

bool bluetoothRioFreshFormat()
{
  const auto expires = rioFreshLease.load(std::memory_order_relaxed);
  return expires && int32_t(expires - time_get_ms()) > 0;
}

bool bluetoothTakeRioClock(uint8_t& token, uint32_t& received)
{
  const auto pending = rioClockPending.load(std::memory_order_acquire);
  if (!pending) return false;
  token = pending - 1;
  received = rioClockReceive;
  rioClockPending.store(0, std::memory_order_release);
  return true;
}

// Single producer (UART parser), single consumer (menus task).
static uint8_t rioInputEdit[7];
static std::atomic<bool> rioInputEditReady{false};

static bool receiveRioInputEdit(const uint8_t* line, unsigned length)
{
  if (length != 11 || line[0] != 'E') return false;
  static constexpr char alphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  uint8_t request[7];
  uint32_t bits = 0;
  unsigned available = 0;
  unsigned written = 0;
  for (unsigned i = 1; i < length; ++i) {
    const char* digit = strchr(alphabet, line[i]);
    if (!line[i] || !digit) return false;
    bits = (bits << 6) | unsigned(digit - alphabet);
    available += 6;
    if (available >= 8) {
      available -= 8;
      request[written++] = bits >> available;
    }
  }
  if ((bits & 0x0f) == 0 && !rioInputEditReady.load(std::memory_order_acquire)) {
    memcpy(rioInputEdit, request, sizeof(request));
    rioInputEditReady.store(true, std::memory_order_release);
  }
  return true;
}

bool bluetoothTakeRioInputEdit(uint8_t (&request)[7])
{
  if (!rioInputEditReady.load(std::memory_order_acquire)) return false;
  memcpy(request, rioInputEdit, sizeof(request));
  rioInputEditReady.store(false, std::memory_order_release);
  return true;
}

static int rioHexDigit(uint8_t digit)
{
  if (digit >= '0' && digit <= '9') return digit - '0';
  if (digit >= 'a' && digit <= 'f') return digit - 'a' + 10;
  return -1;
}

static bool receiveRioBrowseRequest(const uint8_t* line, unsigned length)
{
  if (length != 10 || line[0] != 'R' || line[1] != 'B') return false;
  uint32_t request = 0;
  for (unsigned i = 0; i < 4; ++i) {
    const int high = rioHexDigit(line[2 + i * 2]);
    const int low = rioHexDigit(line[3 + i * 2]);
    if (high < 0 || low < 0) return false;
    request |= uint32_t(high * 16 + low) << (8 * i);
  }
  if ((request & 0xffffff00u) == 0xf17e0000u) {
    const auto now = time_get_ms();
    rioFreshLease.store(now + 30000, std::memory_order_relaxed);
    if (!rioClockPending.load(std::memory_order_acquire)) {
      rioClockReceive = now;
      rioClockPending.store((request & 0xffu) + 1, std::memory_order_release);
    }
    return true;
  }
  if (((request >> 8) & 0xff) <= 5)
    rioBrowseRequest.store(request | 0x8000u, std::memory_order_release);
  return true;
}

bool bluetoothTakeRioBrowseRequest(uint32_t& request)
{
  const auto pending = rioBrowseRequest.exchange(0, std::memory_order_acquire);
  request = pending & ~0x8000u;
  return pending != 0;
}
#endif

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
#if defined(UART4_POSE_AUDIO_BENCH) && defined(BLUETOOTH) && !defined(SIMU)
        if (receiveRioMonitorRequest(buffer, bufferIndex - 1) ||
            receiveRioBrowseRequest(buffer, bufferIndex - 1) ||
            receiveRioInputEdit(buffer, bufferIndex - 1)) {
          bufferIndex = 0;
          continue;
        }
#endif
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
#if defined(UART4_POSE_AUDIO_BENCH) && defined(BLUETOOTH) && !defined(SIMU)
  publishRioTrainerFrame(0, BLUETOOTH_TRAINER_CHANNELS);
#endif
}

#if defined(UART4_POSE_AUDIO_BENCH)
#if defined(PCBTX16SMK3)
bool Bluetooth::headTrackingValid() const
{
  return headTrackingSeen && state == BLUETOOTH_STATE_CONNECTED &&
         g_eeGeneral.bluetoothMode == BLUETOOTH_TRAINER &&
         g_eeGeneral.bluetoothInput != BT_INPUT_TRAINER &&
         uint32_t(get_tmr10ms() - headTrackingLastFrame) < 25;
}
#endif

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
#if defined(PCBTX16SMK3)
  // Pose v1 is roll, pitch, yaw on the wire.
  headTrackingAxes[0] = channels[2] * 2;
  headTrackingAxes[1] = channels[1] * 2;
  headTrackingAxes[2] = channels[0] * 2;
  headTrackingLastFrame = get_tmr10ms();
  headTrackingSeen = true;
  if (g_eeGeneral.bluetoothInput == BT_INPUT_TRACKER_AND_TRAINER ||
      g_model.trainerData.mode != TRAINER_MODE_MASTER_BLUETOOTH) {
#if defined(DEBUG_TRAINER_TIMING)
    ++poseDecoded;
    const uint8_t tag = buffer[8];
    if (tag) {
      poseRxTrace[tag] |= 1;
      const uint32_t write = latWriteCount;
      latRing[write % LAT_RING_SIZE] = {timersGetUsTick(), tag, 0, 0};
      latWriteCount = write + 1;
    }
#endif
    return;
  }
#endif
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
#if defined(UART4_POSE_AUDIO_BENCH) && defined(BLUETOOTH) && !defined(SIMU)
  publishRioTrainerFrame(0, 3, RioTrainerYacht);
#endif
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
#if defined(UART4_POSE_AUDIO_BENCH) && defined(BLUETOOTH) && !defined(SIMU)
      if ((bufferIndex == 7 && buffer[5] == '\r' && receiveRioMonitorRequest(buffer, 5)) ||
          (bufferIndex == 12 && buffer[10] == '\r' && receiveRioBrowseRequest(buffer, 10)) ||
          (bufferIndex == 13 && buffer[11] == '\r' && receiveRioInputEdit(buffer, 11))) {
        bufferIndex = 0;
        return;
      }
#endif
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
        if (g_eeGeneral.bluetoothInput != BT_INPUT_TRACKER &&
            g_eeGeneral.bluetoothInput != BT_INPUT_TRACKER_AND_TRAINER &&
            g_model.trainerData.mode == TRAINER_MODE_MASTER_BLUETOOTH)
#endif
          processTrainerFrame(buffer);
#if defined(PCBTX16SMK3) && defined(UART4_POSE_AUDIO_BENCH)
      } else if (buffer[0] == 0x93 &&
                 g_eeGeneral.bluetoothInput == BT_INPUT_TRACKER_AND_TRAINER &&
                 g_model.trainerData.mode == TRAINER_MODE_MASTER_BLUETOOTH) {
        processTrainerFrame(buffer);
#endif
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
#if defined(UART4_POSE_AUDIO_BENCH) && !defined(SIMU)
      g_model.trainerData.mode != TRAINER_MODE_SLAVE_BLUETOOTH &&
#else
      g_model.trainerData.mode == TRAINER_MODE_MASTER_BLUETOOTH &&
#endif
      !otaRequested && !otaCancelRequested
#if !defined(UART4_POSE_AUDIO_BENCH) || defined(SIMU)
      && !bluetoothIsWriting()
#endif
      ) {
    // The routed Anchor UART has independent RX and TX. A queued GPS or
    // audio frame must not defer incoming poses on that full-duplex link.
    receiveTrainer();
  }
}

#if defined(UART4_POSE_AUDIO_BENCH) && defined(BLUETOOTH) && !defined(SIMU)
static void rioPut(uint8_t* packet, unsigned offset, uint32_t value, unsigned bytes)
{
  for (unsigned i = 0; i < bytes; ++i)
    packet[offset + i] = uint8_t(value >> (i * 8));
}

// Background code prepares frames. The mixer only attempts to queue them.
struct RioFrame {
  char line[49];
  tmr10ms_t preparedAt;
};
template <size_t N, size_t L>
static void rioEncodeLine(const uint8_t (&packet)[N], const char* prefix, char (&line)[L])
{
  static constexpr char hex[] = "0123456789abcdef";
  const auto prefixLen = L - 2 * N - 2;
  memcpy(line, prefix, prefixLen);
  for (unsigned i = 0; i < N; ++i) {
    line[prefixLen + i * 2] = hex[packet[i] >> 4];
    line[prefixLen + 1 + i * 2] = hex[packet[i] & 15];
  }
  line[L - 2] = '\r';
  line[L - 1] = '\n';
}

static std::atomic<bool> rioLinkActive{false};
static std::atomic<bool> rioMonitorManual{false};
static std::atomic<bool> rioMonitorLinkActive{false};
// The timer replaces the pending sample. Neither producer nor mixer waits.
static std::atomic_flag rioMonitorAccess = ATOMIC_FLAG_INIT;
static bool rioMonitorReady = false;
static uint32_t rioMonitorSampleAt;
static std::atomic<uint32_t> rioMonitorSent{0};
static RioFrame rioMonitorFrame;
static struct {
  int16_t channels[8];
  uint32_t publishedAt;
  bool ready;
} rioMixerOutput;

static struct {
  char line[78];
  tmr10ms_t preparedAt;
} ueMonitorFrame;
static std::atomic<bool> ueMonitorReady{false};

static timer_handle_t rioMonitorTimer;
static std::atomic<unsigned> rioMonitorPeriod{5};

static bool rioLeaseActive(const std::atomic<uint32_t>& lease, uint32_t now)
{
  const auto expiry = lease.load(std::memory_order_relaxed);
  return expiry && int32_t(expiry - now) > 0;
}

bool bluetoothRioMonitorWanted()
{
  return rioMonitorManual.load(std::memory_order_relaxed) ||
         rioLeaseActive(rioMonitorLease, time_get_ms());
}

uint32_t bluetoothRioMonitorSent()
{
  return rioMonitorSent.load(std::memory_order_relaxed);
}

// The timer callback is bounded and never waits on the UART or UI task.
static void prepareRioMonitor(timer_handle_t*)
{
  if (!rioMonitorLinkActive.load(std::memory_order_relaxed)) return;
  const auto now = time_get_ms();
  static uint32_t lastUeSample;
  const bool rio = bluetoothRioMonitorWanted();
  const bool ue = uint32_t(now - lastUeSample) >= 19 && rioLeaseActive(ueMonitorLease, now) && !ueMonitorReady.load(std::memory_order_acquire);
  if (!rio && !ue) return;

  static uint32_t lastSample;
  // Skip catch-up callbacks after a stall. Each frame represents current state.
  if (uint32_t(now - lastSample) < rioMonitorPeriod.load(std::memory_order_relaxed) / 2) return;
  lastSample = now;
  const auto tick = get_tmr10ms();

  auto output = decltype(rioMixerOutput){};
  if (rio && !rioMonitorAccess.test_and_set(std::memory_order_acquire)) {
    output = rioMixerOutput;
    rioMonitorAccess.clear(std::memory_order_release);
  }
  if (output.ready) {
    static uint16_t sequence;
    const bool stamped = bluetoothRioFreshFormat();
    uint8_t packet[20] = {1, uint8_t(stamped ? 13 : 4)};
    rioPut(packet, 2, sequence++, 2);
    if (stamped) {
      rioPut(packet, 4, output.publishedAt, 4);
      for (unsigned i = 0, at = 8; i < 8; i += 2, at += 3) {
        const int first = std::clamp<int>(output.channels[i], -2048, 2047);
        const int second = std::clamp<int>(output.channels[i + 1], -2048, 2047);
        rioPut(packet, at, (uint32_t(first) & 0xfff) | ((uint32_t(second) & 0xfff) << 12), 3);
      }
    } else {
      for (unsigned i = 0; i < 8; ++i)
        rioPut(packet, 4 + i * 2, uint16_t(output.channels[i]), 2);
    }
    RioFrame frame;
    rioEncodeLine(packet, "AT+RIO=", frame.line);
    frame.preparedAt = tick;
    if (!rioMonitorAccess.test_and_set(std::memory_order_acquire)) {
      rioMonitorFrame = frame;
      rioMonitorSampleAt = now;
      rioMonitorReady = true;
      rioMonitorAccess.clear(std::memory_order_release);
    }
  }
  if (ue) {
    lastUeSample = now;
    static uint16_t sequence;
    uint8_t packet[34];
    rioPut(packet, 0, sequence++, 2);
    for (unsigned i = 0; i < 16; ++i) {
      rioPut(packet, 2 + i * 2, uint16_t(channelOutputs[i]), 2);
    }
    rioEncodeLine(packet, "AT+UECH=", ueMonitorFrame.line);
    ueMonitorFrame.preparedAt = tick;
    ueMonitorReady.store(true, std::memory_order_release);
  }
}

void bluetoothRioMonitorInit()
{
  timer_create(&rioMonitorTimer, prepareRioMonitor, "RIO monitor", 5, true);
  timer_start(&rioMonitorTimer);
}

unsigned bluetoothRioMonitorRate()
{
  return 1000 / rioMonitorPeriod.load(std::memory_order_relaxed);
}

bool bluetoothRioMonitorRateSet(unsigned hz)
{
  if (hz != 50 && hz != 100 && hz != 200) return false;
  const auto period = 1000 / hz;
  if (timer_set_period(&rioMonitorTimer, period)) return false;
  rioMonitorPeriod.store(period, std::memory_order_relaxed);
  return true;
}

void bluetoothRioMonitorSet(bool enabled)
{
  rioMonitorManual.store(enabled, std::memory_order_relaxed);
}

#if defined(INTERNAL_GPS) && defined(UART4_POSE_AUDIO_BENCH) && !defined(SIMU)
static RioFrame rioGpsFrame;
static std::atomic<bool> rioGpsReady{false};

void bluetoothPrepareRioGps()
{
  if (!rioLinkActive.load(std::memory_order_relaxed) ||
      rioGpsReady.load(std::memory_order_acquire)) return;
  const auto now = get_tmr10ms();
  static tmr10ms_t lastSummary;
  static uint32_t lastSequence = UINT32_MAX;
  static uint8_t nextSatellite;
  static bool positionPending;
  uint8_t packet[20] = {1};
  const auto* navSat = gpsGetNavSat();
  const uint32_t sequence = gpsData.ubxSatCount;
  const bool satFresh = navSat && uint32_t(now - navSat->tick) <= GPS_NAV_SAT_MAX_AGE;
  const uint8_t count = satFresh ? std::min(navSat->reported, GPS_NAV_SAT_CAPACITY) : 0;
  const bool fix = gpsNavigationFresh() && gpsData.fix;
  if (uint32_t(now - lastSummary) >= 100) {
    const auto config = gpsUbxGetSettings();
    lastSummary = now;
    positionPending = true;
    packet[1] = 1;
    packet[2] = (gpsGetProtocol() != GPS_PROTOCOL_AUTO ? 1 : 0) |
                (fix ? 2 : 0) | (satFresh ? 4 : 0) | (config.fresh ? 8 : 0);
    packet[3] = gpsData.ubxFixType;
    packet[4] = satFresh ? navSat->used : gpsData.numSat;
    packet[5] = satFresh ? navSat->reported : 0;
    packet[6] = satFresh ? navSat->maxCn0 : 0;
    packet[7] = config.constellations;
    rioPut(packet, 8, gpsMeasuredPvtIntervalMs(), 2);
    rioPut(packet, 10, std::min<uint32_t>(uint32_t(config.measurementMs) * config.navRatio, 65535u), 2);
    rioPut(packet, 12, config.fresh ? config.baud : gpsData.ubxUartBaud, 4);
    rioPut(packet, 16, sequence, 2);
    packet[18] = count;
  } else if (positionPending) {
    positionPending = false;
    if (!fix) return;
    packet[1] = 2;
    rioPut(packet, 2, gpsData.latitude, 4);
    rioPut(packet, 6, gpsData.longitude, 4);
    rioPut(packet, 10, gpsData.altitude, 4);
  } else {
    if (!satFresh) {
      lastSequence = UINT32_MAX;
      return;
    }
    if (sequence != lastSequence) {
      lastSequence = sequence;
      nextSatellite = 0;
    }
    if (nextSatellite >= count) return;
    packet[1] = 3;
    rioPut(packet, 2, sequence, 2);
    packet[4] = nextSatellite;
    packet[5] = count;
    for (unsigned offset = 6; offset < sizeof(packet) && nextSatellite < count; offset += 7) {
      const auto& sat = navSat->satellites[nextSatellite++];
      packet[offset] = sat.gnssId;
      packet[offset + 1] = sat.svId;
      packet[offset + 2] = sat.cn0;
      packet[offset + 3] = uint8_t(sat.elevation);
      rioPut(packet, offset + 4, uint16_t(sat.azimuth), 2);
      packet[offset + 6] = (sat.flags & 8u) != 0;
    }
  }
  rioEncodeLine(packet, "AT+RIO=", rioGpsFrame.line);
  rioGpsFrame.preparedAt = now;
  rioGpsReady.store(true, std::memory_order_release);
}

#endif

// Aircraft coordinates come from model telemetry, independently of the radio GNSS.
static RioFrame rioFlightFrame;
static std::atomic<bool> rioFlightReady{false};

static struct {
  uint32_t model;
  tmr10ms_t received;
  int32_t latitude, longitude;
  bool valid;
} rioCrossfirePosition;
static std::atomic_flag rioCrossfireAccess = ATOMIC_FLAG_INIT;

static uint32_t rioFlightModel()
{
  uint32_t model = 2166136261u;
#if defined(STORAGE_MODELSLIST)
  const char* filename = g_eeGeneral.currModelFilename;
#else
  char filename[MODELIDX_STRLEN + sizeof(YAML_EXT)];
  getModelNumberStr(g_eeGeneral.currModel, filename);
  strcat(filename, YAML_EXT);
#endif
  for (const char* ch = filename; *ch; ++ch)
    model = (model ^ uint8_t(*ch)) * 16777619u;
  return model;
}

void bluetoothObserveRioCrossfireGps(int32_t lat, int32_t lon, uint8_t satellites)
{
  if (rioCrossfireAccess.test_and_set(std::memory_order_acquire)) return;
  rioCrossfirePosition = {rioFlightModel(), get_tmr10ms(), lat, lon,
      satellites >= 3 && (lat || lon) && lat >= -90000000 && lat <= 90000000 &&
      lon >= -180000000 && lon <= 180000000};
  rioCrossfireAccess.clear(std::memory_order_release);
}

void bluetoothPrepareRioFlight()
{
  if (!rioMonitorLinkActive.load(std::memory_order_relaxed) ||
      rioFlightReady.load(std::memory_order_acquire)) return;
  const auto now = get_tmr10ms();
  static tmr10ms_t last;
  if (tmr10ms_t(now - last) < 25) return;
  last = now;

  // Version, type, validity, sensor slot, model ID, lat, lon, age in ms.
  uint8_t packet[20] = {1, 27};
  const auto model = rioFlightModel();
  rioPut(packet, 4, model, 4);
  if (TELEMETRY_STREAMING()) {
    for (unsigned i = 0; i < MAX_TELEMETRY_SENSORS; ++i) {
      if (g_model.telemetrySensors[i].unit != UNIT_GPS ||
          !g_model.telemetrySensors[i].isAvailable()) continue;
      auto& item = telemetryItems[i];
      const int age = item.getDelaySinceLastValue();
      const auto lat = item.gps.latitude;
      const auto lon = item.gps.longitude;
      if (!item.hasReceiveTime() || age < 0 || age > 8 ||
          (!lat && !lon) || lat < -90000000 || lat > 90000000 ||
          lon < -180000000 || lon > 180000000) continue;
      packet[2] = 1;
      packet[3] = i + 1;
      rioPut(packet, 8, lat, 4);
      rioPut(packet, 12, lon, 4);
      rioPut(packet, 16, age * 160u, 2);
      break;
    }
  }
  if (!packet[2] && !rioCrossfireAccess.test_and_set(std::memory_order_acquire)) {
    const auto gps = rioCrossfirePosition;
    rioCrossfireAccess.clear(std::memory_order_release);
    const auto age = tmr10ms_t(now - gps.received);
    if (gps.valid && gps.model == model && age <= 128) {
      packet[2] = 1;
      packet[3] = 255; // Direct CRSF fix, independent of the model's sensor list.
      rioPut(packet, 8, gps.latitude, 4);
      rioPut(packet, 12, gps.longitude, 4);
      rioPut(packet, 16, age * 10u, 2);
    }
  }
  rioEncodeLine(packet, "AT+RIO=", rioFlightFrame.line);
  rioFlightFrame.preparedAt = now;
  rioFlightReady.store(true, std::memory_order_release);
}

static RioFrame rioLiveFrame;
static std::atomic<bool> rioLiveReady{false};

bool bluetoothQueueRioLive(const uint8_t (&packet)[20])
{
  if (!rioMonitorLinkActive.load(std::memory_order_relaxed) ||
      rioLiveReady.load(std::memory_order_acquire)) return false;
  rioEncodeLine(packet, "AT+RIO=", rioLiveFrame.line);
  rioLiveFrame.preparedAt = get_tmr10ms();
  rioLiveReady.store(true, std::memory_order_release);
  return true;
}

static RioFrame rioBrowseFrame;
static std::atomic<bool> rioBrowseReady{false};

bool bluetoothQueueRioBrowse(const uint8_t (&packet)[20])
{
  if (!rioMonitorLinkActive.load(std::memory_order_relaxed) ||
      rioBrowseReady.load(std::memory_order_acquire)) return false;
  rioEncodeLine(packet, "AT+RIO=", rioBrowseFrame.line);
  rioBrowseFrame.preparedAt = get_tmr10ms();
  rioBrowseReady.store(true, std::memory_order_release);
  return true;
}

// The menus task prepares one complete read-only snapshot. All three
// packets carry the same sequence so a receiver can discard partial updates.
static struct {
  char lines[3][49];
  tmr10ms_t preparedAt;
} rioModel;
static std::atomic<unsigned> rioModelPending{0};

static void rioModelText(uint8_t type, uint8_t sequence, const char* source,
                         size_t capacity, char (&line)[49])
{
  uint8_t packet[20] = {1, type, sequence};
  const size_t maxLength = std::min(capacity, sizeof(packet) - 4);
  size_t length = strnlen(source, maxLength);
  while (length && source[length - 1] == ' ') --length;
  packet[3] = length;
  memcpy(packet + 4, source, length);
  rioEncodeLine(packet, "AT+RIO=", line);
}

void bluetoothPrepareRioModel()
{
  if (!rioMonitorLinkActive.load(std::memory_order_relaxed) ||
      rioModelPending.load(std::memory_order_acquire)) return;

  static tmr10ms_t lastSnapshot;
  static uint8_t sequence;
  const auto now = get_tmr10ms();
  if (tmr10ms_t(now - lastSnapshot) < 50) return;
  lastSnapshot = now;
  ++sequence;

  // Same active model and filename sources used by model.getInfo and by
  // the UltraEdge getters. No storage access is needed for this page.
  static_assert(LEN_MODEL_NAME <= 16 && LEN_MODEL_FILENAME <= 16);
  rioModelText(5, sequence, g_model.header.name, LEN_MODEL_NAME, rioModel.lines[0]);
#if defined(STORAGE_MODELSLIST)
  rioModelText(7, sequence, g_eeGeneral.currModelFilename, LEN_MODEL_FILENAME,
               rioModel.lines[1]);
#else
  char filename[MODELIDX_STRLEN + sizeof(YAML_EXT)];
  getModelNumberStr(g_eeGeneral.currModel, filename);
  strcat(filename, YAML_EXT);
  rioModelText(7, sequence, filename, sizeof(filename), rioModel.lines[1]);
#endif

  uint8_t settings[20] = {1, 6, sequence};
  settings[3] = (TELEMETRY_STREAMING() ? 1 : 0) |
                (!g_model.disableThrottleWarning ? 2 : 0) |
                (g_model.throttleReversed ? 4 : 0) |
                (g_model.extendedLimits ? 8 : 0) |
                (isModuleELRS(INTERNAL_MODULE) ? 16 : 0) |
                (isModuleELRS(EXTERNAL_MODULE) ? 32 : 0) | 64;  // Model Trainer page.
#if defined(USBJ_EX)
  settings[3] |= 128;  // Model USB Joystick settings.
#endif
  settings[4] = g_model.trainerData.mode;
  settings[5] = g_eeGeneral.stickMode + 1;
  settings[14] = getFlightMode();
#if defined(GUI) && defined(COLORLCD)
  settings[15] = MAX_INPUTS;
  settings[16] = MAX_OUTPUT_CHANNELS;
  settings[17] = 2;  // Input field editor version
  settings[18] = 1;  // Extended Mixes editor
#if defined(HELI)
  if (modelHeliEnabled()) settings[18] |= 0x02;
#endif
#if defined(FUNCTION_SWITCHES)
  settings[18] |= 0x04;
#endif
  settings[18] |= 0x08 | 0x10;  // Model Setup: Other and Model Notes.
#if defined(LUA_MODEL_SCRIPTS)
  if (modelCustomScriptsEnabled()) settings[18] |= 0x20;
#endif
  settings[19] = (modelCurvesEnabled() ? 1 : 0) | (modelLSEnabled() ? 2 : 0) |
                 (modelSFEnabled() ? 4 : 0) | (modelFMEnabled() ? 8 : 0);
#if defined(GVARS)
  if (modelGVEnabled()) settings[19] |= 16;
#endif
  settings[19] |= 32 | 64;  // Timers and Model Setup.
#if defined(HARDWARE_INTERNAL_MODULE) || defined(HARDWARE_EXTERNAL_MODULE)
  settings[19] |= 128;  // RF Modules.
#endif
#endif
  const auto putModule = [&settings](unsigned offset, uint8_t index) {
    const auto& module = g_model.moduleData[index];
    settings[offset] = module.type;
    if (module.type != MODULE_TYPE_NONE) {
      settings[offset + 1] = module.channelsStart + 1;
      settings[offset + 2] = sentModuleChannels(index);
    }
    settings[offset + 3] = isModuleModelIndexAvailable(index)
                           ? g_model.header.modelId[index] : 255;
  };
  putModule(6, INTERNAL_MODULE);
  putModule(10, EXTERNAL_MODULE);
  rioEncodeLine(settings, "AT+RIO=", rioModel.lines[2]);
  rioModel.preparedAt = now;
  rioModelPending.store(3, std::memory_order_release);
}

void Bluetooth::sendRioAfterMixer()
{
  const bool active = state == BLUETOOTH_STATE_CONNECTED &&
                      g_eeGeneral.bluetoothMode == BLUETOOTH_TRAINER &&
                      g_model.trainerData.mode != TRAINER_MODE_SLAVE_BLUETOOTH &&
                      !otaRequested && !otaCancelRequested;
  rioLinkActive.store(active, std::memory_order_relaxed);
  const bool monitorActive = g_eeGeneral.bluetoothMode == BLUETOOTH_TRAINER &&
      g_model.trainerData.mode != TRAINER_MODE_SLAVE_BLUETOOTH &&
      !otaRequested && !otaCancelRequested &&
      (active || state == BLUETOOTH_STATE_IDLE ||
       state == BLUETOOTH_STATE_CONNECT_SENT || state == BLUETOOTH_STATE_DISCONNECTED);
  rioMonitorLinkActive.store(monitorActive, std::memory_order_relaxed);

  const auto now = get_tmr10ms();
#if defined(INTERNAL_GPS) && defined(UART4_POSE_AUDIO_BENCH) && !defined(SIMU)
  if (rioGpsReady.load(std::memory_order_acquire) &&
      (!active || tmr10ms_t(now - rioGpsFrame.preparedAt) > 25 ||
       bluetoothTryWriteRio(rioGpsFrame.line, sizeof(rioGpsFrame.line)))) {
    rioGpsReady.store(false, std::memory_order_release);
  }
#endif
  if (ueMonitorReady.load(std::memory_order_acquire) &&
      (!monitorActive || tmr10ms_t(now - ueMonitorFrame.preparedAt) >= 2 ||
       !rioLeaseActive(ueMonitorLease, time_get_ms()) ||
       bluetoothTryWriteRio(ueMonitorFrame.line, sizeof(ueMonitorFrame.line)))) {
    ueMonitorReady.store(false, std::memory_order_release);
  }
  const bool monitorWanted = monitorActive && bluetoothRioMonitorWanted();
  if (!rioMonitorAccess.test_and_set(std::memory_order_acquire)) {
    if (monitorWanted) {
      memcpy(rioMixerOutput.channels, channelOutputs, sizeof(rioMixerOutput.channels));
      rioMixerOutput.publishedAt = time_get_ms();
    }
    rioMixerOutput.ready = monitorWanted;
    if (rioMonitorReady) {
      if (!monitorWanted || time_get_ms() - rioMonitorSampleAt >= rioMonitorPeriod.load(std::memory_order_relaxed)) {
        rioMonitorReady = false;
      } else if (bluetoothTryWriteRio(rioMonitorFrame.line, sizeof(rioMonitorFrame.line))) {
        rioMonitorSent.fetch_add(1, std::memory_order_relaxed);
        rioMonitorReady = false;
      }
    }
    rioMonitorAccess.clear(std::memory_order_release);
  }

  if (rioFlightReady.load(std::memory_order_acquire) &&
      (!monitorActive || tmr10ms_t(now - rioFlightFrame.preparedAt) > 25 ||
       bluetoothTryWriteRio(rioFlightFrame.line, sizeof(rioFlightFrame.line)))) {
    rioFlightReady.store(false, std::memory_order_release);
  }

  const auto pending = rioModelPending.load(std::memory_order_acquire);
  if (pending) {
    if (!monitorActive || tmr10ms_t(now - rioModel.preparedAt) > 25) {
      rioModelPending.store(0, std::memory_order_release);
    } else {
      const auto& line = rioModel.lines[3 - pending];
      if (bluetoothTryWriteRio(line, sizeof(line))) {
        rioModelPending.store(pending - 1, std::memory_order_release);
      }
    }
  }

  if (rioBrowseReady.load(std::memory_order_acquire) &&
      (!monitorActive || tmr10ms_t(now - rioBrowseFrame.preparedAt) > 25 ||
       bluetoothTryWriteRio(rioBrowseFrame.line, sizeof(rioBrowseFrame.line)))) {
    rioBrowseReady.store(false, std::memory_order_release);
  }
  if (rioLiveReady.load(std::memory_order_acquire) &&
      (!monitorActive || tmr10ms_t(now - rioLiveFrame.preparedAt) >= 10 ||
       bluetoothTryWriteRio(rioLiveFrame.line, sizeof(rioLiveFrame.line)))) {
    rioLiveReady.store(false, std::memory_order_release);
  }
}
#endif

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
#if defined(PCBTX16SMK3)
  const bool independent = central && g_eeGeneral.bluetoothInput == BT_INPUT_TRACKER_AND_TRAINER;
#else
  const bool independent = false;
#endif
  const bool configChanged = activeBluetoothBaud != g_eeGeneral.bluetoothBaudrate ||
                             activeBluetoothCentral != central ||
                             activeBluetoothIndependent != independent;
  activeBluetoothBaud = g_eeGeneral.bluetoothBaudrate;
  activeBluetoothCentral = central;
  activeBluetoothIndependent = independent;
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
    startupCapsQueried = false;
    startupBaud = 0;
    benchBaudAttempt = !otaRequested &&
                       g_eeGeneral.bluetoothBaudrate != BT_BAUD_115200 &&
                       initAttemptCount <= 2 && central;
    // Allow Anchor to boot after its enable signal or AUX power is switched on.
    wakeupTime = now + (benchBaudAttempt && bluetoothStartupBaudLimit() > 1000000 ? 90 : 50);
    return;
#endif
  }

  if (state == BLUETOOTH_STATE_FACTORY_BAUDRATE_INIT) {
#if defined(UART4_POSE_AUDIO_BENCH)
    if (benchBaudAttempt) {
      if (!startupCapsQueried) {
        bufferIndex = 0;
        readline(false);
        bufferIndex = 0;
        writeString("AT+CAPS?");
        startupCapsQueried = true;
        wakeupTime = now + 25;
        return;
      }
      const char* line;
      while ((line = readline(false)) != nullptr) {
        if (strncmp(line, "OK+CAPS:1,", 10)) continue;
        const uint32_t maximum = bluetoothStartupBaudLimit();
        const char* token = line + 10;
        while (*token) {
          const char* end = strchr(token, ',');
          const auto size = end ? size_t(end - token) : strlen(token);
          uint32_t baud = 0;
          if (size == 11 && !memcmp(token, "BAUD4000000", size)) baud = 4000000;
          if (size == 11 && !memcmp(token, "BAUD1000000", size)) baud = 1000000;
          if (size == 10 && !memcmp(token, "BAUD115200", size)) baud = 115200;
          if (baud <= maximum && baud > startupBaud &&
              (baud < 4000000 || initAttemptCount == 1))
            startupBaud = baud;
          if (!end) break;
          token = end + 1;
        }
        break;
      }
      if (!startupBaud && tmr10ms_t(now - initStateEntered) < 75) {
        // A module that just powered up may miss the first command.
        bufferIndex = 0;
        writeString("AT+CAPS?");
        wakeupTime = now + 25;
        return;
      }
    }
    if (startupBaud) {
      char command[24];
      snprintf(command, sizeof(command), "AT+BAUD=%lu", (unsigned long)startupBaud);
      writeString(command);
    } else {
      bufferIndex = 0;
      writeString(benchBaudAttempt ? "AT+BAUD1M" : "AT+BAUD4");
    }
#else
    writeString("AT+BAUD4");
#endif
    state = BLUETOOTH_STATE_BAUDRATE_SENT;
    wakeupTime = now + 10; /* 100ms */
  }
  else if (state == BLUETOOTH_STATE_BAUDRATE_SENT) {
#if defined(UART4_POSE_AUDIO_BENCH)
    if (startupBaud) {
      char expected[24];
      snprintf(expected, sizeof(expected), "OK+BAUD:%lu", (unsigned long)startupBaud);
      const char* line;
      while ((line = readline(false)) != nullptr) {
        if (strcmp(line, expected)) continue;
        bluetoothInit(startupBaud, true);
        state = BLUETOOTH_STATE_BAUDRATE_PROBE;
        wakeupTime = now + 5;
        return;
      }
      return;
    }
    bluetoothInit(benchBaudAttempt ? 1000000 : BLUETOOTH_DEFAULT_BAUDRATE, true);
#else
    bluetoothInit(BLUETOOTH_DEFAULT_BAUDRATE, true);
#endif
    state = BLUETOOTH_STATE_BAUDRATE_INIT;
    readline(false);
    wakeupTime = now + 10; /* 100ms */
  }
#if defined(UART4_POSE_AUDIO_BENCH)
  else if (state == BLUETOOTH_STATE_BAUDRATE_PROBE) {
    const char* line;
    while ((line = readline(false)) != nullptr) {
      if (!strcmp(line, "OK")) {
        state = BLUETOOTH_STATE_BAUDRATE_INIT;
        return;
      }
    }
    writeString("AT");
    wakeupTime = now + 10;
  }
#endif
  else if (state == BLUETOOTH_STATE_CONNECTED) {
    // The mixer drains master trainer data immediately before calculations.
#if defined(PCBTX16SMK3) && defined(UART4_POSE_AUDIO_BENCH)
    if (!central) {
#else
    if (g_eeGeneral.bluetoothMode != BLUETOOTH_TRAINER ||
        g_model.trainerData.mode != TRAINER_MODE_MASTER_BLUETOOTH) {
#endif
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
        writeString(central ? (independent ? "AT+ROLE1I" : "AT+ROLE1") : "AT+ROLE0");
#else
        if (g_eeGeneral.bluetoothMode == BLUETOOTH_TRAINER &&
            g_model.trainerData.mode == TRAINER_MODE_MASTER_BLUETOOTH)
          writeString("AT+ROLE1");
        else
          writeString("AT+ROLE0");
#endif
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
#if defined(UART4_POSE_AUDIO_BENCH)
    } else if (independent && line && !strcmp(line, "Ready:UART") &&
               (state == BLUETOOTH_STATE_IDLE || state == BLUETOOTH_STATE_CONNECT_SENT ||
                state == BLUETOOTH_STATE_DISCOVER_END || state == BLUETOOTH_STATE_DISCONNECTED)) {
      state = BLUETOOTH_STATE_CONNECTED;
#endif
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
