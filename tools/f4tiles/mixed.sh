#!/bin/bash
# Produce a separate mixed archive. Pass "reference" for the unmodified 9.6.1 path.
set -euo pipefail
cd "$(dirname "$0")"
base=$(realpath ../../../lvbench)
src=$base/lvgl-a57f5f6880774798fed780267f0c7f7ed28e4973
export PATH=$HOME/tx15-bridge/uart4-pose-audio-bench/tools/arm-gnu-toolchain-14.2.rel1-x86_64-arm-none-eabi/bin:$PATH
mode=${1:-solid}
[[ $mode == solid || $mode == reference ]]
d=$(mktemp -d "$base/mixed.XXXXXX")
export src d mode
export flags="-mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -ffunction-sections -fdata-sections"
if [[ $mode == solid ]]; then
  python3 ../../radio/src/gui/colorlcd/lv96/refresh.py "$src/src/core/lv_refr.c" "$d/lv_refr.c"
fi
find "$src/src" -name '*.c' -print0 | xargs -0 -P16 -n1 bash -ec '
  opt=-Os
  if [[ $0 =~ /lv_draw_(sw_blend_to_rgb565|sw_letter|sw_fill|label|sw_blend)\.c$ ]];then opt=-O3;fi
  input=$0
  extra=()
  if [[ $mode == solid ]]; then
    case "$0" in
      */lv_draw_sw_blend_to_rgb565.c) extra=(-include "$PWD/../../radio/src/gui/colorlcd/lv96/solid.h");;
      */core/lv_refr.c) input=$d/lv_refr.c; extra=(-I"$src/src/core");;
    esac
  fi
  arm-none-eabi-gcc $flags "$opt" -include "$PWD/config.h" -I"$src" "${extra[@]}" -c "$input" -o "$d/${0//\//_}.o"
'
arm-none-eabi-gcc $flags -O2 -include "$PWD/config.h" -I"$src" -DEXPECT=9 -c scene.c -o "$d/scene.o"
arm-none-eabi-ar rcs "$d/tiles.a" "$d"/*.o
echo "$d/tiles.a"
