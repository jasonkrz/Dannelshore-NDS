// Raw deflate (RFC 1951) into a buffer that holds the whole output (the story films: film.c). Written for
// this game; the whole output stays in memory, so a match copies from earlier in it and no window is kept. Huffman
// codes are read with a 9-bit lookup table, longer ones bit by bit.
#include "inflate.h"
#include <string.h>

#define FAST 9

typedef struct {
    u16 fast[1 << FAST];        // (symbol << 4) | length, 0 = longer than FAST bits
    u16 count[16];              // codes of each length
    u16 sym[288];               // symbols by code
} Huff;

typedef struct {
    const u8 *in, *inEnd;
    u32 bits, nbits;
    u8 *out, *outStart, *outEnd;
} Bits;

static inline bool Need(Bits *b, u32 n)
{
    while (b->nbits < n) {
        if (b->in >= b->inEnd) {
            if (b->nbits + 32 > 64) return false;   // (never: n <= 16)
            b->nbits += 8;                          // past the end: zeros (a well-formed stream never reads them)
            continue;
        }
        b->bits |= (u32)*b->in++ << b->nbits;
        b->nbits += 8;
    }
    return true;
}

static inline u32 Get(Bits *b, u32 n)
{
    Need(b, n);
    u32 v = b->bits & ((1u << n) - 1);
    b->bits >>= n;
    b->nbits -= n;
    return v;
}

static bool Build(Huff *h, const u8 *len, u32 n)
{
    u16 offs[16];
    memset(h->count, 0, sizeof h->count);
    memset(h->fast, 0, sizeof h->fast);
    for (u32 i = 0; i < n; i++)
        h->count[len[i]]++;
    h->count[0] = 0;
    offs[1] = 0;
    for (int i = 1; i < 15; i++)
        offs[i + 1] = offs[i] + h->count[i];
    for (u32 i = 0; i < n; i++)
        if (len[i])
            h->sym[offs[len[i]]++] = (u16)i;
    // the fast table: walk the canonical codes of up to FAST bits, reversed (deflate sends codes MSB first)
    u32 code = 0, k = 0;
    for (u32 l = 1; l <= FAST; l++) {
        for (u32 j = 0; j < h->count[l]; j++, k++, code++) {
            u32 r = 0;
            for (u32 x = 0; x < l; x++)
                r |= ((code >> x) & 1) << (l - 1 - x);
            for (u32 f = r; f < (1u << FAST); f += 1u << l)
                h->fast[f] = (u16)(h->sym[k] << 4 | l);
        }
        code <<= 1;
    }
    return true;
}

static inline int Decode(Bits *b, const Huff *h)
{
    Need(b, 16);
    u32 e = h->fast[b->bits & ((1u << FAST) - 1)];
    if (e) {
        b->bits >>= e & 15;
        b->nbits -= e & 15;
        return e >> 4;
    }
    // longer than FAST: canonical decode, bit by bit
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= b->bits & 1;
        b->bits >>= 1;
        b->nbits--;
        int count = h->count[l];
        if (code - count < first)
            return h->sym[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static const u16 kLenBase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99,
                                  115, 131, 163, 195, 227, 258 };
static const u8 kLenExtra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const u16 kDistBase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025,
                                   1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const u8 kDistExtra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12,
                                   12, 13, 13 };

static Huff sLit, sDist;        // (static: 1.4 KB, off the small stack)

ITCM_CODE ARM_CODE static bool Codes(Bits *b)
{
    for (;;) {
        int s = Decode(b, &sLit);
        if (s < 0)
            return false;
        if (s < 256) {
            if (b->out >= b->outEnd)
                return false;
            *b->out++ = (u8)s;
            continue;
        }
        if (s == 256)
            return true;
        s -= 257;
        if (s >= 29)
            return false;
        u32 len = kLenBase[s] + Get(b, kLenExtra[s]);
        int d = Decode(b, &sDist);
        if (d < 0 || d >= 30)
            return false;
        u32 dist = kDistBase[d] + Get(b, kDistExtra[d]);
        if (dist > (u32)(b->out - b->outStart) || len > (u32)(b->outEnd - b->out))
            return false;
        u8 *o = b->out;
        const u8 *f = o - dist;
        u8 *end = o + len;
        while (o < end)
            *o++ = *f++;
        b->out = o;
    }
}

static bool Dynamic(Bits *b)
{
    static const u8 order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    u8 len[320];
    u32 nlen = Get(b, 5) + 257, ndist = Get(b, 5) + 1, ncode = Get(b, 4) + 4;
    if (nlen > 286 || ndist > 30)
        return false;
    memset(len, 0, 19);
    for (u32 i = 0; i < ncode; i++)
        len[order[i]] = (u8)Get(b, 3);
    Build(&sLit, len, 19);
    for (u32 i = 0; i < nlen + ndist;) {
        int s = Decode(b, &sLit);
        if (s < 0)
            return false;
        if (s < 16) {
            len[i++] = (u8)s;
            continue;
        }
        u32 rep;
        u8 v = 0;
        if (s == 16) {
            if (!i) return false;
            v = len[i - 1];
            rep = 3 + Get(b, 2);
        } else if (s == 17) {
            rep = 3 + Get(b, 3);
        } else {
            rep = 11 + Get(b, 7);
        }
        if (i + rep > nlen + ndist)
            return false;
        while (rep--)
            len[i++] = v;
    }
    Build(&sLit, len, nlen);
    Build(&sDist, len + nlen, ndist);
    return Codes(b);
}

static bool Fixed(Bits *b)
{
    u8 len[320];
    u32 i = 0;
    for (; i < 144; i++) len[i] = 8;
    for (; i < 256; i++) len[i] = 9;
    for (; i < 280; i++) len[i] = 7;
    for (; i < 288; i++) len[i] = 8;
    for (; i < 288 + 30; i++) len[i] = 5;
    Build(&sLit, len, 288);
    Build(&sDist, len + 288, 30);
    return Codes(b);
}

s32 Inflate(const u8 *in, u32 inLen, u8 *out, u32 outCap)
{
    Bits b = { .in = in, .inEnd = in + inLen, .out = out, .outStart = out, .outEnd = out + outCap };
    u32 last;
    do {
        last = Get(&b, 1);
        u32 type = Get(&b, 2);
        if (type == 0) {                        // stored: to a byte boundary, LEN, NLEN, the bytes
            b.bits >>= b.nbits & 7;
            b.nbits -= b.nbits & 7;
            u32 n = Get(&b, 16);
            if ((Get(&b, 16) ^ 0xFFFF) != n)
                return -1;
            while (n--) {                       // (from the bit buffer first, then the input)
                if (b.out >= b.outEnd)
                    return -1;
                *b.out++ = (u8)Get(&b, 8);
            }
        } else if (type == 1) {
            if (!Fixed(&b)) return -1;
        } else if (type == 2) {
            if (!Dynamic(&b)) return -1;
        } else {
            return -1;
        }
    } while (!last);
    return (s32)(b.out - out);
}
