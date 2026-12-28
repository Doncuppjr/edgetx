"""Generate a local LVGL 9.6.1 refresh unit for EdgeTX and the tile benchmark."""
from pathlib import Path
import sys

source, target = map(Path, sys.argv[1:])
s = source.read_text()
def replace(old, new):
    global s
    if s.count(old) != 1:
        raise ValueError('Expected LVGL 9.6.1 refresh code')
    s = s.replace(old, new)

# Keep first-render state transitions. Use the same extended bounds as
# lv_obj_redraw, and leave transformed and composited layers to LVGL.
anchor = '    if(lv_obj_is_hidden(obj)) return;'
replace(anchor, anchor + """
    if(obj->rendered && lv_obj_get_layer_type(obj) == LV_LAYER_TYPE_NONE) {
        const lv_area_t *clip = &layer->_clip_area;
        int32_t pad = lv_obj_get_ext_draw_size(obj);
        if(obj->coords.y2 + pad < clip->y1 || obj->coords.y1 - pad > clip->y2 ||
           obj->coords.x2 + pad < clip->x1 || obj->coords.x1 - pad > clip->x2) return;
    }
""")
# Recheck on every pass. Never skip a styled layer, child or draw listener.
for name in ['top', 'sys']:
    line = f'    refr_obj_and_children(layer, lv_display_get_layer_{name}(disp_refr));'
    replace(line, """
    {
        lv_obj_t *overlay = lv_display_get_layer_""" + name + """(disp_refr);
        if(!overlay || !overlay->rendered || overlay->class_p != &lv_obj_class ||
           overlay->style_cnt || lv_obj_get_child_count(overlay) ||
           lv_obj_get_event_count(overlay) || lv_obj_get_scrollbar_mode(overlay) != LV_SCROLLBAR_MODE_OFF) {
            refr_obj_and_children(layer, overlay);
        }
    }""")
if not target.exists() or target.read_text() != s:
    target.write_text(s)
