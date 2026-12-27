#include "quantize.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

/*
 * A V9938 palette has only 16 entries. Entry 0 is fixed black (border),
 * and one other entry is reserved as a spare on every displayed row.
 * The spare can be rewritten while that row is displayed, then used
 * on the next row. A different entry becomes the next spare.
 *
 * We choose colors from all 512 hardware RGB combinations, not arbitrary
 * RGB888 centers. Internally a color is encoded as RRR GGG BBB.
 */
typedef struct {
    const uint8_t *source;
    size_t row_stride;
    int width;
    int height;
    int samples;
    int rgb[COLOR_COUNT][3];

    /* Weighted squared RGB distances for the current search window.
     * Color-major layout keeps each candidate's samples contiguous. */
    int distances[COLOR_COUNT][MAX_SAMPLES];

    /* Two consecutive spatial rows, not two independent field buffers. */
    float error[2][HRMC_MAX_WIDTH + 2][3];
    bool used[COLOR_COUNT];
} Quantizer;

static const uint8_t *source_row(const Quantizer *q, int y)
{
    return q->source + (size_t)y * q->row_stride;
}

static void initialize_colors(Quantizer *q)
{
    /* Match the Web encoder's integer conversion to 8-bit DAC levels. */
    for (int c = 0; c < COLOR_COUNT; ++c) {
        q->rgb[c][0] = ((c >> 6) * 255 + 3) / 7;
        q->rgb[c][1] = (((c >> 3) & 7) * 255 + 3) / 7;
        q->rgb[c][2] = ((c & 7) * 255 + 3) / 7;
    }
}

static int squared_distance(const Quantizer *q, const uint8_t *pixel,
                            int color)
{
    int distance = 0;
    for (int channel = 0; channel < 3; ++channel) {
        int delta = pixel[channel] - q->rgb[color][channel];
        distance += delta * delta;
    }
    return distance;
}

/*
 * Joint mode: the even/odd spatial row pair has weight 100%; future
 * pairs receive a linearly decreasing weight. This favors a palette
 * that works for both fields and reduces sudden color changes.
 * Independent mode instead searches only the current spatial row.
 *
 * Integer weights and strict comparisons are intentional: changing
 * rounding or tie-breaking changes the reference bitstream.
 */
static void build_distances(Quantizer *q, int y, const HrmcOptions *options)
{
    int remaining = q->height - y;
    int group = (options->format & 1) ? 2 : 1;
    bool independent = group == 2 && options->independent;
    int pairs = options->window / group;
    int rows = independent ? 1 : (remaining < group ? remaining : group);

    if (!independent && options->lookahead && options->window > group) {
        rows = remaining < options->window ? remaining : options->window;
    }

    q->samples = rows * q->width;
    for (int dy = 0; dy < rows; ++dy) {
        int pair = dy / group;
        int weight = pair == 0 ? 100
            : (options->lookahead * (pairs - pair) + (pairs - 1) / 2)
              / (pairs - 1);
        const uint8_t *row = source_row(q, y + dy);

        for (int color = 0; color < COLOR_COUNT; ++color) {
            for (int x = 0; x < q->width; ++x) {
                int d = squared_distance(q, row + 3 * x, color);
                q->distances[color][dy * q->width + x] =
                    (d * weight + 50) / 100;
            }
        }
    }
}

/*
 * Greedy initial palette construction.
 * Start with black, then add one color at a time to minimize the
 * total distance to the nearest active palette entry. Entry 15 stays
 * unused, so the viewer can also use it for the INFO text during VBlank.
 */
static void initial_palette(const Quantizer *q, int palette[PALETTE_SIZE])
{
    int best[MAX_SAMPLES];
    palette[0] = 0;

    for (int x = 0; x < q->samples; ++x) {
        best[x] = q->distances[0][x];
    }

    for (int slot = 1; slot < 15; ++slot) {
        int best_score = INT_MAX;
        int chosen = 0;

        for (int color = 0; color < COLOR_COUNT; ++color) {
            bool used = false;
            for (int j = 0; j < slot; ++j) {
                if (palette[j] == color) {
                    used = true;
                }
            }
            if (used) {
                continue;
            }

            int score = 0;
            for (int x = 0; x < q->samples; ++x) {
                int d = q->distances[color][x];
                score += d < best[x] ? d : best[x];
            }
            if (score < best_score) {
                best_score = score;
                chosen = color;
            }
        }

        palette[slot] = chosen;
        for (int x = 0; x < q->samples; ++x) {
            if (q->distances[chosen][x] < best[x]) {
                best[x] = q->distances[chosen][x];
            }
        }
    }
    palette[15] = 0;
}

