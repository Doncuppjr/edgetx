#include <assert.h>
#include <lvgl.h>
#include <stdio.h>

#include "src/core/lv_global.h"
#include "src/core/lv_obj_scroll_private.h"
static lv_point_t delta;
static void scrolled(lv_event_t* e)
{
  const lv_point_t* p = lv_event_get_param(e);
  assert(p);
  delta = *p;
}
static unsigned draws;
static void drawn(lv_event_t* e) { (void)e; draws++; }
static void flush(lv_display_t* display, const lv_area_t* area, uint8_t* pixels)
{
  (void)area;
  (void)pixels;
  lv_display_flush_ready(display);
}
static void check_overlays(lv_display_t* display)
{
  static uint16_t buf[480 * 16];
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, flush);
  lv_refr_now(display);
  lv_obj_invalidate(lv_screen_active());
  lv_refr_now(display);
  lv_obj_add_event_cb(lv_layer_top(), drawn, LV_EVENT_DRAW_MAIN, NULL);
  lv_obj_invalidate(lv_screen_active());
  lv_refr_now(display);
  assert(draws > 0);
  lv_obj_t* child = lv_obj_create(lv_layer_sys());
  lv_obj_set_size(child, 48, 24);
  lv_obj_set_pos(child, 10, 200);
  lv_obj_add_event_cb(child, drawn, LV_EVENT_DRAW_MAIN, NULL);
  lv_obj_remove_event_cb(lv_layer_top(), drawn);
  draws = 0;
  lv_obj_invalidate(lv_screen_active());
  lv_refr_now(display);
  assert(draws > 0);
  lv_obj_delete(child);
}
int main(void)
{
  lv_init();
  check_overlays(lv_display_create(480, 272));
  lv_obj_enable_style_refresh(false);
  lv_obj_enable_style_refresh(false);
  lv_obj_enable_style_refresh(true);
  assert(!LV_GLOBAL_DEFAULT()->style_refresh);
  lv_obj_enable_style_refresh(true);
  assert(LV_GLOBAL_DEFAULT()->style_refresh);
  lv_obj_t* obj = lv_obj_create(lv_screen_active());
  lv_obj_add_event_cb(obj, scrolled, LV_EVENT_SCROLL, NULL);
  lv_obj_scroll_by_raw(obj, -3, 11);
  assert(delta.x == -3 && delta.y == 11);
  lv_obj_t* table = lv_table_create(lv_screen_active());
  lv_table_set_row_count(table, 3);
  lv_table_set_column_count(table, 2);
  lv_table_set_selected_cell(table, 2, 1);
  uint32_t key = LV_KEY_RIGHT, row, col;
  lv_obj_send_event(table, LV_EVENT_KEY, &key);
  lv_table_get_selected_cell(table, &row, &col);
  assert(row == 0 && col == 0);
  key = LV_KEY_LEFT;
  lv_obj_send_event(table, LV_EVENT_KEY, &key);
  lv_table_get_selected_cell(table, &row, &col);
  assert(row == 2 && col == 1);
  printf(
      "PASS LVGL %d.%d.%d nested styles, signed scroll delta and table wrap "
      "both ways\n",
      LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
  return 0;
}
