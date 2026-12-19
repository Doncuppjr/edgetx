/*
 * Copyright (C) EdgeTX
 * SPDX-License-Identifier: GPL-2.0-only
 */

#if defined(UART4_POSE_AUDIO_BENCH) && defined(BLUETOOTH) && !defined(SIMU)
#include "edgetx.h"
#include "hal/usb_driver.h"
#include "rio_model_files.h"

#if defined(STORAGE_MODELSLIST) && defined(COLORLCD) && defined(GUI)
#include <cstdlib>
#include "gui/colorlcd/model/model_select.h"
#include "storage/modelslist.h"
#include "storage/sdcard_common.h"
#include "thirdparty/lz4/lz4.h"

namespace {
enum Status : uint8_t { Applied, NotFound, Invalid, Live, Storage, Unsupported };
enum Command : uint8_t {
  Backup = 0x80, Read, Duplicate, Select, BeginRestore, FinishRestore, Abort,
  Write = 0x90
};
constexpr unsigned MaxModelBytes = UINT16_MAX;
constexpr unsigned ReplyBytes = 10;
constexpr char StageName[] = "riostage.yml";
constexpr char StagePath[] = RADIO_PATH "/riostage.yml";
#if defined(PCBTX16SMK3)
constexpr uint8_t Board = 1;
#else
constexpr uint8_t Board = 2;
#endif

struct Transfer {
  uint8_t* data = nullptr;
  unsigned size = 0;
  unsigned written = 0;
  unsigned sequence = 0;
  unsigned expandedSize = 0;
  tmr10ms_t touched = 0;
  bool restoring = false;

  void clear()
  {
    free(data);
    *this = {};
  }

