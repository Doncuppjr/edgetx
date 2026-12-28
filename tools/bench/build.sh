#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
profile=${1:?profile required}
out=${2:?separate output directory required}
shift 2
args=(-DLUA=ON -DCLI=ON -DUSB_SERIAL=ON -DCMAKE_BUILD_TYPE=Release)
case "$profile" in
  mk3-[89]-*|tx15-[89]-*)
    IFS=- read -r board version mode <<<"$profile"
    args+=(-DBLUETOOTH=ON -DINTERNAL_GPS=ON)
    if [[ $board == mk3 ]]; then
      args+=(-DPCB=TX16SMK3 -DUART4_POSE_AUDIO_BENCH=ON)
      if [[ $mode != off ]]; then args+=(-DDEBUG_TRAINER_TIMING=ON); fi
    else
      args+=(-DPCB=TX15 -DBENCH_TX15_UF2=ON)
    fi
    if [[ $version == 9 ]]; then
      args+=(-DBENCH_MIXER_ITCM=ON "-DETX_LV96_${board^^}=ON" "-DETX_LV96_DIR=${LV9:?set LV9 to the LVGL v9.6.1 directory}")
    else
      args+=(-DBENCH_MIXER_ITCM=OFF)
    fi
    case "$mode" in
      frame|paint|pipeline|elrs|off) probes=${mode^^};;
      dma) [[ $profile == mk3-8-dma ]] || exit 2; probes=DETAIL; args+=(-DLVGL_DMA2D=ON);;
      *) echo "Unknown color profile: $profile" >&2; exit 2;;
    esac;;
  gx12|gx12-off|gx12-tiles|gx12-CN|gx12-TW|gx12-JP|gx12-CN[AB]|gx12-TW[AB]|gx12-JPA)
    args+=(-DPCB=X7 -DPCBREV=GX12 -DBENCH_NATIVE_BIN=ON)
    case $profile in
      gx12) probes=MONO;;
      gx12-off) probes=OFF;;
      gx12-tiles) probes=TILES; args+=("-DF4_TILE_ARCHIVE=${TILES:?absolute path to tiles.a}");;
      *) probes=FONT; args+=("-DF4_FONT_LANGUAGE=${profile:5}");;
    esac;;
  *) echo "See tools/bench/README.md for profiles" >&2; exit 2;;
esac
if [[ -e $out/CMakeCache.txt ]]; then
  echo "Choose an unused output directory to avoid stale options" >&2; exit 1
fi
cmake -S . -B "$out" -GNinja "-DPython3_EXECUTABLE=$(command -v python3)" "${args[@]}" "$@" "-DETX_DIAGNOSTICS=$probes"
cmake --build "$out" --target firmware --parallel "${JOBS:-8}"
git rev-parse HEAD
sha256sum "$out"/arm-none-eabi/firmware.bin
if [[ $profile != gx12* ]]; then sha256sum "$out"/arm-none-eabi/firmware.uf2; fi
python3 tools/bench/manifest.py "$out" --expect "$profile" >"$out/diagnostics.json.tmp"
mv "$out/diagnostics.json.tmp" "$out/diagnostics.json"
cat "$out/diagnostics.json"
