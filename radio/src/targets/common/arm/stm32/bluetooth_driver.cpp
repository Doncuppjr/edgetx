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
#include "serial.h"

#define BT_USART_IRQ_PRIORITY 6

static const stm32_usart_t btUSART = {
  .USARTx = BT_USART,
  .txGPIO = BT_TX_GPIO,
  .rxGPIO = BT_RX_GPIO,
  .IRQn = BT_USART_IRQn,
  .IRQ_Prio = BT_USART_IRQ_PRIORITY,
#if defined(BT_BENCH_TX_DMA)
  .txDMA = BT_BENCH_TX_DMA,
  .txDMA_Stream = BT_BENCH_TX_DMA_STREAM,
  .txDMA_Channel = BT_BENCH_TX_DMA_REQUEST,
#else
  .txDMA = nullptr,
  .txDMA_Stream = 0,
  .txDMA_Channel = 0,
#endif
  .rxDMA = nullptr,
  .rxDMA_Stream = 0,
  .rxDMA_Channel = 0,
};

DEFINE_STM32_SERIAL_PORT(BTModule, btUSART, BT_RX_FIFO_SIZE, BT_TX_FIFO_SIZE);
#if defined(UART4_POSE_AUDIO_BENCH)
static const etx_serial_port_t* bluetoothAux()
{
  const int port = serialBluetoothPort();
  return port < 0 ? nullptr : serialGetPort(port);
}

static const stm32_serial_port* bluetoothAuxHardware()
{
  auto port = bluetoothAux();
  return port ? static_cast<const stm32_serial_port*>(port->hw_def) : nullptr;
}
#endif

#if defined(BLUETOOTH_PROBE)
volatile uint8_t btChipPresent = 0;
#endif

void* _bt_usart_ctx = nullptr;
static volatile bool btMaintenance = false;

#if defined(UART4_POSE_AUDIO_BENCH)
#include "bluetooth.h"
#include "timers_driver.h"
#include "cue_adpcm.h"
#include "speaker_fallback.h"
#include "edgetx.h"
#include "tasks/mixer_task.h"

static volatile BluetoothAudioMode audioMode = BluetoothAudioMode::Auto;
static volatile uint32_t audioSent, audioDropped;
static volatile uint32_t receiverHeartbeat;
static volatile bool speakerOff;
static SpeakerFallback speakerFallback;
static volatile uint8_t remoteVolume = 100;
static volatile uint8_t pendingHeadphoneCommand;
static uint8_t pendingHeadphoneAddress[7];
static bool headphoneReconnectPaused;
static bool headphoneSelectionPending;
static bool headphoneVolumeEdited;

// Alternate records so a power cut during a write leaves the previous setting readable.
struct HeadphoneProfile {
  uint32_t magic;
  uint32_t generation;
  uint8_t address[6];
  uint8_t addressType;
  uint8_t volume;
  uint16_t reserved;
  uint16_t checksum;
};
static_assert(sizeof(HeadphoneProfile) == 20 && offsetof(HeadphoneProfile, checksum) == 18);
static constexpr uint32_t HEADPHONE_PROFILE_MAGIC = 0x31504845; // EHP1
static constexpr const char* headphoneProfileFiles[] = {
  RADIO_PATH "/phones0.cfg", RADIO_PATH "/phones1.cfg",
};
static HeadphoneProfile headphoneProfile{};
static int headphoneProfileSlot = -1;
static bool headphoneProfileLoaded;
static uint8_t headphoneSavedVolume = 100;
static volatile int headphoneSaveResult;
static volatile unsigned headphoneSaveStage;

void bluetoothHeadphonesProfileStatus(int& result, unsigned& stage, int& slot)
{
  result = headphoneSaveResult;
  stage = headphoneSaveStage;
  slot = headphoneProfileSlot;
}

static uint16_t headphoneProfileChecksum(const HeadphoneProfile& profile)
{
  return crc16(CRC_1021, reinterpret_cast<const uint8_t*>(&profile),
               offsetof(HeadphoneProfile, checksum));
}

static bool readHeadphoneProfile(int slot, HeadphoneProfile& profile)
{
  FIL file;
  if (f_open(&file, headphoneProfileFiles[slot], FA_READ) != FR_OK) return false;
  UINT count;
  const bool full = f_size(&file) == sizeof(profile) &&
                    f_read(&file, &profile, sizeof(profile), &count) == FR_OK &&
                    count == sizeof(profile);
  f_close(&file);
  return full && profile.magic == HEADPHONE_PROFILE_MAGIC && profile.addressType <= 1 &&
         profile.volume <= 100 && !profile.reserved &&
         profile.checksum == headphoneProfileChecksum(profile);
}

