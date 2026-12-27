#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
export PATH=$HOME/tx15-bridge/uart4-pose-audio-bench/tools/arm-gnu-toolchain-14.2.rel1-x86_64-arm-none-eabi/bin:$PATH
export flags="-mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -O2 -ffunction-sections -fdata-sections -include $PWD/config.h"
for v in 8 9; do
 src=$(realpath ../../radio/src/thirdparty/lvgl)
 if [ "$v" = 9 ]; then src=$(realpath ../../../lvbench/lvgl-a57f5f6880774798fed780267f0c7f7ed28e4973); fi
 export src
 d=$(mktemp -d "$HOME/tx15-bridge/lvbench/tile$v.XXXXXX")
 export d
 find "$src/src" -name '*.c' -print0 | xargs -0 -P16 -n1 bash -c 'arm-none-eabi-gcc $flags -I"$src" -c "$0" -o "$d/${0//\//_}.o"'
 arm-none-eabi-gcc $flags -I"$src" -DEXPECT=$v -c scene.c -o "$d/scene.o"
 arm-none-eabi-ar rcs "$d/tiles.a" "$d"/*.o
 cp "$d/tiles.a" ../../../lvbench/f4tiles$v.a
 echo "PASS $v $d"
done
