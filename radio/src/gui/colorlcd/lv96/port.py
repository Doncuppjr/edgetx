"""Carry EdgeTX's UI behavior into build-local copies of LVGL 9.6.1."""
from pathlib import Path
import sys

src, out = map(Path, sys.argv[1:])
out.mkdir(parents=True, exist_ok=True)


def patch(name, start, end, replacement):
    original = (src / name).read_text()
    if original.count(start) != 1:
        raise ValueError(f"Unexpected LVGL source in {name}")
    i = original.index(start)
    j = original.index(end, i) if end else i + len(start)
    dest = out / Path(name).name
    code = original[:i] + replacement + original[j:]
    if not dest.exists() or dest.read_text() != code:
        dest.write_text(code)


# Window::eventHandler consumes the delta while dispatching LV_EVENT_SCROLL.
patch("core/lv_obj_scroll.c", "lv_result_t res = lv_obj_send_event(obj, LV_EVENT_SCROLL, NULL);", None,
      """lv_point_t delta = {x, y};
    lv_result_t res = lv_obj_send_event(obj, LV_EVENT_SCROLL, &delta);""")
patch("core/lv_obj.c", "lv_obj_scroll_to_view_recursive(obj, LV_ANIM_ON);", None,
      "lv_obj_scroll_to_view_recursive(obj, LV_ANIM_OFF);")
patch("core/lv_obj_style.c", "    style_refr = en;", None,
      """    static unsigned depth;
    if(!en) depth++;
    else if(depth) depth--;
    style_refr = depth == 0;""")
patch("widgets/table/lv_table.c", "        if(col >= (int32_t)table->col_cnt) {",
      "        if((int32_t)table->col_act != col", """        if(!table->col_cnt || !table->row_cnt) return;
        if(col >= (int32_t)table->col_cnt) {
            col = 0;
            row++;
        }
        else if(col < 0) {
            col = table->col_cnt - 1;
            row--;
        }
        if(row >= (int32_t)table->row_cnt) row = 0;
        else if(row < 0) row = table->row_cnt - 1;

""")
