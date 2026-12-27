#ifndef HRMC_QUANTIZE_H
#define HRMC_QUANTIZE_H

#include "hrmc.h"

/* Internal representation. All row/color indices are image-relative here;
 * hrmc.c converts local even/odd fields to display parity when serializing. */
enum {
    FIELD_LINES = HRMC_MAX_HEIGHT / 2,
    PALETTE_SIZE = 16,
    COLOR_COUNT = 512,
    PALETTE_GUARD = 8,
    MAX_WINDOW = 16,
    MAX_SAMPLES = HRMC_MAX_WIDTH * MAX_WINDOW,
    MAX_UPDATES = FIELD_LINES - 2 * PALETTE_GUARD
};

typedef struct {
    uint8_t format;
    int width;
    int height;
    int stride;           /* Packed 4bpp bytes per row */
    int update_start;     /* Row on which the first write occurs */
    int update_count;
    unsigned colors;

    /* Each field is tightly packed, with no display margins. */
    uint8_t pixels[2][FIELD_LINES * (HRMC_MAX_WIDTH / 2)];
    uint8_t initial[2][PALETTE_SIZE * 2];  /* VDP RB,G pairs */
    uint8_t updates[2][MAX_UPDATES][3];   /* slot,RB,G */
} HrmcQuantized;

/* out is zero-initialized by the caller. Arguments already validated. */
HrmcStatus hrmc_quantize(const uint8_t *rgb, int width, int height,
                       size_t row_stride, const HrmcOptions *options,
                       HrmcQuantized *out);
#endif
