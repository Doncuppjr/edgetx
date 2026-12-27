// Direct RGB565 display buffers and wallpapers share external memory. Batch
// reads and writes through internal SRAM to reduce SDRAM bus turnarounds.
// Only the synchronous display blend callback owns the scratch buffer.
#include <lvgl/src/draw/sw/lv_draw_sw.h>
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
  const auto start = rp_time();
  if (dmaProbeMode == 6) {
    lv_draw_sw_blend_basic(ctx, d);
    rp_count(59, rp_time() - start);
    return true;
  }
#endif
  for (size_t i = 0; i < bytes; i += sizeof(panelScratch)) {
    const size_t left = bytes - i;
    const size_t n = left < sizeof(panelScratch) ? left : sizeof(panelScratch);
    copyBlocks(panelScratch, src + i, n);
    copyBlocks(dst + i, panelScratch, n);
  }
#ifdef LIVE_RENDER_PROBE
  rp_count(59, rp_time() - start);
  rp_count(63, bytes / sizeof(lv_color_t));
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
  // Keep the explicitly selected DMA backend for its supported operations.
  if (dmaOpaque(ctx, d)) return;
#endif
  if (!copyPanelRows(ctx, d)) lv_draw_sw_blend_basic(ctx, d);
}
