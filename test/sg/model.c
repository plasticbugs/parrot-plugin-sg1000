// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// test/sg/model.c -- the plugin's machine (src/sg.c) on the Mac, writing what
// MAME's SG-1000 writes through the kit's tools/mame-compare/dump.lua: a
// record a frame (test/sg/sg1000.desc), the pictures, the sound chip's
// writes, the instruction trace. test/sg/compare.sh runs both and compares
// them.
//
//   model CART [-sc] [-frames N] [-script FILE] [-dump FILE] [-pix FILE]
//         [-pixevery N] [-taps FILE] [-trace FILE -tfrom F -tto F]
//         [-lists FILE] [-turns] [-cpix FILE] [-stats FILE] [-quiet]
//
// A frame ends where MAME calls frame_done: the screen's VBLANK, line 244.
// MAME's screen starts there, so frame n ends at cycle n * 59,736. Frame
// n's input events are set after frame n has run (tools/mame-compare/
// README.md), so the game reads them in frame n + 1, as in MAME.
//
// The picture is drawn as MAME's TMS9928A draws it: a line at a time, each
// at its own moment (37 pixels into the line, so line 244 + i at i * 228 +
// 24 cycles into the frame), from the video RAM and registers as they are
// then. The screen's 280 x 216 is the picture with a 12-pixel border.
// pixels() in frame_done gives the picture finished at the VBLANK before
// this one (the screen has just swapped its two bitmaps): the model writes
// the frame before's too (-pixlag 0 for the one just finished).
//
// -lists runs lib/tms9918's mirror as the plugin does: a list made at each F
// (where the plugin's sg_frame() stops), with the sound bytes, written as
// test/host/host.c does (lists.bin, for tools/mame-replay.sh). After each
// list the console's picture, drawn from the video RAM and registers the
// lists have given it, is set against the machine's picture of the frame
// that has just been drawn: the console shows it one TV frame later. -turns
// sets the mirror's sprite_turns. The run says how many were the same and
// how long the others lasted, and what the sprites and the sound writes
// did. -cpix writes the console's pictures (256 x 192, for
// tools/png256.py), -stats one line of numbers for test/sg/all.py.
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sg.h"
#include "mame_compare.h"
#include "tms9918.h"
#include "tms9918/mirror.h"
#include "z80/z80.h"
#include "crc.h"

#define SCR_W     280
#define SCR_H     216
#define TOP       28                    // the first line MAME shows (40 - 12)
#define LEFT      25                    // and pixel (37 - 12)

static const uint32_t PALETTE[16] = {   // tms9928a.cpp's
    0x000000, 0x000000, 0x21C842, 0x5EDC78, 0x5455ED, 0x7D76FC, 0xD4524D, 0x42EBF5,
    0xFC5554, 0xFF7978, 0xD4C154, 0xE6CE80, 0x21B03B, 0xC95BBA, 0xCCCCCC, 0xFFFFFF};

static uint8_t rom48[SG_ROM_MAX];

// ---- the picture, a line at a time ------------------------------------------------------
static uint32_t drawing[SCR_H][SCR_W];  // this frame's, as the lines come
static uint32_t shown[SCR_H][SCR_W];    // the picture pixels() gives
static uint32_t finished[3][SCR_H][SCR_W];  // the last frames finished, newest first
static int at = 251;                    // -at LINE: the frame's line (from 244) where the list is made
static int pixlag = 1;                 // pixels() in frame_done: the picture finished a frame before
static uint8_t pic[TMS_H][TMS_W];
static bool pic_ok;                     // pic is the video RAM and registers as they are
static uint8_t pic_reg[8];
static uint8_t pic_vram[0x4000];        // the video RAM pic was drawn from