  bool allocate(unsigned length, tmr10ms_t now, bool write)
  {
    clear();
    if (!length || length > MaxModelBytes) return false;
    data = static_cast<uint8_t*>(malloc(length));
    if (!data) return false;
    size = length;
    touched = now;
    restoring = write;
    return true;
  }
} transfer;

uint32_t getLe(const uint8_t* data, unsigned count)
{
  uint32_t value = 0;
  for (unsigned i = 0; i < count; ++i) value |= uint32_t(data[i]) << (i * 8);
  return value;
}

void putLe(uint8_t* data, uint32_t value, unsigned count)
{
  for (unsigned i = 0; i < count; ++i) data[i] = value >> (i * 8);
}

uint32_t fileCrc()
{
  uint32_t crc = UINT32_MAX;
  for (unsigned i = 0; i < transfer.size; ++i) {
    crc ^= transfer.data[i];
    for (unsigned bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0);
  }
  return ~crc;
}

ModelCell* findModel(uint32_t wanted)
{
  ModelCell* found = nullptr;
  for (auto* model : modelCellManager) {
    uint32_t hash = 2166136261u;
    for (const char* ch = model->modelFilename; *ch; ++ch)
      hash = (hash ^ uint8_t(*ch)) * 16777619u;
    if (hash == wanted) {
      if (found) return nullptr;
      found = model;
    }
  }
  return found;
}

bool flushModel()
{
  storageFlushCurrentModel();
  storageCheck(true);
  return !(storageDirtyMsk & EE_MODEL);
}

uint8_t backupModelFile(ModelCell* model, uint8_t* reply, tmr10ms_t now)
{
  transfer.clear();
  if (model == modelCellManager.getCurrentModel() && !flushModel()) return Storage;
  char path[sizeof(MODELS_PATH) + LEN_MODEL_FILENAME + 2];
  getModelPath(path, model->modelFilename);
  FIL file;
  if (f_open(&file, path, FA_READ) != FR_OK) return Storage;
  const auto size = f_size(&file);
  UINT read = 0;
  const bool valid = size > 0 && size <= MaxModelBytes &&
      transfer.allocate(size, now, false) &&
      f_read(&file, transfer.data, size, &read) == FR_OK && read == size;
  const auto closed = f_close(&file);
  if (!valid || closed != FR_OK) {
    transfer.clear();
    return Storage;
  }
  auto* workspace = malloc(LZ4_sizeofState());
  auto* packed = static_cast<uint8_t*>(malloc(transfer.size));
  if (workspace && packed) {
    const auto length = LZ4_compress_fast_extState(workspace,
        reinterpret_cast<const char*>(transfer.data), reinterpret_cast<char*>(packed),
        transfer.size, transfer.size - 1, 1);
    if (length > 0) {
      std::swap(transfer.data, packed);
      transfer.expandedSize = transfer.size;
      transfer.size = length;
    }
  }
  free(workspace);
  free(packed);
  putLe(reply, transfer.size, 2);
  putLe(reply + 2, fileCrc(), 4);
  reply[6] = Board;
  putLe(reply + 7, transfer.expandedSize, 2);
  return Applied;
}

uint8_t addModelFile(ModelCell* source)
{
  char name[LEN_MODEL_FILENAME + 1] = MODEL_FILENAME_PATTERN;
  if (!findNextFileIndex(name, LEN_MODEL_FILENAME, MODELS_PATH)) return Storage;
  if (source) {
    if (source == modelCellManager.getCurrentModel() && !flushModel()) return Storage;
    if (sdCopyFile(source->modelFilename, MODELS_PATH, name, MODELS_PATH)) {
      char path[sizeof(MODELS_PATH) + LEN_MODEL_FILENAME + 2];
      getModelPath(path, name);
      f_unlink(path);
      return Storage;
    }
    auto* copy = modelCellManager.addModel(name, true, source);
    copy->setUniqueName();
    copy->updateModelFile();
  } else {
    FIL file;
    if (f_open(&file, StagePath, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return Storage;
    UINT written = 0;
    const auto result = f_write(&file, transfer.data, transfer.size, &written);
    const auto closed = f_close(&file);
    PartialModel model{};
    char path[sizeof(MODELS_PATH) + LEN_MODEL_FILENAME + 2];
    getModelPath(path, name);
    if (result != FR_OK || closed != FR_OK || written != transfer.size) {
      f_unlink(StagePath);
      return Storage;
    }
    if (readModel(StageName, reinterpret_cast<uint8_t*>(&model), sizeof(model), RADIO_PATH)) {
      f_unlink(StagePath);
      return Invalid;
    }
    if (f_rename(StagePath, path) != FR_OK) {
      f_unlink(StagePath);
      return Storage;
    }
    auto* restored = modelCellManager.addModel(name);
    restored->updateModelCell();
  }
  return Applied;
}
}

uint8_t rioModelFilesCommand(const uint8_t (&request)[7], uint8_t* reply,
                             tmr10ms_t now, bool modelLive)
{
  const uint8_t command = request[1];
  if (command == Abort) {
    transfer.clear();
    return Applied;
  }
  if (!sdMounted() || usbPluggedInStorageMode()) return Storage;
  if (modelLive && command != Backup && command != Read) {
    transfer.clear();
    return Live;
  }
  switch (command) {
    case Backup:
    case Duplicate:
    case Select: {
      auto* model = findModel(getLe(request + 2, 4));
      if (!model) return NotFound;
      if (command == Backup) return backupModelFile(model, reply, now);
      if (command == Duplicate) return addModelFile(model);
      return selectModelCell(model) ? Applied : Storage;
    }
    case Read: {
      const auto offset = getLe(request + 2, 2);
      if (!transfer.data || transfer.restoring || offset >= transfer.size) return Invalid;
      memcpy(reply, transfer.data + offset, std::min<unsigned>(ReplyBytes, transfer.size - offset));
      transfer.touched = now;
      return Applied;
    }
    case BeginRestore: {
      if (request[4] != Board) return Unsupported;
      const auto length = getLe(request + 2, 2);
      const auto expanded = getLe(request + 5, 2);
      if (expanded && expanded <= length) return Invalid;
      if (!transfer.allocate(length, now, true)) return Storage;
      transfer.expandedSize = expanded;
      return Applied;
    }
    case FinishRestore: {
      const bool intact = transfer.data && transfer.restoring && transfer.written == transfer.size &&
                          fileCrc() == getLe(request + 2, 4);
      if (!intact) {
        transfer.clear();
        return Invalid;
      }
      if (transfer.expandedSize) {
        auto* unpacked = static_cast<uint8_t*>(malloc(transfer.expandedSize));
        if (!unpacked) {
          transfer.clear();
          return Storage;
        }
        const auto length = LZ4_decompress_safe(reinterpret_cast<const char*>(transfer.data),
            reinterpret_cast<char*>(unpacked), transfer.size, transfer.expandedSize);
        if (length != int(transfer.expandedSize)) {
          free(unpacked);
          transfer.clear();
          return Invalid;
        }
        std::swap(transfer.data, unpacked);
        free(unpacked);
        transfer.size = length;
      }
      const auto status = addModelFile(nullptr);
      transfer.clear();
      return status;
    }
    default:
      if ((command & 0xf0) != Write || !transfer.data || !transfer.restoring ||
          transfer.written == transfer.size || (command & 0xf) != (transfer.sequence & 0xf))
        return Invalid;
      const unsigned count = std::min(5u, transfer.size - transfer.written);
      memcpy(transfer.data + transfer.written, request + 2, count);
      transfer.written += count;
      ++transfer.sequence;
      transfer.touched = now;
      return Applied;
    }
}

void rioModelFilesTick(tmr10ms_t now)
{
  if (transfer.data && (tmr10ms_t(now - transfer.touched) >= 3000 || !sdMounted() ||
                        usbPluggedInStorageMode()))
    transfer.clear();
}
#else
uint8_t rioModelFilesCommand(const uint8_t (&)[7], uint8_t*, tmr10ms_t, bool) { return 5; }
void rioModelFilesTick(tmr10ms_t) {}
#endif
#endif
