// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// keys.h -- a USB keyboard as the SC-3000's: a key by its HID usage, as a
// place in sg.keys (rows 0-7, port A's bits) or sg.keysb (port B's). The
// matrix is MAME's (src/devices/bus/sg1000_exp/sk1100.cpp). A key is the
// SC-3000's key with the same character on a US keyboard, unshifted.
#pragma once
#include <stdint.h>

#include "sg.h"

#define KEYS_RESET 0x45                 // F12: the SC-3000's RESET key, its NMI

// row << 4 | bit, with 0x80 for port B; 0xFF for a key it doesn't have
static inline uint8_t keys_place(uint8_t usage) {
    static const uint8_t LETTERS[26] = {    // a .. z
        0x02, 0x43, 0x23, 0x22, 0x21, 0x32, 0x42, 0x52, 0x07, 0x62, 0x06, 0x16, 0x63,
        0x53, 0x17, 0x27, 0x01, 0x31, 0x12, 0x41, 0x61, 0x33, 0x11, 0x13, 0x51, 0x03};
    static const uint8_t DIGITS[10] = {0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x80, 0x90, 0xA0};    // 1 .. 9, 0
    if (usage >= 0x04 && usage <= 0x1D) return LETTERS[usage - 0x04];
    if (usage >= 0x1E && usage <= 0x27) return DIGITS[usage - 0x1E];
    switch (usage) {
    case 0x28: case 0x58: return 0x56;  // Enter: CR
    case 0x29: return 0xE0;             // Escape: BREAK
    case 0x2A: case 0x4C: return 0x34;  // Backspace, Delete: INS/DEL
    case 0x2B: return 0xD3;             // Tab: FUNC
    case 0x2C: return 0x14;             // Space
    case 0x2D: return 0xB0;             // -
    case 0x2E: return 0xC0;             // =: ^
    case 0x2F: return 0x47;             // [
    case 0x30: return 0x46;             // ]
    case 0x31: return 0xD0;             // \: yen
    case 0x33: return 0x26;             // ;
    case 0x34: return 0x36;             // ': the colon
    case 0x35: return 0x37;             // `: @
    case 0x36: return 0x05;             // ,
    case 0x37: return 0x15;             // .
    case 0x38: return 0x25;             // /
    case 0x3A: return 0x04;             // F1: ENG DIER'S
    case 0x3B: return 0x35;             // F2: pi
    case 0x4A: return 0x24;             // Home: HOME/CLR
    case 0x4F: return 0x65;             // right
    case 0x50: return 0x55;             // left
    case 0x51: return 0x45;             // down
    case 0x52: return 0x66;             // up
    case 0xE0: case 0xE4: return 0xE2;  // Ctrl
    case 0xE1: case 0xE5: return 0xE3;  // Shift
    case 0xE2: case 0xE6: return 0xE1;  // Alt: GRAPH
    default: return 0xFF;
    }
}

static inline void keys_set(uint8_t usage, bool down) {
    const uint8_t p = keys_place(usage);
    if (p == 0xFF) return;
    uint8_t *row = p & 0x80 ? &sg.keysb[p >> 4 & 7] : &sg.keys[p >> 4 & 7];
    const uint8_t bit = (uint8_t)(1 << (p & 7));
    *row = (uint8_t)(down ? *row & ~bit : *row | bit);
}