static void draw_line(int v) {          // MAME's update_line for line v
    const int row = v - TOP;
    if (row < 0 || row >= SCR_H) return;
    const tms_t *t = &sg.vdp;
    const uint32_t back = PALETTE[t->reg[7] & 15];
    const int y = v - 40;
    if (y < 0 || y >= 192 || !(t->reg[1] & 0x40)) {
        for (int x = 0; x < SCR_W; x++) drawing[row][x] = back;
        return;
    }
    // (the mirror takes the chip's dirty bits: the video RAM is compared instead)
    if (!pic_ok || memcmp(pic_reg, t->reg, 8) || memcmp(pic_vram, t->vram, sizeof pic_vram)) {
        tms_picture(t->vram, t->reg, pic);
        memcpy(pic_reg, t->reg, 8);
        memcpy(pic_vram, t->vram, sizeof pic_vram);
        pic_ok = true;
    }
    for (int x = 0; x < SCR_W; x++) {
        const int px = x - 12;
        drawing[row][x] = px < 0 || px >= 256 ? back : PALETTE[pic[y][px]];
    }
}

// ---- the sprites on the console ---------------------------------------------------------
static uint32_t frame_no;               // the frame running, from 1
typedef struct {
    uint8_t pat, col;
    int x, y, idx;
    uint32_t run, mrun;                 // frames in a row hidden on the console, and on the machine
} obj_t;
static obj_t objs[32], objs_new[32];
static int nobjs;
static uint32_t crowded, losing, closing, reordered, worst_run, worst_frame, worst_mrun, worst_mframe, long_runs,
    long_mruns;
static int worst_on_line;
static uint32_t worst_line;

// the sprite table's entries before the end mark, and how tall a sprite is; 0 if none are drawn
static int sprite_table(const tms_t *t, const uint8_t *sat, int *h) {
    const uint8_t r1 = t->reg[1];
    if (!(r1 & 0x40) || (r1 & 0x10)) return 0;
    *h = ((r1 & 2) ? 16 : 8) << (r1 & 1);
    int n = 0;
    while (n < 32 && sat[4 * n] != 208) n++;
    return n;
}

static int top_of(const uint8_t *e) { return (e[0] > 0xE0 ? e[0] - 256 : e[0]) + 1; }

// A sprite of colour 0 takes its place on a line but shows nothing: it can
// hide others, and isn't counted as hidden itself.
static void sprite_stats(const tms_t *t, const mirror_t *m) {
    const uint8_t *sat = &t->vram[(t->reg[5] & 0x7F) << 7];
    const uint8_t *con = m->sat_on ? m->sat : sat;          // the order the console's chip has
    int h = 8;
    const int n = sprite_table(t, sat, &h);
    int cn = n;
    if (m->sat_on) {
        cn = 0;
        while (cn < 32 && con[4 * cn] != 208) cn++;
    }
    int place[32];                                          // each machine entry's place in the console's table
    bool used[32] = {0};
    for (int i = 0; i < n; i++) {
        place[i] = 99;
        for (int p = 0; p < cn; p++)
            if (!used[p] && !memcmp(&sat[4 * i], &con[4 * p], 4)) {
                place[i] = p;
                used[p] = true;
                break;
            }
    }
    int on_line[192] = {0};
    bool hidden[32] = {0}, mhidden[32] = {0}, crowd = false;
    for (int i = 0; i < n; i++) {
        const int top = top_of(&sat[4 * i]);
        for (int y = top < 0 ? 0 : top; y < top + h && y < 192; y++) on_line[y]++;
    }
    for (int y = 0; y < 192; y++) {
        if (on_line[y] <= 4) continue;
        crowd = true;
        if (on_line[y] > worst_on_line) worst_on_line = on_line[y], worst_line = frame_no;
        for (int i = 0; i < n; i++) {
            const int top = top_of(&sat[4 * i]);
            if (y < top || y >= top + h || !(sat[4 * i + 3] & 15)) continue;
            int before = 0, mbefore = 0;                    // ahead of it on this line, on the console and the machine
            for (int k = 0; k < n; k++) {
                const int tk = top_of(&sat[4 * k]);
                if (k == i || y < tk || y >= tk + h) continue;
                before += place[k] < place[i];
                mbefore += k < i;
            }
            if (before >= 4) hidden[i] = true;
            if (mbefore >= 4) mhidden[i] = true;
        }
    }
    bool lose = false, close = false;
    for (int i = 0; i < n; i++) lose |= mhidden[i], close |= hidden[i];
    crowded += crowd;
    losing += lose;
    closing += close;
    // follow each sprite from the frame before
    bool taken[32] = {0};
    int moved = 0;
    for (int i = 0; i < n; i++) {
        const uint8_t *e = &sat[4 * i];
        obj_t *o = &objs_new[i];
        o->pat = e[2];
        o->col = e[3];
        o->x = e[1] - (e[3] & 0x80 ? 32 : 0);
        o->y = top_of(e);
        o->idx = i;
        int best = -1, bd = 17;
        for (int k = 0; k < nobjs; k++) {
            if (taken[k] || objs[k].pat != o->pat || objs[k].col != o->col) continue;
            const int d = abs(objs[k].x - o->x) + abs(objs[k].y - o->y);
            if (d < bd) bd = d, best = k;
        }
        o->run = hidden[i] ? (best >= 0 ? objs[best].run : 0) + 1 : 0;
        o->mrun = mhidden[i] ? (best >= 0 ? objs[best].mrun : 0) + 1 : 0;
        if (best >= 0) {
            taken[best] = true;
            if (objs[best].idx != i && (o->col & 15)) moved++;
        }
        if (o->run > worst_run) worst_run = o->run, worst_frame = frame_no;
        long_runs += o->run == 2;
        long_mruns += o->mrun == 2;
        if (o->mrun > worst_mrun) worst_mrun = o->mrun, worst_mframe = frame_no;
    }
    if (lose && moved >= 2 && n == nobjs) reordered++;
    memcpy(objs, objs_new, sizeof objs);
    nobjs = n;
}