static void saveHeadphoneProfile(uint8_t volume)
{
  auto next = headphoneProfile;
  ++next.generation;
  next.volume = volume;
  next.checksum = headphoneProfileChecksum(next);
  const int slot = headphoneProfileSlot == 0 ? 1 : 0;
  FIL file;
  headphoneSaveStage = 1;
  auto result = f_open(&file, headphoneProfileFiles[slot], FA_WRITE | FA_CREATE_ALWAYS);
  headphoneSaveResult = result;
  if (result != FR_OK) return;

  headphoneSaveStage = 2;
  UINT count;
  result = f_write(&file, &next, sizeof(next), &count);
  if (result == FR_OK && count != sizeof(next)) result = FR_DISK_ERR;
  if (result == FR_OK) {
    headphoneSaveStage = 3;
    result = f_sync(&file);
  }
  const auto closed = f_close(&file);
  if (result == FR_OK && closed != FR_OK) {
    headphoneSaveStage = 4;
    result = closed;
  }
  headphoneSaveResult = result;
  if (result != FR_OK) return;
  headphoneSaveStage = 5;
  headphoneProfile.generation = next.generation;
  headphoneProfileSlot = slot;
  headphoneSavedVolume = volume;
}

bool audioSetInternalSpeakerPower(bool enabled);

void bluetoothBenchAudioEnable(BluetoothAudioMode mode) { audioMode = mode; }

void bluetoothBenchAudioReceiverReady(bool ready)
{
  receiverHeartbeat = ready ? (timersGetMsTick() & ~1U) | 1U : 0U;
}

static bool audioTransportConnected()
{
  return bluetooth.state == BLUETOOTH_STATE_CONNECTED && bluetoothBenchBaud() >= 1000000;
}

static bool audioReceiverReady(uint32_t now)
{
  const uint32_t heartbeat = receiverHeartbeat;
  return heartbeat && now - (heartbeat & ~1U) < 3500 && audioTransportConnected();
}

void bluetoothBenchSpeakerStatus(unsigned &mode, bool &ready, bool &off)
{
  mode = unsigned(audioMode);
  ready = audioReceiverReady(timersGetMsTick());
  off = speakerOff;
}

HeadphonesStatus bluetoothHeadphonesStatus()
{
  mixerTaskLock();
  const auto state = bluetooth.trainerDiagnostics.records[8];
  mixerTaskUnlock();

  HeadphonesStatus status{};
  if (state.received && get_tmr10ms() - state.updated < 350 && audioTransportConnected()) {
    status.flags = state.auxiliary;
    for (unsigned i = 0; i < 4; ++i) status.address[i] = state.first >> (8 * i);
    for (unsigned i = 0; i < 2; ++i) status.address[4 + i] = state.second >> (8 * i);
  }
  status.addressType = state.second >> 16;
  status.volume = remoteVolume;
  status.ready = audioReceiverReady(timersGetMsTick());
  status.speakerOff = speakerOff;
  return status;
}

static bool queueHeadphoneCommand(unsigned command, const HeadphoneProfile* profile = nullptr)
{
  const uint32_t irqState = __get_PRIMASK();
  __disable_irq();
  const bool queued = !pendingHeadphoneCommand;
  if (queued) {
    if (profile) {
      pendingHeadphoneAddress[0] = profile->addressType;
      memcpy(pendingHeadphoneAddress + 1, profile->address, sizeof(profile->address));
    }
    pendingHeadphoneCommand = command;
  }
  if (!irqState) __enable_irq();
  return queued;
}

bool bluetoothHeadphonesCommand(unsigned command)
{
  const auto status = bluetoothHeadphonesStatus();
  if (command < 1 || command > 3 || !(status.flags & 0x80) ||
      (command == 2 && !(status.flags & 2)) || !queueHeadphoneCommand(command))
    return false;

  // Scan and Disconnect suspend automatic selection until Connect or a reboot.
  headphoneReconnectPaused = command != 2;
  headphoneSelectionPending = command == 2;
  return true;
}

