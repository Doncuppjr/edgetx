# Horus static profile

The opt-in application build extends the native simulator port. The bootloader always uses the pinned LVGL 8 sources. Run the usual EdgeTX Release toolchain with the following additional arguments, using a separate build directory for each profile.

    -DPCB=X10 -DPCBREV=TX16S -DLUA=ON -DCLI=ON -DUSB_SERIAL=ON
    -DETX_LV96_HORUS=ON -DETX_LV96_DIR=/absolute/path/to/lvgl-9.6.1

Omit the second line for the 8.4.1 reference. Both default to -O3 for LVGL and -Os for application code. Add -DETX_LV96_SIZE=ON for a separate size experiment. Do not use the v8-only panel copy or custom blend hooks with v9. The rotated LTDC port copies actual flushed rectangles to avoid reading LVGL internal invalidation lists. Both libraries use a fixed 2 MiB pool in SDRAM. Static usage cannot establish runtime peak allocation, display synchronization, mixer jitter or hardware viability. Treat these as unverified builds.