// the console's picture: the video RAM and registers the lists have given it
static void console_picture(FILE *f, const mirror_t *m) {
    static uint8_t cpic[TMS_H][TMS_W];
    static uint32_t rgb[TMS_H][TMS_W];
    tms_picture(m->vram, m->reg, cpic);
    for (int y = 0; y < TMS_H; y++)
        for (int x = 0; x < TMS_W; x++) rgb[y][x] = PALETTE[(m->reg[1] & 0x40) ? cpic[y][x] : m->reg[7] & 15];
    mc_pix(f, frame_no, TMS_W, TMS_H, &rgb[0][0]);
}

// ---- the trace ----------------------------------------------------------------------------
static FILE *trace;
static uint32_t tfrom, tto;

void sg_trace(void) {
    if (!trace || frame_no < tfrom || frame_no >= tto) return;
    z80_regs_t r;
    z80_regs(0, &r);
    fprintf(trace, "SP=%04X AF=%04X BC=%04X DE=%04X HL=%04X IX=%04X IY=%04X %04X:\n", r.sp, r.af, r.bc, r.de, r.hl,
            r.ix, r.iy, r.pc);
}

// ---- the sound chip's writes ----------------------------------------------------------------
#define CYCLE_AS 279365114840LL         // a Z80 cycle in MAME's attoseconds
static FILE *tapsf;
static uint32_t psg_writes, psg_frame_most, psg_changes, psg_lost, psg_lost_frames, noise_again, noise_same_frame;
static uint32_t frame_writes;
static uint16_t reg_was[8];             // the chip as the last list had it
static uint32_t reg_sets[8];            // changes to each since
static uint32_t vol_writes;             // volume changes since: samples, when there are many
static uint32_t vol_most;

void sg_trace_psg(uint8_t v) {
    if (tapsf) {
        const uint64_t c = sg_now();
        const unsigned __int128 t = (unsigned __int128)c * CYCLE_AS;
        mc_tap(tapsf, "psg", frame_no - 1, 0x7F, v, (uint32_t)(t / 1000000000000000000u), (int64_t)(t % 1000000000000000000u));
    }
    static uint16_t was[8];
    psg_writes++;
    frame_writes++;
    const int r = sg.sn.last;
    if (r == 6 && (v & 0x80)) {
        noise_again++;
        noise_same_frame += reg_sets[6] > 0;
        reg_sets[6]++;
    }
    if (sg.sn.reg[r] != was[r]) {
        was[r] = sg.sn.reg[r];
        if (r != 6) reg_sets[r]++;
        if (r & 1) vol_writes++;
    }
}

