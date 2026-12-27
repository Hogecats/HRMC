        .module crt0
        .globl  _main
        .area   _CODE

; MSX-DOS COM entry at 0100h. DOS supplies the stack.
; All mutable storage is explicitly initialized before use in viewer.c.
start:
        call    _main
        ld      c,#0
        jp      0x0005

        .area   _DATA
