// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// sg.c -- the SG-1000 and its cartridge (sg.h), wired to the kit's lib/z80
// (MAME 0.288's Z80, included here as its README says), lib/tms9918's chip
// and lib/ay2sn's SN76489.
#include "sg.h"

#include <string.h>

#include "z80/z80.h"

sg_t sg;

static uint8_t rd_hook(uint16_t a);
static void wr_hook(uint16_t a, uint8_t v);
static uint8_t in_hook(uint16_t port);
static void out_hook(uint16_t port, uint8_t v);

#define Z80_CPUS 1
#define Z80_RD(cpu, a) rd_hook(a)
#define Z80_WR(cpu, a, d) wr_hook(a, d)
#define Z80_IN(cpu, port) in_hook(port)
#define Z80_OUT(cpu, port, d) out_hook(port, d)
#if defined(SG_TRACE) && !defined(Z80_NO_TRACE)
#define Z80_TRACE(cpu) sg_trace()
#endif
#include "z80/z80.c"

#define PG_RD (z80_rd_page[0])
#define PG_WR (z80_wr_page[0])

// ---- the memory map ------------------------------------------------------------------
static void map_ram(int from, int to, uint8_t *m, int mask) {   // pages from .. to - 1: m, mirrored
    for (int p = from; p < to; p++) PG_RD[p] = PG_WR[p] = m + ((p & mask) << 8);
}

static void map_all(void) {
    for (int p = 0; p < 0xC0; p++) {
        PG_RD[p] = sg.rom + (p << 8);
        PG_WR[p] = NULL;
    }
    map_ram(0xC0, 0x100, sg.ram, sg.sc3000 ? 7 : 3);
    switch (sg.cart) {
    case SG_CART_OTHELLO: map_ram(0x80, 0xA0, sg.xram, 0x07); break;
    case SG_CART_CASTLE: map_ram(0x80, 0xA0, sg.xram, 0x1F); break;
    case SG_CART_DAHJEE_A:
        map_ram(0x20, 0x40, sg.xram, 0x1F);
        map_ram(0xC0, 0x100, sg.xram + 0x2000, 0x03);
        break;
    case SG_CART_DAHJEE_B: map_ram(0xC0, 0x100, sg.xram, 0x1F); break;
    case SG_CART_BASIC3:
        map_ram(0x80, 0xC0, sg.xram, 0x3F);
        map_ram(0xC0, 0x100, sg.xram + 0x4000, 0x3F);
        break;
    case SG_CART_MUSIC:
        map_ram(0x80, 0xA0, sg.xram, 0x1F);
        map_ram(0xC0, 0x100, sg.xram + 0x2000, 0x07);
        break;
    default: break;
    }
}

static uint8_t rd_hook(uint16_t a) {            // (every page is mapped)
    (void)a;
    return 0xFF;
}

static void wr_hook(uint16_t a, uint8_t v) {    // the cartridge's ROM
    (void)a;
    (void)v;
}

// ---- the ports -------------------------------------------------------------------------
static uint8_t pads_read(uint8_t p) {
    if (!(p & 1)) return (uint8_t)((sg.pad[0] & 0x3F) | (sg.pad[1] & 3) << 6);
    return (uint8_t)(0xF0 | (sg.pad[1] >> 2 & 0x0F));
}

// the SC-3000's 8255: ports A and B read the keyboard's row that port C's
// low 3 bits pick, or the controllers when that is row 7
static uint8_t ppi_row(void) { return sg.ppi_ctrl & 0x01 ? 7 : sg.ppi_out[2] & 7; }

static uint8_t ppi_read(uint8_t p) {
    const uint8_t row = ppi_row();
    if (row == 7 && (p & 3) < 2) return (uint8_t)(pads_read(p) & (p & 1 ? 0x7F : 0xFF));   // (B's top bit: the tape, silent)
    switch (p & 3) {
    case 0: return sg.ppi_ctrl & 0x10 ? sg.keys[row] : sg.ppi_out[0];
    case 1: return sg.ppi_ctrl & 0x02 ? (uint8_t)(0x70 | (sg.keysb[row] & 0x0F)) : sg.ppi_out[1];
    case 2: return sg.ppi_out[2];
    default: return sg.ppi_ctrl;
    }
}

static void ppi_write(uint8_t p, uint8_t v) {
    if ((p & 3) < 3) {
        sg.ppi_out[p & 3] = v;
    } else if (v & 0x80) {
        sg.ppi_ctrl = v;                        // the mode: the outputs go to 0
        memset(sg.ppi_out, 0, sizeof sg.ppi_out);
    } else {                                    // a bit of port C
        const uint8_t bit = (uint8_t)(1 << (v >> 1 & 7));
        sg.ppi_out[2] = (uint8_t)(v & 1 ? sg.ppi_out[2] | bit : sg.ppi_out[2] & ~bit);
    }
}