// at each list: what the writes since the last one lose by there being one a frame
static void psg_stats(void) {
    bool lost = false;
    for (int i = 0; i < 8; i++) {
        psg_changes += reg_sets[i];
        // a tone's two bytes are one change
        const uint32_t steps = i < 6 && !(i & 1) ? (reg_sets[i] + 1) / 2 : reg_sets[i];
        if (steps > 1 && i != 6) psg_lost += steps - 1, lost = true;
        reg_sets[i] = 0;
        reg_was[i] = sg.sn.reg[i];
    }
    psg_lost_frames += lost;
    if (frame_writes > psg_frame_most) psg_frame_most = frame_writes;
    if (vol_writes > vol_most) vol_most = vol_writes;
    frame_writes = vol_writes = 0;
}

// ---- the console's picture against the machine's -----------------------------------------------
// The list made at frame n's F has video RAM as it is after the machine
// drew frame n's picture. A game that writes to it while the beam is in the
// picture has part of the change in that picture and all of it in the next,
// and the console, which gets it all at once, shows it whole. So a console
// picture is "exact" when it is frame n's to the pixel, "whole" when each
// line of it is frame n's, n + 1's or n - 1's, and "behind" when it has a line
// that is neither with video RAM still to send, or "mixed" when it has one
// with everything sent: a change from the middle of frame n's picture with
// the sprites of frame n, where the machine showed it with frame n + 1's.
static uint32_t con_mixed;
static bool sent_prev;
static uint32_t con_exact, con_whole, con_behind, con_run, con_worst, con_worst_at, con_on;
static uint32_t con_state;              // the mirror had all of the machine's video RAM and registers
static uint32_t con_hist[8];            // runs of 1, 2, 3 .. pictures behind
static uint32_t con_prev[TMS_H][TMS_W], mac_prev[TMS_H][TMS_W], mac_prev2[TMS_H][TMS_W];
static bool have_prev;

static bool con_line(const uint32_t mac[TMS_W], int y) { return !memcmp(con_prev[y], mac, sizeof con_prev[0]); }

static uint32_t con_now[TMS_H][TMS_W];
static bool sent_now;

static void console_take(const mirror_t *m, const tms_t *t) {     // the console's picture with this list run
    static uint8_t cpic[TMS_H][TMS_W];
    const bool on = m->reg[1] & 0x40;
    if (on) tms_picture(m->vram, m->reg, cpic);
    for (int y = 0; y < TMS_H; y++)
        for (int x = 0; x < TMS_W; x++) con_now[y][x] = PALETTE[on ? cpic[y][x] : m->reg[7] & 15];
    sent_now = !m->backlog && !((t->reg[1] ^ m->reg[1]) & 0x40);
    con_on += on;
    con_state += sent_now;
}

static void console_check(void) {       // F: the machine's picture is drawn
    static uint32_t mac[TMS_H][TMS_W];
    for (int y = 0; y < TMS_H; y++) memcpy(mac[y], &drawing[y + 40 - TOP][12], sizeof mac[0]);
    if (have_prev) {                    // the frame before's, now that this one's lines are known too
        bool exact = true, whole = true;
        for (int y = 0; y < TMS_H; y++) {
            const bool now = con_line(mac_prev[y], y);
            exact &= now;
            whole &= now || con_line(mac[y], y) || con_line(mac_prev2[y], y);
        }
        con_exact += exact;
        con_whole += !exact && whole;
        if (exact || whole || sent_prev) {
            con_mixed += !exact && !whole;
            if (con_run) con_hist[con_run < 8 ? con_run - 1 : 7]++;
            con_run = 0;
        } else {
            con_behind++;
            if (++con_run > con_worst) con_worst = con_run, con_worst_at = frame_no - 1;
        }
    }
    memcpy(con_prev, con_now, sizeof con_prev);
    memcpy(mac_prev2, mac_prev, sizeof mac_prev);
    memcpy(mac_prev, mac, sizeof mac);
    sent_prev = sent_now;
    have_prev = true;
}

