# EdgeTX CJK font storage and drawing test

Run `python report.py` from this directory to recompute timing.csv from five raw USB captures. flash.csv records the complete TX16S Mk2 firmware BIN sizes, including bootloader, measured against 2,097,152 bytes. A negative headroom entry means the linker refused the image. No Mk2 was flashed.

## Results

| Mk2 BIN bytes | CN | TW | JP |
|---|---:|---:|---:|
| Stock EdgeTX LZ4 | 2,021,488 | 2,062,488 | 1,797,552 |
| Compact DEFLATE | 1,958,944 | 1,997,040 | 1,764,880 |
| Regular STD only with LVGL RLE | 2,005,232 | 2,047,512 | 1,788,168 |
| All RLE with outer LZ4 on five blocks | 2,049,628 | 2,090,068 | 1,810,432 |
| All RLE without outer LZ4 | 2,094,100 | 35,588 over limit | 1,864,308 |

| GX12 F407 median ms per frame | CN | TW | JP |
|---|---:|---:|---:|
| Restored plain glyphs, repeat A | 19.23 | 19.17 | 18.51 |
| Restored plain glyphs, repeat B | 19.22 | 19.23 | 18.51 |
| Regular STD only with LVGL RLE | 25.78 | 25.97 | 24.65 |
| All sizes with LVGL RLE | 60.33 | 60.79 | 57.38 |

DEFLATE saved 62,544 / 65,448 / 32,672 bytes against stock for CN / TW / JP and used 1,024 additional BSS bytes. The earlier TW comparison used delta-filtered LZ4 (2,053,488 bytes), giving a 56,448-byte saving. See the [paired loading benchmark](../README.md#gx12-paired-lz4-and-deflate-benchmark) for the separate first-use cost.

All pixel hashes agreed within each language. Across 5,109 mixer intervals in the three rendering windows, the range was 3,997–4,001 µs. The GX12 test uses the shared post-load glyph representation, so A and B are repeats, not independent decoder timings.

## Layouts

* stock uses the unmodified EdgeTX regular STD and five original LZ4 blocks. This disables the migration's delta filter for an actual stock control.
* deflate uses the compact migration's delta metadata and raw DEFLATE where smaller. The decoded glyphs match stock. Both cases pay their loading cost separately.
* std uses LVGL native 4-bit RLE without XOR prefilter on regular STD only. The five other blocks retain their original LZ4 encoding.
* all applies that RLE to all six faces and wraps the five secondary blocks with high-compression LZ4.
* bare removes that outer layer. It retains the same secondary font buffer layout and copies those five RLE blocks to RAM. This isolates the storage change. It does not benchmark a hypothetical zero-copy implementation.

## Mk2 rebuild on Linux

Use a clean, fully initialized [migration checkout](https://github.com/Doncuppjr/edgetx/tree/46009f1ee77f33ed5d5a59db88686f597442a46e), EdgeTX build dependencies, ARM GNU 14.2, Python with lz4, CMake, Ninja, GCC and a separate [LVGL 9.6.1 checkout](https://github.com/lvgl/lvgl/tree/a57f5f6880774798fed780267f0c7f7ed28e4973). Set SOURCE and v to the two absolute checkout directories and export both. Run in a disposable directory outside both repositories. From the diagnostic repository root, after exporting SOURCE and v, copy the scripts as follows.

    export BENCH="$PWD"
    scratch=$(mktemp -d)
    cp -R tools/bench/cjk/. "$scratch/"
    cd "$scratch"

The build needs room for five source copies and 15 builds. The bare TW link failure is expected. Inspect the individual logs and run sizes.py after the matrix finishes. No binaries are supplied. These are static test configurations only.

    bash prepare
    for p in stock std all bare deflate; do bash launch "$p"; done
    python sizes.py

The verify script compiles the pinned LVGL decoder with host memory and stride shims. It compares every alpha value across 10,908 nonempty glyphs. gen.py updates indices, block sizes and JP kerning offsets. No font subset is removed from the Mk2. Generated data is local to the scratch directory. Use only the data file you generated yourself.

## GX12 F407 hardware

Use the [diagnostic checkout](https://github.com/Doncuppjr/edgetx/tree/41f57953cfc788c498067759504be84fc6c20f63) as BENCH (the pinned revision contains the firmware and updater, while this directory supplies the new fixture). After prepare, run the commands below with absolute paths. Use its documented native BIN procedure on a prepared GX12 and verify the revision, application CRC and installed loader CRC. Do not replace the loader.

    export LV9="$v" TILE_OUT="$PWD/gx"
    export TILES="$(bash gx/mixed.sh reference)"
    bash "$BENCH/tools/bench/build.sh" gx12-tiles "$PWD/test-build"

For a new capture, place the verified full GX12.bin, SHA256SUMS and COMMIT in an empty results directory. After the verified update run the commands below with your own serial number and known installed loader CRC. Requires pyserial.

    PYTHONPATH="$BENCH/tools/bench" python capture.py results "$SERIAL" "$LOADER_CRC"
    (cd results && python ../report.py)

The fixture draws six labels on a 480 by 160 RGB565 surface in ten 16-row strips with the mixed software renderer. Each language samples 12 evenly spaced glyph IDs per face, repeats regular STD twice, and draws 84 glyphs total. The fixture uses fixed advances and remaps IDs to ASCII for identical lookup across layouts. It tests rasterization and blending, excluding the timed cost of hashing the strips. It does not reproduce real text shaping, the full UI, LCD transfer, F429 SDRAM traffic or startup. STD bitmaps stay in flash and other bitmaps use internal SRAM.

Each of three sweeps uses CN, TW then JP, with plain A, plain B, std and all in that order. Each group has ten frames. Discard the first two and the final eight padding frames of each 128-frame capture. Medians use 24 frames per group. Compare full pixel hashes within each language. A and B repeat the same restored plain glyphs, since neither LZ4 nor DEFLATE runs during drawing. Both all and bare draw identical RLE glyphs. Mixer statistics cover entire 128-frame windows, including hash work. No per-mode jitter attribution is possible.