static uint8_t vdp_in(uint8_t p) {
    if (!(p & 1)) return tms_read_data(&sg.vdp);
    const uint8_t s = tms_read_status(&sg.vdp); // (the lines up to the beam first: beam(), below)
    z80_set_irq(0, tms_irq(&sg.vdp));           // F cleared: the line falls
    return s;
}

static uint8_t in_hook(uint16_t port) {
    const uint8_t p = (uint8_t)port;
    if (sg.sc3000) {
        if ((p & 0xFE) == 0xBE) return vdp_in(p);
        if ((p & 0xFC) == 0xDC) return ppi_read(p);
        return 0xFF;
    }
    if ((p & 0xC0) == 0x80) return vdp_in(p);
    if ((p & 0xFC) == 0xDC) return pads_read(p);
    return 0xFF;
}

static void out_hook(uint16_t port, uint8_t v) {
    const uint8_t p = (uint8_t)port;
    if (sg.sc3000 ? p == 0x7F : (p & 0xC0) == 0x40) {
        ay2sn_sn_write(&sg.sn, v);
#ifdef SG_TRACE
        sg_trace_psg(v);
#endif
    } else if (sg.sc3000 ? (p & 0xFE) == 0xBE : (p & 0xC0) == 0x80) {
        if (p & 1) {
            tms_write_ctrl(&sg.vdp, v);
            z80_set_irq(0, tms_irq(&sg.vdp));   // R1's interrupt bit may have changed
        } else {
            tms_write_data(&sg.vdp, v);
        }
    } else if (sg.sc3000 && (p & 0xFC) == 0xDC) {
        ppi_write(p, v);
    }
}

// ---- the cartridge -------------------------------------------------------------------------
sg_cart_t sg_cart_for(const uint8_t *rom, uint32_t size, uint32_t crc) {
    // MAME's sg1000.xml, the ones with RAM
    static const struct { uint32_t crc; uint8_t cart; } LIST[] = {
        {0xaf4f14bc, SG_CART_OTHELLO},      // Othello (Jpn)
        {0x1d1a0ca3, SG_CART_OTHELLO},      // Hei Bai Qi (Tw)
        {0x092f29d6, SG_CART_CASTLE},       // The Castle (Jpn)
        {0x69fc1494, SG_CART_DAHJEE_B},     // Bomber Man Special (Tw)
        {0xce5648c3, SG_CART_DAHJEE_A},     // Hongzha Dui (Tw)
        {0x2e366ccf, SG_CART_DAHJEE_B},     // Mowang migong (Tw)
        {0xfc87463c, SG_CART_DAHJEE_A},     // Da Cike (Tw)
        {0x223397a1, SG_CART_DAHJEE_A},     // Jinzita (Tw)
        {0xffc4ee3f, SG_CART_DAHJEE_B},     // Magical Kid Wiz (Tw)
        {0x281d2888, SG_CART_DAHJEE_A},     // Moyu Chuanqi (Tw)
        {0xaaac12cf, SG_CART_DAHJEE_B},     // Rally-X (Tw)
        {0x306d5f78, SG_CART_DAHJEE_A},     // Du Du Che (Tw)
        {0xd2edd329, SG_CART_DAHJEE_B},     // Road Fighter (Tw)
        {0x29e047cc, SG_CART_DAHJEE_A},     // Huojian Che (Tw)
        {0xc550b4f0, SG_CART_DAHJEE_A},     // Shuangxiang Pao (Tw)
        {0x5cbd1163, SG_CART_DAHJEE_A},     // Tanke Dazhan (Tw)
        {0x2e7166d5, SG_CART_DAHJEE_A},     // Yingzi Chuanshuo (Tw)
        {0xd5e919c1, SG_CART_BASIC3},       // Link World (Prototype?)
        {0x78a37cbc, SG_CART_BASIC3},       // Home BASIC (Jpn)
        {0xa46e3c73, SG_CART_BASIC3},       // BASIC Level III (Jpn)
        {0x5d9f11ca, SG_CART_BASIC3},       // BASIC Level III (Export)
        {0x622010e1, SG_CART_MUSIC},        // Sega Music Editor
        {0x2ec28526, SG_CART_MUSIC},        // Music (Jpn)
    };
    for (unsigned i = 0; i < sizeof LIST / sizeof LIST[0]; i++)
        if (LIST[i].crc == crc) return (sg_cart_t)LIST[i].cart;

    // MAME's sega8_slot.cpp: what the known ones have in them
    if (size >= 0x1CC3 + 10 && !memcmp(rom + 0x1CC3, "ASCII 1986", 10)) return SG_CART_CASTLE;
    if (size >= 0x6A20 + 29 && !memcmp(rom + 0x6A20, "SC-3000 BASIC Level 3 ver 1.0", 29)) return SG_CART_BASIC3;
    if (size >= 0x0841 + 5 && (!memcmp(rom + 0x0841, "PIANO", 5) || !memcmp(rom + 0x0841, "music", 5))) return SG_CART_MUSIC;
    // the RAM expanders: nothing at 2000-3FFF, and many LD (nn),A to the
    // RAM of one of them
    if (size >= 0x8000) {
        int a = 0, b = 0;
        for (uint32_t i = 0; i < 0x7FFE; i++) {
            if (rom[i] != 0x32) continue;
            const uint8_t top = rom[i + 2] >> 4;
            if (top == 2 || top == 3) a++, i += 2;
            else if (top >= 0xD) b++, i += 2;
        }
        bool empty = true;
        for (uint32_t i = 0x2000; i < 0x4000 && empty; i++) empty = rom[i] == 0xFF;
        if (empty && (a > 10 || b > 10)) return b > a ? SG_CART_DAHJEE_B : SG_CART_DAHJEE_A;
    }
    return SG_CART_ROM;
}

