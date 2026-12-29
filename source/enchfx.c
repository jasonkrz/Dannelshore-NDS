#include "enchfx.h"
#include "music.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "gfx.h"
#include "player.h"

#define ENCH_FILE  "fx/enchant/%u.bin"   // (perf) one file an animation (tools/enchant_split_2026_12_09.py)
#define MAX_FRAMES 24

typedef struct { u8 frames, w, h, flags; s16 ax, ay; u32 off; u8 ticks[24]; } EnchAnimHdr;   // 36 B; flags 1 = 2x
#define ENCH_AFFINE 22                      // matrix id (feel.h: mobs 0-17, player 20, mount 21)
_Static_assert(sizeof(EnchAnimHdr) == 36, "EnchAnimHdr layout (tools/pack_assets.py)");

static u16 *sFrame[MAX_FRAMES];
static u8 sTicks[MAX_FRAMES];
static u8 sCount, sCur, sTick, sW, sH;
static s16 sAx, sAy;
static bool sPlaying, sDouble, sFlip;
// (perf) the frames come in one a game frame (the whole file took ~54 ms in one frame): the play unpacks the
// first, EnchFx_Update the next before it can show (FrameIn catches up if one were ever behind)
static AssetLz sLz;
static u8 *sBuf, sReady;
static u32 sBytes;                          // one frame's

static void StreamEnd(void)
{
    if (sLz.f || sLz.win)
        Asset_LzClose(&sLz);
    free(sBuf);
    sBuf = NULL;
}

#define PX_AT (8 + sizeof(EnchAnimHdr))     // a file's pixels (one animation, ENC1 count 1)
static bool FrameIn(int i)
{
    if (!Asset_LzUpto(&sLz, PX_AT + (u32)(i + 1) * sBytes))
        return false;
    const u32 *src = (const u32 *)(sBuf + PX_AT + i * sBytes);   // (word aligned: 44 + a multiple of 32)
    u32 *dst = (u32 *)sFrame[i];
    for (u32 w = 0; w < sBytes / 4; w++)    // whole words: VRAM has no byte writes
        dst[w] = src[w];
    sReady = (u8)(i + 1);
    if (sReady >= sCount)
        StreamEnd();
    return true;
}

static void FreeFrames(void)
{
    StreamEnd();
    sReady = 0;
    for (int i = 0; i < sCount; i++)
        if (sFrame[i])
            oamFreeGfx(&oamMain, sFrame[i]);
    sCount = 0;
    sPlaying = false;
    Gfx_Hide(OAM_ENCH);
}

void EnchFx_Play(bool success) { EnchFx_PlayKind(success ? ENCH_SUCCESS : ENCH_FAILURE); }

void EnchFx_PlayKind(u8 kind)
{
    FreeFrames();
    char path[32];
    snprintf(path, sizeof path, ENCH_FILE, kind);
    u32 size = 0;
    Asset_KeepSong(Music_BossSong());       // an extra: no room for it, and a boss's song plays on without it
    sBuf = Asset_LzOpen(&sLz, path, &size);
    Asset_KeepSong(false);
    if (!sBuf || size < PX_AT || !Asset_LzUpto(&sLz, PX_AT) || memcmp(sBuf, "ENC1", 4) != 0) {
        StreamEnd();
        return;
    }
    const EnchAnimHdr *a = (const EnchAnimHdr *)(sBuf + 8);
    sBytes = (u32)a->w * a->h / 2;
    SpriteSize ssz = Gfx_SizeFor(a->w, a->h);
    int frames = a->frames < MAX_FRAMES ? a->frames : MAX_FRAMES;
    if (PX_AT + (u32)frames * sBytes > size)
        frames = (int)((size - PX_AT) / sBytes);
    for (int i = 0; i < frames; i++) {
        u16 *dst = oamAllocateGfx(&oamMain, ssz, SpriteColorFormat_16Color);
        if (!dst) {                         // VRAM full right now: skip the effect
            FreeFrames();
            return;
        }
        sFrame[i] = dst;
        sTicks[i] = a->ticks[i] ? a->ticks[i] : 1;
        sCount = i + 1;
    }
    sW = a->w; sH = a->h; sAx = a->ax; sAy = a->ay;
    sDouble = a->flags & 1;
    sFlip = gPlayer.facing > 0;             // the source art faces left
    sCur = sTick = 0;
    if (!sCount || !FrameIn(0)) {
        FreeFrames();
        return;
    }
    sPlaying = true;
}

void EnchFx_Update(void)
{
    if (!sPlaying)
        return;
    if (sBuf && sReady < sCount && !FrameIn(sReady)) {      // the next frame in (see sLz)
        FreeFrames();
        return;
    }
    if (++sTick < sTicks[sCur])
        return;
    sTick = 0;
    if (++sCur >= sCount) {
        FreeFrames();
        return;
    }
    while (sCur >= sReady && sBuf)          // (never: one is unpacked each update; but never show an empty one)
        if (!FrameIn(sReady)) {
            FreeFrames();
            return;
        }
}

void EnchFx_Draw(void)
{
    if (!sPlaying)
        return;
    s32 sx, sy;
    if (sDouble) {                          // 2x: the double-size box (2w x 2h) is the whole scaled cell
        s32 ax = sFlip ? sW - sAx : sAx;
        bool vis = Gfx_ToScreen(FX_INT(gPlayer.body.x) - 2 * ax, Body_DrawFeet(&gPlayer.body) - 2 * sAy, 2 * sW, 2 * sH,
                                &sx, &sy);
        if (!vis) {
            oamSet(&oamMain, OAM_ENCH, 0, 0, SPRITE_PRIO_OVER, SPRITE_PAL_FX, Gfx_SizeFor(sW, sH),
                   SpriteColorFormat_16Color, sFrame[sCur], -1, false, true, false, false, false);
            return;
        }
        oamRotateScale(&oamMain, ENCH_AFFINE, 0, sFlip ? -(1 << 7) : (1 << 7), 1 << 7);   // inverse scale 0.5 = 2x
        oamSet(&oamMain, OAM_ENCH, sx, sy, SPRITE_PRIO_OVER, SPRITE_PAL_FX, Gfx_SizeFor(sW, sH),
               SpriteColorFormat_16Color, sFrame[sCur], ENCH_AFFINE, true, false, false, false, false);
        return;
    }
    bool vis = Gfx_ToScreen(FX_INT(gPlayer.body.x) - sAx, Body_DrawFeet(&gPlayer.body) - sAy, sW, sH, &sx, &sy);
    oamSet(&oamMain, OAM_ENCH, sx, sy, SPRITE_PRIO_OVER, SPRITE_PAL_FX, Gfx_SizeFor(sW, sH),
           SpriteColorFormat_16Color, sFrame[sCur], -1, false, !vis, false, false, false);
}
