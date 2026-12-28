"""Exclusive paint timing. Only valid with synchronous software dispatch."""
from pathlib import Path
import re
import sys

source, output = map(Path, sys.argv[1:3])
nine = sys.argv[3] == 'ON'
s = source.read_text()


def scope(name, marker):
    global s
    s, n = re.subn(r'\b' + name + r'\([^;{}]*\)\s*\{',
                   lambda m: m[0] + f' RP_SCOPE({marker}, NULL);', s)
    if n != 1:
        raise ValueError((source, name, n))


if source.name == 'probe_frame.c':
    key = 'RP_BLOCK(15, refr_invalid_areas());'
    assert s.count(key) == 1
    s = s.replace(key, 'RP_BLOCK(15, { RP_SCOPE(70, NULL); refr_invalid_areas(); });')
    scope('lv_obj_refr' if nine else 'refr_obj', 171)
    # Keep event handlers (including immediate v8 drawing) out of traversal.
    pattern = (r'lv_(?:obj_send_event|event_send)\([^;\n]*LV_EVENT_DRAW_(MAIN|POST)_BEGIN[^;]*;\s*'
               r'lv_[^;]*LV_EVENT_DRAW_\1,[^;]*;\s*lv_[^;]*LV_EVENT_DRAW_\1_END[^;]*;')
    s, n = re.subn(pattern, r'{ RP_SCOPE(172, NULL); \g<0> }', s)
    if n != (7 if nine else 3):
        raise ValueError((source, n))
elif source.name == 'lv_font.c':
    suffix = '_internal' if nine else ''
    scope('lv_font_get_glyph_dsc' + suffix, 178)
    scope('lv_font_get_glyph_bitmap' + suffix, 179)
    if nine:
        scope('lv_font_get_glyph_static_bitmap_internal', 179)
elif source.name == 'lv_draw.c':
    scope('lv_draw_add_task', 173)
    scope('lv_draw_finalize_task_creation', 174)
    scope('lv_draw_dispatch', 176)
elif source.name == 'lv_draw_sw.c':
    scope('execute_drawing', 177)
else:
    raise ValueError(source)

if nine and sys.argv[4] == 'ON':
    def patch(key, value):
        global s
        if s.count(key) != 1:
            raise ValueError(key)
        s = s.replace(key, value)

    if source.name == 'lv_draw.c':
        key = 'lv_draw_task_t * lv_draw_add_task('
        patch(key, Path(__file__).with_name('fast_draw.inc').read_text() + key)
        patch('lv_malloc_zeroed(LV_ALIGN_UP(sizeof(lv_draw_task_t), 8) + dsc_size)',
              'etx_alloc(layer, LV_ALIGN_UP(sizeof(lv_draw_task_t), 8) + dsc_size, type)')
        patch('    lv_free(t);', '    if((void *)t == etx_slot) etx_busy = false; else lv_free(t);')
        patch('        lv_draw_dispatch();', '        if(!etx_dispatch(layer, t)) lv_draw_dispatch();')
    elif source.name == 'lv_draw_sw.c':
        s += Path(__file__).with_name('fast_sw.inc').read_text()

output.write_text('#include "render_probe.h"\n' + s)
