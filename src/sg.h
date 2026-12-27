// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// sg.h -- an SG-1000 (or an SC-3000 with its keyboard) and its cartridge,
// as MAME 0.288 has them (src/mame/sega/sg1000.cpp), on the kit's lib/z80,
// lib/tms9918 and lib/ay2sn.
//
//   memory   0000-BFFF the cartridge (SG_CART_*: some have RAM there)
//            C000-FFFF 1K of RAM, mirrored (2K on the SC-3000), or the
//                      cartridge's own
//   ports    SG-1000: 40-7F out the SN76489, 80-BF the video chip (even
//            data, odd control), DC-DF in the controllers. SC-3000: 7F, BE
//            and BF, and DC-DF its 8255, which reads the keyboard, or the
//            controllers when row 7 is picked.
//
// The Z80 has no waits, as in MAME. The video chip's interrupt is the Z80's
// INT, a level that a status read clears. It comes where MAME's TMS9918A
// sets F: line 233 of 262, 37 pixels into it. MAME's screen starts at its
// VBLANK, line 244, so that is cycle 57,252 from power on, and every 59,736
// after that. The Pause button is the Z80's NMI. There is no BIOS: the Z80
// starts in the cartridge.
//
// The board is a singleton (lib/z80 keeps its registers in statics): one
// machine, `sg`, in sg.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ay2sn/ay2sn.h"
#include "tms9918/tms.h"

#define SG_FRAME        59736           // Z80 cycles a frame: 262 lines of 228
#define SG_FIRST_VBLANK 57252           // where F is first set: ((262 - 244 + 233) * 342 + 37) * 2 / 3
#define SG_ROM_MAX      0xC000          // 48K: all the cartridge port has

// the cartridges (MAME's names: sega8/rom.cpp)
typedef enum {
    SG_CART_ROM,                        // up to 48K
    SG_CART_OTHELLO,                    // 2K of RAM at 8000-9FFF, mirrored
    SG_CART_CASTLE,                     // 8K of RAM at 8000-9FFF
    SG_CART_DAHJEE_A,                   // a RAM expander: 8K at 2000-3FFF, 1K at C000
    SG_CART_DAHJEE_B,                   // a RAM expander: 8K at C000, mirrored
    SG_CART_BASIC3,                     // 16K of RAM at 8000 and 16K at C000
    SG_CART_MUSIC,                      // 8K of RAM at 8000-9FFF and 2K at C000
} sg_cart_t;

typedef struct {
    tms_t vdp;                          // the machine's TMS9918A (the console's chip draws it: mirror.h)
    ay2sn_sn_t sn;                      // its SN76489A, as the game wrote it
    ay2sn_t snd;                        // the console's SN76489, as the lists leave it
    uint8_t ram[0x800];                 // the machine's: 1K, or 2K on the SC-3000
    uint8_t xram[0x8000];               // the cartridge's
    const uint8_t *rom;                 // 48K, the banks a smaller cartridge repeats filled in
    sg_cart_t cart;
    bool sc3000;                        // an SC-3000: its RAM, ports and keyboard
    uint8_t pad[2];                     // controllers: bits 0-3 up, down, left, right, 4 and 5 buttons 1 and 2; low is pressed
    uint8_t keys[8];                    // the keyboard's rows, port A's bits; low is pressed
    uint8_t keysb[8];                   // and port B's 4
    uint8_t ppi_ctrl, ppi_out[3];       // the 8255
    bool pause;                         // the Pause button's NMI line
    uint64_t next_vbl;                  // the cycle the next F comes at
    uint32_t frames;                    // F set so far
} sg_t;

extern sg_t sg;

// What cartridge a file is (size bytes, with no header): by its CRC-32 for
// the ones MAME's software list has with RAM, or by its contents, as
// MAME's sega8_slot.cpp does.
sg_cart_t sg_cart_for(const uint8_t *rom, uint32_t size, uint32_t crc);
const char *sg_cart_name(sg_cart_t c);

// Power on with the cartridge in rom48 (SG_ROM_MAX of room, size bytes of it
// the file's): a smaller one is repeated there as the port shows it.
void sg_power(uint8_t *rom48, uint32_t size, sg_cart_t cart, bool sc3000);

// Runs to the next F: the Z80 to it, then F set and the INT line after it.
void sg_frame(void);
// Runs to cycle t (from power on), with every F on the way.
void sg_run_to(uint64_t t);
uint64_t sg_now(void);

// The Pause button: held or not. Each press is one NMI.
void sg_pause(bool down);

// The console's sound bytes for now (ay2sn). Returns how many
// (AY2SN_OUT_MAX at most).
int sg_sound(uint8_t out[AY2SN_OUT_MAX]);

// a byte as the Z80 would read it now (for dumps and tests)
uint8_t sg_peek(uint16_t a);

#ifdef SG_TRACE
// on the Mac (test/sg/model.c): before each instruction, and at each sound byte
void sg_trace(void);
void sg_trace_psg(uint8_t v);
#endif
