"""Nested task-clock attribution for matched, synchronous software renderers."""
from pathlib import Path
import re
import sys

source, output = map(Path, sys.argv[1:3])
nine = sys.argv[3] == 'ON'
s = source.read_text()


def insert(old, new):
    global s
    if s.count(old) != 1:
        raise ValueError(f'{source}: expected one {old}')
    s = s.replace(old, new)


def scope(name, slot, owner='NULL'):
    global s
    s, n = re.subn(r'\b' + name + r'\([^;{}]*\)\s*\{',
                   lambda m: m[0] + f' RP_SCOPE({slot}, {owner});', s)
    if n != 1:
        raise ValueError(f'{source}: {n} definitions of {name}')


if source.name == 'probe_frame.c':
    insert('RP_BLOCK(15, refr_invalid_areas());',
           'RP_BLOCK(15, { RP_SCOPE(70, NULL); refr_invalid_areas(); });')
    scope('lv_obj_refr' if nine else 'refr_obj', 0, 'obj')
elif source.name == 'lv_draw_sw_blend.c':
    if nine:
        key = '    lv_draw_sw_blend_handler_t handler = lv_draw_sw_get_blend_handler(layer->color_format);'
        insert(key, '''    const int masked = dsc->mask_buf && dsc->mask_res != LV_DRAW_SW_MASK_RES_FULL_COVER;
    RP_SCOPE(masked ? (dsc->src_buf ? 78 : 77) :
             (dsc->opa < LV_OPA_MAX || dsc->blend_mode != LV_BLEND_MODE_NORMAL ||
             (dsc->src_buf && lv_color_format_has_alpha(dsc->src_color_format))) ?
             79 : (dsc->src_buf ? 81 : 80), NULL);
''' + key)
    else:
        key = '    lv_coord_t dest_stride = lv_area_get_width(draw_ctx->buf_area);'
        insert(key, '''    RP_SCOPE(mask ? (dsc->src_buf ? 78 : 77) :
             (dsc->opa < LV_OPA_MAX || dsc->blend_mode != LV_BLEND_MODE_NORMAL) ?
             79 : (dsc->src_buf ? 81 : 80), NULL);
''' + key)
else:
    hooks = {
        'lv_draw_label.c': [('lv_draw_label', 71)],
        'lv_draw_sw_letter.c': [('lv_draw_sw_label', 71), ('lv_draw_sw_letter', 72),
                                ('draw_letter_cb', 72)] if nine else [('lv_draw_sw_letter', 72)],
        'lv_draw_sw_rect.c': [('lv_draw_sw_rect', 73)],
        'lv_draw_sw_fill.c': [('lv_draw_sw_fill', 73)],
        'lv_draw_sw_img.c': [('lv_draw_sw_image', 74)],
        'lv_draw_img.c': [('lv_draw_img', 74)],
    }
    for fn, bucket in hooks[source.name]:
        scope(fn, bucket)

output.write_text('#include "render_probe.h"\n' + s)
