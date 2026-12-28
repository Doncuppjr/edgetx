# EdgeTX LVGL diagnostic bench

Use this branch on a dedicated bench radio. The firmware includes experimental
rendering paths, test-only startup behavior and an optional timer override.
Disconnect actuators and receivers, back up the SD card and settings, use
stable power and retain physical bootloader recovery. Do not fly this build.
The capture scripts never install firmware. The two update helpers below do.

## Selecting diagnostics

Use this branch for bench work. Normal builds default to `ETX_DIAGNOSTICS=OFF`.
This selector controls the render, Lua, mono, tile and font probes. It does
not select a bootloader, change saved settings, or enable unrelated logging.
The USB lifecycle is independent. Use a bench **off** profile for a baseline
that keeps unattended updates. Do not install a normal distribution image
when you need the bench update loop.

With the prerequisites below and LV9 exported, run one of these from the
repository root. Each helper invocation needs a fresh output directory.

    bash tools/bench/build.sh mk3-9-off ../mk3-control
    bash tools/bench/build.sh mk3-9-elrs ../mk3-elrs
    bash tools/bench/build.sh tx15-9-frame ../tx15-frame
    bash tools/bench/build.sh tx15-9-off ../tx15-control
    bash tools/bench/build.sh gx12-off ../gx12-control
    bash tools/bench/build.sh gx12-JPA ../gx12-font

| CMake value | Helper profile | Enabled measurements |
|---|---|---|
| OFF | mk3-V-off, tx15-V-off, gx12-off | USB lifecycle only for the selected bench |
| FRAME | mk3-V-frame, tx15-V-frame | UI frames and mixer timing |
| PAINT | mk3-V-paint, tx15-V-paint | Drawing components |
| PIPELINE | mk3-V-pipeline, tx15-V-pipeline | Draw pipeline and widgets |
| ELRS | mk3-V-elrs, tx15-V-elrs | Pipeline plus Lua tool timing |
| DETAIL | mk3-8-dma | Detailed 8.x draw hooks with DMA2D |
| MONO | gx12 | Monochrome display and mixer timing |
| FONT | gx12-TAG | MONO with F4_FONT_LANGUAGE set to TAG |
| TILES | gx12-tiles | MONO with a supplied F4_TILE_ARCHIVE |

V is 8 or 9. For the font tags and tile archive see the recipes below.
The Mk3 helper also enables trainer timing on instrumented builds.
The TX15 needs its own UF2 loader and updater. Never run mk3.sh on a TX15.

For manual ARM builds use `-DETX_DIAGNOSTICS=FRAME` or another table value.
ON selects FRAME on supported color targets and MONO on supported mono
targets. Include CLI and USB_SERIAL. The TX15 needs BENCH_TX15_UF2, the
Mk3 needs UART4_POSE_AUDIO_BENCH and BLUETOOTH, and the mono path needs
BENCH_NATIVE_BIN, an STM32F407xG and the SPI display driver. ELRS needs LUA.
These profiles target hardware. Native builds omit radio probes. Legacy
individual probe flags remain available when the selector is absent.
In a warm tree explicitly select the new profile or OFF. OFF overrides
cached render and mono probe flags, while loader options stay independent.
Use fresh output directories when switching boards or LVGL versions.

### Reference build costs

Release on ARM GNU 14.2 with the same revision and timestamp. These are
changes from the corresponding USB-enabled bench OFF profile. The static
totals use ELF data plus BSS, including external SDRAM where present.
The font image includes the paired JP assets. The Mk3 ELRS profile includes
trainer timing. These numbers describe the whole selected profile.

| Profile | Additional BIN bytes | Additional static bytes |
|---|---:|---:|
| gx12-JPA | 418,276 | 10,040 |
| tx15-9-frame | 5,948 | 122,752 |
| mk3-9-elrs | 15,104 | 1,005,516 |

At fixed revision e799532c with the selector changes applied locally,
plain Release BINs with probes off matched the pre-change builds byte
for byte on these three radios. This comparison holds the bench branch
constant. It does not compare this branch to upstream main.