/* Distance to the nearest active color, excluding one or two slots.
 * omit == spare means only one slot is excluded. */
static int nearest_distance(const Quantizer *q, const int *palette,
                            int sample, int spare, int omit)
{
    int best = INT_MAX;
    for (int slot = 0; slot < PALETTE_SIZE; ++slot) {
        if (slot != spare && slot != omit) {
            int d = q->distances[palette[slot]][sample];
            if (d < best) {
                best = d;
            }
        }
    }
    return best;
}

/*
 * Search every legal transition:
 *
 *   previous row   : all slots except spare are usable
 *   palette write  : replace color in spare
 *   next row       : all slots except omit are usable
 *
 * For each possible omit (the next spare), find the best replacement
 * color. Penalize changing the active palette by a percentage of the
 * no-change error. Slot 0 can never become spare.
 *
 * The return value is the NEW spare; the only modified entry is the
 * OLD spare. This is the key raster-safety invariant.
 */
static int advance_palette(const Quantizer *q, int palette[PALETTE_SIZE],
                           int spare, int change_penalty)
{
    int baseline = 0;
    for (int x = 0; x < q->samples; ++x) {
        baseline += nearest_distance(q, palette, x, spare, spare);
    }

    int64_t penalty = ((int64_t)baseline * change_penalty + 99) / 100;
    int64_t best_score = INT64_MAX;
    int chosen = palette[spare];
    int next_spare = spare;

    for (int omit = 1; omit < PALETTE_SIZE; ++omit) {
        if (omit == spare) {
            /* No change; preserve the historical tie-breaking rule. */
            if (baseline < best_score ||
                (change_penalty && baseline == best_score)) {
                best_score = baseline;
                next_spare = spare;
                chosen = palette[spare];
            }
            continue;
        }

        int base[MAX_SAMPLES];
        for (int x = 0; x < q->samples; ++x) {
            base[x] = nearest_distance(q, palette, x, spare, omit);
        }

        for (int color = 1; color < COLOR_COUNT; ++color) {
            int sum = 0;
            for (int x = 0; x < q->samples; ++x) {
                int d = q->distances[color][x];
                sum += d < base[x] ? d : base[x];
            }

            int64_t score = (int64_t)sum + penalty;
            if (score < best_score) {
                best_score = score;
                chosen = color;
                next_spare = omit;
            }
        }
    }

    palette[spare] = chosen;
    return next_spare;
}

/* V9938 palette port format: 0RRR0BBB, 00000GGG. */
static void encode_color(uint8_t *output, int color)
{
    output[0] = (uint8_t)(((color >> 6) << 4) | (color & 7));
    output[1] = (uint8_t)((color >> 3) & 7);
}

/*
 * Quantize one spatial row to palette indices. The spare is excluded
 * even if it has the closest color, so changing it cannot affect the
 * currently visible row.
 *
 * Floyd-Steinberg diffusion is performed in spatial order. In an
 * interlaced image y+1 belongs to the opposite field. The residual
 * limit prevents excessive accumulation when a color is unavailable.
 */
