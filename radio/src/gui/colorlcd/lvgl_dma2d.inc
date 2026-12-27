// The registered display uses an RGB565 software draw context. Keep layers,
// alpha, masks, and small spans on LVGL's standard path.
#include <lvgl/src/draw/sw/lv_draw_sw.h>
#include "stm32_hal_ll.h"
#ifdef LIVE_RENDER_PROBE
#include "render_probe.h"
extern unsigned dmaProbeMode;
extern uint32_t dmaStats[6];
#endif

static bool dmaOpaque(lv_draw_ctx_t *ctx, const lv_draw_sw_blend_dsc_t *d)
{
#ifdef LIVE_RENDER_PROBE
  if (dmaProbeMode == 1 || (dmaProbeMode == 4 && d->src_buf) ||
      (dmaProbeMode == 5 && !d->src_buf)) return false;
#endif
  if (d->opa < LV_OPA_MAX || d->blend_mode != LV_BLEND_MODE_NORMAL ||
      (d->mask_buf && d->mask_res != LV_DRAW_MASK_RES_FULL_COVER) ||
      (ctx->buf != disp_buf.buf1 && ctx->buf != disp_buf.buf2) ||
      !ctx->buf || (DMA2D->CR & DMA2D_CR_START)) return false;

  lv_area_t a;
  if (!_lv_area_intersect(&a, d->blend_area, ctx->clip_area)) return false;
  const unsigned w = lv_area_get_width(&a), h = lv_area_get_height(&a);
  const unsigned stride = lv_area_get_width(ctx->buf_area);
  if (w*h < 2048 || w > 2048 || w > stride || stride > LCD_W ||
      a.x1 < ctx->buf_area->x1 || a.y1 < ctx->buf_area->y1 ||
      a.x2 > ctx->buf_area->x2 || a.y2 > ctx->buf_area->y2) return false;
  auto dst = static_cast<lv_color_t *>(ctx->buf) +
      (a.y1 - ctx->buf_area->y1)*stride + a.x1 - ctx->buf_area->x1;
  auto src = d->src_buf;
  unsigned pitch = 0;
  if (src) {
    pitch = lv_area_get_width(d->blend_area);
    if (pitch < w || pitch > 0x3fff) return false;
    src += (a.y1 - d->blend_area->y1)*pitch + a.x1 - d->blend_area->x1;
    // Only external SDRAM, never TCM, peripheral space, or overlapping spans.
    const uintptr_t s = uintptr_t(src), t = uintptr_t(dst);
    if ((s & 1) || s < 0xc0000000u || s >= 0xe0000000u ||
        (s < t + 2*((h-1)*stride+w) && t < s + 2*((h-1)*pitch+w))) return false;
  }
#ifdef LIVE_RENDER_PROBE
  uint32_t ts = rp_time();
#endif
#if __DCACHE_PRESENT == 1U
  SCB_CleanDCache();
#endif
  __DSB();
#ifdef LIVE_RENDER_PROBE
  rp_count(33, rp_time()-ts);
  ts = rp_time();
#endif
  // Keep each burst short enough for other tasks that execute from SDRAM.
  constexpr unsigned pace = 8;
  const unsigned previous = DMA2D->AMTCR;
  DMA2D->AMTCR = DMA2D_AMTCR_EN | (pace << DMA2D_AMTCR_DT_Pos);
  DMA2D->CR = src ? 0 : LL_DMA2D_MODE_R2M;
  DMA2D->OPFCCR = LL_DMA2D_OUTPUT_MODE_RGB565;
  DMA2D->OOR = stride-w;
  if (src) {
    DMA2D->FGOR = pitch-w;
    DMA2D->FGPFCCR = LL_DMA2D_INPUT_MODE_RGB565;
  } else {
    DMA2D->OCOLR = d->color.full;
  }
  // Copies both read and write SDRAM, so give them half the pixel budget.
  const unsigned limit = src ? 2048 : 4096;
  const unsigned rows = limit / w;
  bool ok = true;
  [[maybe_unused]] unsigned starts = 0;
  for (unsigned y=0; y<h; y+=rows) {
    const unsigned count = (h-y < rows) ? h-y : rows;
    DMA2D->IFCR = 0x3f;
    DMA2D->OMAR = uintptr_t(dst+y*stride);
    DMA2D->NLR = (w << 16) | count;
    if (src) DMA2D->FGMAR = uintptr_t(src+y*pitch);
    DMA2D->CR |= DMA2D_CR_START;
    ++starts;
    unsigned budget = 4000000;
    while ((DMA2D->CR & DMA2D_CR_START) && --budget) {}
    if (!budget || !(DMA2D->ISR & DMA2D_ISR_TCIF)) {
      if (!budget) LL_DMA2D_DeInit(DMA2D);
      ok = false;
      break;
    }
  }
  DMA2D->AMTCR = previous;
  __DSB();
#if __DCACHE_PRESENT == 1U
  // Only the UI task owns the back buffer. Discard speculative line fills.
  const uintptr_t start = uintptr_t(dst) & ~uintptr_t(31);
  const uintptr_t end = uintptr_t(dst + (h-1)*stride+w);
  SCB_InvalidateDCache_by_Addr((uint32_t*)start, (end-start+31)&~31u);
#endif
#ifdef LIVE_RENDER_PROBE
  rp_count(32, rp_time()-ts);
  rp_count(34, starts);
  rp_count(35, w*h);
  if (dmaProbeMode) {
    dmaStats[src ? 1 : 0]++;
    dmaStats[2] += w*h;
    if (!ok) dmaStats[3]++;
    if (dmaProbeMode == 3 && ok) {
      for (unsigned y=0; y<h; ++y)
        for (unsigned x=0; x<w; ++x)
          if (dst[y*stride+x].full != (src ? src[y*pitch+x].full : d->color.full))
            dmaStats[4]++;
      dmaStats[5] += w*h;
    }
  }
#endif
  return ok;
}

[[maybe_unused]] static void dmaBlend(lv_draw_ctx_t *ctx, const lv_draw_sw_blend_dsc_t *d)
{
  if (!dmaOpaque(ctx,d)) lv_draw_sw_blend_basic(ctx,d);
}
