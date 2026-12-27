#include <lvgl/src/draw/sw/lv_draw_sw.h>
#include "render_probe.h"
extern unsigned dmaProbeMode;
alignas(32) static uint8_t staging[1024];
static void bursts(uint8_t *dst, const uint8_t *src, size_t bytes)
{
  if (!((uintptr_t(dst)|uintptr_t(src)) & 3)) {
    while (bytes >= 32) {
      asm volatile("ldmia %0!, {r2-r6,r8-r10}\n\tstmia %1!, {r2-r6,r8-r10}"
                   : "+&r"(src), "+&r"(dst) :: "r2","r3","r4","r5","r6","r8","r9","r10","memory");
      bytes -= 32;
    }
  }
  memcpy(dst,src,bytes);
}
static void panelBlend(lv_draw_ctx_t *ctx, const lv_draw_sw_blend_dsc_t *d)
{
  lv_area_t a;
  if (!d->src_buf || d->opa < LV_OPA_MAX || d->mask_buf ||
      d->blend_mode != LV_BLEND_MODE_NORMAL ||
      (ctx->buf != disp_buf.buf1 && ctx->buf != disp_buf.buf2) ||
      !_lv_area_intersect(&a,d->blend_area,ctx->clip_area) ||
      lv_area_get_width(&a)!=LCD_W || lv_area_get_width(d->blend_area)!=LCD_W ||
      lv_area_get_width(ctx->buf_area)!=LCD_W || a.x1!=ctx->buf_area->x1 ||
      a.y1<ctx->buf_area->y1 || a.y2>ctx->buf_area->y2) {
    lv_draw_sw_blend_basic(ctx,d);
    return;
  }
  auto dst = reinterpret_cast<uint8_t *>(ctx->buf)+2*LCD_W*(a.y1-ctx->buf_area->y1);
  auto src = reinterpret_cast<const uint8_t *>(d->src_buf)+2*LCD_W*(a.y1-d->blend_area->y1);
  size_t bytes = lv_area_get_size(&a)*2;
  unsigned ts=rp_time();
  if (dmaProbeMode==6) lv_draw_sw_blend_basic(ctx,d);
  else if (dmaProbeMode==7) memcpy(dst,src,bytes);
  else if (dmaProbeMode==8) {
    for(size_t i=0;i<bytes;i+=sizeof(staging)){
      size_t n=bytes-i<sizeof(staging)?bytes-i:sizeof(staging);
      bursts(staging,src+i,n);bursts(dst+i,staging,n);
    }
  } else bursts(dst,src,bytes);
  rp_count(59,rp_time()-ts);
  if(dmaProbeMode!=6){rp_count(63,bytes/2);rp_count(65,1);}
  if(dmaProbeMode==3){
    rp_count(66,bytes/2);
    rp_count(67,memcmp(dst,src,bytes)!=0);
    rp_count(32,uintptr_t(src)&31);
    unsigned same=0;
    for(size_t i=2;i<bytes;i+=2) same+=src[i]==src[i-2] && src[i+1]==src[i-1];
    rp_count(33,same);
  }
}