void bluetoothHeadphonesWakeup()
{
  if (!headphoneProfileLoaded) {
    if (!sdMounted()) return;
    for (int slot = 0; slot < 2; ++slot) {
      HeadphoneProfile candidate{};
      if (readHeadphoneProfile(slot, candidate) &&
          (headphoneProfileSlot < 0 ||
           int32_t(candidate.generation - headphoneProfile.generation) > 0)) {
        headphoneProfile = candidate;
        headphoneProfileSlot = slot;
      }
    }
    headphoneProfileLoaded = true;
    if (headphoneProfileSlot >= 0) {
      headphoneSavedVolume = headphoneProfile.volume;
      if (!headphoneVolumeEdited) remoteVolume = headphoneSavedVolume;
    }
  }

  const auto now = get_tmr10ms();
  static tmr10ms_t lastPoll = now - 20;
  if (tmr10ms_t(now - lastPoll) < 20) return;
  lastPoll = now;

  const auto status = bluetoothHeadphonesStatus();
  const bool selected = (status.flags & 0x50) == 0x50;
  if (headphoneSelectionPending && selected && status.ready) {
    headphoneSelectionPending = false;
    if (headphoneProfile.magic != HEADPHONE_PROFILE_MAGIC ||
        status.addressType != headphoneProfile.addressType ||
        memcmp(status.address, headphoneProfile.address, sizeof(status.address))) {
      headphoneProfile.magic = HEADPHONE_PROFILE_MAGIC;
      headphoneProfile.addressType = status.addressType;
      memcpy(headphoneProfile.address, status.address, sizeof(status.address));
      headphoneSavedVolume = 255; // Force a save even if volume is unchanged.
    }
  }
  if (headphoneProfile.magic != HEADPHONE_PROFILE_MAGIC) return;

  static tmr10ms_t lastSave = now - 100;
  const uint8_t volume = remoteVolume;
  if (volume != headphoneSavedVolume && sdMounted() && tmr10ms_t(now - lastSave) >= 100) {
    lastSave = now;
    saveHeadphoneProfile(volume);
  }

  // Anchor announces support and acknowledges the target in its periodic status.
  // Retry against a restarted Anchor without repeatedly interrupting its BLE scan.
  static tmr10ms_t lastRestore = now - 200;
  if (!headphoneReconnectPaused && !headphoneSelectionPending && !selected &&
      (status.flags & 0xc0) == 0xc0 && tmr10ms_t(now - lastRestore) >= 200 &&
      queueHeadphoneCommand(4, &headphoneProfile))
    lastRestore = now;
}

bool bluetoothHeadphonesVolume(unsigned volume)
{
  if (volume > 100) return false;
  headphoneVolumeEdited = true;
  remoteVolume = volume;
  return true;
}

bool bluetoothHeadphonesTestCue()
{
  if (!audioReceiverReady(timersGetMsTick()) || audioMode == BluetoothAudioMode::Off)
    return false;
  audioQueue.playTone(700, 200, 20, PLAY_NOW | PLAY_PURE);
  return true;
}

static size_t encodeUartPacket(const uint8_t* packet, size_t size, uint8_t* frame)
{
  size_t code = 2, next = 3;
  frame[0] = 0;
  frame[1] = 0xff;
  for (size_t i = 0; i < size; ++i) {
    if (packet[i]) frame[next++] = packet[i];
    else {
      frame[code] = next - code;
      code = next++;
    }
  }
  frame[code] = next - code;
  frame[next++] = 0;
  return next;
}

#if defined(ANCHOR_LC3_BENCH)
// Bench transport. One ordered stereo block fits in one BLE data PDU.
bool bluetoothSendLc3(const uint8_t* stereo)
{
  static uint16_t sequence;
  const uint16_t seq = ++sequence;
  if (!audioReceiverReady(timersGetMsTick())) return false;
  uint8_t packet[125] = {5, uint8_t(seq), uint8_t(seq >> 8)};
  memcpy(packet + 3, stereo, 120);
  unsigned sum = 0, accumulated = 0;
  for (unsigned i = 0; i < sizeof(packet) - 2; ++i) {
    sum += packet[i];
    accumulated += sum;
  }
  packet[123] = sum % 255;
  packet[124] = accumulated % 255;
  uint8_t frame[sizeof(packet) + 4];
  const size_t length = encodeUartPacket(packet, sizeof(packet), frame);
  const uint32_t irqState = __get_PRIMASK();
  __disable_irq();
  const bool sent = _bt_usart_ctx && !btMaintenance &&
                    stm32SerialTrySendFrame(_bt_usart_ctx, frame, length);
  if (!irqState) __enable_irq();
  return sent;
}

#endif

static void sendHeadphoneCommand()
{
  const unsigned command = pendingHeadphoneCommand;
  if (!command) return;
  if (!audioTransportConnected()) {
    pendingHeadphoneCommand = 0;
    return;
  }
  uint8_t packet[11] = {3, uint8_t(command)};
  const size_t size = command == 4 ? sizeof(packet) : 4;
  if (command == 4) memcpy(packet + 2, pendingHeadphoneAddress, sizeof(pendingHeadphoneAddress));
  unsigned sum = 0, accumulated = 0;
  for (size_t i = 0; i < size - 2; ++i) {
    sum += packet[i];
    accumulated += sum;
  }
  packet[size - 2] = sum % 255;
  packet[size - 1] = accumulated % 255;

  uint8_t frame[sizeof(packet) + 4];
  const size_t frameSize = encodeUartPacket(packet, size, frame);
  const uint32_t irqState = __get_PRIMASK();
  __disable_irq();
  const bool sent = stm32SerialTrySendFrame(_bt_usart_ctx, frame, frameSize);
  if (sent) pendingHeadphoneCommand = 0;
  if (!irqState) __enable_irq();
  if (sent && command != 1)
    bluetoothBenchAudioEnable(command == 3 ? BluetoothAudioMode::Off : BluetoothAudioMode::Auto);
}

