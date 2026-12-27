; SPDX-License-Identifier: MIT
; Copyright (c) 2026 Parrot Cart contributors
;
; sgtest.asm -- a test cartridge for the SG-1000 plugin (sjasmplus). It does
; what games do with the machine, and test/sg/compare.sh sets it against
; MAME's:
;
;   - the memory map: 12 addresses, each written in turn and all of them read
;     after it, the 144 bytes into video RAM at 3C00 (the cartridge's RAM and
;     every mirror show there)
;   - the video chip's four modes, two seconds each, with 8 sprites that
;     cross the picture, 6 of them on a line, and the status read in the
;     frame interrupt (INT, IM 1), its 5S and C kept at 3D00
;   - the controllers, their two bytes at 3D02
;   - the Pause button (NMI): each press changes the border
;   - the sound chip: a tune on tone 1, a noise now and then
;   - with SC=1, an SC-3000's keyboard: its 7 rows at 3D10
;     (port C isn't read back: MAME gives FF there, the plugin the 8255's
;     latch, as the chip's data sheet has it)
;
; KIND puts in what the plugin (and MAME) knows the RAM cartridges by:
;   0 none   1 The Castle's   2 RAM expander A   3 RAM expander B
;   4 BASIC Level 3's   5 the Music Editor's
;
;   sjasmplus -DKIND=1 -DSC=0 --raw=castle.sg sgtest.asm


    ORG 0

VDATA equ $BE
VCTRL equ $BF
PSG   equ $7F

; the machine's RAM (the 1K at C000, away from the addresses the map test uses)
frame  equ $C300
paused equ $C301
status equ $C302
mode   equ $C303
pad    equ $C304            ; 2 bytes
rows   equ $C310            ; 14 bytes
sat    equ $C340            ; 32 bytes

    di
    im 1
    ld sp, $C3F0
    jp start

    ds $38 - $, 0
    jp interrupt

    ds $66 - $, 0
    push af
    ld a, (paused)
    inc a
    ld (paused), a
    pop af
    retn

; ---- the video chip
vreg:                       ; register c = a
    out (VCTRL), a
    ld a, c
    or $80
    out (VCTRL), a
    ret
vaddr:                      ; hl, to write
    ld a, l
    out (VCTRL), a
    ld a, h
    or $40
    out (VCTRL), a
    ret

probes:
    dw $2020, $3FF0, $8020, $8820, $9FF0, $A020, $BFF0, $C020, $C420, $C820, $E020, $FC20
PROBES equ 12

start:
    ld a, $9F               ; quiet
    out (PSG), a
    ld a, $BF
    out (PSG), a
    ld a, $DF
    out (PSG), a
    ld a, $FF
    out (PSG), a
    ld hl, regs1
    ld c, 0
.r: ld a, (hl)
    call vreg
    inc hl
    inc c
    ld a, c
    cp 8
    jr nz, .r
    ; all 16K cleared
    ld hl, 0
    call vaddr
    ld bc, $4000
.c: xor a
    out (VDATA), a
    dec bc
    ld a, b
    or c
    jr nz, .c

    ; ---- the memory map
    ld hl, $3C00
    call vaddr
    ld ix, probes
    ld b, PROBES
.w: ld l, (ix + 0)
    ld h, (ix + 1)
    ld a, b
    add a, $5A
    ld d, (hl)
    ld (hl), a
    push hl
    push de
    push bc
    ld iy, probes
    ld b, PROBES
.v: ld l, (iy + 0)
    ld h, (iy + 1)
    ld a, (hl)
    out (VDATA), a
    inc iy
    inc iy
    djnz .v
    pop bc
    pop de
    pop hl
    ld (hl), d
    inc ix
    inc ix
    djnz .w

    ; ---- patterns: every byte its own number, turned a little each line
    ld hl, 0
    call vaddr
    ld bc, $1800
    ld de, 0
.p: ld a, e
    rrca
    rrca
    rrca
    xor e
    xor d
    out (VDATA), a
    inc de
    dec bc
    ld a, b
    or c
    jr nz, .p
    ; colours at 2000: Graphics II's, and Graphics I's first 32
    ld hl, $2000
    call vaddr
    ld bc, $1800
    ld de, 0
.q: ld a, e
    rrca
    rrca
    rrca
    add a, d
    or $10
    out (VDATA), a
    inc de
    dec bc
    ld a, b
    or c
    jr nz, .q
    ; names at 3800: 0, 1, 2 ..
    ld hl, $3800
    call vaddr
    ld bc, 960
    ld e, 0
.n: ld a, e
    out (VDATA), a
    inc e
    dec bc
    ld a, b
    or c
    jr nz, .n
    IF SC
    ld a, $92               ; the 8255: ports A and B in, C out
    out ($DF), a
    ENDIF

    xor a
    ld (frame), a
    ld (paused), a
    ld (mode), a
    ld a, $E2
    ld c, 1
    call vreg
    ei
.forever:
    halt
    ; every two seconds the next mode
    ld a, (frame)
    and $7F
    jr nz, .forever
    ld a, (mode)
    inc a
    and 3
    ld (mode), a
    ld e, a
    ld d, 0
    ld hl, modes
    add hl, de
    add hl, de
    di
    ld a, (hl)
    ld c, 0
    call vreg
    inc hl
    ld a, (hl)
    ld c, 1
    call vreg
    ; G2 has its colours' and patterns' masks full; the others take R3 and R4 as bases
    ld a, (mode)
    cp 1
    ld a, $80
    jr nz, .m3
    ld a, $FF
.m3:
    ld c, 3
    call vreg
    ld a, (mode)
    cp 1
    ld a, 0
    jr nz, .m4
    ld a, 3
.m4:
    ld c, 4
    call vreg
    ei
    jr .forever

regs1:                      ; the screen off: names 3800, colours 2000, patterns 0, sprites 3F00 and 0
    db $00, $82, $0E, $80, $00, $7E, $00, $01
modes:                      ; R0, R1: Graphics I, Graphics II, multicolor, text
    db $00, $E2, $02, $E2, $00, $EB, $00, $F0

interrupt:
    push af
    push bc
    push de
    push hl
    in a, (VCTRL)
    ld (status), a
    ; the sprites, worked out last frame
    ld hl, $3F00
    call vaddr
    ld hl, sat
    ld bc, 32 * 256 + VDATA
    otir
    ld a, $D0
    out (VDATA), a
    ld hl, $3D00
    call vaddr
    ld a, (status)
    out (VDATA), a
    ld a, (paused)
    out (VDATA), a
    in a, ($DC)
    out (VDATA), a
    in a, ($DD)
    out (VDATA), a
    ld a, (paused)          ; the border
    and 7
    add a, 4
    ld c, 7
    call vreg
    ld a, (frame)
    inc a
    ld (frame), a

    ; the next frame's sprites: 6 on lines 80 on, 2 going down, each at its own speed
    ld hl, sat
    ld b, 8
    ld a, (frame)
    ld d, a
.s: ld a, b
    cp 7
    ld a, 80
    jr c, .y
    ld a, d
    and $7F
.y: ld (hl), a
    inc hl
    ld a, b                 ; x: frame * (1 + (b & 1)) + b * 32, the odd ones faster
    rrca
    rrca
    rrca
    and $E0
    add a, d
    bit 0, b
    jr z, .x
    add a, d
.x: ld (hl), a
    inc hl
    ld a, b
    add a, a
    add a, a
    ld (hl), a
    inc hl
    ld a, b
    add a, 6
    ld (hl), a
    inc hl
    djnz .s

    ; the sound: a note every 16 frames, a noise every 64
    ld a, d
    and 15
    jr nz, .quiet
    ld a, d
    and $70
    rrca
    rrca
    rrca
    rrca
    or $80
    out (PSG), a
    ld a, d
    rrca
    rrca
    rrca
    rrca
    and 15
    add a, 6
    out (PSG), a
    ld a, $92
    out (PSG), a
    ld a, d
    and 63
    jr nz, .nn
    ld a, $E5
    out (PSG), a
    ld a, $F4
    out (PSG), a
    jr .quiet
.nn:
    ld a, $FF
    out (PSG), a
.quiet:
    IF SC
    ; the keyboard's rows, ports A and B
    ld hl, $3D10
    call vaddr
    ld b, 7
    ld c, 0
.k: ld a, c
    out ($DE), a
    in a, ($DC)
    out (VDATA), a
    in a, ($DD)
    and $0F
    out (VDATA), a
    inc c
    djnz .k
    ld a, 7
    out ($DE), a
    ENDIF
    pop hl
    pop de
    pop bc
    pop af
    ei
    ret

    IF KIND == 5
    ds $0841 - $, 0
    db "PIANO"
    ENDIF
    IF KIND == 2 || KIND == 3
    ; the RAM expanders' marks: 11 or more LD (nn),A to their RAM, 2000-3FFF empty
    REPT 12
    IF KIND == 2
    ld ($2100), a
    ELSE
    ld ($E100), a
    ENDIF
    ENDR
    ENDIF
    IF KIND == 1
    ds $1CC3 - $, 0
    db "ASCII 1986"
    ENDIF
    ds $2000 - $, 0
    IF KIND == 2 || KIND == 3
    ds $2000, $FF
    ENDIF
    IF KIND == 4
    ds $6A20 - $, 0
    db "SC-3000 BASIC Level 3 ver 1.0"
    ENDIF
    IF KIND
    ds $8000 - $, 0
    ENDIF
