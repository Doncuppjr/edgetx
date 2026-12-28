// Direct RGB565 display buffers and wallpapers share external memory. Batch
// reads and writes through internal SRAM to reduce SDRAM bus turnarounds.
// Only the synchronous display blend callback owns the scratch buffer.
#ifndef ETX_PANEL_96
#include <lvgl/src/draw/sw/lv_draw_sw.h>
#endif
#ifdef LIVE_RENDER_PROBE
#include "render_probe.h"
extern unsigned dmaProbeMode;
#endif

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
#ifdef LIVE_RENDER_PROBE
  if (dmaProbeMode == 8) return nullptr;
#endif
#ifdef ETX_PANEL_96
  if (buf == LCD_FIRST_FRAME_BUFFER) return dirty[0];
  if (buf == LCD_SECOND_FRAME_BUFFER) return dirty[1];
#else
  if (buf == disp_buf.buf1) return dirty[0];
  if (buf == disp_buf.buf2) return dirty[1];
#endif
  return nullptr;
}

#ifdef ETX_WIDGET_TEXT_PROBE
namespace widgetText { void damage(const lv_area_t&); }
#endif
void panelDamage(void *buf, const lv_area_t *area)
{
#ifdef ETX_WIDGET_TEXT_PROBE
  widgetText::damage(*area);
#endif
  auto map = panelMap(buf);
  if (!map) return;
  const lv_area_t screen = {0, 0, LCD_W - 1, LCD_H - 1};
  lv_area_t a;
#ifdef ETX_PANEL_96
  if (!lv_area_intersect(&a, area, &screen)) return;
#else
  if (!_lv_area_intersect(&a, area, &screen)) return;
#endif
  const uint32_t bits = (UINT32_MAX << (a.x1 / tileWidth)) &
                        (UINT32_MAX >> (31 - a.x2 / tileWidth));
  for (unsigned y = a.y1 / tileHeight; y <= a.y2 / tileHeight; ++y)
    map[y] |= bits;
}

#ifndef ETX_PANEL_96
static void panelSync(lv_draw_ctx_t *ctx, void *dst, lv_coord_t stride,
                      const lv_area_t *area, void *src, lv_coord_t srcStride,
                      const lv_area_t *srcArea)
{
  panelDamage(dst, area);
  lv_draw_sw_buffer_copy(ctx, dst, stride, area, src, srcStride, srcArea);
}

#endif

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

#ifdef LIVE_RENDER_PROBE
void panelResetDamage()
{
  memset(dirty, 0xff, sizeof(dirty));
}

#endif

#ifdef ETX_PANEL_96
#include "lv96/panel.inc"
#else
static bool copyPanelRows(lv_draw_ctx_t *ctx, const lv_draw_sw_blend_dsc_t *d)
{
  if (!d->src_buf || d->opa < LV_OPA_MAX || d->mask_buf ||
      d->blend_mode != LV_BLEND_MODE_NORMAL || !ctx->buf ||
      (ctx->buf != disp_buf.buf1 && ctx->buf != disp_buf.buf2))
    return false;

  // Require equal contiguous pitches. A vertically clipped band may start
  // at different rows in the source image and the display buffer.
  lv_area_t a;
  if (lv_area_get_width(d->blend_area) != LCD_W ||
      lv_area_get_width(ctx->buf_area) != LCD_W ||
      !_lv_area_intersect(&a, d->blend_area, ctx->clip_area) ||
      lv_area_get_width(&a) != LCD_W || a.x1 != ctx->buf_area->x1 ||
      a.y1 < ctx->buf_area->y1 || a.y2 > ctx->buf_area->y2)
    return false;

  constexpr size_t pitch = LCD_W * sizeof(lv_color_t);
  auto dst = static_cast<uint8_t *>(ctx->buf) + pitch * (a.y1 - ctx->buf_area->y1);
  auto src = reinterpret_cast<const uint8_t *>(d->src_buf) +
             pitch * (a.y1 - d->blend_area->y1);
  const size_t bytes = pitch * lv_area_get_height(&a);
  const uintptr_t s = uintptr_t(src), t = uintptr_t(dst);
  if (bytes < sizeof(panelScratch) || (bytes & 31) || ((s | t) & 3) ||
      (s < t ? t - s : s - t) < bytes)
    return false;

#ifdef LIVE_RENDER_PROBE
  RP_SCOPE(75, nullptr);
  const auto start = rp_time();
  if (dmaProbeMode == 6) {
    panelDamage(ctx->buf, &a);
    lv_draw_sw_blend_basic(ctx, d);
    rp_count(59, rp_time() - start);
    return true;
  }
#endif
  auto map = panelMap(ctx->buf);
  [[maybe_unused]] size_t copied = bytes;
  // Only clear bits for whole tiles of the registered, unshifted canvas.
  if (map && d->src_buf == wallpaper && a.y1 % tileHeight == 0 &&
      (a.y2 == LCD_H - 1 || (a.y2 + 1) % tileHeight == 0) &&
      ctx->buf_area->y1 == 0 && d->blend_area->y1 == 0 &&
      a.y2 < LCD_H && d->blend_area->y2 == LCD_H - 1) {
    copied = restoreTiles(map, dst, src, a.y1, a.y2 + 1);
  } else {
    panelDamage(ctx->buf, &a);
    stagedCopy(dst, src, bytes);
  }
#ifdef LIVE_RENDER_PROBE
  rp_count(59, rp_time() - start);
  rp_count(63, copied / sizeof(lv_color_t));
  if (lv_area_get_height(&a) == LCD_H) rp_count(65, 1);
  if (dmaProbeMode == 7) {
    rp_count(66, bytes / sizeof(lv_color_t));
    rp_count(67, memcmp(dst, src, bytes) != 0);
  }
#endif
  return true;
}

static void panelBlend(lv_draw_ctx_t *ctx, const lv_draw_sw_blend_dsc_t *d)
{
#ifdef ETX_DMA_BLEND
  // Only the registered wallpaper takes precedence over explicit DMA.
  if (wallpaper && d->src_buf == wallpaper && copyPanelRows(ctx, d)) return;
#else
  if (copyPanelRows(ctx, d)) return;
#endif
  if (panelMap(ctx->buf)) {
    lv_area_t a;
    if (_lv_area_intersect(&a, d->blend_area, ctx->clip_area))
      panelDamage(ctx->buf, &a);
  }
#ifdef ETX_DMA_BLEND
  if (dmaOpaque(ctx, d) || copyPanelRows(ctx, d)) return;
#endif
  lv_draw_sw_blend_basic(ctx, d);
}

#endif
