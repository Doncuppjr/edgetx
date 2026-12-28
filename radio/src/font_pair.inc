#include "gui/colorlcd/lv96/font_inflate.h"
#include "thirdparty/lz4/lz4.h"

namespace fontpair {
struct Cut { unsigned src, end; };
struct Asset {
  unsigned id;
  const uint8_t* lz;
  unsigned lbytes;
  const uint8_t* df;
  unsigned dbytes;
  const Cut* cuts;
  unsigned size, prefix, head, tail;
};
#include FONT_PROBE_DATA
constexpr unsigned capacity = 73728;
struct Result { unsigned wall, cpu, extra; };

static bool original(const Asset& f, uint8_t* buf, Result& r, bool check)
{
  unsigned pos = 0, offset = 0;
  uint32_t crc = ~0u;
  auto handle = xTaskGetCurrentTaskHandle();
  for (auto c = f.cuts; pos < f.size; ++c) {
    unsigned hist = pos ? 65536 : 0;
    unsigned len = c->end - pos;
    if (!len || hist + len > capacity || c->src > f.lbytes) return false;
    auto dst = (char*)buf + hist;
    auto src = (const char*)f.lz + offset;
    auto t = timersGetUsTick();
    auto cpu = ulTaskGetRunTimeCounter(handle);
    // Original byte stream, stopped at match boundaries. No recompression.
    int n = c->end == f.size ?
        (pos ? LZ4_decompress_safe_usingDict(src, dst, f.lbytes-offset, len,
                                             (const char*)buf, hist)
             : LZ4_decompress_safe(src, dst, f.lbytes, len)) :
        LZ4_decompress_safe_partial_usingDict(src, dst, f.lbytes-offset, len,
                                             len, (const char*)buf, hist);
    r.cpu += ulTaskGetRunTimeCounter(handle) - cpu;
    r.wall += timersGetUsTick() - t;
    if (n != (int)len) return false;
    if (check) {
      if (!pos && ~benchCrc(~0u, buf, 8192) != f.head) return false;
      unsigned skip = pos ? 0 : 8192;
      crc = benchCrc(crc, buf + hist + skip, len - skip);
    }
    if (c->end < f.size) {
      // GX12 only. Exclude history relocation from decoder timings.
      t = timersGetUsTick();
      memmove(buf, buf + hist + len - 65536, 65536);
      r.extra += timersGetUsTick() - t;
    }
    pos = c->end;
    offset = c->src;
  }
  return !check || ~crc == f.tail;
}

struct Ring {
  uint8_t* buf;
  uint8_t& operator[](unsigned i) const
  {
    return buf[i < 8192 ? i : 8192 + ((i - 8192) & 32767)];
  }
};
struct Check {
  Ring ring;
  unsigned* pos;
  uint32_t* crc;
  uint8_t& operator[](unsigned i) const
  {
    auto& b = ring[i];
    if (i == *pos) {
      if (i >= 40960) *crc = benchCrc(*crc, &b, 1);
      ++*pos;
    }
    return b;
  }
};

static bool packed(const Asset& f, uint8_t* buf, Result& r, bool check)
{
  auto handle = xTaskGetCurrentTaskHandle();
  uint32_t crc = ~0u;
  unsigned pos = 0;
  auto t = timersGetUsTick();
  auto cpu = ulTaskGetRunTimeCounter(handle);
  bool ok = f.size <= capacity ?
      fontinflate::decode(f.df, f.dbytes, buf, f.size) :
      check ? fontinflate::decode(f.df, f.dbytes, Check{{buf}, &pos, &crc}, f.size) :
              fontinflate::decode(f.df, f.dbytes, Ring{buf}, f.size);
  if (!ok) return false;
  auto decoded = ulTaskGetRunTimeCounter(handle);
  for (unsigned i = 8; i < f.prefix; ++i) buf[i] += buf[i - 8];
  r.cpu = ulTaskGetRunTimeCounter(handle) - cpu;
  r.wall = timersGetUsTick() - t;
  r.extra = r.cpu - (decoded - cpu);
  if (!check) return true;
  if (f.size <= capacity)
    crc = benchCrc(crc, buf + 8192, f.size - 8192);
  else {
    if (pos != f.size) return false;
    for (unsigned i = f.size - 32768; i < f.size; ++i)
      crc = benchCrc(crc, &Ring{buf}[i], 1);
  }
  return ~crc == f.tail && ~benchCrc(~0u, buf, 8192) == f.head;
}
} // namespace fontpair

static int cliFonts(const char** argv)
{
  using namespace fontpair;
  if (!benchUsb() || !argv[1]) return -1;
  auto state = mono::state.load();
  if (state != mono::Idle && state != mono::Done) return -1;
  bool check = !strcmp(argv[1], "check");
  bool idle = !strcmp(argv[1], "idle");
  bool lz = !strcmp(argv[1], "lz4");
  if (!lz && !check && !idle && strcmp(argv[1], "run")) return -1;
  auto buf = (uint8_t*)malloc(capacity);
  if (!buf) { cliSerialPrint("No scratch RAM"); return -1; }
  Result res[5] = {};
  mono::mix = {};
  mono::mix.low = UINT32_MAX;
  bool ok = true;
  mono::state.store(mono::Fonts);
  if (idle) vTaskDelay(pdMS_TO_TICKS(1000));
  else for (auto& f : assets) {
    auto& r = res[f.id];
    if ((lz || check) && !original(f, buf, r, check)) { ok = false; break; }
    if ((!lz || check) && !packed(f, buf, r, check)) { ok = false; break; }
  }
  mono::state.store(mono::Idle);
  free(buf);
  if (!ok) { cliSerialPrint("CRC or decoder error"); return -1; }
  if (check) {
    cliSerialPrint("PASS %s %u", language, unsigned(SystemCoreClock));
    return 0;
  }
  auto& m = mono::mix;
  cliSerialPrint("M %s %u %u %u %u %u %u %u %u %u %u", language,
                 m.samples,m.sum,m.low,m.high,m.over15,m.over2,m.work,m.peak,
                 m.near10,m.near50);
  if (!idle) for (auto& f : assets) {
    auto& r = res[f.id];
    cliTxWait(100);
    cliSerialPrint("D %u %u %u %u %u", f.id, f.size, r.wall, r.cpu, r.extra);
  }
  return 0;
}
