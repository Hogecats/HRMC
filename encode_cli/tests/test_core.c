/* Standalone API smoke test: no PNG, file I/O, or external libraries. */
#include "hrmc.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned get16(const uint8_t *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

int main(void)
{
    enum { WIDTH = 5, HEIGHT = 35, STRIDE = WIDTH * 3 + 7 };
    uint8_t rgb[HEIGHT][STRIDE];
    uint8_t tight[HEIGHT][WIDTH * 3];

    memset(rgb, 0xAB, sizeof rgb);  /* padding must not affect encoding */
    for (int y = 0; y < HEIGHT; ++y) {
        for (int x = 0; x < WIDTH * 3; ++x) {
            rgb[y][x] = tight[y][x] = (uint8_t)(x * 31 + y * 17);
        }
    }

    HrmcOptions options = hrmc_default_options();
    options.raw = true;
    HrmcBuffer a = {0}, b = {0};
    assert(hrmc_encode_rgb(&rgb[0][0], WIDTH, HEIGHT, STRIDE,
                          &options, &a) == HRMC_OK);
    assert(hrmc_encode_rgb(&tight[0][0], WIDTH, HEIGHT, WIDTH * 3,
                          &options, &b) == HRMC_OK);
    assert(a.size == b.size && !memcmp(a.data, b.data, a.size));

    assert(!memcmp(a.data, "HMC1", 4));
    assert(get16(a.data + 4) == WIDTH && get16(a.data + 6) == HEIGHT);
    assert(a.data[14] == 0x71 && a.data[15] == 8 && a.data[16] == 1);
    assert(a.raw_pixels == ((WIDTH + 1) / 2) * HEIGHT);
    assert(get16(a.data + 8) + get16(a.data + 10) == a.raw_pixels);
    assert(a.size == 17 + 2 * (32 + 3) + a.raw_pixels);

    /* Test output lifetime and consecutive calls with different sizes. */
    hrmc_buffer_free(&a);
    hrmc_buffer_free(&b);
    assert(!a.data && !a.size && !b.data && !b.size);
    assert(hrmc_encode_rgb(&rgb[0][0], 1, 1, STRIDE, NULL, &a) == HRMC_OK);
    assert(a.data[16] == 0 && a.raw_pixels == 1);
    hrmc_buffer_free(&a);

    assert(hrmc_encode_rgb(&rgb[0][0], WIDTH, HEIGHT, 1,
                          NULL, &a) == HRMC_INVALID_ARGUMENT);
    assert(hrmc_encode_rgb(&rgb[0][0], 513, HEIGHT, STRIDE,
                          NULL, &a) == HRMC_INVALID_ARGUMENT);
    options.window = 3;
    assert(hrmc_encode_rgb(&rgb[0][0], WIDTH, HEIGHT, STRIDE,
                          &options, &a) == HRMC_INVALID_ARGUMENT);
    assert(!a.data && !a.size);

    /* Same 17-byte header in all four modes. Non-interlaced mode uses
     * one palette and one contiguous raster stream. */
    static const uint8_t formats[] = {0x50, 0x51, 0x70, 0x71};
    for (unsigned i = 0; i < sizeof formats; ++i) {
        options = hrmc_default_options();
        options.format = formats[i];
        options.raw = true;
        unsigned fields = (formats[i] & 1) ? 2 : 1;
        assert(hrmc_max_width(formats[i]) == (i < 2 ? 256 : 512));
        assert(hrmc_max_height(formats[i]) == (fields == 2 ? 424 : 212));
        assert(hrmc_encode_rgb(&tight[0][0], WIDTH, HEIGHT, WIDTH * 3,
                              &options, &a) == HRMC_OK);
        unsigned n = HEIGHT / fields - 16;
        assert(a.data[14] == formats[i] && a.data[16] == n);
        assert(a.size == 17 + fields * (32 + 3*n) + a.raw_pixels);
        assert(get16(a.data + 8) + get16(a.data + 10) == a.raw_pixels);
        if (fields == 1) assert(get16(a.data + 10) == 0);
        hrmc_buffer_free(&a);
    }

    puts("HRMC core API checks passed.");
    return 0;
}
