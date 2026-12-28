// mac.c - see mac.h
#include "mac.h"

#define ROUNDS              12
#define ROTL(x, n)          ((x) << (n) | (x) >> (32 - (n)))

// The key times two in the field of 128 bits
static uint32_t twice(const uint32_t *key, int i) {

    if (i) return key[i] << 1 | key[i - 1] >> 31;

    return key[0] << 1 ^ (key[3] >> 31 ? 0x87 : 0);
}

void mac(const uint32_t *key, uint32_t *v) {
    int i;

    for (i = 0; i < 4; i++) v[i] ^= key[i] ^ twice(key, i);
    for (i = 0; i < ROUNDS; i++) {
        v[0] += v[1];
        v[1] = ROTL(v[1], 5) ^ v[0];
        v[0] = ROTL(v[0], 16);
        v[2] += v[3];
        v[3] = ROTL(v[3], 8) ^ v[2];
        v[0] += v[3];
        v[3] = ROTL(v[3], 13) ^ v[0];
        v[2] += v[1];
        v[1] = ROTL(v[1], 7) ^ v[2];
        v[2] = ROTL(v[2], 16);
    }
    for (i = 0; i < 4; i++) v[i] ^= twice(key, i);
}
