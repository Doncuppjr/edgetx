"""Exercise the same LVGL objects and configuration the native simulator linked."""
import json
import shlex
import subprocess
import sys
from pathlib import Path

build = Path(sys.argv[1]).resolve()
entries = json.loads((build / 'compile_commands.json').read_text())
init = next(e for e in entries if e['file'].endswith('/src/lv_init.c') and 'radiolib_native.dir/' in e['command'])
args = shlex.split(init['command'])
root = Path(init['file']).parents[1]
edits = build / 'radio/src/lv96'
objects = []
for e in entries:
    src = Path(e['file'])
    if 'radiolib_native.dir/' in e['command'] and (root in src.parents or edits in src.parents):
        cmd = shlex.split(e['command'])
        objects.append(Path(e['directory']) / cmd[cmd.index('-o')+1])
out = build / 'check-lvgl96'
subprocess.run(args[:args.index('-o')] + ['-UNDEBUG', str(Path(__file__).resolve().with_name('check.c')),
               *objects, '-lm', '-o', out], cwd=init['directory'], check=True)
subprocess.run([out], check=True)
