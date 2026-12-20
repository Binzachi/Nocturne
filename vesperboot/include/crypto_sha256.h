#ifndef NOCTURNE_CRYPTO_SHA256_H
#define NOCTURNE_CRYPTO_SHA256_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint32_t state[8];
    uint64_t bit_count;
    uint8_t block[64];
    size_t block_used;
} VbSha256Context;

void vb_sha256_init(VbSha256Context *context);
void vb_sha256_update(VbSha256Context *context, const void *data, size_t length);
void vb_sha256_final(VbSha256Context *context, uint8_t output[32]);

#endif
