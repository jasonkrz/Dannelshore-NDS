// 24.8 fixed point for world positions/velocities. The ARM946 has no FPU;
// everything gameplay-side stays integer.
#pragma once
#include <nds.h>

typedef s32 fx;

#define FX_SHIFT     8
#define FX_ONE       (1 << FX_SHIFT)
#define FX(n)        ((fx)((n) * FX_ONE))           // compile-time constants only
#define FX_INT(v)    ((v) >> FX_SHIFT)              // floor to pixel
#define FX_FROM(i)   ((fx)(i) << FX_SHIFT)

static inline s32 clamp_s32(s32 v, s32 lo, s32 hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline s32 abs_s32(s32 v) { return v < 0 ? -v : v; }

// Small, fast, deterministic RNG (xorshift32). Deterministic so idle/offline
// simulation can be replayed from a seed.
u32 Rng_Next(void);
void Rng_Seed(u32 seed);
static inline u32 Rng_Range(u32 n) { return (u32)(((u64)Rng_Next() * n) >> 32); }
