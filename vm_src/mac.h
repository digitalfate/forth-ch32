// mac.h - Chaskey-12, a message authentication code for 32-bit chips, ISO/IEC 29192-6.
// See https://eprint.iacr.org/2015/1182. Only for messages of one block, 16 bytes
#ifndef MAC_H
#define MAC_H

#include <stdint.h>

// v: the message, after it the code. Words are little-endian
void mac(const uint32_t *key, uint32_t *v);

#endif /* MAC_H */