static void updateInternalSpeaker()
{
  const auto now = timersGetMsTick();
  const bool desired = speakerFallback.speakerOff(now, audioMode != BluetoothAudioMode::Off,
                                                   audioReceiverReady(now));
  static uint32_t lastError;
  static bool retry;
  if (desired == speakerOff || (retry && now - lastError < 250)) return;
  retry = !audioSetInternalSpeakerPower(!desired);
  if (retry) lastError = now;
  else speakerOff = desired;
}
uint32_t bluetoothBenchAudioSent() { return audioSent; }
uint32_t bluetoothBenchAudioDropped() { return audioDropped; }

void bluetoothBenchRxDiagnostics(uint32_t (&values)[4])
{
  values[0] = stm32SerialRxErrors(_bt_usart_ctx);
  values[1] = stm32SerialRxOverruns(_bt_usart_ctx);
  values[2] = stm32SerialRxHighWater(_bt_usart_ctx);
#if defined(BT_BENCH_TX_DMA)
  auto hw = bluetoothAuxHardware();
  values[3] = _bt_usart_ctx && hw && LL_USART_IsEnabledFIFO(hw->usart->USARTx);
#else
  values[3] = 0;
#endif
}

bool bluetoothBenchRxFifo(bool enabled)
{
#if defined(BT_BENCH_TX_DMA)
  // The alternate AUX ports use DMA reception, which can be active here.
  if (serialBluetoothPort() != SP_AUX3 || !_bt_usart_ctx || btMaintenance ||
      !STM32SerialDriver.txCompleted(_bt_usart_ctx)) return false;
  if (bool(LL_USART_IsEnabledFIFO(BT_USART)) == enabled) return true;
  const uint32_t mask = __get_PRIMASK();
  __disable_irq();
  LL_USART_Disable(BT_USART);
  if (enabled) LL_USART_EnableFIFO(BT_USART);
  else LL_USART_DisableFIFO(BT_USART);
  LL_USART_Enable(BT_USART);
  if (!mask) __enable_irq();
  return true;
#else
  return false;
#endif
}

uint32_t bluetoothStartupBaudLimit()
{
  const auto port = bluetoothAux();
  return port && port->bluetooth_max_baud ? port->bluetooth_max_baud : 1000000;
}

uint32_t bluetoothBenchBaud()
{
  const uint32_t irqState = __get_PRIMASK();
  __disable_irq();
  const uint32_t baud = _bt_usart_ctx && !btMaintenance
                            ? STM32SerialDriver.getBaudrate(_bt_usart_ctx) : 0;
  if (!irqState) __enable_irq();
  return baud;
}

struct CueAudioBlock {
  uint8_t bytes[CUE_BYTES];
  uint32_t captureUs;
  uint16_t sequence;
};

static CueAudioBlock audioQueueBlocks[8];
static unsigned audioRead, audioCount;
static uint32_t audioLastWire;
static uint32_t audioFull, audioStale, audioOffline, audioUartBusy;
static uint32_t audioMinSpacing = UINT32_MAX, audioMaxSpacing;
void bluetoothBenchAudioPacing(uint32_t (&result)[7])
{
  result[0] = audioFull;
  result[1] = audioStale;
  result[2] = audioOffline;
  result[3] = audioUartBusy;
#if defined(BT_BENCH_TX_DMA)
  result[4] = stm32SerialTxDmaStarted(_bt_usart_ctx);
#else
  result[4] = 0;
#endif
  result[5] = audioMinSpacing == UINT32_MAX ? 0 : audioMinSpacing;
  result[6] = audioMaxSpacing;
}
struct AudioTrace { uint16_t sequence; uint32_t captureUs, uartUs; };
static AudioTrace audioTrace[32];

bool bluetoothBenchAudioTrace(uint16_t sequence, uint32_t &captureUs, uint32_t &uartUs)
{
  uint32_t mask = __get_PRIMASK();
  __disable_irq();
  const AudioTrace trace = audioTrace[sequence % 32];
  if (!mask) __enable_irq();
  captureUs = trace.captureUs;
  uartUs = trace.uartUs;
  return trace.uartUs && trace.sequence == sequence;
}

static bool cueLinkReady()
{
  const auto mode = audioMode;
  return (mode == BluetoothAudioMode::On && audioTransportConnected()) ||
         (mode == BluetoothAudioMode::Auto && audioReceiverReady(timersGetMsTick()));
}

