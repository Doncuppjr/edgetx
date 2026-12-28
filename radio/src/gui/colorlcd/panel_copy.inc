// Direct RGB565 display buffers and wallpapers share external memory. Batch
// reads and writes through internal SRAM to reduce SDRAM bus turnarounds.
// Only the synchronous display blend callback owns the scratch buffer.

alignas(32) static uint8_t panelScratch[1024];

// The caller supplies word-aligned buffers and whole 32-byte blocks.
// No IRQ masking, peripheral ownership or cache maintenance required.
static inline void copyBlocks(uint8_t *dst, const uint8_t *src, size_t bytes)
{
  while (bytes) {
    asm volatile("ldmia %0!, {r2-r6,r8-r10}\n\t"
                 "stmia %1!, {r2-r6,r8-r10}"
                 : "+&r"(src), "+&r"(dst)
                 :
                 : "r2","r3","r4","r5","r6","r8","r9","r10","memory");
    bytes -= 32;
  }
}

// A clear bit means this tile still contains the immutable wallpaper in
// this particular framebuffer. Unknown content always starts dirty.
constexpr unsigned tileWidth = 32, tileHeight = 8;
constexpr unsigned columns = (LCD_W + tileWidth - 1) / tileWidth;
static_assert(columns <= 32 && LCD_W % 16 == 0);
constexpr uint32_t allTiles = UINT32_MAX >> (32 - columns);
static uint32_t dirty[2][(LCD_H + tileHeight - 1) / tileHeight];
static const void *wallpaper;
static bool trackDisplay;

void panelWallpaper(const void *data)
{
  wallpaper = data;
  memset(dirty, 0xff, sizeof(dirty));
}

static uint32_t *panelMap(void *buf)
{
  if (!trackDisplay || !wallpaper || !buf) return nullptr;
  if (buf == LCD_FIRST_FRAME_BUFFER) return dirty[0];
  if (buf == LCD_SECOND_FRAME_BUFFER) return dirty[1];
  return nullptr;
}

void panelDamage(void *buf, const lv_area_t *area)
{
  auto map = panelMap(buf);
  if (!map) return;
  const lv_area_t screen = {0, 0, LCD_W - 1, LCD_H - 1};
  lv_area_t a;
  if (!lv_area_intersect(&a, area, &screen)) return;
  const uint32_t bits = (UINT32_MAX << (a.x1 / tileWidth)) &
                        (UINT32_MAX >> (31 - a.x2 / tileWidth));
  for (unsigned y = a.y1 / tileHeight; y <= a.y2 / tileHeight; ++y)
    map[y] |= bits;
}


static void stagedCopy(uint8_t *dst, const uint8_t *src, size_t bytes)
{
  for (size_t i = 0; i < bytes; i += sizeof(panelScratch)) {
    const size_t left = bytes - i;
    const size_t n = left < sizeof(panelScratch) ? left : sizeof(panelScratch);
    copyBlocks(panelScratch, src + i, n);
    copyBlocks(dst + i, panelScratch, n);
  }
}

// Combine adjacent damaged tiles into spans, including a short last row.
static size_t restoreTiles(uint32_t *map, uint8_t *dst, const uint8_t *src,
                           unsigned top, unsigned bottom)
{
  constexpr unsigned pitch = LCD_W * 2;
  size_t copied = 0;
  for (unsigned y = top; y < bottom; y += tileHeight) {
    auto &row = map[y / tileHeight];
    uint32_t bits = row & allTiles;
    row = 0;
    if (!bits) continue;
    const unsigned h = bottom - y < tileHeight ? bottom - y : tileHeight;
    if (bits == allTiles) {
      stagedCopy(dst + (y - top)*pitch, src + (y - top)*pitch, h*pitch);
      copied += h*pitch;
      continue;
    }
    while (bits) {
      unsigned first = __builtin_ctz(bits);
      unsigned end = first + __builtin_ctz(~(bits >> first));
      bits &= end == 32 ? 0u : UINT32_MAX << end;
      unsigned x = first * tileWidth;
      unsigned right = end * tileWidth < LCD_W ? end * tileWidth : LCD_W;
      unsigned n = (right - x) * 2;
      for (unsigned line = y; line < y + h; ++line) {
        unsigned offset = (line - top) * pitch + x * 2;
        stagedCopy(dst + offset, src + offset, n);
      }
      copied += n*h;
    }
  }
  return copied;
}


#include "lv96/panel.inc"
