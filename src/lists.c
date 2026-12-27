// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// lists.c -- lists.h.
#include "lists.h"

#include "sg.h"

static mirror_t mirror;

const mirror_t *lists_mirror(void) { return &mirror; }

void lists_init(void) {
    mirror_reset(&mirror);
    mirror.start_t = 660;           // the kernel reads controller 2 first (CONTROLLER2)
}

size_t lists_make(uint8_t *list, bool running, bool sprite_turns) {
    static const uint8_t SILENCE[4] = {0x9F, 0xBF, 0xDF, 0xFF};
    mirror.sprite_turns = running && sprite_turns;
    if (!running) return mirror_frame(&mirror, &sg.vdp, SILENCE, sizeof SILENCE, list);
    uint8_t psg[AY2SN_OUT_MAX];
    const int n = sg_sound(psg);
    return mirror_frame(&mirror, &sg.vdp, psg, n, list);
}
