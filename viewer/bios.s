        .module bios
        .globl  _bdos, _bios_read, _bios_mode, _bios_reg
        .globl  _bios_vram_copy, _bios_clear_keys
        .globl  _bdos_read_block, _bios_wait_irq

        .area   _CODE

; uint8_t bdos(uint16_t function,const void *arg)
; HL=function, DE=arg, result A (__sdcccall(1)).
_bdos::
        ld      c,l
        push    ix
        push    iy
        call    0x0005
        pop     iy
        pop     ix
        ret

; uint16_t bdos_read_block(uint16_t bytes,const void *fcb)
; HL=byte count (record size=1), DE=FCB, return DE=bytes read or 0.
_bdos_read_block::
        ld      c,#0x27
        push    ix
        push    iy
        call    0x0005
        pop     iy
        pop     ix
        or      a
        jr      z,block_ok
        ld      hl,#0
block_ok:
        ex      de,hl
        ret

; uint8_t bios_read(uint16_t address) : HL=address, A=result
_bios_read::
        ld      a,(#0xfcc1)
        push    ix
        push    iy
        call    0x000c         ; RDSLT
        pop     iy
        pop     ix
        ei
        ret

; void bios_mode(uint8_t mode): A=mode
_bios_mode::
        push    ix
        push    iy
        ld      ix,#0x005f      ; CHGMOD
        call    mainrom
        pop     iy
        pop     ix
        ei
        ret

; void bios_reg(uint16_t reg_value): L=register, H=value
_bios_reg::
        ld      b,h
        ld      c,l
        push    ix
        push    iy
        ld      ix,#0x0047      ; WRTVDP (also updates BIOS register shadow)
        call    mainrom
        pop     iy
        pop     ix
        ei
        ret

; void bios_vram_copy(const uint8_t *src,uint16_t address,uint16_t bytes)
; SDCCcall(1): HL=src, DE=address, third argument on stack (callee cleanup).
_bios_vram_copy::
        pop     bc              ; return address
        ex      (sp),hl         ; HL=bytes, stack=src
        push    bc              ; restore return address above saved src
        ld      b,h
        ld      c,l
        pop     hl              ; return address
        ex      (sp),hl         ; HL=src, stack=return address
        push    ix
        push    iy
        ld      ix,#0x005c      ; LDIRVM, ACPAGE selects mode-specific page
        call    mainrom
        pop     iy
        pop     ix
        ei
        ret

_bios_clear_keys::
        push    ix
        push    iy
        ld      ix,#0x0156      ; KILBUF
        call    mainrom
        pop     iy
        pop     ix
        ei
        ret

; No raster DI loop on a static error screen; normal BIOS IRQs remain enabled.
_bios_wait_irq::
        ei
        halt
        ret

mainrom:
        ld      iy,(#0xfcc0)    ; IY high = main ROM slot (EXPTBL)
        jp      0x001c         ; CALSLT