static void render_row(Quantizer *q, HrmcQuantized *out, int y,
                       const int palette[PALETTE_SIZE], int spare,
                       const HrmcOptions *options)
{
    int field = (options->format & 1) ? (y & 1) : 0;
    int line = (options->format & 1) ? y / 2 : y;
    uint8_t *output = out->pixels[field] + line * out->stride;
    const uint8_t *input = source_row(q, y);

    float (*current)[3] = q->error[y & 1];
    float (*next)[3] = q->error[(y + 1) & 1];
    memset(next, 0, sizeof q->error[0]);

    for (int x = 0; x < q->width; ++x) {
        float rgb[3];
        float best = 1e30f;
        int index = 0;

        for (int k = 0; k < 3; ++k) {
            rgb[k] = input[3 * x + k] +
                (options->dither ? current[x + 1][k] : 0);
        }

        for (int slot = 0; slot < PALETTE_SIZE; ++slot) {
            if (slot == spare) {
                continue;
            }
            float distance = 0;
            for (int k = 0; k < 3; ++k) {
                float delta = rgb[k] - q->rgb[palette[slot]][k];
                distance += delta * delta;
            }
            if (distance < best) {
                best = distance;
                index = slot;
            }
        }

        q->used[palette[index]] = true;

        /* SCREEN 7: left pixel in the high nibble. Assignment of the
         * high nibble also initializes an odd-width black low nibble. */
        if (!(x & 1)) {
            output[x / 2] = (uint8_t)(index << 4);
        } else {
            output[x / 2] |= (uint8_t)index;
        }

        if (options->dither) {
            for (int k = 0; k < 3; ++k) {
                float error = rgb[k] - q->rgb[palette[index]][k];
                int limit = options->error_limit;
                if (limit) {
                    if (error > limit) {
                        error = (float)limit;
                    }
                    if (error < -limit) {
                        error = (float)-limit;
                    }
                }
                error /= 16.0f;
                current[x + 2][k] += 7 * error;
                next[x][k] += 3 * error;
                next[x + 1][k] += 5 * error;
                next[x + 2][k] += error;
            }
        }
    }
}

HrmcStatus hrmc_quantize(const uint8_t *rgb, int width, int height,
                       size_t row_stride, const HrmcOptions *options,
                       HrmcQuantized *out)
{
    /* Per-call workspace (~16 MiB), allocated on the heap so no giant
     * stack or static storage is required by an embedding application. */
    Quantizer *q = calloc(1, sizeof *q);
    if (!q) {
        return HRMC_OUT_OF_MEMORY;
    }

    q->source = rgb;
    q->row_stride = row_stride;
    q->width = width;
    q->height = height;
    initialize_colors(q);

    out->format = options->format;
    bool interlaced = (options->format & 1) != 0;
    out->width = width;
    out->height = height;
    out->stride = (width + 1) / 2;
    out->update_start = PALETTE_GUARD;

    /* Use the shorter field to determine the common update count.
     * With odd height the longer field has one extra fixed bottom row.
     * <=16 field rows need no mid-field palette writes at all. */
    out->update_count = height / (interlaced ? 2 : 1) - 2 * PALETTE_GUARD;
    if (out->update_count < 0) {
        out->update_count = 0;
    }

    int palette[2][PALETTE_SIZE] = {{0}};
    int spare[2] = {15, 15};

    for (int y = 0; y < height; ++y) {
        int field = interlaced ? (y & 1) : 0;
        int line = interlaced ? y / 2 : y;

        /* Joint mode searches once per pair and mirrors its result. */
        if (options->independent || field == 0) {
            if (line == 0) {
                build_distances(q, y, options);
                initial_palette(q, palette[field]);
                for (int slot = 0; slot < PALETTE_SIZE; ++slot) {
                    encode_color(out->initial[field] + 2 * slot,
                                 palette[field][slot]);
                }
                if (interlaced && !options->independent) {
                    memcpy(out->initial[1], out->initial[0],
                           sizeof out->initial[0]);
                }
            } else if (line > out->update_start &&
                       line <= out->update_start + out->update_count) {
                build_distances(q, y, options);

                int old_spare = spare[field];
                spare[field] = advance_palette(q, palette[field], old_spare,
                                               options->change_penalty);

                /* The new palette is used on this row. Its write must
                 * take place during the preceding row (line - 1).
                 * The viewer therefore arms FH one row before THAT. */
                int record = line - 1 - out->update_start;
                uint8_t *update = out->updates[field][record];
                update[0] = (uint8_t)old_spare;
                encode_color(update + 1, palette[field][old_spare]);

                if (interlaced && !options->independent) {
                    memcpy(out->updates[1][record], update, 3);
                }
            }

            if (interlaced && !options->independent) {
                memcpy(palette[1], palette[0], sizeof palette[0]);
                spare[1] = spare[0];
            }
        }

        render_row(q, out, y, palette[field], spare[field], options);
    }

    /* Count distinct displayed RGB values, not palette entries or
     * padding/background pixels outside the source image. */
    for (int color = 0; color < COLOR_COUNT; ++color) {
        out->colors += q->used[color];
    }

    free(q);
    return HRMC_OK;
}
