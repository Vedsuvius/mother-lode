/* SHA-256, as FIPS 180-4 gives it: the names of its functions and constants are the standard's. */
#include "sha256.h"

#include <stdio.h>
#include <string.h>

#include "platform.h"

/* The hash works on blocks of 64 bytes, each read as 16 big-endian words and stretched to 64. */
#define BLOCK_SIZE 64
#define BLOCK_WORDS 16
#define ROUNDS 64
#define STATE_WORDS 8
/* The message's length in bits ends its last block, as 8 bytes, after a byte of 0x80 and zeroes. */
#define LENGTH_SIZE 8
#define PADDING_FIRST_BYTE 0x80

typedef struct Sha256 {
    u32 state[STATE_WORDS];
    u8 block[BLOCK_SIZE];
    u32 block_length; /* the bytes of the block filled so far */
    u64 length;       /* the bytes hashed, whole blocks only */
} Sha256;

/* The first 32 bits of the fractional parts of the square roots of the first 8 primes. */
static const u32 gInitialState[STATE_WORDS] = {
    0x6A09E667, 0xBB67AE85, 0x3C6EF372, 0xA54FF53A, 0x510E527F, 0x9B05688C, 0x1F83D9AB, 0x5BE0CD19,
};

/* The first 32 bits of the fractional parts of the cube roots of the first 64 primes. */
static const u32 gRoundConstants[ROUNDS] = {
    0x428A2F98, 0x71374491, 0xB5C0FBCF, 0xE9B5DBA5, 0x3956C25B, 0x59F111F1, 0x923F82A4, 0xAB1C5ED5,
    0xD807AA98, 0x12835B01, 0x243185BE, 0x550C7DC3, 0x72BE5D74, 0x80DEB1FE, 0x9BDC06A7, 0xC19BF174,
    0xE49B69C1, 0xEFBE4786, 0x0FC19DC6, 0x240CA1CC, 0x2DE92C6F, 0x4A7484AA, 0x5CB0A9DC, 0x76F988DA,
    0x983E5152, 0xA831C66D, 0xB00327C8, 0xBF597FC7, 0xC6E00BF3, 0xD5A79147, 0x06CA6351, 0x14292967,
    0x27B70A85, 0x2E1B2138, 0x4D2C6DFC, 0x53380D13, 0x650A7354, 0x766A0ABB, 0x81C2C92E, 0x92722C85,
    0xA2BFE8A1, 0xA81A664B, 0xC24B8B70, 0xC76C51A3, 0xD192E819, 0xD6990624, 0xF40E3585, 0x106AA070,
    0x19A4C116, 0x1E376C08, 0x2748774C, 0x34B0BCB5, 0x391C0CB3, 0x4ED8AA4A, 0x5B9CCA4F, 0x682E6FF3,
    0x748F82EE, 0x78A5636F, 0x84C87814, 0x8CC70208, 0x90BEFFFA, 0xA4506CEB, 0xBEF9A3F7, 0xC67178F2,
};

static u32 Sha256_RotateRight(u32 word, u32 bits) {
    return (word >> bits) | (word << (32 - bits));
}

static u32 Sha256_BigEndianWord(const u8 *bytes) {
    return (u32)bytes[0] << 24 | (u32)bytes[1] << 16 | (u32)bytes[2] << 8 | bytes[3];
}

/* The block's 16 words, then each further one made from four before it. */
static void Sha256_Schedule(const u8 *block, u32 *words) {
    u32 i;

    for (i = 0; i < BLOCK_WORDS; i++) {
        words[i] = Sha256_BigEndianWord(&block[i * sizeof(u32)]);
    }
    for (i = BLOCK_WORDS; i < ROUNDS; i++) {
        u32 sigma0 = Sha256_RotateRight(words[i - 15], 7) ^ Sha256_RotateRight(words[i - 15], 18) ^ (words[i - 15] >> 3);
        u32 sigma1 = Sha256_RotateRight(words[i - 2], 17) ^ Sha256_RotateRight(words[i - 2], 19) ^ (words[i - 2] >> 10);

        words[i] = words[i - 16] + sigma0 + words[i - 7] + sigma1;
    }
}

/* Mixes the filled block into the state. */
static void Sha256_HashBlock(Sha256 *hash) {
    u32 words[ROUNDS];
    u32 a = hash->state[0], b = hash->state[1], c = hash->state[2], d = hash->state[3];
    u32 e = hash->state[4], f = hash->state[5], g = hash->state[6], h = hash->state[7];
    u32 i;

    Sha256_Schedule(hash->block, words);
    for (i = 0; i < ROUNDS; i++) {
        u32 sum1 = Sha256_RotateRight(e, 6) ^ Sha256_RotateRight(e, 11) ^ Sha256_RotateRight(e, 25);
        u32 choice = (e & f) ^ (~e & g);
        u32 sum0 = Sha256_RotateRight(a, 2) ^ Sha256_RotateRight(a, 13) ^ Sha256_RotateRight(a, 22);
        u32 majority = (a & b) ^ (a & c) ^ (b & c);
        u32 temporary1 = h + sum1 + choice + gRoundConstants[i] + words[i];
        u32 temporary2 = sum0 + majority;

        h = g;
        g = f;
        f = e;
        e = d + temporary1;
        d = c;
        c = b;
        b = a;
        a = temporary1 + temporary2;
    }
    hash->state[0] += a;
    hash->state[1] += b;
    hash->state[2] += c;
    hash->state[3] += d;
    hash->state[4] += e;
    hash->state[5] += f;
    hash->state[6] += g;
    hash->state[7] += h;
    hash->length += BLOCK_SIZE;
    hash->block_length = 0;
}

static void Sha256_AddByte(Sha256 *hash, u8 byte) {
    hash->block[hash->block_length++] = byte;
    if (hash->block_length == BLOCK_SIZE) {
        Sha256_HashBlock(hash);
    }
}

/* Ends the message: the padding byte, zeroes up to the last 8 bytes of a block, and its length in bits there. */
static void Sha256_Finish(Sha256 *hash) {
    u64 bits = (hash->length + hash->block_length) * 8;
    s32 shift;

    Sha256_AddByte(hash, PADDING_FIRST_BYTE);
    while (hash->block_length != BLOCK_SIZE - LENGTH_SIZE) {
        Sha256_AddByte(hash, 0);
    }
    for (shift = 56; shift >= 0; shift -= 8) {
        Sha256_AddByte(hash, bits >> shift);
    }
}

s32 Sha256_OfFile(const char *path, char *text) {
    FILE *file = Platform_OpenFile(path, "rb");
    Sha256 hash = {0};
    s32 byte;
    s32 read_whole;
    u32 i;

    if (file == NULL) {
        return FALSE;
    }
    memcpy(hash.state, gInitialState, sizeof(hash.state));
    while ((byte = fgetc(file)) != EOF) {
        Sha256_AddByte(&hash, byte);
    }
    read_whole = !ferror(file);
    fclose(file);
    Sha256_Finish(&hash);
    for (i = 0; i < STATE_WORDS; i++) {
        snprintf(&text[i * 8], 9, "%08x", hash.state[i]);
    }
    return read_whole;
}
