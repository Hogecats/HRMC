        .module lzsc_decode_ram

        .area _DATA
src_addr:       .ds 2
dst_size:       .ds 2
wr_over:        .ds 1
flags_remain:   .ds 1
flags:          .ds 1

        .area _CODE

;; HL = dictionary buffer (4096 + 24 bytes)
_lzsc_ram_set_buf::
        ld      (buf_limit+1),hl
        ld      (buf_spill+1),hl
        ld      (buf_empty+1),hl
        ld      (buf_copy+1),hl
        ld      de,#4096
        add     hl,de
        ld      (buf_spill+4),hl
        ret

;; HL = compressed source, DE = total output size
_lzsc_ram_start_decode::
        ld      (src_addr),hl
        ld      (dst_size),de
        xor     a
        ld      (wr_over),a
        ld      (flags),a
        inc     a
        ld      (flags_remain),a  ; first byte has no flag
        ret

;; DE = next unread input address
_lzsc_ram_get_src::
        ld      de,(src_addr)
        ret

;; HL = relocated input address
_lzsc_ram_set_src::
        ld      (src_addr),hl
        ret

;; DE = number of bytes returned
_lzsc_ram_decode::
        ld      de,(dst_size)
        ld      a,d
        or      e
        ret     z
        ld      a,d
        cp      #16
        jr      c,have_size
        ld      de,#4096
have_size:
        push    de              ; return size
        ld      hl,(dst_size)
        or      a
        sbc     hl,de
        ld      (dst_size),hl

        ;; Near EOF, check after each token to avoid input overread.
        ;; Otherwise check before copies and at the end of flag groups.
        ;; Max spill = (18-1)+7 = 24 bytes.
        ld      a,h
        or      a
        jr      nz,fast
        ld      a,l
        cp      #25
        jr      nc,fast
        ld      a,#0xc3         ; JP last_copy_check
        ld      hl,#last_copy_check
        ld      (copy_dispatch),a
        ld      (copy_dispatch+1),hl
        ld      hl,#last_check  ; JP last_check
        jr      patch_dispatch
fast:
        ld      a,#0xc2         ; JP NZ,loop
        ld      hl,#loop
        ld      (copy_dispatch),a
        ld      (copy_dispatch+1),hl
        ld      a,#0xea         ; JP PE,loop
patch_dispatch:
        ld      (literal_dispatch),a
        ld      (literal_dispatch+1),hl

        ;; Negative output boundary, carry if DE >= buffer + size.
buf_limit:
        ld      hl,#0
        add     hl,de
        ex      de,hl
        xor     a
        ld      h,a
        ld      l,a
        sbc     hl,de
        ld      (limit_group+1),hl
        ld      (limit_copy+1),hl
        ld      (limit_last+1),hl
        ld      (limit_last_copy+1),hl

        ld      a,(wr_over)
        or      a
        jr      z,no_spill
buf_spill:
        ld      de,#0
        ld      hl,#0           ; buffer + 4096
        ld      c,a
        ld      b,#0
        ldir                    ; DE = output pointer

        ;; Final output may already have been produced in last call.
        pop     hl
        push    hl
        ld      a,h
        or      a
        jr      nz,setup
        ld      a,(wr_over)
        cp      l
        jr      c,setup
        pop     de
        ret
no_spill:
buf_empty:
        ld      de,#0
setup:
        ld      hl,(src_addr)   ; HL=input, DE=output
        ld      a,(flags_remain)
        or      a
        jr      z,next_flag
        ld      c,a
        ld      b,#0
        ld      a,(flags)

loop:
        rrca
        jr      c,copy
        ldi                     ; BC--, PV=(BC != 0), A unchanged
literal_dispatch:
        jp      pe,loop         ; rewritten only once per call

group_check:
        push    hl
limit_group:
        ld      hl,#0
        add     hl,de
        jp      c,exit
        pop     hl
next_flag:
        ld      a,(hl)
        inc     hl
        ld      bc,#8
        jp      loop

last_check:
        push    hl
limit_last:
        ld      hl,#0
        add     hl,de           ; preserves PV from LDI
        jp      c,exit
        pop     hl
        jp      pe,loop
        jr      next_flag

copy:
        ;; No copy token may start in spill space. HL still points at
        ;; the unread two-byte token and BC has not been decremented.
        push    hl
limit_copy:
        ld      hl,#0
        add     hl,de
        jr      c,copy_boundary
        pop     hl

        push    bc
        push    af
        push    de
        ld      e,(hl)
        inc     hl
        ld      d,(hl)
        inc     hl
        ex      (sp),hl         ; HL=output, stack=next input
        push    hl              ; save output

        ld      a,d
        rrca
        rrca
        rrca
        rrca
        and     #15
        add     a,#3
        ld      c,a
        ld      b,#0
        ld      a,d
        and     #15
        ld      d,a             ; DE = offset
buf_copy:
        ld      hl,#0
        add     hl,de
        pop     de              ; output pointer
        ldir                    ; forward, overlapping copies allowed
        pop     hl              ; next input
        pop     af
        pop     bc
        dec     c               ; Z reflects remaining flags

copy_dispatch:
        jp      nz,loop         ; near EOF rewritten to JP last_copy_check
        jp      group_check     ; last token in a flag group

last_copy_check:
        push    hl
limit_last_copy:
        ld      hl,#0
        add     hl,de           ; preserves Z from DEC C
        jp      c,exit
        pop     hl
        jp      z,next_flag
        jp      loop

copy_boundary:
        rlca                    ; undo RRCA: retry exactly this flag next call
                                ; input pointer and remaining count unchanged
exit:
        ld      (flags),a
        ld      a,c
        ld      (flags_remain),a
        ld      a,l             ; bytes past output boundary
        ld      (wr_over),a
        pop     hl
        ld      (src_addr),hl
        pop     de
        ret