// ---- the controllers ----------------------------------------------------------------------
static void event(const char *name, unsigned v) {
    if (!strcmp(name, ":ctrl1:mspad:JOYPAD")) sg.pad[0] = (uint8_t)~v;
    else if (!strcmp(name, ":ctrl2:mspad:JOYPAD")) sg.pad[1] = (uint8_t)~v;
    else if (!strcmp(name, ":NMI")) sg_pause(sg.sc3000 ? v : !v);  // MAME has an SG-1000's at the button's release
    else if (!strncmp(name, ":sgexp:sk1100:PA", 16) && name[16] >= '0' && name[16] < '8') sg.keys[name[16] - '0'] = (uint8_t)~v;
    else if (!strncmp(name, ":sgexp:sk1100:PB", 16) && name[16] >= '0' && name[16] < '8') sg.keysb[name[16] - '0'] = (uint8_t)~v;
    else {
        fprintf(stderr, "model: the script names %s, which isn't a port here\n", name);
        exit(2);
    }
}

// ---- files ---------------------------------------------------------------------------------
static uint8_t *load(const char *path, uint32_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = malloc(n ? (size_t)n : 1);
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) {
        fprintf(stderr, "model: can't read %s\n", path);
        exit(2);
    }
    fclose(f);
    *size = (uint32_t)n;
    return p;
}

