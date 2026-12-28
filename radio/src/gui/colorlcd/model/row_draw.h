#pragma once

#ifdef ETX_LV96
#include <memory>
inline bool useRowDrawing()
{
#ifdef LIVE_RENDER_PROBE
  extern char rpRowPage;
  if (rpRowPage == 'M' || rpRowPage == 'O') return false;
#endif
  return true;
}

struct RowDrawing {
  lv_layer_t* layer;
  lv_area_t origin;
  lv_draw_label_dsc_t label;

  RowDrawing(lv_event_t* e, lv_obj_t* row) : layer(lv_event_get_layer(e))
  {
    lv_obj_get_content_coords(row, &origin);
    lv_draw_label_dsc_init(&label);
    label.color = lv_obj_get_style_text_color(row, LV_PART_MAIN);
    label.opa = lv_obj_get_style_text_opa(row, LV_PART_MAIN);
  }

  void field(const std::string& text, int x, int y, int w, int h,
             const lv_font_t* font, lv_text_align_t align = LV_TEXT_ALIGN_LEFT)
  {
    if (text.empty()) return;
    x += origin.x1;
    y += origin.y1;
    lv_area_t box{x, y, x+w-1, y+h-1};
    auto saved = layer->_clip_area;
    lv_area_t clip;
    if (!lv_area_intersect(&clip, &saved, &box)) return;
    layer->_clip_area = clip;
    label.font = font;
    label.align = align;
    label.text = text.c_str();
    lv_draw_label(layer, &label, &box);
    layer->_clip_area = saved;
  }
};
#endif
