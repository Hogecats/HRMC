#include "hrmc.h"
#include "quantize.h"
#include "lzsc_encode.h"

#include <stdlib.h>
#include <string.h>

/*
 * HRMC on-disk layout (all multibyte integers little-endian):
 *
 *   00  magic "HMC1"                 4 bytes
 *   04  image width                   2 bytes
 *   06  image height                  2 bytes
 *   08  even field stored size        2 bytes
 *   10  odd field stored size         2 bytes
 *   12  distinct used RGB colors      2 bytes
 *   14  format (0x50/51/70/71)                 1 byte
 *   15  first write row (relative)    1 byte
 *   16  palette update count N        1 byte
 *   17  even palette                  32 + 3N bytes
 *       odd palette                   32 + 3N bytes
 *       even pixel stream
 *       odd pixel stream
 * Progressive: omit odd palette and pixels; odd stored size is zero.
 *
 * No C structs are written to the output: padding and host byte order
 * must never affect a reference bitstream.
 */
enum { HEADER_SIZE = 17 };

static void put16(uint8_t *p, unsigned value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

HrmcOptions hrmc_default_options(void)
{
    return (HrmcOptions) {
        .format = HRMC_FORMAT_SCREEN7_INTERLACE,
        .dither = true,
        .independent = false,
        .raw = false,
        .lookahead = 50,
        .window = 8,
        .change_penalty = 2,
        .error_limit = 18
    };
}

int hrmc_max_width(uint8_t format)
{
    switch (format) {
    case 0x50: case 0x51: return 256;
    case 0x70: case 0x71: return 512;
    default: return 0;
    }
}

int hrmc_max_height(uint8_t format)
{
    return hrmc_max_width(format) ? ((format & 1) ? 424 : 212) : 0;
}

void hrmc_buffer_free(HrmcBuffer *buffer)
{
    if (buffer) {
        free(buffer->data);
        *buffer = (HrmcBuffer){0};
    }
}

static bool valid_options(const HrmcOptions *options)
{
    return hrmc_max_width(options->format) != 0
        && options->lookahead >= 0 && options->lookahead <= 100
        && options->window >= 2 && options->window <= MAX_WINDOW
        && !(options->window & 1)
        && options->change_penalty >= 0 && options->change_penalty <= 100
        && options->error_limit >= 0 && options->error_limit <= 255;
}

static HrmcStatus pack_image(const HrmcQuantized *image, bool raw,
                             HrmcBuffer *out)
{
    const uint8_t *stored[2] = {NULL, NULL};
    uint8_t *compressed[2] = {NULL, NULL};
    int raw_size[2] = {0, 0}, stored_size[2] = {0, 0};
    int fields = (image->format & 1) ? 2 : 1;

    /* The viewer centers at y0. If y0 is odd, local even rows are
     * displayed in the odd field and vice versa. Serialize both palettes
     * and pixel streams in display parity order, as the viewer expects. */
    int y0 = (hrmc_max_height(image->format) - image->height) / 2;
    for (int field = 0; field < fields; ++field) {
        int local = field ^ (fields == 2 ? (y0 & 1) : 0);
        int rows = fields == 2 ? (image->height + 1 - local) / 2 : image->height;
        raw_size[field] = image->stride * rows;
        stored_size[field] = raw_size[field];
        stored[field] = image->pixels[local];

        if (!raw && raw_size[field]) {
            int size = 0;
            compressed[field] = lzsc_ram_encode(stored[field],
                                                 raw_size[field], &size);
            /* The format needs no compression flag: a stream of the
             * expected raw size is raw; a smaller stream is LZSS.
             * Fall back to raw if compression cannot improve the size. */
            if (compressed[field] && size < raw_size[field]) {
                stored[field] = compressed[field];
                stored_size[field] = size;
            }
        }
    }

    size_t update_bytes = (size_t)image->update_count * 3;
    size_t palette_bytes = 32 + update_bytes;
    size_t size = HEADER_SIZE + fields * palette_bytes
                + stored_size[0] + stored_size[1];

    uint8_t *data = malloc(size);
    if (!data) {
        free(compressed[0]);
        free(compressed[1]);
        return HRMC_OUT_OF_MEMORY;
    }

    memcpy(data, "HMC1", 4);
    put16(data + 4, image->width);
    put16(data + 6, image->height);
    put16(data + 8, stored_size[0]);
    put16(data + 10, stored_size[1]);
    put16(data + 12, image->colors);
    data[14] = image->format;
    data[15] = (uint8_t)image->update_start;
    data[16] = (uint8_t)image->update_count;

    uint8_t *p = data + HEADER_SIZE;
    for (int field = 0; field < fields; ++field) {
        int local = field ^ (fields == 2 ? (y0 & 1) : 0);
        memcpy(p, image->initial[local], 32);
        memcpy(p + 32, image->updates[local], update_bytes);
        p += palette_bytes;
    }
    for (int field = 0; field < fields; ++field) {
        memcpy(p, stored[field], stored_size[field]);
        p += stored_size[field];
        free(compressed[field]);
    }

    *out = (HrmcBuffer) {
        .data = data,
        .size = size,
        .colors = image->colors,
        .raw_pixels = (size_t)raw_size[0] + raw_size[1],
        .stored_pixels = (size_t)stored_size[0] + stored_size[1]
    };
    return HRMC_OK;
}

HrmcStatus hrmc_encode_rgb(const uint8_t *rgb, int width, int height,
                         size_t row_stride, const HrmcOptions *options,
                         HrmcBuffer *out)
{
    if (!out) {
        return HRMC_INVALID_ARGUMENT;
    }
    *out = (HrmcBuffer){0};

    if (!rgb || width < 1 || width > HRMC_MAX_WIDTH ||
        height < 1 || height > HRMC_MAX_HEIGHT ||
        row_stride < (size_t)width * 3 ||
        (height > 1 &&
         row_stride > (SIZE_MAX - (size_t)width * 3) / (size_t)(height - 1))) {
        return HRMC_INVALID_ARGUMENT;
    }

    HrmcOptions defaults = hrmc_default_options();
    if (!options) {
        options = &defaults;
    }
    if (!valid_options(options) || width > hrmc_max_width(options->format) ||
        height > hrmc_max_height(options->format)) {
        return HRMC_INVALID_ARGUMENT;
    }

    HrmcQuantized *image = calloc(1, sizeof *image);
    if (!image) {
        return HRMC_OUT_OF_MEMORY;
    }

    HrmcStatus status = hrmc_quantize(rgb, width, height, row_stride,
                                    options, image);
    if (status == HRMC_OK) {
        status = pack_image(image, options->raw, out);
    }
    free(image);
    return status;
}
