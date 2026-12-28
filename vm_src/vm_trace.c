#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#include "vm.h"
#include "fs_boot.h"
#include "fs_dict.h"

#define ALIAS(id, name, func)
#define PRIM(id, name, func) [id] = name,

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
const char * const prims[] = {
    [0x00 ... 0x7F] = "???",
#include "prims_def.h"
};
#pragma GCC diagnostic pop

extern uint32_t	*SP;
extern uint32_t	*RP;
extern uint32_t	*UP;

static void print_sp(int x) {
    int i, v;

    printf("SP: ");
    for (i = 0; i < x; i++) {
        v = *(SP_BASE + i);
        printf("%s%X ", (v < 0) ? "-" : "", abs(v));
    }
}

static void print_rp(int x) {
    int i, v;

    printf("RP: ");
    for (i = 0; i < x; i++) {
        v = *(RP_BASE - i);
        printf("%s%X ", (v < 0) ? "-" : "", abs(v));
    }
}

void trace(uint16_t token, int ip) {
    fs_word_entry_t word;
    static uint8_t head = 2;
    
    if (head >>= 1) printf("   token ip       next\n-------- -----    --------\n");

    if ((token - 32u) < 96u) {
        printf(ip < 0 ? "%-8s" : "%8s", prims[token]);
    } else {
        fs_dict_find(token, NULL, 0, &word);
        printf(ip < 0 ? "%-8.*s" : "%8.*s", (int)word.name_len, word.name);
    }
    if (ip < 0) {
        printf("  ");
        print_sp(((size_t)SP - (size_t)SP_BASE) / sizeof(uint32_t));
        print_rp((((int64_t)(size_t)RP - (size_t)RP_BASE) * -1) / sizeof(uint32_t));
        printf("\n");
    } else {
        printf(":0x%-3x -> ", ip);
    }

}