void bluetoothMirrorPcm(const int16_t* samples, uint16_t count)
{
  if (!cueLinkReady() || !count || count > CUE_SAMPLES) return;
  static uint16_t sequence;
  static int initialIndex = 24;
  ++sequence;
  if (audioCount == 8) {
    ++audioFull;
    ++audioDropped;
    return;
  }

  auto &block = audioQueueBlocks[(audioRead + audioCount) % 8];
  auto *packet = block.bytes;
  block.sequence = sequence;
  block.captureUs = timersGetUsTick();
  packet[0] = 2;
  packet[1] = sequence;
  packet[2] = sequence >> 8;
  const int volume = remoteVolume;
  if (!volume) initialIndex = 0;
  const auto scaled = [&](unsigned i) { return i < count ? (volume == 100 ? int(samples[i]) : int(samples[i]) * volume / 100) : 0; };
  const int firstSample = scaled(0);
  packet[3] = uint16_t(firstSample);
  packet[4] = uint16_t(firstSample) >> 8;
  packet[5] = initialIndex;
  cue_ima ima{firstSample, initialIndex};
  for (unsigned i = 1; i < CUE_SAMPLES; i += 2) {
    unsigned low = cue_ima_encode(&ima, scaled(i));
    unsigned high = i+1 < CUE_SAMPLES ? cue_ima_encode(&ima, scaled(i + 1)) : 0;
    packet[6 + (i-1)/2] = low | (high << 4);
  }
  initialIndex = ima.index;
  unsigned sum = 0, accumulated = 0;
  for (unsigned i = 0; i < CUE_BYTES - 2; ++i) {
    sum += packet[i];
    accumulated += sum;
  }
  packet[CUE_BYTES - 2] = sum % 255;
  packet[CUE_BYTES - 1] = accumulated % 255;
  ++audioCount;
}

void bluetoothPcmService()
{
  updateInternalSpeaker();
  sendHeadphoneCommand();
  if (!audioCount) return;
  if (!cueLinkReady()) {
    audioOffline += audioCount;
    audioDropped += audioCount;
    audioRead = audioCount = 0;
    return;
  }
  const uint32_t now = timersGetUsTick();
  // The mixer produces one block per 10 ms of audio. Discard stale
  // frames before pacing, and allow one fresh frame per audio-task wakeup.
  // A frame uses under 2 ms on the 1 Mbaud wire. Leave room between starts
  // while letting the queue recover after an unusually late wakeup.
  while (audioCount && uint32_t(now - audioQueueBlocks[audioRead].captureUs) > 60000) {
    audioRead = (audioRead + 1) % 8;
    --audioCount;
    ++audioStale;
    ++audioDropped;
  }
  if (!audioCount || uint32_t(now - audioLastWire) < 6000) return;
  const auto &block = audioQueueBlocks[audioRead];

  uint8_t frame[CUE_BYTES + 4];
  const size_t next = encodeUartPacket(block.bytes, sizeof(block.bytes), frame);

  const uint32_t irqState = __get_PRIMASK();
  __disable_irq();
  const uint32_t uartUs = timersGetUsTick();
  const bool queued = cueLinkReady() && stm32SerialTrySendFrame(_bt_usart_ctx, frame, next);
  if (queued) audioTrace[block.sequence % 32] = {block.sequence, block.captureUs, uartUs};
  if (!irqState) __enable_irq();
  if (!queued) {
    ++audioUartBusy;
    return;
  }
  audioRead = (audioRead + 1) % 8;
  --audioCount;
  ++audioSent;
  const uint32_t spacing = uartUs - audioLastWire;
  if (audioLastWire && spacing < 50000) {
    if (spacing < audioMinSpacing) audioMinSpacing = spacing;
    if (spacing > audioMaxSpacing) audioMaxSpacing = spacing;
  }
  audioLastWire = uartUs;
}
#endif

void bluetoothInit(uint32_t baudrate, bool enable)
{
  if (btMaintenance) return;
#if defined(UART4_POSE_AUDIO_BENCH)
  auto port = bluetoothAux();
  if (!port) return;
  if (port->set_pwr) port->set_pwr(1);
#else
#if defined(BT_EN_GPIO)
  gpio_init(BT_EN_GPIO, GPIO_OUT, GPIO_PIN_SPEED_LOW);
#endif
#if defined(BT_PWR_GPIO)
  gpio_init(BT_PWR_GPIO, GPIO_OUT, GPIO_PIN_SPEED_LOW);
#endif
#endif

  etx_serial_init cfg = {
    .baudrate = baudrate,
    .encoding = ETX_Encoding_8N1,
    .direction = ETX_Dir_TX_RX,
    .polarity = ETX_Pol_Normal,
  };

  if (!_bt_usart_ctx) {
#if defined(UART4_POSE_AUDIO_BENCH)
    const auto hw = bluetoothAuxHardware();
    // Construct the descriptor once for the lifetime of the active port.
    // The port and buffers themselves are reserved by serial startup.
    static const stm32_serial_port selectedHardware{
        hw->usart,
        serialBluetoothPort() == SP_AUX3 ? BTModule_STM32Serial.rx_buffer
                                         : hw->rx_buffer,
        BTModule_STM32Serial.tx_buffer,
        true};
    _bt_usart_ctx = STM32SerialDriver.init(
        const_cast<stm32_serial_port*>(&selectedHardware), &cfg);
#else
    _bt_usart_ctx = STM32SerialDriver.init(REF_STM32_SERIAL_PORT(BTModule), &cfg);
#endif
  } else {
    STM32SerialDriver.setBaudrate(_bt_usart_ctx, baudrate);
  }

#if defined(UART4_POSE_AUDIO_BENCH)
  if (port->set_enable) port->set_enable(enable);
#else
#if defined(BT_EN_GPIO)
  gpio_write(BT_EN_GPIO, !enable);
#endif
#if defined(BT_PWR_GPIO)
  gpio_set(BT_PWR_GPIO);
#endif
#endif
}

