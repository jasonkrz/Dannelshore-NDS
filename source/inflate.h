#pragma once
#include <nds.h>
// Raw deflate (zlib wbits -15) into out (the whole output in memory). Returns the bytes written, -1 on a bad stream
// or one that doesn't fit. (the story films: film.c)
s32 Inflate(const u8 *in, u32 inLen, u8 *out, u32 outCap);
