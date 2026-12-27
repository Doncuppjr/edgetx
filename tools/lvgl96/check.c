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
int main(void)
{
  lv_init();
  lv_display_create(480, 272);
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
