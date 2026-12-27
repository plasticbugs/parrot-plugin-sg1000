// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// SG-1000: Sega SG-1000 games on the ColecoVision, drawn by the console's
// own video chip.
//
// The machine is sg.c: MAME 0.288's SG-1000 (and SC-3000) on the kit's
// lib/z80. Its video chip is the console's chip, so nothing is drawn here:
// lib/tms9918's mirror copies the machine's video RAM and registers to the
// console's, a frame kernel list a TV frame, and the console draws them,
// sprites and all (references/porting.md, "Machines with the console's
// chips"). The sound chip is the console's too: what the game last wrote
// to it goes out once a frame (lib/ay2sn).
//
//   core 1  the SDK's: it serves the frame kernel, which runs one list a
//           TV frame and reports both controllers (CONTROLLER2)
//   core 0  this loop: a frame of the machine for each frame the console
//           starts, then its list
//
// Sprites: the console's video chip draws 4 sprites on a line, as the
// machine's did, so games look as they did on an SG-1000. With the
// mirror's sprite turns on (lib/tms9918, "More than 4 sprites on a line"),
// the ones a crowded line leaves out take turns with the others. Off at
// first; both fire buttons and # held for a second switch them, as in
// virtualSGM, and /SG-1000/SG1000.SAV keeps the choice.
//
// Files: the game is the file the menu opened the plugin with, a .sg, a .sc
// (an SC-3000's cartridge: it gets that machine and its keyboard) or a zip
// with one in it. All of it stays in SRAM. An SG-1000 has no BIOS.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#include "cvdiag.h"             // a crash becomes a note on the menu's bottom line
#include "cvframes.h"
#include "cvinput.h"
#include "cvplayers.h"
#include "cvsd.h"
#include "cvusb.h"
#include "gbkernel.h"           // made by the build: the frame kernel
#include "handoff.h"
#include "swzip.h"

#include "keys.h"
#include "lists.h"
#include "screen.h"
#include "sg.h"

#define NAME "SG-1000"
#define HOME "/SG-1000"

static uint8_t rom48[SG_ROM_MAX];
static uint8_t file[SG_ROM_MAX + 0x400];   // the game's file as read: a ROM (and a copier's header), or a zip
static uint8_t list[MIRROR_LIST_MAX];
static size_t list_len;
static fs_t fs;                         // (static: the file system's structures are big)
static uint8_t sector[512];

// ---- the settings file -------------------------------------------------------------------
// /SG-1000/SG1000.SAV, 512 bytes: SET_MAGIC, then the sprite turns (1 on, 0
// off). Read at the start; written a second after the player changes it,
// and on the way back to the menu if that write hasn't happened yet.
#define SET_FILE  "SG1000.SAV"
#define SET_MAGIC "SG1000_1"
static fs_file_t set_f;
static bool set_ok, set_dirty, sprite_turns;
static uint32_t set_changed;            // the frame it changed at

static void settings_write(void) {
    if (!set_ok || !set_dirty) return;
    memset(sector, 0, sizeof sector);
    memcpy(sector, SET_MAGIC, 8);
    sector[8] = sprite_turns;
    if (fs_open(&fs, &set_f) == FS_OK) fs_write_sec(&fs, 0, sector);
    set_dirty = false;
}

static void settings_start(void) {      // found, or made with the folder; its contents if they are ours
    static const uint16_t HOME16[] = {'S', 'G', '-', '1', '0', '0', '0'};
    uint16_t name[16];
    int n = 0;
    for (; SET_FILE[n]; n++) name[n] = (uint8_t)SET_FILE[n];
    fs_file_t dir;
    bool made;
    if (fs_mkdir(&fs, "/", HOME16, 7, &dir, &made) != FS_OK || fs_create(&fs, HOME, name, n, 512, &set_f, &made) != FS_OK ||
        fs_open(&fs, &set_f) != FS_OK)
        return;
    set_ok = true;
    if (!made && cvsd_read(fs_lba(&fs, 0), sector) && !memcmp(sector, SET_MAGIC, 8)) {
        sprite_turns = sector[8] == 1;
    } else {                                    // new, or not ours: the defaults, written now
        set_dirty = true;
        settings_write();
    }
}

