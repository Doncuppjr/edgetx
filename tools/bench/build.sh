#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
profile=${1:?profile required}
out=${2:?separate output directory required}
shift 2
args=(-DLUA=ON -DCLI=ON -DUSB_SERIAL=ON -DCMAKE_BUILD_TYPE=Release)
case "$profile" in
  mk3-[89]-*)
    args+=(-DPCB=TX16SMK3 -DBLUETOOTH=ON -DINTERNAL_GPS=ON -DDEBUG_TRAINER_TIMING=ON
      -DUART4_POSE_AUDIO_BENCH=ON -DLIVE_RENDER_PROBE=ON)
    if [[ $profile == mk3-9-* ]]; then
      args+=(-DBENCH_MIXER_ITCM=ON -DETX_LV96_MK3=ON "-DETX_LV96_DIR=${LV9:?set LV9 to absolute path of LVGL v9.6.1}")
    else
      args+=(-DBENCH_MIXER_ITCM=OFF)
    fi
    case ${profile:6} in
      pipeline|elrs) args+=(-DRENDER_COMPARE=ON -DRENDER_PIPELINE=ON)
        if [[ $profile == mk3-9-* ]]; then args+=(-DRENDER_FAST_SW=ON); fi
        if [[ $profile == *-elrs ]]; then args+=(-DELRS_TOOL_PROBE=ON); fi;;
      paint) args+=(-DRENDER_COMPARE=ON -DRENDER_COMPONENTS=ON);;
      frame) args+=(-DRENDER_COMPARE=ON);;
      dma) [[ $profile == mk3-8-dma ]] || exit 2; args+=(-DLVGL_DMA2D=ON);;
      *) exit 2;;
    esac;;
  gx12|gx12-tiles|gx12-CN|gx12-TW|gx12-JP|gx12-CN[AB]|gx12-TW[AB]|gx12-JPA)
    args+=(-DPCB=X7 -DPCBREV=GX12 -DBENCH_NATIVE_BIN=ON -DMONO_RENDER_PROBE=ON)
    case $profile in
      gx12-tiles) args+=("-DF4_TILE_ARCHIVE=${TILES:?absolute path to tiles.a}");;
      gx12-??|gx12-???) args+=("-DF4_FONT_LANGUAGE=${profile:5}");;
    esac;;
  *) echo "See tools/bench/README.md for profiles" >&2; exit 2;;
esac
if [[ -e $out/CMakeCache.txt ]]; then
  echo "Choose an unused output directory to avoid stale options" >&2; exit 1
fi
cmake -S . -B "$out" -GNinja "-DPython3_EXECUTABLE=$(command -v python3)" "${args[@]}" "$@"
cmake --build "$out" --target firmware --parallel "${JOBS:-8}"
git rev-parse HEAD
sha256sum "$out"/arm-none-eabi/firmware.bin
if [[ $profile == mk3-* ]]; then sha256sum "$out"/arm-none-eabi/firmware.uf2; fi
