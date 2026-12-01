#ifndef CUE_ADPCM_H
#define CUE_ADPCM_H
#include <stdint.h>

enum { CUE_SAMPLES = 320, CUE_BYTES = 168 };
struct cue_ima { int predictor; int index; };

static inline int cue_clamp(int value, int lo, int hi)
{
    return value < lo ? lo : value > hi ? hi : value;
}
static inline int cue_step(int index)
{
    static const int steps[] = {
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
        34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
        157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544,
        598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707,
        1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
        5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635,
        13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
    };
    return steps[index];
}
static inline int cue_ima_decode(struct cue_ima *ima, unsigned code)
{
    static const int adjustments[] = {-1,-1,-1,-1,2,4,6,8};
    int step = cue_step(ima->index);
    int difference = (step >> 3);
    if (code & 4) difference += step;
    if (code & 2) difference += step >> 1;
    if (code & 1) difference += step >> 2;
    ima->predictor = cue_clamp(ima->predictor + ((code & 8) ? -difference : difference), -32768, 32767);
    ima->index = cue_clamp(ima->index + adjustments[code & 7], 0, 88);
    return ima->predictor;
}
static inline unsigned cue_ima_encode(struct cue_ima *ima, int sample)
{
    int step = cue_step(ima->index);
    int delta = sample - ima->predictor;
    unsigned code = 0;
    if (delta < 0) {
        delta = -delta;
        code = 8;
    }
    if (delta >= step) { code |= 4; delta -= step; }
    if (delta >= (step >> 1)) { code |= 2; delta -= step >> 1; }
    if (delta >= (step >> 2)) code |= 1;
    cue_ima_decode(ima, code);
    return code;
}
#endif
