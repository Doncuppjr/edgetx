#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
base=${TILE_OUT:?set TILE_OUT to an absolute output path}
mkdir -p "$base"
: "${LV9:?set LV9 to the upstream 9.6.1 directory}"
export flags="-mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 ${OPT:--O3} -ffunction-sections -fdata-sections -include $PWD/config.h"
for v in 8 9; do
 src=$(realpath ../../radio/src/thirdparty/lvgl)
 if [ "$v" = 9 ]; then src="$LV9"; fi
 export src
 d=$(mktemp -d "$base/tile$v.XXXXXX")
 export d
 find "$src/src" -name '*.c' -print0 | xargs -0 -P16 -n1 bash -c 'arm-none-eabi-gcc $flags -I"$src" -c "$0" -o "$d/${0//\//_}.o"'
 arm-none-eabi-gcc $flags -I"$src" -DEXPECT=$v -c scene.c -o "$d/scene.o"
 arm-none-eabi-ar rcs "$d/tiles.a" "$d"/*.o
 cp "$d/tiles.a" "$base/f4tiles$v.a"
 echo "PASS $v $d"
done
