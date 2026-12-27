// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// lists.h -- each TV frame's list for the console: the machine's video chip
// (lib/tms9918's mirror) and its sound chip (lib/ay2sn). The plugin and the
// armcount bench (test/bench.c) make their lists here.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "tms9918/mirror.h"

// the console's video chip as the lists leave it (the mirror's copy)
const mirror_t *lists_mirror(void);

void lists_init(void);
// The next list into list (MIRROR_LIST_MAX): its length. running false: the
// plugin's own screen (a message), quiet. sprite_turns: the player's switch
// (mirror.h).
size_t lists_make(uint8_t *list, bool running, bool sprite_turns);
