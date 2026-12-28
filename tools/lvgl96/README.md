# EdgeTX native simulator migration

By default this branch keeps firmware, bootloader and the simulator on EdgeTX LVGL 8.4.1. The opt-in Linux SDL simulator uses the upstream 9.6.1 source tree. No radio flash is required. Use a clean build directory and the native EdgeTX Python environment, CMake, Ninja, GCC, SDL2 development files and a working OpenGL driver. CMake also fetches GoogleTest v1.14.0 and Dear ImGui v1.92.6. Qt Companion is disabled in this test.

## Reproduce from the EdgeTX checkout

    git clone --depth 1 --branch v9.6.1 https://github.com/lvgl/lvgl.git ../lvgl-9.6.1
    test "$(git -C ../lvgl-9.6.1 rev-parse HEAD)" = a57f5f6880774798fed780267f0c7f7ed28e4973
    cmake -S . -B ../sim96/build -GNinja -DEdgeTX_SUPERBUILD=OFF \
      -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/toolchain/native.cmake" -DNATIVE_BUILD=ON \
      -DDISABLE_COMPANION=ON -DPCB=X10 -DPCBREV=TX16S -DLUA=ON \
      -DCMAKE_BUILD_TYPE=Debug -DPython3_EXECUTABLE="$(which python)" \
      -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DETX_LV96_DIR="$(realpath ../lvgl-9.6.1)"
    cmake --build ../sim96/build --target simu --parallel 16
    python tools/lvgl96/check.py ../sim96/build
    mkdir -p ../sim96/card
    ../sim96/build/simu --storage "$(realpath ../sim96/card)"

Use a disposable card. To exercise Lua widgets, copy the global, color and c480x272 directories of edgetx-sdcard into it in that order, dereferencing symlinks. Never use a physical radio volume. For a baseline omit ETX_LV96_DIR and use another build directory.

## Offscreen SDL test on Linux

    gcc -shared -fPIC tools/lvgl96/smoke.c -o ../sim96/smoke.so -lSDL2 -ldl
    cd ../sim96
    SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy LIBGL_ALWAYS_SOFTWARE=1 \
      LD_PRELOAD="$PWD/smoke.so" ./build/simu --storage "$PWD/card"

The test sends Enter and Escape to dismiss prompts, presses S and M and exits through SDL_QUIT. Inspect screen3.bmp, screen5.bmp and screen7.bmp for home, quick menu and Model Setup. Repeat to check stored settings. This uses timed inputs, so inspect captures on slow hosts. The check.py test links the simulator's actual LVGL objects and checks nested style refresh, scroll deltas and selection wrap.

## Fork audit

Pinned EdgeTX/lvgl 5f129c540ec43a4e5aebff9f77b3688b57a78063 matches the staged 8.4.1 src tree. The fork-specific range from cc655c2d66c59db930bce1755862f2b878bf0d8f contains 3490f7019, f492ab6f5 and 5f129c540. Eight files changed, with 30 insertions and 36 deletions. This is a comparison of the pinned sources. The current fork branch tip is a separate revision.

| Area | Migration decision |
| --- | --- |
| Keypad state before focus checks | 9.6.1 saves prior key state first. Its reset handler still expects a valid device. Verify loss of focus on hardware. |
| Focus scrolling | Keep immediate scrolling for keyboard and rotary focus. |
| Scroll event | EdgeTX Window consumes signed x and y deltas. Stock 9.6.1 sends NULL. Supply the delta synchronously and tolerate other null events. |
| Nested style refresh | Preserve disable depth so an inner enable cannot unfreeze an outer update. |
| Table selection | Preserve wrapping at the first and last cells in both directions. |
| Horizontal dashed line | Upstream 9.6.1 already uses the strict width comparison. |
| QR generator | The old fork relaxed assertions for build warnings. Leave upstream checks intact. |

The four behavioral adaptations in radio/src/gui/colorlcd/lv96/port.py are generated in the build tree. Neither dependency checkout is modified. Source changes that break the anchors fail configuration.

## Dependencies and remaining work

The pre-port scan found 368 C/C++ source and header files with LVGL identifiers, including generated fonts. Of these, 25 mention object classes, 20 display/input drivers or invalid areas, nine legacy draw context APIs, and seven private underscore APIs. Categories overlap. The driver list spans firmware, bootloaders and simulator.

* The simulator uses a direct RGB565 double buffer, native SDL flush acknowledgement and new input devices. Layer drawing, canvas helpers, image decoding, styles and table draw events use a transitional compatibility header. The upstream v8 API map alone cannot cover those interfaces.
* The native configuration uses an 8 MiB LVGL pool, private headers, integer points, font data, bidi, QR and snapshots. Measure RAM and flash separately before embedded deployment. Recheck translated fonts, alpha and mask images, Lua custom drawing, clipping, screenshots, table decoration and touch navigation.
* Hardware DMA2D, cache coherency, boot display, render instrumentation, Companion and production footprint remain separate follow-up work. The default firmware build excludes the 9.6 sources. See horus.md for the opt-in F429 profile.

## Application builds

Keep the checkout of LVGL at the revision above. Configure a fresh Release
directory per target. The default application and the bootloader retain the
EdgeTX LVGL 8 fork. The flags below select LVGL 9.6.1 for the application.

    LV9=$(realpath ../lvgl-9.6.1)
    cmake -S . -B ../mk3-96 -GNinja -DPCB=TX16SMK3 -DLUA=ON -DCMAKE_BUILD_TYPE=Release -DETX_LV96_MK3=ON -DETX_LV96_DIR="$LV9"
    cmake --build ../mk3-96 --target firmware
    cmake -S . -B ../tx15-96 -GNinja -DPCB=TX15 -DLUA=ON -DCMAKE_BUILD_TYPE=Release -DETX_LV96_TX15=ON -DETX_LV96_DIR="$LV9"
    cmake --build ../tx15-96 --target firmware

See [F429 builds](horus.md) for TX16S Mk2. The renderer uses build-local
source adaptations for refresh culling, damage tracking and RGB565 copies.
Recheck the private LVGL API and generator anchors before changing versions.
The application options do not install bench CLI or loader extensions.

## Validation

Use the simulator build directory from the instructions above. The font test
compiles the firmware inflater with the host C++ compiler and compares each
CN, TW and JP block against its original decompressed bytes.

    cmake --build ../sim96/build --target gtests-radio
    (cd ../sim96/build && ./gtests-radio)
    python3 -m pip install lz4
    python3 -B tools/lvgl96/check_fonts.py

[Hardware diagnostics and GX12 replay](https://github.com/Doncuppjr/edgetx/tree/b89cd6a74ae19e9602210734fe91f97315fced91/tools/bench)
live on a separate branch. Those builds include experimental firmware and
scheduler instrumentation. Their timing results do not establish performance
of these application builds.