static void dump_record(FILE *f) {
    mc_begin(f, "SGFR", frame_no);
    z80_regs_t r;
    z80_regs(0, &r);
    const uint16_t regs[8] = {r.sp, r.af, r.bc, r.de, r.hl, r.ix, r.iy, r.pc};
    for (int i = 0; i < 8; i++) mc_u16(f, regs[i]);
    for (uint32_t a = 0; a <= 0xFFFF; a++) mc_u8(f, sg_peek((uint16_t)a));
    mc_bytes(f, sg.vdp.vram, 0x4000);
    mc_bytes(f, sg.vdp.reg, 8);
    mc_u8(f, sg.vdp.status);
    uint32_t sn[8];
    for (int i = 0; i < 8; i++) sn[i] = sg.sn.reg[i];
    mc_entries(f, sn, 4, 8);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: model CART [options] (the top of test/sg/model.c)\n");
        return 2;
    }
    uint32_t size;
    uint8_t *b = load(argv[1], &size);
    uint8_t *cart = b;
    if ((size & 0x3FFF) == 512) cart += 512, size -= 512;       // a copier's header
    if (!size || size > SG_ROM_MAX) {
        fprintf(stderr, "model: %s: %u bytes isn't a cartridge\n", argv[1], size);
        return 2;
    }
    memcpy(rom48, cart, size);
    const uint32_t crc = crc32_of(cart, size);
    const sg_cart_t kind = sg_cart_for(rom48, size, crc);
    free(b);
    uint32_t frames = 600, pixevery = 0;
    const char *script_path = NULL, *dump_path = NULL, *pix_path = NULL, *trace_path = NULL, *lists_path = NULL,
               *taps_path = NULL, *stats_path = NULL, *cpix_path = NULL;
    bool sc = false, quiet = false, turns = false;
    for (int i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "-sc")) sc = true;
        else if (!strcmp(a, "-quiet")) quiet = true;
        else if (!strcmp(a, "-turns")) turns = true;
        else if (!v) { fprintf(stderr, "model: %s needs a value\n", a); return 2; }
        else if (!strcmp(a, "-frames")) frames = (uint32_t)strtoul(v, NULL, 0), i++;
        else if (!strcmp(a, "-script")) script_path = v, i++;
        else if (!strcmp(a, "-dump")) dump_path = v, i++;
        else if (!strcmp(a, "-pix")) pix_path = v, i++;
        else if (!strcmp(a, "-pixevery")) pixevery = (uint32_t)strtoul(v, NULL, 0), i++;
        else if (!strcmp(a, "-pixlag")) pixlag = atoi(v) & 3, i++;
        else if (!strcmp(a, "-at")) at = atoi(v), i++;
        else if (!strcmp(a, "-trace")) trace_path = v, i++;
        else if (!strcmp(a, "-tfrom")) tfrom = (uint32_t)strtoul(v, NULL, 0), i++;
        else if (!strcmp(a, "-tto")) tto = (uint32_t)strtoul(v, NULL, 0), i++;
        else if (!strcmp(a, "-lists")) lists_path = v, i++;
        else if (!strcmp(a, "-taps")) taps_path = v, i++;
        else if (!strcmp(a, "-stats")) stats_path = v, i++;
        else if (!strcmp(a, "-cpix")) cpix_path = v, i++;
        else { fprintf(stderr, "model: what is %s?\n", a); return 2; }
    }
    mc_script_t script;
    if (mc_script_load(script_path, &script) != 0) {
        perror(script_path);
        return 2;
    }
    FILE *dump = dump_path ? fopen(dump_path, "wb") : NULL;
    FILE *pix = pix_path ? fopen(pix_path, "wb") : NULL;
    FILE *lists = lists_path ? fopen(lists_path, "wb") : NULL;
    tapsf = taps_path ? fopen(taps_path, "w") : NULL;
    FILE *cpix = cpix_path ? fopen(cpix_path, "wb") : NULL;
    trace = trace_path ? fopen(trace_path, "w") : NULL;
    if (!tto) tto = frames + 1;
    if ((dump_path && !dump) || (pix_path && !pix) || (trace_path && !trace) || (lists_path && !lists) ||
        (taps_path && !tapsf) || (cpix_path && !cpix)) {
        perror("model");
        return 2;
    }

    sg_power(rom48, size, kind, sc);
    static mirror_t mirror;
    static uint8_t list[MIRROR_LIST_MAX];
    mirror_reset(&mirror);
    mirror.start_t = 660;
    mirror.sprite_turns = turns;
    uint32_t max_list = 0, behind = 0, bytes = 0, most_bytes = 0;

    // A frame's lines from its start (line 244, the VBLANK): line 244 + i at
    // pixel 37, as MAME times them. Its screen's times are whole
    // attoseconds: a pixel of the 5,369,317 Hz clock (clock() / 2, an
    // integer) is 186,243,427,236, a line 342 of them and a frame 89,604,
    // and a Z80 cycle (3,579,545 Hz) is 279,365,114,840. So MAME's frame is
    // 59,736.0056 cycles, not 59,736, and its frames run a cycle later every
    // 180 or so. Its scheduler runs the Z80 the whole cycles before a
    // timer's moment. The model follows those times exactly (frame_done,
    // the lines and F), so a long run stays with MAME's; the plugin keeps
    // the console's 59,736 (sg.h).
    typedef unsigned __int128 u128;
    const u128 PIX = 186243427236u, FRAME = PIX * 342 * 262, LINE = FRAME / 262, CYCLE = 279365114840u;
    for (frame_no = 1; frame_no <= frames; frame_no++) {
        const u128 start = (u128)(frame_no - 1) * FRAME;
        sg.next_vbl = (uint64_t)((start + 251 * LINE + 37 * PIX) / CYCLE);   // line 233's pixel 37: F
        for (int i = 0; i < 262; i++) {
            sg_run_to((uint64_t)((start + (u128)i * LINE + 37 * PIX) / CYCLE));
            draw_line((244 + i) % 262);
            if (i == at && lists) {    // the plugin's list for this frame, the machine's sound now and the mirror
                uint8_t psg[AY2SN_OUT_MAX];
                const int np = sg_sound(psg);
                psg_stats();
                const size_t len = mirror_frame(&mirror, &sg.vdp, psg, np, list);
                mc_list(lists, mc_frame_ms(frame_no, SG_FRAME, 3579545), list, len, MC_LIST_CONTROLLER2);
                if (mirror.cost > max_list) max_list = mirror.cost;
                bytes += mirror.bytes;
                if (mirror.bytes > most_bytes) most_bytes = mirror.bytes;
                behind += mirror.backlog != 0;
                sprite_stats(&sg.vdp, &mirror);
                console_take(&mirror, &sg.vdp);
                if (cpix && pixevery && frame_no % pixevery == 0) console_picture(cpix, &mirror);
            }
            if (i == 251 && lists) console_check();
        }
        sg_run_to((uint64_t)((start + FRAME) / CYCLE));   // frame_done
        memmove(finished[1], finished[0], 2 * sizeof finished[0]);
        memcpy(finished[0], drawing, sizeof finished[0]);
        memcpy(shown, finished[pixlag], sizeof shown);
        if (trace) fprintf(trace, "-- frame %u\n", frame_no);
        if (pix && pixevery && frame_no % pixevery == 0) mc_pix(pix, frame_no, SCR_W, SCR_H, &shown[0][0]);
        if (dump) dump_record(dump);
        for (int i = 0; i < script.n; i++)
            if (script.ev[i].frame == frame_no) event(script.ev[i].name, script.ev[i].value);
    }
    if (!quiet)
        printf("model: %s, %u bytes, CRC %08x: %u frames, %u F\n", sg_cart_name(kind), size, crc, frames, sg.frames);
    if (lists && !quiet) {
        printf("model: lists: longest %u T, %u frames with a backlog, at most %u bytes behind\n", max_list, behind,
               mirror.max_backlog);
        printf("model: lists: %.0f bytes of video RAM each on average, %u at most\n", (double)bytes / frames, most_bytes);
        printf("model: the console's picture a TV frame later: %u exact, %u whole (changed while the machine drew it), %u mixed, %u behind, "
               "of %u; the longest behind %u frames (to frame %u); runs of 1, 2, .. 8+: %u %u %u %u %u %u %u %u; all video RAM "
               "sent in %u lists\n",
               con_exact, con_whole, con_mixed, con_behind, con_exact + con_whole + con_mixed + con_behind, con_worst, con_worst_at, con_hist[0],
               con_hist[1], con_hist[2], con_hist[3], con_hist[4], con_hist[5], con_hist[6], con_hist[7], con_state);
        printf("model: sound: %u writes, %u in a frame at most, %u changes, %u of them written over before the frame's end "
               "(in %u frames); volumes changed %u times in a frame at most; the noise register written %u times, %u again in "
               "one frame\n",
               psg_writes, psg_frame_most, psg_changes, psg_lost, psg_lost_frames, vol_most, noise_again, noise_same_frame);
        printf("model: sprites: %u frames with more than 4 on a line (%d at most, frame %u); a sprite with a colour "
               "left out in %u by the machine (the game reorders its table in %u of those), in %u on the console\n",
               crowded, worst_on_line, worst_line, losing, reordered, closing);
        printf("model: sprites: a sprite left out %u frames in a row at most by the machine (to frame %u, %u times 2 or "
               "more), %u on the console (to frame %u, %u times 2 or more); turns %s, %u lists turned\n",
               worst_mrun, worst_mframe, long_mruns, worst_run, worst_frame, long_runs, turns ? "on" : "off",
               mirror.turned);
    }
    if (stats_path) {
        FILE *f = fopen(stats_path, "w");
        if (f) {
            fprintf(f, "%s %u %08x frames %u max_list %u behind %u bytes_avg %.1f bytes_max %u con_exact %u con_whole %u con_mixed %u con_behind %u con_state %u "
                       "con_worst %u con_worst_at %u con_on %u psg %u psg_most %u changes %u lost %u lost_frames %u vol_most %u "
                       "noise %u noise_again %u crowded %u online %d losing %u mrun %u reordered %u\n",
                    sg_cart_name(kind)[0] == 'R' && kind == SG_CART_ROM ? "plain" : "ram", size, crc, frames, max_list, behind,
                    (double)bytes / frames, most_bytes, con_exact, con_whole, con_mixed, con_behind, con_state, con_worst, con_worst_at, con_on, psg_writes,
                    psg_frame_most, psg_changes, psg_lost, psg_lost_frames, vol_most, noise_again, noise_same_frame, crowded,
                    worst_on_line, losing, worst_mrun, reordered);
            fclose(f);
        }
    }
    if (dump) fclose(dump);
    if (pix) fclose(pix);
    if (trace) fclose(trace);
    if (lists) fclose(lists);
    if (tapsf) fclose(tapsf);
    if (cpix) fclose(cpix);
    mc_script_free(&script);
    return 0;
}
