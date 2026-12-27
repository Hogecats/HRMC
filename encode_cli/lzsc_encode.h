#ifndef LZSC_ENCODE_H_
#define LZSC_ENCODE_H_

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/*
 * データを圧縮する。出力は呼出元で free() する。
 * 失敗、または圧縮結果が65535バイトを超える場合は
 * NULL を返し、*size_ret = 0 とする。
 *
 * lzsc_encode:     旧VRAMデコーダ用 10bit offset / 6bit length
 * lzsc_ram_encode: RAMデコーダ用    12bit offset / 4bit length
 * RAM版の入力サイズは 1..65535 バイト。
 */
uint8_t *lzsc_encode(const void *data, int size, int *size_ret);
uint8_t *lzsc_ram_encode(const void *data, int size, int *size_ret);

#endif
