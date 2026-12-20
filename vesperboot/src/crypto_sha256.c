#include "crypto_sha256.h"

static const uint32_t round_constants[64] = {
    0x428a2f98U,0x71374491U,0xb5c0fbcfU,0xe9b5dba5U,0x3956c25bU,0x59f111f1U,0x923f82a4U,0xab1c5ed5U,
    0xd807aa98U,0x12835b01U,0x243185beU,0x550c7dc3U,0x72be5d74U,0x80deb1feU,0x9bdc06a7U,0xc19bf174U,
    0xe49b69c1U,0xefbe4786U,0x0fc19dc6U,0x240ca1ccU,0x2de92c6fU,0x4a7484aaU,0x5cb0a9dcU,0x76f988daU,
    0x983e5152U,0xa831c66dU,0xb00327c8U,0xbf597fc7U,0xc6e00bf3U,0xd5a79147U,0x06ca6351U,0x14292967U,
    0x27b70a85U,0x2e1b2138U,0x4d2c6dfcU,0x53380d13U,0x650a7354U,0x766a0abbU,0x81c2c92eU,0x92722c85U,
    0xa2bfe8a1U,0xa81a664bU,0xc24b8b70U,0xc76c51a3U,0xd192e819U,0xd6990624U,0xf40e3585U,0x106aa070U,
    0x19a4c116U,0x1e376c08U,0x2748774cU,0x34b0bcb5U,0x391c0cb3U,0x4ed8aa4aU,0x5b9cca4fU,0x682e6ff3U,
    0x748f82eeU,0x78a5636fU,0x84c87814U,0x8cc70208U,0x90befffaU,0xa4506cebU,0xbef9a3f7U,0xc67178f2U
};

static uint32_t rotate_right(uint32_t value, unsigned count) {
    return (value >> count) | (value << (32U - count));
}

static uint32_t load_be32(const uint8_t *bytes) {
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | (uint32_t)bytes[3];
}

static void store_be32(uint8_t *bytes, uint32_t value) {
    bytes[0] = (uint8_t)(value >> 24);
    bytes[1] = (uint8_t)(value >> 16);
    bytes[2] = (uint8_t)(value >> 8);
    bytes[3] = (uint8_t)value;
}

static void transform(VbSha256Context *context, const uint8_t block[64]) {
    uint32_t words[64];
    uint32_t a, b, c, d, e, f, g, h;
    for (size_t i = 0; i < 16; i++) words[i] = load_be32(block + 4 * i);
    for (size_t i = 16; i < 64; i++) {
        uint32_t x = words[i - 15], y = words[i - 2];
        uint32_t s0 = rotate_right(x, 7) ^ rotate_right(x, 18) ^ (x >> 3);
        uint32_t s1 = rotate_right(y, 17) ^ rotate_right(y, 19) ^ (y >> 10);
        words[i] = words[i - 16] + s0 + words[i - 7] + s1;
    }
    a = context->state[0]; b = context->state[1]; c = context->state[2]; d = context->state[3];
    e = context->state[4]; f = context->state[5]; g = context->state[6]; h = context->state[7];
    for (size_t i = 0; i < 64; i++) {
        uint32_t sum1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
        uint32_t choice = (e & f) ^ (~e & g);
        uint32_t t1 = h + sum1 + choice + round_constants[i] + words[i];
        uint32_t sum0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
        uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = sum0 + majority;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    context->state[0] += a; context->state[1] += b; context->state[2] += c; context->state[3] += d;
    context->state[4] += e; context->state[5] += f; context->state[6] += g; context->state[7] += h;
    volatile uint8_t *wipe = (volatile uint8_t *)words;
    for (size_t i = 0; i < sizeof(words); i++) wipe[i] = 0;
}

void vb_sha256_init(VbSha256Context *context) {
    static const uint32_t initial_state[8] = {
        0x6a09e667U,0xbb67ae85U,0x3c6ef372U,0xa54ff53aU,
        0x510e527fU,0x9b05688cU,0x1f83d9abU,0x5be0cd19U
    };
    for (size_t i = 0; i < 8; i++) context->state[i] = initial_state[i];
    context->bit_count = 0;
    context->block_used = 0;
    for (size_t i = 0; i < sizeof(context->block); i++) context->block[i] = 0;
}

void vb_sha256_update(VbSha256Context *context, const void *data, size_t length) {
    const uint8_t *bytes = (const uint8_t *)data;
    if (length == 0) return;
    context->bit_count += (uint64_t)length * 8U;
    while (length != 0) {
        size_t available = sizeof(context->block) - context->block_used;
        size_t take = length < available ? length : available;
        for (size_t i = 0; i < take; i++) context->block[context->block_used + i] = bytes[i];
        context->block_used += take;
        bytes += take;
        length -= take;
        if (context->block_used == sizeof(context->block)) {
            transform(context, context->block);
            context->block_used = 0;
        }
    }
}

void vb_sha256_final(VbSha256Context *context, uint8_t output[32]) {
    uint64_t bits = context->bit_count;
    context->block[context->block_used++] = 0x80;
    if (context->block_used > 56) {
        while (context->block_used < 64) context->block[context->block_used++] = 0;
        transform(context, context->block);
        context->block_used = 0;
    }
    while (context->block_used < 56) context->block[context->block_used++] = 0;
    for (size_t i = 0; i < 8; i++) context->block[63 - i] = (uint8_t)(bits >> (8 * i));
    transform(context, context->block);
    for (size_t i = 0; i < 8; i++) store_be32(output + 4 * i, context->state[i]);
    volatile uint8_t *wipe = (volatile uint8_t *)context;
    for (size_t i = 0; i < sizeof(*context); i++) wipe[i] = 0;
}
