#ifndef HRMC_H
#define HRMC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* HMC1: SCREEN 5/7, progressive or interlaced. */
enum {
    HRMC_MAX_WIDTH = 512,
    HRMC_MAX_HEIGHT = 424,
    HRMC_FORMAT_SCREEN5_PROGRESSIVE = 0x50,
    HRMC_FORMAT_SCREEN5_INTERLACE = 0x51,
    HRMC_FORMAT_SCREEN7_PROGRESSIVE = 0x70,
    HRMC_FORMAT_SCREEN7_INTERLACE = 0x71
};

typedef struct {
    uint8_t format;       /* One of the four HRMC_FORMAT constants */
    bool dither;          /* Floyd-Steinberg error diffusion */
    bool independent;     /* Separate even/odd palette optimization */
    bool raw;             /* Disable LZSS compression */
    int lookahead;        /* Future pair weight, 0..100 percent */
    int window;           /* Spatial rows, even number in 2..16 */
    int change_penalty;   /* Required improvement, 0..100 percent */
    int error_limit;      /* RGB residual limit, 0..255; 0 = unlimited */
} HrmcOptions;

typedef struct {
    uint8_t *data;        /* Complete HRMC file, owned by the caller */
    size_t size;
    unsigned colors;
    size_t raw_pixels;
    size_t stored_pixels;
} HrmcBuffer;

typedef enum {
    HRMC_OK = 0,
    HRMC_INVALID_ARGUMENT,
    HRMC_OUT_OF_MEMORY
} HrmcStatus;

HrmcOptions hrmc_default_options(void);
int hrmc_max_width(uint8_t format);  /* 0 for unknown format */
int hrmc_max_height(uint8_t format);

/*
 * Encode a top-down RGB888 image into an in-memory HRMC file.
 *
 * rgb:        interleaved R,G,B bytes; caller retains ownership
 * row_stride: byte distance between successive source rows
 * width/height: 1..format-specific maximum (no resizing or cropping)
 * options:    NULL selects the defaults
 * output:     receives an owned buffer on success, or an empty buffer on error
 *
 * Call hrmc_buffer_free() before reusing a previously returned output.
 * No file I/O, libpng, or global mutable state is required by this API.
 * Distinct calls can run independently, including on different threads.
 */
HrmcStatus hrmc_encode_rgb(const uint8_t *rgb, int width, int height,
                         size_t row_stride, const HrmcOptions *options,
                         HrmcBuffer *output);
void hrmc_buffer_free(HrmcBuffer *buffer);

#ifdef __cplusplus
}
#endif

#endif
