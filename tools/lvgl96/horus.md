# Horus static profile

The opt-in application build extends the native simulator port. The bootloader always uses the pinned LVGL 8 sources. Run the usual EdgeTX Release toolchain with the following additional arguments, using a separate build directory for each profile.

    -DPCB=X10 -DPCBREV=TX16S -DLUA=ON -DCLI=ON -DUSB_SERIAL=ON
    -DETX_LV96_F429=ON -DETX_LV96_DIR=/absolute/path/to/lvgl-9.6.1

Omit the second line for the 8.4.1 reference. The LVGL 8 reference uses -O3. The F429 migration defaults to five hot drawing files at -O3 with the rest at -Os. Use -DETX_LV96_MIXED=OFF for full -O3 or -DETX_LV96_SIZE=ON to force size optimization throughout LVGL. Use -DETX_LV96_FAST=OFF to compare without refresh culling and accelerated opaque stores. Native simulation shares the refresh changes and uses portable stores. Do not use the v8-only panel copy or custom blend hooks with v9. The rotated LTDC port copies actual flushed rectangles to avoid reading LVGL internal invalidation lists. Both libraries use a fixed 2 MiB pool in SDRAM. Static usage cannot establish runtime peak allocation, display synchronization, mixer jitter or hardware viability. Treat these as unverified builds.

### F429 compact release experiment

For SDRAM F429 color radios, add `-DETX_LV96_COMPACT=ON` to the LVGL 9.6
Release build. Keep mixed optimization enabled. This is an opt-in bench
configuration for ARM GCC 14.2. It uses -Oz and firmware LTO except for
the five speed-critical drawing files. Destination dispatch is restricted
in the blend dispatcher alone to RGB565/RGB565A8, ARGB8888, A8 and I1.
Source decoders and conversion routines remain available. Revisit this list
if a new canvas or layer format is added. The loader is unchanged.

For CN/TW/JP standard fonts, the build uses Python lz4.block to delta-code
the prefix before the glyph bitmap and verify the round trip. The loader
in fonts.cpp reverses it in the existing buffer once on first use. Original
sources, bitmaps and fallback fonts are retained. Always check the actual
linked size for the requested language and options. Do not distribute until
physical F429 testing covers startup, font loading and rendering latency.

On the compact F429 profile CN, TW and JP additionally use raw DEFLATE
when it beats LZ4. Use ETX_FONT_DEFLATE=OFF for the LZ4 control. Both
codecs restore the same delta-filtered metadata before the font is used.
The firmware decoder uses one shared 3,328-byte table area, serially on
font load. It writes into the existing buffer and has no per-frame cache.
No compression settings affect the bootloader.
