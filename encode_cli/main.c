/* Command-line front end. The encoder core does not depend on libpng. */
#include "hrmc.h"

#include <limits.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t *pixels;
    size_t row_stride;
    int width;
    int height;
} Image;

/* Convert PNG to RGB888, compositing transparency over black.
 * Preserve the existing CLI crop policy: keep the top-left 512x424.
 * The original row stride is passed to the core, so no second copy is
 * necessary for cropping. There is no resampling. */
static bool load_png(const char *name, Image *out, uint8_t format)
{
    png_image png = {0};
    png.version = PNG_IMAGE_VERSION;

    if (!png_image_begin_read_from_file(&png, name)) {
        fprintf(stderr, "PNG: %s\n", png.message);
        png_image_free(&png);
        return false;
    }

    png.format = PNG_FORMAT_RGB;
    if (!png.width || !png.height || png.width > INT_MAX / 3 ||
        (size_t)png.height > SIZE_MAX / ((size_t)png.width * 3)) {
        fprintf(stderr, "PNG dimensions too large\n");
        png_image_free(&png);
        return false;
    }

    size_t row_stride = (size_t)png.width * 3;
    uint8_t *rgb = malloc(row_stride * png.height);
    if (!rgb) {
        fprintf(stderr, "Out of memory\n");
        png_image_free(&png);
        return false;
    }

    png_color background = {0, 0, 0};
    if (!png_image_finish_read(&png, &background, rgb, 0, NULL)) {
        fprintf(stderr, "PNG: %s\n", png.message);
        free(rgb);
        png_image_free(&png);
        return false;
    }

    unsigned maxw = hrmc_max_width(format), maxh = hrmc_max_height(format);
    *out = (Image) {
        .pixels = rgb,
        .row_stride = row_stride,
        .width = png.width > maxw ? (int)maxw : (int)png.width,
        .height = png.height > maxh ? (int)maxh : (int)png.height
    };
    png_image_free(&png);
    return true;
}

static bool save_file(const char *name, const HrmcBuffer *buffer)
{
    FILE *file = fopen(name, "wb");
    if (!file) {
        perror(name);
        return false;
    }
    bool ok = fwrite(buffer->data, 1, buffer->size, file) == buffer->size;
    if (fclose(file) != 0) {
        ok = false;
    }
    if (!ok) {
        fprintf(stderr, "Cannot write %s\n", name);
    }
    return ok;
}

static void usage(const char *name)
{
    fprintf(stderr,
        "HRMC Encoder Ver.0.2 - High Resolution & Multi-Color\n"
        "Usage: %s input.png output.hmc [options]\n"
        "  --screen=5|7           Screen mode (default 7)\n"
        "  --interlace=on|off     Interlace (default on)\n"
        "  --raw                  Disable compression\n"
        "  --no-dither            Disable Floyd-Steinberg diffusion\n"
        "  --independent          Separate even/odd palettes\n"
        "  --lookahead=0..100     Future pair weight (default 50)\n"
        "  --window=2..16         Search rows, even (default 8)\n"
        "  --change-penalty=0..100  Minimum improvement %% (default 2)\n"
        "  --error-limit=0..255   RGB error limit (default 18; 0 unlimited)\n"
        "Input is cropped to the selected mode; no resizing or preview.\n",
        name);
}

static bool number(const char *text, int min, int max, int *out)
{
    char *end;
    long value = strtol(text, &end, 10);
    if (end == text || *end || value < min || value > max) {
        return false;
    }
    *out = (int)value;
    return true;
}

static bool parse_options(int argc, char **argv, HrmcOptions *options)
{
    for (int i = 3; i < argc; ++i) {
        const char *arg = argv[i];
        if (!strcmp(arg, "--screen=5")) {
            options->format = 0x50 | (options->format & 1);
        } else if (!strcmp(arg, "--screen=7")) {
            options->format = 0x70 | (options->format & 1);
        } else if (!strcmp(arg, "--interlace=off")) {
            options->format &= 0xfe;
        } else if (!strcmp(arg, "--interlace=on")) {
            options->format |= 1;
        } else if (!strcmp(arg, "--raw")) {
            options->raw = true;
        } else if (!strcmp(arg, "--no-dither")) {
            options->dither = false;
        } else if (!strcmp(arg, "--independent")) {
            options->independent = true;
        } else if (!strncmp(arg, "--lookahead=", 12)) {
            if (!number(arg + 12, 0, 100, &options->lookahead)) {
                return false;
            }
        } else if (!strncmp(arg, "--window=", 9)) {
            if (!number(arg + 9, 2, 16, &options->window) ||
                (options->window & 1)) {
                return false;
            }
        } else if (!strncmp(arg, "--change-penalty=", 17)) {
            if (!number(arg + 17, 0, 100, &options->change_penalty)) {
                return false;
            }
        } else if (!strncmp(arg, "--error-limit=", 14)) {
            if (!number(arg + 14, 0, 255, &options->error_limit)) {
                return false;
            }
        } else {
            return false;
        }
    }
    return true;
}

int main(int argc, char **argv)
{
    HrmcOptions options = hrmc_default_options();
    if (argc == 2 && !strcmp(argv[1], "--help")) {
        usage(argv[0]);
        return 0;
    }
    if (argc < 3 || !parse_options(argc, argv, &options)) {
        usage(argv[0]);
        return 1;
    }

    Image image;
    if (!load_png(argv[1], &image, options.format)) {
        return 1;
    }

    HrmcBuffer result = {0};
    HrmcStatus status = hrmc_encode_rgb(image.pixels, image.width, image.height,
                                     image.row_stride, &options, &result);
    free(image.pixels);

    if (status != HRMC_OK) {
        fprintf(stderr, "HRMC encode failed: %s\n",
                status == HRMC_OUT_OF_MEMORY ? "out of memory" : "invalid input");
        return 1;
    }

    bool ok = save_file(argv[2], &result);
    if (ok) {
        fprintf(stderr, "%dx%d, %u colors -> %zu bytes (pixels %zu -> %zu)\n",
                image.width, image.height, result.colors, result.size,
                result.raw_pixels, result.stored_pixels);
    }
    hrmc_buffer_free(&result);
    return ok ? 0 : 1;
}
