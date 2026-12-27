// SPDX-License-Identifier: MIT
// crc.h -- CRC-32 (the zip files' and MAME's)
#pragma once
#include <stdint.h>
static inline uint32_t crc32_of(const uint8_t *p, uint32_t n) {
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}