void bluetoothDisable()
{
  if (btMaintenance) return;
#if defined(UART4_POSE_AUDIO_BENCH)
  auto port = bluetoothAux();
  if (port) {
    if (port->set_enable) port->set_enable(0);
    if (port->set_pwr) port->set_pwr(0);
  }
#else
#if defined(BT_EN_GPIO)
  // Drive the inactive level before enabling the GPIO output.
  gpio_set(BT_EN_GPIO);
  gpio_init(BT_EN_GPIO, GPIO_OUT, GPIO_PIN_SPEED_LOW);
#endif
#if defined(BT_PWR_GPIO)
  gpio_clear(BT_PWR_GPIO);
#endif
#endif
  if (_bt_usart_ctx) {
    STM32SerialDriver.deinit(_bt_usart_ctx);
    _bt_usart_ctx = nullptr;
  }
}

void bluetoothWrite(const void* buffer, uint32_t len)
{
  if (!_bt_usart_ctx || btMaintenance) return;
  STM32SerialDriver.sendBuffer(_bt_usart_ctx, (const uint8_t*)buffer, len);
}

#if defined(UART4_POSE_AUDIO_BENCH) && defined(BLUETOOTH) && !defined(SIMU)
bool bluetoothTryWriteRio(const char* frame, unsigned length)
{
  const uint32_t irqState = __get_PRIMASK();
  __disable_irq();
  const bool queued = _bt_usart_ctx && !btMaintenance &&
      STM32SerialDriver.txCompleted(_bt_usart_ctx) &&
      stm32SerialTrySendFrame(_bt_usart_ctx,
                             reinterpret_cast<const uint8_t*>(frame), length);
  if (!irqState) __enable_irq();
  return queued;
}
#endif

int bluetoothRead(uint8_t* data)
{
  if (!_bt_usart_ctx || btMaintenance) return 0;
  return STM32SerialDriver.getByte(_bt_usart_ctx, data);
}

uint8_t bluetoothIsWriting(void)
{
  if (!_bt_usart_ctx)
    return false;

  return !STM32SerialDriver.txCompleted(_bt_usart_ctx);
}

#if defined(USB_SERIAL)
#include "hal/usb_driver.h"
#include <string.h>
#include <stdio.h>
#include "hal/bluetooth_usb_handshake.h"

// Separate buffers exist only for maintenance; normal Trainer/Telemetry
// retains its 64-byte TX / 256-byte RX configuration.
#if defined(BT_BENCH_TX_DMA)
static const auto btMaintenanceUSART = [] {
  auto config = btUSART;
  config.txDMA = nullptr;
  config.txDMA_Stream = 0;
  config.txDMA_Channel = 0;
  return config;
}();
DEFINE_STM32_SERIAL_PORT(BTMaintenance, btMaintenanceUSART, 256, 64);
#else
DEFINE_STM32_SERIAL_PORT(BTMaintenance, btUSART, 256, 64);
#endif
static BluetoothUsbStats btUsbCounters = {};
static volatile bool btUsbRom = false, btUsbRecover = false, btUsbFinish = false;
static bool btUsbWasOpen = false, btUsbCompleting = false;
static uint32_t btUsbConnectionEpoch = 0;
static volatile bool btUsbSessionSeen = false;
static uint32_t btUsbLastCycle = 0, btUsbOverrunBase = 0, btUsbErrorBase = 0;
static BluetoothUsbHandshake btUsbHandshake;
static uint32_t btUsbDfuBaud = 115200;
static bool btUsbSwitchPending = false;
static unsigned btUsbAckPos = 0;
static uint32_t btUsbSwitchCycle = 0;

