#pragma once
#include <stdint.h>

// LVGL 9.6 calls this hook only for unmasked opaque RGB565 spans.
// Fall back to its generic loop on other architectures or layouts.
#if defined(__ARM_ARCH_7EM__) && defined(__GNUC__)
static inline int etx_solid565(void *buf, int32_t w, int32_t h,
                               int32_t stride, uint16_t pixel)
{
    if (((uintptr_t)buf & 1) || (stride & 1) || w <= 0 || h <= 0 ||
        stride <= 0 || w > stride / 2) return 0;
    uint32_t pair = pixel * 0x10001u;
    uint8_t *row = buf;
    uint32_t n = w;
    if (stride / 2 == w) {
        n *= (uint32_t)h;
        h = 1;
    }
    for (;;) {
        uint16_t *p = (uint16_t *)row;
        uint32_t left = n;
        if ((uintptr_t)p & 2) {
            *p++ = pixel;
            --left;
        }
        // Four consecutive stores per instruction. No IRQ masking.
        uint32_t blocks = left / 32;
        if (blocks) {
            __asm__ volatile (
                "mov r4, %[c]\n\t mov r5, %[c]\n\t"
                "mov r6, %[c]\n\t mov r8, %[c]\n\t"
                "1:\n\t"
                ".rept 4\n\t stmia %[ptr]!, {r4,r5,r6,r8}\n\t .endr\n\t"
                "subs %[count], #1\n\t bne 1b"
                : [ptr] "+&r"(p), [count] "+&r"(blocks)
                : [c] "r"(pair)
                : "r4", "r5", "r6", "r8", "cc", "memory");
        }
        left %= 32;
        while (left >= 2) {
            __builtin_memcpy(p, &pair, 4);
            p += 2;
            left -= 2;
        }
        if (left) *p = pixel;
        if (--h == 0) break;
        row += stride;
    }
    return 1;
}
#define LV_DRAW_SW_COLOR_BLEND_TO_RGB565(d) \
    (etx_solid565((d)->dest_buf, (d)->dest_w, (d)->dest_h, (d)->dest_stride, \
                  lv_color_to_u16((d)->color)) ? LV_RESULT_OK : LV_RESULT_INVALID)
#endif