### Automation contract

A successful helper build writes `diagnostics.json` in the output directory.
Schema 1 gives the board, profile, Git revision, BIN or UF2 transport,
artifact sizes and SHA-256 digests, and read-only CLI checks. Use a clean
checkout for reproducible revision IDs. Compare the binary digest as well
as the revision because different profiles share a commit. Inspect an
existing helper build without accessing USB with

    python3 tools/bench/manifest.py ../tx15-frame --expect tx15-9-frame
    python3 -m unittest discover -s tools/bench -p 'test*.py'

The report checks the local build configuration and image markers. It cannot
prove a radio booted. Use the target-specific updater, verify the device
identity, wait for USB CLI to return, then run the checks and capture script.
The report contains no device credentials, serial numbers or local paths.

When adding a probe, register its profile and capability checks in
`radio/src/diagnostics.cmake`. Guard both the measured code and its CLI
handler. Add the helper mapping, manifest checks, offline test and replay
recipe here. Compare a fixed-revision Release build with identical flags and
SOURCE_DATE_EPOCH before and after, including the OFF case. Record the
firmware size and static memory change, then check the target's update loop.

## CJK flash and rendering comparison

[Compare five font layouts on the Mk2 and replay the GX12 F407 rendering captures](cjk/README.md).
From this branch, run `(cd tools/bench/cjk && python3 report.py)` with standard Python and no hardware.
The [paired decode test](#gx12-paired-lz4-and-deflate-benchmark) measures first-use time separately.

## Build on Linux

Use the normal EdgeTX build environment with Git submodules, CMake, Ninja,
ARM GNU 14.2 in PATH and the EdgeTX Python environment. Use paths without
spaces. Create a fresh output directory per build. Run from the repo root.

    git clone --recursive -b codex/lvgl96-bench https://github.com/Doncuppjr/edgetx.git
    cd edgetx
    python3 -m pip install pyserial Pillow
    git clone --depth 1 -b v9.6.1 https://github.com/lvgl/lvgl.git ../lvgl9
    export LV9=$(realpath ../lvgl9)
    test "$(git -C "$LV9" rev-parse HEAD)" = a57f5f6880774798fed780267f0c7f7ed28e4973
    bash tools/bench/build.sh mk3-8-elrs ../radio8
    bash tools/bench/build.sh mk3-9-elrs ../radio9
    bash tools/bench/build.sh gx12 ../mono

Record the printed Git revision and SHA-256. Images are in each output's
arm-none-eabi directory. The original instrumented firmware source is
9adb0202. The scripts here use that source with portable host tools.
Extra CMake options can follow the output directory. Keep a record of them.
Use [SDL and fork checks](../lvgl96/README.md) and [F429 builds](../lvgl96/horus.md)
for the simulator and Mk2. For compact builds add -DETX_LV96_COMPACT=ON
and repeat with -DTRANSLATIONS=CN, TW and JP. Compare firmware.map sections
and firmware.bin bytes against a separate default build. Mk2 results are
static and simulator results only.

## Set up and update

For first installation use the target's own supported local firmware procedure.
Both automated helpers require an already working bench CLI and matching
loader. Use a dedicated MODEL01 with USB Serial, VCP CLI and throttle warning
off. Confirm model and settings with `set bench`. The tethered GX12 bench
firmware can skip startup checks for that model. Keep unrelated radios
disconnected. Set PORT to the exact /dev/serial/by-id path. Check identity
before use. Never use repository examples of another radio's serial or CRC.

* Mk3 only. Set SERIAL to the serial number on your Mk3. Set IMAGE to the
  absolute firmware.uf2 and SHA to its recorded digest. Run
  `sudo -v` then `bash tools/bench/mk3.sh "$IMAGE" "$SHA" "$SERIAL"`.
  Requires Linux udev, util-linux and permission to mount the UF2 disk.
  Disable desktop automount for the device. The script checks the payload,
  requests UF2, checks the disk identity and Board-ID, flushes the copy
  and checks the running revision and model. Use only a probe build.
* GX12 only. Use the native BIN loader on a supported GX12. Independently
  verify the installed loader against your known working bench loader and
  record its CRC32 as LOADER. Use the full firmware.bin and its SHA.
  Run `python3 tools/bench/gx12.py status "$IMAGE" "$SHA" --serial "$SERIAL" --loader-crc "$LOADER"`.
  Replace status with check to stage BENCH.UPD and run the read-only CRC
  cycle, or update to repeat preflight and install the application. Use
  reboot to check normal CLI return. The first 32 KiB stay installed.
  Never request UF2 or ROM DFU on GX12. Stop on any mismatch.
* After either update verify USB CLI return, version and settings, then run
  the intended probe. After changing USB defaults also test an ordinary
  reboot. The optional helpers assume the Linux device naming used on our
  bench. Inspect them before use on other hosts.

## Mk3 rendering and Lua

Use the same SD contents, wallpaper, widget layout, inputs and ELRS settings
for both builds. Record model, module version, screen and requested interval.
Use a new results directory per run. Set B to the absolute tools directory.

    B="$PWD/tools/bench"
    python3 "$B/run.py" "$PORT" results/8 1d 1x 1n 1d
    (cd results/8 && python3 "$B/analyze.py")
    # Install the second build and repeat on the same screen
    python3 "$B/run.py" "$PORT" results/9 1d 1x 1n 1d
    (cd results/9 && python3 "$B/analyze.py")
    (cd results && python3 "$B/pipeline.py")

Each capture includes raw RP timing and G mixer bins, W widget names,
D frame rows and, when enabled, P paint and E event counters. The analyzer
writes summary.csv and loops.csv. Pipeline analysis expects home-screen
flips in 8 and 9. Use the pipeline CSV for the overloaded timing columns
70–81 on pipeline builds. Compare matching modes and screens. Check mixer
interval minimum, maximum, histogram and sample count alongside UI time.
Use several runs in alternating order. Detailed instrumentation adds cost.

| Build profile (V is 8 or 9) | Test arguments |
| --- | --- |
| mk3-V-frame | 0 idle, 1 full, 2 band, 3 light, 4 light full, 5/6 menu, 7/8 channels |
| mk3-V-paint | 1x font, alpha, widget compositing and object events |
| mk3-V-pipeline | 1x traversal, dispatch and font lookup, 1y stock timed, 1q stock, 1d optimized |
| mk3-V-pipeline | 1n cache off, 1j verify cache, 1l labels only, 1d labels and bars |
| mk3-V-elrs | Pipeline plus the Lua tool probe below |
| mk3-8-dma | 1s software, 1v verify, 1c copies, 1f fills, 1d combined |

Use 1b for original wallpaper copy, 1u for staging without tile reuse,
1k for copy verification and 1p for alternating overdraw checks. The
single k suffix is a verification mode. On pipeline and ELRS builds
only, append **1k after a mode letter**, e.g. 1d1k or 1n1k, for the
bounded 1 ms mixer comparison with internal CRSF and no external module.
Check the reported period and roughly 8000 samples for a full eight-second
window. Leave this override out when diagnosing module rate negotiation.
Use the same Mixers widget files across builds. External SD scripts and
private radio settings are not bundled. For historical variants use
`git log --oneline 4200201..9adb0202` and the matching firmware revision.

Install your trusted ExpressLRS tool at /SCRIPTS/TOOLS/elrs.lua (our test
used Lua r18). Start on the home screen with the tool closed. Run once
per firmware version, changing the destination and log file.

    python3 "$B/elrs.py" "$PORT" lua8 >lua8.log
    python3 "$B/elrs.py" "$PORT" lua9 >lua9.log
    for f in initial next back; do cmp "lua8/$f.png" "lua9/$f.png"; done

Compare loaded FILE CRC, runs per elapsed second, errors, CRSF replies,
blocked writes and SYNC counts before, during and after both launches.
The tool navigates one row each way and exits. Live counters may change
pixels. The guard limits CRSF writes during this test. It is not a Lua
sandbox. No binding, parameter changes or OTA are tested.

### Standalone Lua rendering regression

Use the ELRS profiles above. Run each capture on the corresponding firmware,
from the home screen with the script closed. Keep the receiver disconnected.
Use a fresh directory per capture. No command below forces the mixer period.

    python3 "$B/lua_rate.py" capture "$PORT" rate8
    # Install the current mk3-9-elrs build before the second capture
    python3 "$B/lua_rate.py" capture "$PORT" rate9 --optimized
    python3 "$B/lua_rate.py" frames rate8 rate9 >frames.csv
    python3 "$B/lua_rate.py" callbacks lua8.log lua9.log >callbacks.csv
    python3 "$B/test_lua_rate.py"

The last command runs offline tests. The callbacks command reads the two
navigation logs from elrs.py above. Match the loaded CRC, compare like cycles
and inspect screenshots. For a separate pre-change 9.6 reference, build
e595576 and run the current host tools without --optimized. Never mix the
ordinary home-screen analyzer with these standalone-screen results.

The default sequence runs 0d, 0x, 0d. The optimized sequence isolates the
following paths on the new 9.6 firmware while ELRS is open.

| Mode | What runs |
| --- | --- |
| 0s | Both canvas changes disabled |
| 0b | Opaque canvas cover only |
| 0u | Staged copy only |
| 0d | Both optimizations |
| 0k | Compare copied pixels against the source |
| 0x | Detailed pipeline timing |
| 0d | Repeat normal timing |

Use the two 0d windows for throughput and mixer statistics. Pixel checks
and detailed tracing add overhead. The frame report measures UI loops per
second. Only the navigation logs measure Lua callbacks directly.

On our Mk3 with ELRS r18 the first navigation cycle measured 12.36 callbacks/s
on 8.4, 10.67 on the earlier 9.6 build and 15.52 after optimization.
The two optimized 0d windows averaged 1 ms mixer intervals with a maximum
of 1,220 µs. The earlier 9.6 maximum was 1,191 µs. These are observations
from short runs, not timing guarantees.

## GX12 monochrome, headless RGB565 and fonts

    python3 tools/bench/run.py "$PORT" mono-data start diff start diff
    export TILE_OUT="$PWD/../archives"
    bash tools/f4tiles/compile.sh
    TILES="$TILE_OUT/f4tiles8.a" bash tools/bench/build.sh gx12-tiles ../tile8
    TILES="$TILE_OUT/f4tiles9.a" bash tools/bench/build.sh gx12-tiles ../tile9
    TILES=$(bash tools/f4tiles/mixed.sh reference) bash tools/bench/build.sh gx12-tiles ../mixed
    TILES=$(bash tools/f4tiles/mixed.sh solid) bash tools/bench/build.sh gx12-tiles ../solid
    # Install each image separately and use distinct output directories
    python3 tools/bench/run.py "$PORT" tile8-data start tiles tiles tiles start
    bash tools/bench/build.sh gx12-CN ../cn
    # After installing CN, repeat this sequence for TW and JP
    python3 tools/bench/run.py "$PORT" cn-data idle run run run run run idle

compile.sh defaults to -O3 for both libraries. Use OPT=-O2 for the early
baseline. Mixed uses -Os with five hot drawing files at -O3. The solid
variant also applies the fill and refresh optimizations. T records are
headless 480×272 RGB565 work on an F407. Check 130560 pixels and 17 tiles
on full refreshes. They exclude Mk2 display hardware and SDRAM. F records
include total, home, changed pixels, pages and pages sent. Compare with
0f0269d7 for the original pre-suppression mono firmware (older F rows
have one fewer field). Font runs verify checksums and report five D rows.
For each M line use the sample count and interval sum to calculate the
mean and retain the extrema. Compare with idle on the same radio.

## Mk3 full UI sweep and scheduler timing

Build the two ELRS profiles above. The helper sets BENCH_MIXER_ITCM off
for 8.4 and on for 9.6. To isolate placement, build the 9.6 profile again
in a fresh directory with -DBENCH_MIXER_ITCM=OFF. Check the ARM cache
and the .iram section of firmware.map. The measured 9.6 image moved
7,032 bytes of scheduler, mixer task and FreeRTOS code into H750 ITCM.
The existing startup copy loads it. No interrupt priorities change.

Start on MODEL01 at home with the same trusted ELRS tool on both builds,
USB Serial, VCP CLI and a 1 ms mixer period. Install each verified build
separately with the Mk3 helper. Use a new capture directory for each.

    python3 tools/bench/sweep.py ../sweep8 --port "$PORT"
    # Switch to the Mk3 9.6 ELRS build, then repeat
    python3 tools/bench/sweep.py ../sweep9 --port "$PORT"
    # Recompute sweep.csv offline from the saved serial traces
    python3 tools/bench/sweep.py ../sweep9

The sweep checks each screen and the measured period. It exercises modes
0 through 8, opens and closes ELRS, repeats the home redraw and samples
Mixers and Outputs twice each. Leave the controls untouched. If a screen
check fails, return to home and use a fresh directory. Check that status.log
shows the same ELRS file CRC for both runs. The row probes use 8m1k and
8o1k. Uppercase M and O select label rows for same-build comparisons
on 9.6. The sweep releases frozen frames with probe elrslive.

### TX16S Mk3 results

The [per-window CSV](mk3-sweep.csv) records two 15-window sweeps at
1 ms on MODEL01 at rest. Each window lasted about eight seconds. The
firmware sources match the radio/src tree in this revision. The original
bench build stamp was d720fdc3. ELRS r18 reported CRC 181547bf and no
script errors. Two wrong-window Quick Menu attempts were excluded and
the case repeated after an ordinary reboot.

| Workload | 8.4.1 FPS | 9.6.1 ITCM FPS |
|---|---:|---:|
| Home full | 8.17 | 9.25 |
| Home full with light instrumentation | 8.18 | 9.20 |
| Home 800 by 40 band | 20.05 | 20.05 |
| Quick Menu full | 4.58 | 5.12 |
| Channels full | 6.94 | 8.07 |
| Mixers full | 10.61 | 11.30 |
| Outputs full | 6.25 | 7.98 |
| ELRS tool | 12.70 | 17.23 |

FPS pools submissions over measured loop duration. The band took 11.46 ms
to paint on 8.4 and 12.05 ms on 9.6. Idle submissions depend on changed
pixels. Mixer intervals within 990 to 1010 microseconds rose from 93.16%
of 121,183 to 99.68% of 120,893. These short observations cover the
combined rendering and scheduler changes and cannot bound flight timing.

PHASE reports sum, peak, count of absolute steps over 10 us and sum of
absolute steps for timer entry and then task wake delay. ERR groups
intervals outside the tight band by the larger same-direction phase
change over 5 us (interrupt, wake, other), followed by total absolute
interval error in us. This attribution is approximate.

## Faster DEFLATE lookup on the GX12

The decoder indexes the first 10 literal/length bits and 7 distance bits.
Long codes and short final inputs fall back to canonical decoding. The font
packer tries ten zlib configurations, including the former setting, and
keeps the smallest stream. Results compare the combined change. No decoding
runs per glyph. The shared non-reentrant workspace grew from 1,024 to 3,328
bytes on the F429. It must be used from only one task at a time.

Run from the repository root with Python 3.9+, lz4 and a C++17 compiler.
The replay alone needs only Python.

    python3 tools/lvgl96/check_fonts.py
    python3 tools/bench/font_pair.py tools/bench/font-results
    python3 tools/bench/font_pair.py tools/bench/font-results-fast

Median wall time in ms for five blocks on the 168 MHz F407. The previous
captures used 14af7dd8 and the new captures used 70b3c751. The same GX12
and 4 ms mixer were used. All five images passed decoded CRC checks.

| Locale | Old DEFLATE | New DEFLATE | New LZ4 control | New excess over LZ4 |
| --- | ---: | ---: | ---: | ---: |
| CN | 953.61 | 457.45 | 50.00 | 407.45 |
| TW | 1,049.33 | 489.34 | 50.28 | 439.06 |
| JP | 509.29 | 244.89 | 26.21 | 218.69 |

The DEFLATE windows recorded 2,930 intervals from 3,997 to 4,003 us,
mean 4,000.00 us. The original run recorded 6,240 from 3,996 to 4,004 us.
Shorter runs mean fewer samples. The range is descriptive, not a guarantee.
These are post-boot estimates with a 72 KiB scratch buffer. Large blocks
use rolling history. They do not measure full Mk2 boot or display time.

Matched Release Mk2 static links on migration base 46009f1e with ARM GNU
14.2, compact mode and DEFLATE enabled. Only the decoder and packer changed.
The stock column is the original EdgeTX LZ4 control from the CJK matrix.

| Locale | Stock bytes | Old DEFLATE | New DEFLATE | Saved vs stock |
| --- | ---: | ---: | ---: | ---: |
| CN | 2,021,488 | 1,958,944 | 1,958,560 | 62,928 |
| TW | 2,062,488 | 1,997,040 | 1,996,656 | 65,832 |
| JP | 1,797,552 | 1,764,880 | 1,764,820 | 32,732 |


## GX12 paired LZ4 and DEFLATE benchmark

Replay the included 168 MHz GX12 measurements offline with Python 3.

    python3 tools/bench/font_pair.py tools/bench/font-results

For a fresh capture, follow the GX12 setup above. Install the extra Python
dependencies and build five separate images. Keep the same SD card, model
and RF settings. The reference mixer ran at 4 ms. Do not force 1 ms.

    python3 -m pip install lz4 pyserial
    for tag in JPA CNA CNB TWA TWB; do
      bash tools/bench/build.sh gx12-$tag ../font-$tag || exit 1
    done

For each tag, set TAG, PORT, SERIAL and LOADER_CRC for your GX12. Set SHA
to the printed SHA-256 for this exact image. Only run update with a verified
native bench loader. Never send GX12 into DFU or UF2.

    IMAGE=$(realpath "../font-$TAG/arm-none-eabi/firmware.bin")
    python3 tools/bench/gx12.py status "$IMAGE" "$SHA" --serial "$SERIAL" --loader-crc "$LOADER_CRC"
    python3 tools/bench/gx12.py update "$IMAGE" "$SHA" --serial "$SERIAL" --loader-crc "$LOADER_CRC"
    python3 tools/bench/font_pair.py ../font-results --capture "$TAG" --port "$PORT"

After all five captures, run the offline command with ../font-results.
Use a new folder for each study. The capture refuses to overwrite a file.
If interrupted, move the partial CSV aside before retrying that tag.

The original EdgeTX LZ4 bytes and delta-filtered raw DEFLATE streams
share a firmware image. The CLI verifies both against decoded CRCs before
timing ten passes per codec with three idle windows. JPA fits all five
blocks. CNA/TWA hold bold_STD and bold_XL, CNB/TWB hold XXS, XS and L.
The summary pairs corresponding passes across batches, sums block times,
then subtracts the LZ4 median from the DEFLATE median. Reference results
from 14af7dd8 in milliseconds were CN 49.2 → 953.6, TW 51.6 → 1049.3
and JP 27.3 → 509.3.

Each CSV row is one CLI window. Blocks contain semicolon-separated tuples
of font index (bold_STD, XXS, XS, L, bold_XL), decoded bytes, wall time,
task time and extra time in microseconds. For lz4, extra is excluded history
relocation time. For run (DEFLATE), extra is included descriptor restoration
task time. Mixer intervals number samples minus one and include relocations.

GX12 uses a 72 KiB temporary buffer. Larger blocks use LZ4 partial/dictionary
calls at original sequence boundaries or DEFLATE rolling history. The latter
includes indexing overhead. Measurements are post-boot estimates of first-use
cost, excluding allocation, fallback fonts and LVGL object setup. F429 SDRAM
and actual radio startup require separate testing.