static uint32_t btCyclesUs(uint32_t cycles) {
  return cycles / (SystemCoreClock / 1000000);
}
static void btMax(uint32_t& value, uint32_t candidate) {
  if (candidate > value) value = candidate;
}
static void bluetoothUsbPoll()
{
  if (!btMaintenance || !_bt_usart_ctx) return;
  bool open = usbSerialMaintenanceOpen();
  uint32_t epoch = usbSerialMaintenanceConnectionEpoch();
  if (open != btUsbWasOpen || epoch != btUsbConnectionEpoch) {
    // A host can close/reopen between SOFs. Observe control-request epochs,
    // not just the sampled DTR level, before accepting management commands.
    btUsbConnectionEpoch = epoch;
    // The first OUT packet may arrive before this SOF observes DTR.
    // Discard only on close; preserve a newly arrived host query on open.
    if (!open) usbSerialMaintenanceDiscard();
    btUsbHandshake.reset(); btUsbCompleting = false; btUsbLastCycle = 0;
    if (open) {
      STM32SerialDriver.clearRxBuffer(_bt_usart_ctx);
      btUsbOverrunBase = stm32SerialRxOverruns(_bt_usart_ctx);
      btUsbErrorBase = stm32SerialRxErrors(_bt_usart_ctx);
      // New host connection explicitly retries a retained ROM session.
      btUsbRecover = false;
    } else if (btUsbRom) btUsbRecover = true;
    btUsbWasOpen = open;
  }
  if (!open) return;
  // A completion acknowledgment owns the USB IN ring until delivered.
  // Do not forward application boot chatter or more ROM traffic meanwhile.
  if (btUsbCompleting) return;
  // A failed UART stream must not block management status/FINISH on a fresh
  // connection. Module reboot chatter can cause framing errors after a
  // verified flash; no such bytes may resume binary forwarding.
  if (btUsbRecover && btUsbHandshake.ready()) return;
  uint32_t cycle = DWT->CYCCNT;
  if (btUsbLastCycle)
    btMax(btUsbCounters.serviceGapMaxUs, btCyclesUs(cycle - btUsbLastCycle));
  btUsbLastCycle = cycle;
  if (btUsbSwitchPending && btUsbAckPos == 13 &&
      btCyclesUs(cycle - btUsbSwitchCycle) >= 20000 &&
      STM32SerialDriver.txCompleted(_bt_usart_ctx)) {
    STM32SerialDriver.setBaudrate(_bt_usart_ctx, btUsbDfuBaud);
    btUsbSwitchPending = false;
  }
  auto pending = usbSerialMaintenancePending();
  btMax(btUsbCounters.usbPendingHighWater, pending);
  btMax(btUsbCounters.hostQueueMaxUs, btCyclesUs(usbSerialMaintenanceAgeCycles()));
  btMax(btUsbCounters.moduleQueueMaxUs, btCyclesUs(stm32SerialRxAgeCycles(_bt_usart_ctx)));
  btUsbCounters.rxHighWater = stm32SerialRxHighWater(_bt_usart_ctx);
  btUsbCounters.overruns = stm32SerialRxOverruns(_bt_usart_ctx);
  btUsbCounters.uartErrors = stm32SerialRxErrors(_bt_usart_ctx);
  if (btUsbCounters.overruns != btUsbOverrunBase ||
      btUsbCounters.uartErrors != btUsbErrorBase) {
    btUsbRecover = true;
    if (btUsbHandshake.ready()) return;
  }
  // Do not enter the ROM automatically. The first complete host line must
  // explicitly request DOWNLOAD after the UI/AT authorization handshake.
  uint8_t byte;
  for (unsigned budget = 0; budget < 64; ++budget) {
    if (btUsbRecover && btUsbHandshake.ready()) break;
    if (!usbSerialMaintenancePeek(&byte)) break;
    if (!btUsbHandshake.ready() || !btUsbRom) {
      usbSerialMaintenanceConsume();
      auto event = btUsbHandshake.feed(byte);
      if (event == BluetoothUsbHandshake::PROBE) {
        btUsbSessionSeen = true;
        char banner[64];
        snprintf(banner, sizeof(banner), "OK+BRIDGE:2,%lu,%s\r\n",
                 (unsigned long)btUsbDfuBaud, btUsbRom ? "RECOVERY" : "READY");
        for (const char* c=banner; *c; ++c) usbSerialMaintenanceWrite(*c);
      } else if (event == BluetoothUsbHandshake::STATUS) {
        char status[240];
        snprintf(status,sizeof(status),
          "OK+BRIDGE:STATUS,tx=%lu,rx=%lu,overrun=%lu,error=%lu,txPending=%lu,rxHwm=%lu,txHwm=%lu,gapUs=%lu,rom=%u\r\n",
          (unsigned long)btUsbCounters.toModule,(unsigned long)btUsbCounters.toHost,
          (unsigned long)btUsbCounters.overruns,(unsigned long)btUsbCounters.uartErrors,
          (unsigned long)stm32SerialTxPending(_bt_usart_ctx),
          (unsigned long)btUsbCounters.rxHighWater,(unsigned long)btUsbCounters.txHighWater,
          (unsigned long)btUsbCounters.serviceGapMaxUs,(unsigned)btUsbRom);
        for (const char* c=status; *c; ++c) usbSerialMaintenanceWrite(*c);
      } else if (event == BluetoothUsbHandshake::FINISH) {
        // FINISH is recognized only before PROBE on a fresh connection.
        // Binary ROM payloads can never be interpreted as bridge commands.
        const char* ack = btUsbRom ? "OK+BRIDGE:FINISH\r\n" : "ERROR\r\n";
        if (usbSerialFreeSpace() < strlen(ack)) {
          btUsbRecover = true; return;
        }
        for (const char* c=ack; *c; ++c) usbSerialMaintenanceWrite(*c);
        if (btUsbRom) {
          btUsbCompleting = true;
          // This confirms receipt, not successful module restart. The
          // Bluetooth task still requires a fresh role/identity handshake.
          usbSerialMaintenanceFlush([]() { btUsbFinish = true; });
        }
        return;
      } else if (event == BluetoothUsbHandshake::DOWNLOAD && !btUsbRom) {
        const char* command = "AT+DOWNLOAD\r\n";
        while (*command) {
          if (!stm32SerialTrySendByte(_bt_usart_ctx, *command++)) {
            btUsbRecover = true; return;
          }
          ++btUsbCounters.toModule;
        }
        btUsbRom = true;
        btUsbSwitchPending = btUsbDfuBaud != 115200;
        btUsbAckPos = 0;
      }
    } else {
      if (btUsbSwitchPending) break;
      if (!stm32SerialTrySendByte(_bt_usart_ctx, byte)) break;
      usbSerialMaintenanceConsume();
      ++btUsbCounters.toModule;
    }
  }
  btMax(btUsbCounters.txHighWater, stm32SerialTxPending(_bt_usart_ctx));
  if (!btUsbHandshake.ready() || btUsbRecover) return;
  for (unsigned budget = 0; budget < 256 && usbSerialFreeSpace(); ++budget) {
    if (!STM32SerialDriver.getByte(_bt_usart_ctx, &byte)) break;
    if (!usbSerialMaintenanceWrite(byte)) { btUsbRecover = true; break; }
    ++btUsbCounters.toHost;
    if (btUsbSwitchPending && btUsbAckPos < 13) {
      static constexpr char ack[] = "OK+DOWNLOAD\r\n";
      if (byte == ack[btUsbAckPos]) ++btUsbAckPos;
      else btUsbAckPos = byte == ack[0] ? 1 : 0;
      if (btUsbAckPos == 13) btUsbSwitchCycle = cycle;
    }
  }
}
bool bluetoothUsbStart(uint32_t dfuBaud)
{
  if (!_bt_usart_ctx || btMaintenance) return false;
  uint32_t prim = __get_PRIMASK(); __disable_irq();
  STM32SerialDriver.deinit(_bt_usart_ctx);
  etx_serial_init cfg = {115200, ETX_Encoding_8N1, ETX_Dir_TX_RX, ETX_Pol_Normal};
  auto hardware = REF_STM32_SERIAL_PORT(BTMaintenance);
#if defined(UART4_POSE_AUDIO_BENCH)
  if (serialBluetoothPort() != SP_AUX3) hardware = bluetoothAux()->hw_def;
#endif
  _bt_usart_ctx = STM32SerialDriver.init(hardware, &cfg);
  btUsbDfuBaud = dfuBaud; btUsbSwitchPending = false; btUsbAckPos = 0;
  btUsbCounters = {};
  btUsbRom = btUsbRecover = btUsbFinish = btUsbWasOpen = btUsbCompleting = false;
  btUsbLastCycle = 0; btUsbHandshake.reset(); btUsbSessionSeen = false;
  btUsbConnectionEpoch = usbSerialMaintenanceConnectionEpoch();
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  btMaintenance = _bt_usart_ctx != nullptr;
  if (btMaintenance) usbSerialMaintenanceBegin(bluetoothUsbPoll);
  if (!prim) __enable_irq();
  return btMaintenance;
}
void bluetoothUsbStop()
{
  uint32_t prim = __get_PRIMASK(); __disable_irq();
  usbSerialMaintenanceEnd();
  if (_bt_usart_ctx) STM32SerialDriver.deinit(_bt_usart_ctx);
  _bt_usart_ctx = nullptr; btMaintenance = false;
  if (!prim) __enable_irq();
}
bool bluetoothUsbOpen() { return usbSerialMaintenanceOpen(); }
bool bluetoothUsbSessionStarted() { return btUsbSessionSeen; }
bool bluetoothUsbRomRequested() { return btUsbRom; }
bool bluetoothUsbFinishRequested() { return btUsbFinish; }
bool bluetoothUsbRecovery() { return btUsbRecover; }
void bluetoothUsbSetRecovery() { btUsbRecover = true; }
BluetoothUsbStats bluetoothUsbStats()
{
  uint32_t prim = __get_PRIMASK(); __disable_irq();
  auto result = btUsbCounters;
  if (!prim) __enable_irq();
  return result;
}
#endif
