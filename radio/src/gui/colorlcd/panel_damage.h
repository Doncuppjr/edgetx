#pragma once
#include <lvgl/lvgl.h>
// LVGL 9 tracks only direct RGB565 radio buffers. Partial/rotated
// displays use LVGL's regular software path.
#if defined(ETX_LV96) && defined(__thumb2__) && !defined(SIMU)
#define ETX_PANEL_96
#endif
#if defined(ETX_PANEL_96)
void panelWallpaper(const void *data);
void panelDamage(void *buf, const lv_area_t *area);
#else
inline void panelWallpaper(const void *) {}
inline void panelDamage(void *, const lv_area_t *) {}
#endif
