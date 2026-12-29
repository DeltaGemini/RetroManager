/* SHA-256, to check a downloaded update is the file the server meant before it replaces the app. */
#ifndef RM_SHA256_H
#define RM_SHA256_H
#include <stddef.h>
#include <stdint.h>

typedef struct { uint32_t h[8]; uint64_t len; unsigned char buf[64]; size_t n; } Sha256;

void sha256_init(Sha256 *s);
void sha256_add(Sha256 *s, const void *data, size_t len);
void sha256_hex(Sha256 *s, char out[65]);   /* lower-case hex; ends the hash */

#endif
