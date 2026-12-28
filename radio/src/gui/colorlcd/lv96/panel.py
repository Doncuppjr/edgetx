"""Adapt the pinned LVGL software renderer in the build tree only."""
from pathlib import Path
import sys

src, out = map(Path, sys.argv[1:])
out.mkdir(parents=True, exist_ok=True)


def patch(path, edits):
    code = (src / path).read_text()
    for key, replacement in edits:
        if code.count(key) != 1:
            raise ValueError(f'Unexpected 9.6.1 source in {path}: {key}')
        code = code.replace(key, replacement)
    target = out / Path(path).name
    if not target.exists() or target.read_text() != code:
        target.write_text(code)


# Image writes are tracked at blend time, after clipping. Mark other tasks
# before dispatch, including direct mask/blur writes outside the blender.
anchor = '    /*Render the draw task*/'
patch('draw/sw/lv_draw_sw.c', [(anchor, """
    extern void etx_panel_damage(void *, const lv_area_t *);
    if(t->type != LV_DRAW_TASK_TYPE_IMAGE && t->target_layer->draw_buf) {
        lv_area_t area;
        if(lv_area_intersect(&area, &t->_real_area, &t->clip_area)) {
            lv_area_move(&area, -t->target_layer->buf_area.x1, -t->target_layer->buf_area.y1);
            etx_panel_damage(t->target_layer->draw_buf->data, &area);
        }
    }
""" + anchor)])

fill = '        lv_draw_sw_blend_color(layer->color_format, &fill_dsc);'
image = '        lv_draw_sw_blend_image(layer->color_format, &image_dsc);'
patch('draw/sw/blend/lv_draw_sw_blend.c', [
    (fill, """        extern void etx_panel_damage(void *, const lv_area_t *);
        if(t->type == LV_DRAW_TASK_TYPE_IMAGE)
            etx_panel_damage(layer->draw_buf->data, &fill_dsc.relative_area);
""" + fill),
    (image, """        extern int etx_panel_copy(void *, const lv_area_t *, const void *);
        extern void etx_panel_damage(void *, const lv_area_t *);
        void *base = layer->draw_buf->data;
        if(layer->color_format != LV_COLOR_FORMAT_RGB565 ||
           image_dsc.src_color_format != LV_COLOR_FORMAT_RGB565 ||
           image_dsc.opa < LV_OPA_MAX || image_dsc.mask_buf ||
           image_dsc.blend_mode != LV_BLEND_MODE_NORMAL ||
           image_dsc.src_stride != image_dsc.dest_stride ||
           image_dsc.dest_stride != (uint32_t)image_dsc.dest_w * 2 ||
           !etx_panel_copy(base, &image_dsc.relative_area, image_dsc.src_buf)) {
            etx_panel_damage(base, &image_dsc.relative_area);
            lv_draw_sw_blend_image(layer->color_format, &image_dsc);
        }""")])

copy = '    dest->handlers->buf_copy_cb(dest, dest_area, src, src_area);'
clear = '    /* TODO(v10): remove the layer check here once `draw_buf_clear` is standardized properly */'
patch('draw/lv_draw_buf.c', [
    (copy, """    extern void etx_panel_damage(void *, const lv_area_t *);
    etx_panel_damage(dest->data, dest_area);
""" + copy),
    (clear, """    extern void etx_panel_damage(void *, const lv_area_t *);
    etx_panel_damage(draw_buf->data, a);
""" + clear)])