const char *sg_cart_name(sg_cart_t c) {
    static const char *const N[] = {"ROM", "RAM 2K", "RAM 8K", "RAM A", "RAM B", "BASIC 3", "Music"};
    return N[c];
}

// ---- the machine ---------------------------------------------------------------------------
// The picture lines the video chip has drawn so far this frame, for
// lib/tms9918's status a line at a time: F comes at sg.next_vbl, which
// sg_run_to() moves on to the next frame's right after tms_vblank().
static int beam(void *ctx) {
    (void)ctx;
    return tms_lines_by(z80_total(0), sg.next_vbl);
}

void sg_power(uint8_t *rom48, uint32_t size, sg_cart_t cart, bool sc3000) {
    memset(&sg, 0, sizeof sg);
    tms_reset(&sg.vdp);
    sg.vdp.beam = beam;
    ay2sn_sn_reset(&sg.sn);
    ay2sn_reset(&sg.snd);
    if (size > SG_ROM_MAX) size = SG_ROM_MAX;
    // MAME fills the file up to whole 16K banks (with 0), and the banks
    // past the last one start again at the first
    uint32_t banks = (size + 0x3FFF) >> 14;
    if (!banks) banks = 1;
    memset(rom48 + size, 0, (banks << 14) - size);
    if (banks == 1) memcpy(rom48 + 0x4000, rom48, 0x4000);
    if (banks < 3) memcpy(rom48 + 0x8000, rom48, 0x4000);
    sg.rom = rom48;
    sg.cart = cart;
    sg.sc3000 = sc3000;
    sg.pad[0] = sg.pad[1] = 0xFF;
    memset(sg.keys, 0xFF, sizeof sg.keys);
    memset(sg.keysb, 0xFF, sizeof sg.keysb);
    sg.ppi_ctrl = 0x9B;                         // every port an input
    map_all();
    z80_start(0);
    z80_reset(0);
    sg.next_vbl = SG_FIRST_VBLANK;
}

void sg_pause(bool down) {
    if (down != sg.pause) z80_set_nmi(0, down);
    sg.pause = down;
}

uint64_t sg_now(void) { return z80_total(0); }

static void vblank(void) {
    tms_vblank(&sg.vdp);                        // the frame's last lines, then F
    z80_set_irq(0, tms_irq(&sg.vdp));
    sg.frames++;
}

void sg_run_to(uint64_t t) {
    for (;;) {
        uint64_t now = z80_total(0);
        const uint64_t stop = t < sg.next_vbl ? t : sg.next_vbl;
        if (now < stop) {
            z80_run(0, (int)(stop - now));
            now = z80_total(0);
        }
        if (now >= sg.next_vbl) {
            vblank();
            sg.next_vbl += SG_FRAME;
        }
        if (now >= t) return;
    }
}

void sg_frame(void) { sg_run_to(sg.next_vbl); }

int sg_sound(uint8_t out[AY2SN_OUT_MAX]) {
    ay2sn_voice_t v[3];
    ay2sn_noise_t noise;
    ay2sn_sn_in(&sg.sn, v, &noise);
    const ay2sn_in_t in = {NULL, 0, v, 3, &noise};
    return ay2sn_frame(&sg.snd, &in, out);
}

uint8_t sg_peek(uint16_t a) { return PG_RD[a >> 8][a & 0xFF]; }