// ---- the note --------------------------------------------------------------------------
static char game_name[16];              // the game's name for the note: the file's, without its extension

static void note(const char *fmt, ...) {
    static char s[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    s[32] = 0;
    cvf_note(s);
}

static void set_game_name(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *n = slash ? slash + 1 : path;
    size_t len = strlen(n);
    const char *dot = strrchr(n, '.');
    if (dot && dot != n) len = (size_t)(dot - n);
    for (size_t i = 1; i + 1 < len; i++)        // "Flicky (Japan)": Flicky
        if (n[i] == ' ' && (n[i + 1] == '(' || n[i + 1] == '[')) {
            len = i;
            break;
        }
    if (len > sizeof game_name - 1) len = sizeof game_name - 1;
    memcpy(game_name, n, len);
    game_name[len] = 0;
}

// ---- the plugin's own screen ----------------------------------------------------------------
static void draw_message(const char *line1, const char *line2) {
    scr_clear();
    scr_text(1, 2, 36, NAME, false);
    scr_text(4, 2, 36, line1, false);
    scr_text(5, 2, 36, line2, false);
    scr_show(&sg.vdp);
}

// ---- the game --------------------------------------------------------------------------------
static bool ext_is(const char *name, const char *ext) {    // ext in lower case, with its dot
    const char *dot = strrchr(name, '.');
    if (!dot || strlen(dot) != strlen(ext)) return false;
    for (; *ext; dot++, ext++)
        if ((*dot >= 'A' && *dot <= 'Z' ? *dot | 0x20 : *dot) != *ext) return false;
    return true;
}

static uint32_t crc32_of(const uint8_t *p, uint32_t n) {
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

// The name of zip entry i, from the central directory (swzip gives the
// entry's bytes but not its name), as the same i counts: "" if it can't be
// had, or is too long to matter.
static void zip_name(const uint8_t *z, uint32_t n, int i, char *out, uint32_t max) {
    out[0] = 0;
    if (n < 22) return;
    uint32_t end = n - 22;                      // the end record: the last 22 bytes, or before a comment
    while (memcmp(z + end, "PK\5\6", 4))
        if (!end--) return;
    uint32_t at = z[end + 16] | (uint32_t)z[end + 17] << 8 | (uint32_t)z[end + 18] << 16 | (uint32_t)z[end + 19] << 24;
    for (;; i--) {
        if (at > n || n - at < 46 || memcmp(z + at, "PK\1\2", 4)) return;
        const uint32_t name = z[at + 28] | z[at + 29] << 8, more = (z[at + 30] | z[at + 31] << 8) + (z[at + 32] | z[at + 33] << 8);
        if (i == 0) {
            if (name > n - at - 46 || name >= max) return;
            memcpy(out, z + at + 46, name);
            out[name] = 0;
            return;
        }
        at += 46 + name + more;
    }
}

// A ROM of size bytes at p (in file[]), called name, into rom48 and the
// machine. NULL, or what is wrong with it.
static const char *start_rom(const uint8_t *p, uint32_t size, bool sc) {
    if ((size & 0x3FFF) == 512) p += 512, size -= 512;     // a copier's header, as MAME skips it
    if (!size) return "The file is empty.";
    if (size > SG_ROM_MAX) return "It's bigger than 48K, a cartridge's most.";
    if (p != rom48) memmove(rom48, p, size);
    const sg_cart_t cart = sg_cart_for(rom48, size, crc32_of(rom48, size));
    if (cart == SG_CART_BASIC3 || cart == SG_CART_MUSIC) sc = true;     // these need the keyboard
    sg_power(rom48, size, cart, sc);
    return NULL;
}

// The file the menu opened the plugin with. NULL when its game is ready to
// run, or what went wrong.
static const char *load_game(const cvl_t *launch) {
    fs_file_t f;
    if (cvsd_open_launched(&fs, launch, true, &f) != FS_OK) return "The card didn't read it.";
    const uint32_t size = (uint32_t)f.size;
    if (f.size > sizeof file) return "It's bigger than 48K, a cartridge's most.";
    for (uint32_t k = 0; k * 512 < size; k++) {
        cvf_task(time_us_32());
        const uint32_t lba = fs_lba(&fs, k);
        if (!lba || !cvsd_read(lba, sector)) return "The card didn't read it.";
        const uint32_t n = size - k * 512 < 512 ? size - k * 512 : 512;
        memcpy(file + k * 512, sector, n);
    }
    if (size < 4 || memcmp(file, "PK\3\4", 4)) return start_rom(file, size, ext_is(launch->path, ".sc"));
    // a zip: its first .sg or .sc, or with neither its first .bin
    swzip_entry_t e;
    char name[128];
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; swzip_entry(file, size, i, &e); i++) {
            zip_name(file, size, i, name, sizeof name);
            const bool sc = ext_is(name, ".sc");
            if (pass ? !ext_is(name, ".bin") : !sc && !ext_is(name, ".sg")) continue;
            if (!e.data || !e.usize || e.usize > sizeof rom48) return "Its game isn't 1 to 48K.";
            if (!swzip_read(&e, rom48)) return "The zip is damaged.";
            return start_rom(rom48, e.usize, sc);
        }
    return "There's no .sg or .sc file in the zip.";
}

// ---- the controllers -------------------------------------------------------------------------
// The console's: the stick, the left fire button (button 1), the right one
// (button 2) and # (Pause). A USB pad's: the d-pad or left stick, the
// bottom face button (1), the right one (2) and plus (Pause). Pad 1 is
// player 1 and pad 2 player 2; Select and R, Select and L change that
// (cvplayers.h). Both work at once.
//
// Both fire buttons and # held for a second (on a pad, the bottom, right and
// left face buttons) switch the sprite turns, as in virtualSGM. While both
// fire buttons are held the keypad is the cart's: # doesn't pause, and *
// is on the way back to the menu.
static cvplayers_t players;
static int combo_held;

static void turns_combo(bool on) {
    if (!on) {
        combo_held = 0;
        return;
    }
    if (combo_held < 0 || ++combo_held < 60) return;
    combo_held = -1;                        // until it's let go
    sprite_turns = !sprite_turns;
    set_dirty = true;
    set_changed = cvf_frames();
}

static bool key_pause;                      // F12 on a keyboard, held

static void controls(void) {
    uint8_t joy[2], fire[2], key[2];
    cvf_input(&joy[0], &fire[0], &key[0]);  // as the console read them at this frame's start: low is pressed
    cvf_input2(&joy[1], &fire[1], &key[1]);
    bool pause = key_pause, combo = false;
    for (int n = 0; n < 2; n++) {
        const uint8_t j = joy[n], f = fire[n];
        // up, right, down, left -> up, down, left, right, buttons 1 and 2
        sg.pad[n] = (uint8_t)(0xC0 | (j & 1) | (j >> 1 & 2) | (j >> 1 & 4) | (j << 2 & 8) | (f & 3) << 4);
        if (cvin_decode_key(key[n]) == CVIN_HASH) {
            if (f & 3) pause = true;
            else combo = true;
        }
    }
    for (int n = 0; n < CVUSB_PAD_MAX; n++) {
        gamepad_t g;
        if (!cvusb_pad(n, &g)) continue;
        const int c = cvplayers_pad(&players, n, &g);
        const uint32_t b = g.buttons, d = cvusb_pad_dirs(&g);
        uint8_t down = 0;
        if (d & GP_UP) down |= 0x01;
        if (d & GP_DOWN) down |= 0x02;
        if (d & GP_LEFT) down |= 0x04;
        if (d & GP_RIGHT) down |= 0x08;
        if (b & GP_SOUTH) down |= 0x10;
        if (b & GP_EAST) down |= 0x20;
        sg.pad[c] &= (uint8_t)~down;
        if ((b & GP_PLUS) && !(b & GP_MINUS)) pause = true;
        if ((b & GP_SOUTH) && (b & GP_EAST) && (b & GP_WEST)) combo = true;
    }
    sg_pause(pause);
    turns_combo(combo);
}

// The keyboard, on an SC-3000. A key pressed and let go within a frame is
// held for that frame: its release waits for the next.
static void keyboard(void) {
    static cvkey_t held;
    static bool waiting;
    uint8_t now[8];
    int n = 0;
    for (;;) {
        cvkey_t k;
        if (waiting) k = held;
        else if (!cvusb_key(&k)) return;
        waiting = false;
        if (k.down) {
            if (n < 8) now[n++] = k.usage;
        } else {
            for (int i = 0; i < n; i++)
                if (now[i] == k.usage) waiting = true;
            if (waiting) {
                held = k;
                return;
            }
        }
        if (k.usage == KEYS_RESET) key_pause = k.down;
        else keys_set(k.usage, k.down);
    }
}

// ---- the note while a game runs ---------------------------------------------------------------
static uint32_t run_lists, late_base, slow_us, slow_window;

static void leave_run_note(void) {
    // lists the console ran twice: frames it started, less the lists made (one may be waiting)
    const uint32_t started = cvf_frames() - late_base;
    const uint32_t late = started > run_lists + 1 ? started - run_lists - 1 : 0;
    note("%.12s %luL %lu.%lums%s", game_name, (unsigned long)late, (unsigned long)(slow_us / 1000),
         (unsigned long)(slow_us / 100 % 10), sprite_turns ? " turns" : "");
}

// ---- the start, and the loop ------------------------------------------------------------------
int main(void) {
    static const cvf_config_t cfg = {gbkernel_bin, GBKERNEL_BIN_LEN, handoff_bin, HANDOFF_BIN_LEN};
    cvf_start(&cfg);
    cvd_start();
    note(NAME);
    tms_reset(&sg.vdp);
    lists_init();
    scr_start(&sg.vdp);
    cvusb_start();

    const cvl_t *launch = cvf_launch();
    const char *err;
    if (launch && launch->path[0]) {
        set_game_name(launch->path);
        err = load_game(launch);        // (the machine powers on when it's all right)
        cvf_task(time_us_32());
    } else {
        err = "Pick a game: a .sg, .sc or .zip file.";
    }
    const bool running = !err;
    if (running) {
        settings_start();
        cvf_on_exit(settings_write);
        cvf_task(time_us_32());
        note("%.12s", game_name);
    } else {
        draw_message(err, "Press RESET for the menu.");
        if (game_name[0]) note(NAME ": can't play %s", game_name);     // (cut at 32)
        else note(NAME ": open a game");
    }

    bool pending = false;
    uint32_t seen = cvf_frames();
    late_base = seen;
    for (;;) {
        cvf_task(time_us_32());
        cvusb_task();
        // never drop a list: the mirror already counts on it
        if (pending && cvf_publish(list, list_len)) pending = false;
        if (pending || cvf_frames() == seen) continue;
        seen = cvf_frames();                // a TV frame has started: the list for the next
        if (running) {
            const uint32_t t0 = time_us_32();
            if (sg.sc3000) keyboard();
            controls();
            if (set_dirty && cvf_frames() - set_changed > 60) settings_write();
            // the machine's frames for this list: 1, the console's TV being an
            // NTSC one (a PAL one would need 2 now and then)
            const int frames = 1;
            for (int i = 0; i < frames; i++) sg_frame();
            list_len = lists_make(list, true, sprite_turns);
            const uint32_t us = time_us_32() - t0;
            if (us > slow_window) slow_window = us;
            if (++run_lists % 60 == 0) {    // the note once a second: the slowest frame of the second
                slow_us = slow_window;
                slow_window = 0;
                leave_run_note();
            }
        } else {
            list_len = lists_make(list, false, false);
        }
        pending = !cvf_publish(list, list_len);
    }
}
