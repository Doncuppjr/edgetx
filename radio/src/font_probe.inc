#ifdef FONT_PROBE_PAIR
#include "font_pair.inc"
#else
#include "gui/colorlcd/lv96/font_inflate.h"

namespace fontprobe {
struct Asset {
  const uint8_t* data;
  unsigned bytes, size, prefix, crc, tail;
};
#include FONT_PROBE_DATA

// Keep the delta-coded prefix and a complete 32 KiB DEFLATE history.
// This replaces only the destination indexing, not the decoder.
static uint8_t window[8192 + 32768] __DMA;
struct Output {
  uint8_t& operator[](unsigned i) const
  {
    return window[i < 8192 ? i : 8192 + ((i - 8192) & 32767)];
  }
};

// Untimed second pass. Consume bytes just before their slots are reused.
struct Check {
  uint32_t pos = 0, crc = ~0u;
  uint8_t& operator[](unsigned i)
  {
    auto& byte = Output{}[i];
    if (i == pos) {
      if (pos >= sizeof(window)) crc = benchCrc(crc, &byte, 1);
      ++pos;
    }
    return byte;
  }
};
struct Verify {
  Check* check;
  uint8_t& operator[](unsigned i) const { return (*check)[i]; }
};
static void restore(const Asset& f)
{
  for (unsigned i = 8; i < f.prefix; ++i) window[i] += window[i - 8];
}
static bool verify(const Asset& f)
{
  Check check;
  if (!fontinflate::decode(f.data, f.bytes, Verify{&check}, f.size)) return false;
  restore(f);
  // Check prefix separately from the rolling window with a second CRC stream.
  uint32_t tail = check.crc;
  for (unsigned i = f.size > sizeof(window) ? f.size - 32768 : 8192; i < f.size; ++i)
    tail = benchCrc(tail, &Output{}[i], 1);
  return check.pos == f.size && ~tail == f.tail &&
         ~benchCrc(~0u, window, 8192) == f.crc;
}
}  // namespace fontprobe

static int cliFonts(const char **argv)
{
  using namespace fontprobe;
  if (!benchUsb() || !argv[1]) return -1;
  auto state = mono::state.load();
  if (state != mono::Idle && state != mono::Done) return -1;
  if (!strcmp(argv[1], "check")) {
    for (auto& f : assets) {
      if (!verify(f)) {
        cliSerialPrint("BAD %u", f.size);
        return -1;
      }
    }
    cliSerialPrint("PASS %s %u", language, unsigned(SystemCoreClock));
    return 0;
  }
  const bool idle = !strcmp(argv[1], "idle");
  if (!idle && strcmp(argv[1], "run")) return -1;
  struct Result { unsigned wall, cpu, delta; };
  Result results[5] = {};
  mono::mix = {};
  mono::mix.low = UINT32_MAX;
  bool ok = true;
  mono::state.store(mono::Fonts);
  if (idle) {
    vTaskDelay(pdMS_TO_TICKS(1000));
  } else {
    auto handle = xTaskGetCurrentTaskHandle();
    for (unsigned i = 0; i < 5; ++i) {
      auto& f = assets[i];
      auto start = timersGetUsTick();
      auto t = ulTaskGetRunTimeCounter(handle);
      ok = fontinflate::decode(f.data, f.bytes, Output{}, f.size);
      if (!ok) break;
      auto decoded = ulTaskGetRunTimeCounter(handle);
      restore(f);
      auto end = ulTaskGetRunTimeCounter(handle);
      results[i] = {timersGetUsTick() - start, end - t, end - decoded};
    }
  }
  mono::state.store(mono::Idle);
  if (!ok) return -1;
  auto& m = mono::mix;
  cliSerialPrint("M %s %u %u %u %u %u %u %u %u %u %u", language,
                 m.samples,m.sum,m.low,m.high,m.over15,m.over2,m.work,m.peak,
                 m.near10,m.near50);
  if (!idle) {
    for (unsigned i = 0; i < 5; ++i) {
      auto& r = results[i];
      cliTxWait(100);
      cliSerialPrint("D %u %u %u %u %u", i, assets[i].size, r.wall, r.cpu, r.delta);
    }
  }
  return 0;
}
#endif
