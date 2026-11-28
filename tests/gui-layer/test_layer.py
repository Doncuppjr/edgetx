# Compile the production stack source/header against a minimal LVGL boundary.
# Only window.h is substituted; no production method bodies are changed.
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = root / 'radio/src/gui/colorlcd/libui'
fixtures = Path(__file__).resolve().parent
with tempfile.TemporaryDirectory(prefix='edgetx-layer-') as name:
    build = Path(name)
    window = (source / 'window.cpp').read_text()
    class_start = window.index('class Layer\n')
    methods_start = window.index('std::list<Layer> Layer::stack;', class_start)
    methods_end = window.index('//-----', methods_start)
    assign_start = window.index('void Window::assignLvGroup(')
    assign_end = window.index('\n}', assign_start) + 2
    (build / 'layer.h').write_text('#include "lvgl_stubs.h"\n' + window[class_start:methods_start])
    (build / 'layer.cpp').write_text('#include "layer.h"\n'
                                    + window[methods_start:methods_end]
                                    + window[assign_start:assign_end])
    for fixture in ('lvgl_stubs.h', 'test_layer.cpp'):
        (build / fixture).write_bytes((fixtures / fixture).read_bytes())
    subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    str(build/'layer.cpp'), str(build/'test_layer.cpp'),
                    '-o', str(build/'test-layer')], check=True)
    subprocess.run([str(build/'test-layer')], check=True)
print('Production popup stack lifetime tests passed.')
