#include "lzsc_encode.h"

#include <stdlib.h>

/*
 * LZSS stream:
 *   - First byte is an unconditional literal.
 *   - A flag byte (LSB first) precedes up to eight tokens.
 *   - 0 = one literal byte, 1 = two-byte little-endian match.
 *   - RAM: low 12 bits = absolute dictionary offset,
 *          high 4 bits = match length - 3 (3..18 bytes).
 *   - The legacy VRAM format uses 10/6 bits instead.
 *
 * The dictionary index is modulo the dictionary size, but a reference
 * must not cross its source-side boundary. Forward overlap is allowed
 * because the Z80 decoder copies in increasing address order.
 *
 * offset は辞書内の絶対位置、length は3以上。
 * 辞書末尾をまたぐ参照は生成しない。
 * 旧VRAM版のみ、移動前のオーバーラン領域への参照を抑制する。
 * RAM版ではコピー開始前にデコーダが辞書境界を処理する。
 */
static int find(const uint8_t *data, int size, int pos, int bits,
                int limit, int extra, int legacy, int *offset_ret)
{
    const int dic = 1 << bits;
    const int max_run = (1 << (16 - bits)) + 2;
    int best_len = 0;
    int far = pos - dic;
    int near = pos - 1;
    if (far < 0) far = 0;
    if (legacy && near >= limit) near = limit - 1;

    /* VRAM版のバッファ容量も超過しないようにする。 */
    int cap = size - pos;
    if (cap > max_run) cap = max_run;
    if (legacy && cap > limit + extra - pos) cap = limit + extra - pos;
    if (cap < 3) return 0;

    /* Search newest matches first; strictly longer matches replace the
     * current candidate, so equal-length matches keep the nearest one. */
    for (int p = near; p >= far; --p) {
        int offset = p & (dic - 1);
        int max_len = dic - offset;
        if (max_len > cap) max_len = cap;
        if (max_len <= best_len || data[p] != data[pos]) continue;

        int len = 1;
        while (len < max_len && data[pos + len] == data[p + len])
            ++len;
        if (len > best_len) {
            best_len = len;
            *offset_ret = offset;
            if (len == cap) break;
        }
    }
    return best_len;
}

/* legacy: 旧VRAM版はコピー後に > limit で復帰する。 */
static uint8_t *encode(const void *data, int size, int *size_ret,
                       int bits, int extra, int legacy)
{
    if (!size_ret) return NULL;
    *size_ret = 0;
    if (!data || size <= 0 || (bits == 12 && size > 65535)) return NULL;

    const uint8_t *src = data;
    uint8_t *dst = malloc(65535);
    if (!dst) return NULL;

    int i = 1, j = 1;
    int flagpos = 8;
    int limit = 1 << bits;
    uint8_t *flag = NULL;
    dst[0] = src[0];  /* 最初の1バイトはフラグなしの即値 */

    while (i < size) {
        /* Reserve the flag byte before emitting its variable-size tokens. */
        if (flagpos == 8) {
            if (j == 65535) goto over;
            flag = &dst[j++];
            *flag = 0;
            flagpos = 0;
        }

        int offset = 0;
        int len = find(src, size, i, bits, limit, extra, legacy, &offset);
        if (len >= 3) {
            /* Absolute ring-dictionary offset, not a backward distance. */
            uint16_t v = ((len - 3) << bits) | offset;
            if (j > 65533) goto over;
            dst[j++] = (uint8_t)v;
            dst[j++] = (uint8_t)(v >> 8);
            *flag |= 1u << flagpos;
            i += len;
        } else {
            if (j == 65535) goto over;
            dst[j++] = src[i++];
        }
        ++flagpos;

        /* 旧VRAM版との互換性維持のためだけに境界を追跡する。 */
        if (legacy && (len >= 3 || flagpos == 8) && i > limit)
            limit += 1 << bits;
    }

    uint8_t *smaller = realloc(dst, j);
    if (smaller) dst = smaller;
    *size_ret = j;
    return dst;
over:
    free(dst);
    return NULL;
}

uint8_t *lzsc_encode(const void *data, int size, int *size_ret)
{
    return encode(data, size, size_ret, 10, 72, 1);
}

uint8_t *lzsc_ram_encode(const void *data, int size, int *size_ret)
{
    return encode(data, size, size_ret, 12, 24, 0);
}
