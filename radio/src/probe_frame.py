"""Instrument the same refresh boundaries on 8.4 and 9.6 direct displays."""
from pathlib import Path
import sys

source, output = map(Path, sys.argv[1:])
text = source.read_text()
for name, slot in [('refr_sync_areas', 13), ('refr_invalid_areas', 15)]:
    call = f'    {name}();'
    if text.count(call) != 1:
        raise ValueError(call)
    text = text.replace(call, f'    RP_BLOCK({slot}, {name}());')
key = 'refr_area(&disp_refr->inv_areas[i]'
if text.count(key) != 1:
    raise ValueError(key)
text = text.replace(key, '''rp_count(17,lv_area_get_size(&disp_refr->inv_areas[i]));
            rp_count(18,1);
            ''' + key)
output.write_text('#include "render_probe.h"\n' + text)
