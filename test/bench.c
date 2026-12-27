// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// bench.c -- the plugin's work for each list (src/main.c's loop), for
// tools/armcount: test/bench.sh builds and counts it. The game and the
// input script come in bench_data: "SGB1", the ROM's size, the script's,
// the SC-3000 flag, the ROM, the script.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "benchclock.h"
#include "lists.h"
#include "sg.h"

uint8_t bench_data[16 + SG_ROM_MAX + 0x4000];

static uint8_t rom48[SG_ROM_MAX];
static uint8_t list[MIRROR_LIST_MAX];
static uint32_t frame, turns;

typedef struct {
    uint32_t frame;
    uint8_t port;
    uint32_t v;
} ev_t;
static ev_t evs[512];
static int nev;
static unsigned held[3];

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static uint32_t crc32_of(const uint8_t *p, uint32_t n) {
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

static void script(const char *s, uint32_t n) {
    static const char *const PORTS[3] = {":ctrl1:mspad:JOYPAD", ":ctrl2:mspad:JOYPAD", ":NMI"};
    static char line[96];
    for (uint32_t i = 0; i < n && nev < 512;) {
        uint32_t k = 0;
        while (i < n && s[i] != '\n' && k < sizeof line - 1) line[k++] = s[i++];
        line[k] = 0;
        i++;
        unsigned f, v;
        char name[32];
        if (line[0] == '#' || sscanf(line, "%u %31s %x", &f, name, &v) != 3) continue;
        for (int p = 0; p < 3; p++)
            if (!strcmp(name, PORTS[p])) evs[nev++] = (ev_t){f, (uint8_t)p, v};
    }
}

static void bench_list(void) {
    frame++;
    for (int i = 0; i < nev; i++)       // (MAME's frame n's events are read in frame n + 1)
        if (evs[i].frame + 1 == frame) held[evs[i].port] = evs[i].v;
    for (int n = 0; n < 2; n++) sg.pad[n] = (uint8_t)~held[n];
    sg_pause(held[2]);
    sg_frame();
    lists_make(list, true, turns);
}

#ifdef BENCH_HOST
#include <stdlib.h>
void bench_mark(void) {
    static uint32_t lists, limit, t0;
    if (!limit) {
        const char *n = getenv("BENCH_LISTS");
        limit = n && atoi(n) > 0 ? (uint32_t)atoi(n) : 600;
        t0 = bench_us();
    }
    if (++lists >= limit) {
        printf("%u lists in %u ms on this computer\n", (unsigned)lists, (unsigned)((bench_us() - t0) / 1000));
        exit(0);
    }
}
#else
void __attribute__((noinline)) bench_mark(void) { __asm volatile("" ::: "memory"); }
#endif

int main(void) {
    bench_load(bench_data, sizeof bench_data);
    if (memcmp(bench_data, "SGB1", 4)) return 1;
    const uint32_t size = le32(bench_data + 4), slen = le32(bench_data + 8), flags = le32(bench_data + 12);
    memcpy(rom48, bench_data + 16, size);
    script((const char *)bench_data + 16 + size, slen);
    turns = flags >> 1 & 1;
    sg_power(rom48, size, sg_cart_for(rom48, size, crc32_of(rom48, size)), flags & 1);
    lists_init();
    for (;;) {
        bench_list();
        bench_mark();
    }
}

#ifndef BENCH_HOST
extern uint32_t __stack_top;
void __attribute__((naked, noreturn)) _start(void) {
    __asm volatile("ldr sp, =__stack_top\n bl main\n b .");
}
void *_sbrk(int n) {
    (void)n;
    return (void *)-1;
}
#endif
