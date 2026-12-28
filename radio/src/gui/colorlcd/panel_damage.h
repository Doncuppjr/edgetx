#pragma once
#include <lvgl/lvgl.h>
// LVGL 9 tracks only direct RGB565 radio buffers. Partial/rotated
// displays use LVGL's regular software path.
#if defined(ETX_LV96) && defined(__thumb2__) && !defined(SIMU)
#define ETX_PANEL_96
#endif
#if !defined(ETX_LV96) && defined(__thumb2__) && !defined(SIMU) && !LV_USE_GPU_STM32_DMA2D && LV_COLOR_DEPTH == 16 && !LV_COLOR_16_SWAP
#define ETX_PANEL_COPY
#endif
#if defined(ETX_PANEL_COPY) || defined(ETX_PANEL_96)
void panelResetDamage();
void panelWallpaper(const void *data);
void panelDamage(void *buf, const lv_area_t *area);
#else
inline void panelResetDamage() {}
inline void panelWallpaper(const void *) {}
inline void panelDamage(void *, const lv_area_t *) {}
#endif
