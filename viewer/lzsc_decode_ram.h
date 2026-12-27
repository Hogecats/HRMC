#ifndef LZSC_DECODE_RAM_H_
#define LZSC_DECODE_RAM_H_

#include <stdint.h>

/*
 * SDCC 4.5 / Z80, __sdcccall(1)
 * 4096バイト辞書 + 最大24バイトのオーバーラン領域。
 * 圧縮形式: 最初の1バイトは即値、以降8トークン単位の
 * LSB-firstフラグ (0:即値, 1:16bit LEコピー)。
 * コピー: bit11..0 = 辞書内offset, bit15..12 = length-3。
 * 辞書境界に達している場合はコピー符号を未消費のまま復帰する。
 * 次の呼出しでオーバーランを辞書先頭に移してからコピーを再開する。
 */
#define LZSC_RAM_DICSIZE 4096
#define LZSC_RAM_BUFSIZE (LZSC_RAM_DICSIZE + 24)

/*
 * 一度の呼出しで必要になり得る圧縮入力の安全な上限。
 * 入力を補充する場合は、このサイズ以上の連続領域を用意する。
 * 最終入力は実データの残り全てでよい。追加パディング不要。
 */
#define LZSC_RAM_INPUT_MAX 4640

/* 展開中はバッファの内容を破壊しない。圧縮入力と重ねない。
 * バッファをアドレス空間の末端にまたがって配置しないこと
 * (buf + LZSC_RAM_BUFSIZE <= 0xffff)。
 * コード領域は書き換え可能なRAMに置く。非リエントラント。
 */
void lzsc_ram_set_buf(uint8_t *buf) __sdcccall(1);

/* 入力先頭と展開後の総バイト数 (1..65535) を指定。 */
void lzsc_ram_start_decode(const uint8_t *src, uint16_t output_size) __sdcccall(1);

/* buf先頭に最大4096バイト展開。完了後の呼び出しは0を返す。
 * 正常な圧縮データ専用。入力長や不正なコピー符号の検査はしない。
 */
uint16_t lzsc_ram_decode(void) __sdcccall(1);

/* 次に読む圧縮データの位置。入力の補充・再配置に使用できる。
 * set_src は辞書、フラグ残数、オーバーランを変更しない。
 */
const uint8_t *lzsc_ram_get_src(void) __sdcccall(1);
void lzsc_ram_set_src(const uint8_t *src) __sdcccall(1);

#endif
