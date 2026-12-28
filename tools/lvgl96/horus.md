# Horus static profile

The opt-in application build extends the native simulator port. The bootloader always uses the pinned LVGL 8 sources. Run the usual EdgeTX Release toolchain with the following additional arguments, using a separate build directory for each profile.

    -DPCB=X10 -DPCBREV=TX16S -DLUA=ON -DCLI=ON -DUSB_SERIAL=ON
    -DETX_LV96_F429=ON -DETX_LV96_DIR=/absolute/path/to/lvgl-9.6.1

Omit the second line for the 8.4.1 reference. The LVGL 8 reference uses -O3. The F429 migration defaults to five hot drawing files at -O3 with the rest at -Os. Use -DETX_LV96_MIXED=OFF for full -O3 or -DETX_LV96_SIZE=ON to force size optimization throughout LVGL. Use -DETX_LV96_FAST=OFF to compare without refresh culling and accelerated opaque stores. Native simulation shares the refresh changes and uses portable stores. Do not use the v8-only panel copy or custom blend hooks with v9. The rotated LTDC port copies actual flushed rectangles to avoid reading LVGL internal invalidation lists. Both libraries use a fixed 2 MiB pool in SDRAM. Static usage cannot establish runtime peak allocation, display synchronization, mixer jitter or hardware viability. Treat these as unverified builds.
