        .module raster
        .globl  _raster_show, _reset_palette, _loading_palette, _palette_tables
        .globl  _nav_enabled, _nav_lock, _poll_keys
        .globl  _hud_scroll, _hud_lock, _hud_forced, _hud_y, _interlaced
        .globl  _palette_first, _palette_count
        .area   _CODE

VDP_CTRL = 0x99
VDP_PAL  = 0x9a
NEWKEY4  = 0xfbe9             ; Q (bit 6)
NEWKEY7  = 0xfbec             ; BACKSPACE (bit 5)
NEWKEY8  = 0xfbed             ; NEWKEY (FBE5h) + row 8
RG0SAV   = 0xf3df
RG1SAV   = 0xf3e0
RG23SAV  = 0xfff6
TABLE_SIZE = 665

; uint8_t raster_show(void) : A=1 PREV, 2 NEXT, 3 QUIT
; 128K VRAM SCREEN 5/7, 212 lines, progressive or interlaced.
; IL: R#2=3Fh, VDP alternates pages 0/1. P: R#2=1Fh, page 0 only.
; Each update is {index, RB, G}: slot unused by the CURRENT line.
; R#19/FH (IE1=1 during raster loop) selects each scanline; VR/EO sync the field.
; No cycle-count synchronization.
; BIOS VBlank ISR runs with S#0 selected; DI during active display.
; Preserve IX/IY by not using them.
_raster_show::
        di
        in      a,(VDP_CTRL)    ; reset control-port latch (S#0)
        ld      a,#2
        out     (VDP_CTRL),a
        ld      a,#0x8f
        out     (VDP_CTRL),a    ; R#15=2, S#2 for field synchronization

; Start with a complete VBlank transition, not its middle.
initial_active:
        in      a,(VDP_CTRL)
        bit     6,a
        jr      nz,initial_active
wait_vblank:
        in      a,(VDP_CTRL)    ; sample outgoing field before IRQ
        and     #2
        ld      d,a             ; EO of field that just ended

; Service the normal BIOS VBlank interrupt (H.TIMI, disk motor timer,
; keyboard scan, etc.). Do NOT read S#0 first; that would clear pending F.
; IE0=1, IE1=IE2=0 were set by viewer.c.
        xor     a
        out     (VDP_CTRL),a
        ld      a,#0x8f
        out     (VDP_CTRL),a    ; S#0 selected for BIOS ISR
        ei
        halt                   ; IE1 is off; wait for VBlank IRQ
        di                     ; resume as soon as the ISR returns
        ld      a,#2
        out     (VDP_CTRL),a
        ld      a,#0x8f
        out     (VDP_CTRL),a    ; S#2 again for EO/VR polling

; One common key handler for raster and disk-loading modes.
; D (field EO) survives the call. Only nonzero actions leave the raster.
        call    _poll_keys
        or      a
        jp      nz,exit_view

; Use the opposite of the EO sampled at the start of VBlank.
; Do not wait for EO to change: the next palette is already known.
; S#2.EO=0 -> first/even field: page 0, table 0.
; S#2.EO=1 -> second/odd field: page 1, table 1.
; R#2 and R#9 remain fixed in automatic interlace mode.
        ld      hl,#_palette_tables
        ld      a,(#_interlaced)
        or      a
        jr      z,even_palette
        ld      a,d
        xor     #2
        jr      nz,odd_palette
even_palette:
        ld      a,(#_palette_first)
        jr      palette_selected
odd_palette:
        ld      hl,#_palette_tables+TABLE_SIZE
        ld      a,(#_palette_first+1)
palette_selected:
        ld      d,a             ; absolute VRAM update line for this field

; R#23 is the first VRAM line displayed. Keep its value in C.
        ld      a,(#_hud_forced)
        or      a
        ld      a,(#_hud_y)
        jr      nz,select_scroll
        ld      a,(#_hud_scroll)
select_scroll:
        ld      (#RG23SAV),a
        ld      c,a
        out     (VDP_CTRL),a
        ld      a,#0x97
        out     (VDP_CTRL),a

; Load colors 0..14, then color 15 = white, in BOTH info modes.
; Color 15 is always unused on the first image line in the HRMC format.
        xor     a
        out     (VDP_CTRL),a
        ld      a,#0x90
        out     (VDP_CTRL),a
        ld      b,#30
initial_palette_out:
        ld      a,(hl)
        inc     hl
        out     (VDP_PAL),a
        djnz    initial_palette_out
        ld      a,#0x77
        out     (VDP_PAL),a
        ld      a,#7
        out     (VDP_PAL),a

; Skip stored color 15. HL points to the first update record.
        inc     hl
        inc     hl

; Header range is in VRAM field coordinates (line of write, not FH compare).
; Clip records falling below
; the visible image when R#23=248 or 240 (8/16-line HUD).
        ld      a,(#_palette_count)
        or      a
        jp      z,initial_active
        ld      a,c
        add     a,#211          ; 0, 248 or 240 -> 211, 203 or 195
        sub     d
        jp      z,initial_active
        jp      c,initial_active
        ld      e,a
        ld      a,(#_palette_count)
        cp      e
        jr      c,count_ready
        ld      a,e
count_ready:
        ld      b,a
        ld      a,d             ; D = first row on which to write the record
        dec     a               ; FH of preceding row, write during D
        out     (VDP_CTRL),a
        ld      a,#0x93
        out     (VDP_CTRL),a

; IE1=1 latches FH. Clear an old flag before waiting for the first match.
        ld      a,#1
        out     (VDP_CTRL),a
        ld      a,#0x8f
        out     (VDP_CTRL),a
        ld      a,(#RG0SAV)
        or      #0x10
        out     (VDP_CTRL),a
        ld      a,#0x80
        out     (VDP_CTRL),a
        in      a,(VDP_CTRL)
        ld      a,#2
        out     (VDP_CTRL),a
        ld      a,#0x8f
        out     (VDP_CTRL),a

; If BIOS returned late but the first match is still ahead, continue.
first_line:
        in      a,(VDP_CTRL)
        bit     6,a
        jr      nz,first_line
        ld      a,#1
        out     (VDP_CTRL),a
        ld      a,#0x8f
        out     (VDP_CTRL),a

; First match can be several lines away. Poll VR periodically to avoid
; waiting into the next field. Preserve B (remaining records) and HL.
first_wait_group:
        ld      e,#64
first_wait_fh:
        in      a,(VDP_CTRL)
        rrca
        jr      c,matched
        dec     e
        jr      nz,first_wait_fh
        ld      a,#2
        out     (VDP_CTRL),a
        ld      a,#0x8f
        out     (VDP_CTRL),a
        in      a,(VDP_CTRL)
        bit     6,a
        ld      a,#1
        out     (VDP_CTRL),a
        ld      a,#0x8f
        out     (VDP_CTRL),a
        jr      z,first_wait_group
        jp      restore_s2

; IE1=1: S#1 reads acknowledge the latched FH.
; Do not rely on CPU speed to outwait the non-latched pulse.
; E timeout is a watchdog, not a sync delay (64 polls for Turbo R).
next_fh:
        ld      e,#64
wait_fh:
        in      a,(VDP_CTRL)
        rrca                   ; FH is bit 0
        jr      c,matched
        dec     e
        jp      nz,wait_fh
        jr      restore_s2     ; missed match: resync next VBlank

matched:
; End of line (D-1). Set next compare value immediately;
; The matched S#1 read already acknowledged FH.
        ld      a,d
        out     (VDP_CTRL),a
        ld      a,#0x93
        out     (VDP_CTRL),a
        inc     d

; The record changes the spare slot for the next image line.
        ld      a,(hl)
        inc     hl
        out     (VDP_CTRL),a
        ld      a,#0x90
        out     (VDP_CTRL),a
        ld      a,(hl)
        inc     hl
        out     (VDP_PAL),a
        ld      a,(hl)
        inc     hl
        out     (VDP_PAL),a
        djnz    next_fh

restore_s2:
        ; S#1 is selected. Acknowledge pending FH and disable IE1
        ; before the next VBlank's EI. BIOS shadow never changed.
        in      a,(VDP_CTRL)
        ld      a,(#RG0SAV)
        and     #0xef
        out     (VDP_CTRL),a
        ld      a,#0x80
        out     (VDP_CTRL),a
        ld      a,#2
        out     (VDP_CTRL),a
        ld      a,#0x8f
        out     (VDP_CTRL),a
        jp      wait_vblank

exit_view:
        ld      c,a            ; keep action code until return
        ld      a,(#RG1SAV)
        and     #0xbf
        ld      (#RG1SAV),a
        out     (VDP_CTRL),a
        ld      a,#0x81
        out     (VDP_CTRL),a
        xor     a
        out     (VDP_CTRL),a
        ld      a,#0x8f
        out     (VDP_CTRL),a    ; restore S#0 selection before EI
        in      a,(VDP_CTRL)    ; clear pending VBlank flag
        ld      a,c            ; __sdcccall(1) uint8_t result
        ei
        ret

; uint8_t poll_keys(void): A=0 none, 1 previous, 2 next, 3 quit.
; NEWKEY is active low. Q has priority even in single-file mode.
; Preserve DE/HL/IX/IY; the raster caller keeps field parity in D.
; nav_lock survives reloads. All four nav keys must be released to re-arm.
_poll_keys::
        ld      a,(#NEWKEY4)
        bit     6,a
        jr      nz,keys_nav
        ld      a,#3
        ret
keys_nav:
; ENTER is row 7 bit 7 (active low). Toggle independently of navigation.
; Forced error HUD starts visible without changing the normal preference.
        ld      a,(#NEWKEY7)
        bit     7,a
        jr      z,hud_key_down
        xor     a
        ld      (#_hud_lock),a
        jr      keys_move
hud_key_down:
        ld      a,(#_hud_lock)
        or      a
        jr      nz,keys_move
        inc     a
        ld      (#_hud_lock),a
        ld      a,(#_hud_forced)
        or      a
        jr      z,hud_toggle
        xor     a
        ld      (#_hud_forced),a
        ld      (#_hud_scroll),a
        jr      keys_move
hud_toggle:
        ld      a,(#_hud_y)
        ld      c,a
        ld      a,(#_hud_scroll)
        xor     c
        ld      (#_hud_scroll),a
keys_move:
        ld      a,(#_nav_enabled)
        or      a
        ret     z
        ld      a,(#NEWKEY8)
        ld      c,a
        ld      b,#0
        bit     4,c
        jr      z,keys_prev
        ld      a,(#NEWKEY7)
        bit     5,a
        jr      nz,keys_check_next
keys_prev:
        set     0,b
keys_check_next:
        ld      a,c
        and     #0x81
        cp      #0x81
        jr      z,keys_mask
        set     1,b
keys_mask:
        ld      a,b
        or      a
        jr      nz,keys_pressed
        ld      (#_nav_lock),a
        ret
keys_pressed:
        ld      a,(#_nav_lock)
        or      a
        jr      nz,keys_none
        ld      a,#1
        ld      (#_nav_lock),a
        ld      a,b
        cp      #3
        ret     nz             ; 1=prev, 2=next; both directions ignored
keys_none:
        xor     a
        ret

; Restore standard MSX2 default palette (RB,G).
_reset_palette::
        di
        xor     a
        out     (VDP_CTRL),a
        ld      a,#0x90
        out     (VDP_CTRL),a
        ld      hl,#default_palette
        ld      bc,#0x209a
        otir
        ei
        ret

; void loading_palette(const uint8_t *pal), SDCCcall(1): HL=32 bytes.
; Called from C with normal BIOS interrupts enabled; display is blank here.
; Same generously spaced output loop as the per-field palette writer.
_loading_palette::
        di
        xor     a
        out     (VDP_CTRL),a
        ld      a,#0x90
        out     (VDP_CTRL),a
        ld      b,#32
loading_palette_out:
        ld      a,(hl)
        inc     hl
        out     (VDP_PAL),a
        djnz    loading_palette_out
        ei
        ret

default_palette:
        .db 0x00,0, 0x00,0, 0x11,6, 0x33,7
        .db 0x17,1, 0x27,3, 0x51,1, 0x27,6
        .db 0x71,1, 0x73,3, 0x61,6, 0x64,6
        .db 0x11,4, 0x65,2, 0x55,5, 0x77,7
