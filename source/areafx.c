#include "areafx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "feel.h"
#include "log.h"
#include "sfx.h"
#include "gen/assets.h"

#define MAX_FRAMES 6
#define TILE_BYTES (64 * 64 / 2)
#define GROUND 56                           // the ground line in a tile (tools/make_area_fx_2026_12_08.py GROUND)
#define NO_KIND 0xFF

static u16 *sTile[MAX_FRAMES][4];           // L, M, R, single (tiled) / four quarters (whole)
static u8 sKind = NO_KIND, sFrames, sTicks, sCur, sTick, sPlays;
static bool sWhole, sPlaying, sFlip, sScreen;
static s32 sX0, sX1, sTop;
// (perf) the frames come in one a game frame: unpacking a whole effect on the cast took ~11 ms, a late
// frame every few casts in a hunt. The cast unpacks the first; a frame lasts 3+ game frames, so the rest are in
// VRAM before they show (AreaFx_Update; FrameIn catches up if one were ever behind).
static AssetLz sLz;                         // the file while frames are still coming (sLz.f open)
static AssetTrickle sTr;                    //  or a little at a time, when the block isn't to be had
static bool Streaming(void);
static u8 *sBuf, sReady;                    // its unpacked block; frames in VRAM so far

static bool sLocked;                        // a boss's ground warning is up: skills' effects wait
static bool Streaming(void) { return sBuf || sTr.f; }

// every effect was gone 9 to 20 game frames in, all of it in the same one. The last picture of what drifts or lies about
// stays a little, a flash's doesn't; and of what scatters the tiles go one after the other. Only the picture: the blow has long landed
static u8 Linger(void)
{
    if (sLocked || sPlays > 1 || sCur + 1 < sFrames)            // (a boss's warning lasts exactly as long as his cast)
        return 0;
    switch (sKind) {
    case AREAFX_SMOKE: case AREAFX_STEAM: case AREAFX_MIASMA: case AREAFX_WITHER: return 6;
    case AREAFX_MIST: case AREAFX_GLOOM: return 4;
    case AREAFX_QUAKE: case AREAFX_BARRAGE: return 5;
    case AREAFX_SUNFALL: case AREAFX_SUNFIRE: case AREAFX_LANCE: case AREAFX_LANCE_BOLT: return 2;
    default: return 0;
    }
}

static bool Scatters(void)
{
    return sKind == AREAFX_SMOKE || sKind == AREAFX_STEAM || sKind == AREAFX_MIASMA || sKind == AREAFX_WITHER || sKind == AREAFX_QUAKE ||
           sKind == AREAFX_BARRAGE;
}

static void StreamEnd(void)
{
    if (sTr.f)
        Asset_TrickleClose(&sTr);
    if (sLz.f || sLz.win)
        Asset_LzClose(&sLz);
    free(sBuf);
    sBuf = NULL;
}

// AreaFx_Mark: strips of 48 px, each as high as its piece of ground needs; the second picture for its last half second
#define MARK_W 48
#define MARK_LAST 30
static u16 *sMarkGfx[2][AREA_TILES];
static s16 sMarkTop[AREA_TILES];
static s32 sMarkX;
static u16 sMarkT;
static bool sMarkHit;
static u8 sMarkOver;
static u8 sMarkN;
static void MarkFree(void)
{
    for (int f = 0; f < 2; f++)
        for (int t = 0; t < AREA_TILES; t++)
            if (sMarkGfx[f][t]) {
                oamFreeGfx(&oamMain, sMarkGfx[f][t]);
                sMarkGfx[f][t] = NULL;
            }
    sMarkN = 0;
    sMarkT = 0;
}

static void FreeTiles(void)
{
    MarkFree();
    StreamEnd();
    sReady = 0;
    for (int f = 0; f < MAX_FRAMES; f++)
        for (int t = 0; t < 4; t++)
            if (sTile[f][t]) {
                oamFreeGfx(&oamMain, sTile[f][t]);
                sTile[f][t] = NULL;
            }
    sKind = NO_KIND;
    sFrames = 0;
}

static void HideAll(void)
{
    for (int i = 0; i < AREA_TILES; i++)
        Gfx_Hide(OAM_AREA_FIRST + i);
}

static u8 sWant = NO_KIND;                  // a cast has begun: this effect's file comes in during the swing
static bool sJustOpen;                      // opened this very frame: its first picture waits for the next one

void AreaFx_Clear(void)
{
    sPlaying = false;
    sLocked = false;
    sWant = NO_KIND;
    FreeTiles();
}

// no VRAM for a monster's or the hero's sprite: the effect's picture gives its up to 48 KB back (the Archdruid's storm
// beside a Necromancer's dead stopped the game). A boss's warning only when `mark` too
bool AreaFx_GiveVram(bool mark)
{
    if (!sFrames && !(mark && sMarkN))
        return false;
    if (sLocked && !mark)
        return false;
    Log("areafx: %u gives its sprite VRAM back", sKind);
    HideAll();
    AreaFx_Clear();
    return true;
}

// unpack frame f (they come in order) and put its four tiles in VRAM
static bool FrameIn(int f)
{
    if (!sTr.f && !Asset_LzUpto(&sLz, 8 + (u32)(f + 1) * 4 * TILE_BYTES))
        return false;
    for (int t = 0; t < 4; t++) {
        const u32 *src = sTr.f ? (const u32 *)Asset_TrickleRead(&sTr, TILE_BYTES)
                               : (const u32 *)(sBuf + 8 + (f * 4 + t) * TILE_BYTES);   // (Asset_LzOpen's block is word aligned)
        if (!src)
            return false;
        u32 *dst = (u32 *)sTile[f][t];
        for (u32 w = 0; w < TILE_BYTES / 4; w++)    // whole words: VRAM has no byte writes, and pairs cost 4x
            dst[w] = src[w];
    }
    sReady = (u8)(f + 1);
    if (sReady >= sFrames)
        StreamEnd();
    return true;
}

#define AREA_RAW_MAX (40 * 1024 + 8)         // the biggest fx/area file unpacked
static bool Open(u8 kind)                   // the file open, its tiles taken, no frame in yet
{
    FreeTiles();
    char path[24];
    snprintf(path, sizeof path, "fx/area/%u.bin", kind);
    u32 size = 0;
    // whole only if its block is there now: asking for it took the boss's music away and still found no room,
    // and the song started over, at almost every cast of the last fight (43 times in ten minutes of tests)
    bool whole = Asset_Fits(AREA_RAW_MAX + ASSET_LZ_WIN + 64);
    bool little = !whole && Asset_TrickleOpen(&sTr, path, &size);
    if (!whole && !little)                  // not even the 7 KB: silent cast sounds before the song
        little = Sfx_MakeRoom(12 * 1024) && Asset_TrickleOpen(&sTr, path, &size);
    if (!little)
        sBuf = Asset_LzOpen(&sLz, path, &size);
    u8 hd[8];
    if (sBuf && size >= 8 && Asset_LzUpto(&sLz, 8))
        memcpy(hd, sBuf, 8);
    else {
        if (!little)
            StreamEnd();
        const u8 *p = little || Asset_TrickleOpen(&sTr, path, &size) ? Asset_TrickleRead(&sTr, 8) : NULL;
        memset(hd, 0, 8);
        if (p)
            memcpy(hd, p, 8);
    }
    if (memcmp(hd, "ARF1", 4) != 0) {
        Log("areafx: %s missing", path);
        StreamEnd();
        return false;
    }
    u8 frames = hd[4] < MAX_FRAMES ? hd[4] : MAX_FRAMES;
    for (int f = 0; f < frames; f++)
        for (int t = 0; t < 4; t++) {
            u16 *dst = oamAllocateGfx(&oamMain, SpriteSize_64x64, SpriteColorFormat_16Color);
            if (!dst) {                     // sprite VRAM full right now: no effect this time
                Log("areafx: sprite VRAM full (%s, frame %d)", path, f);
                FreeTiles();
                return false;
            }
            sTile[f][t] = dst;
        }
    sFrames = frames;
    sWhole = hd[5] == 1;
    sTicks = hd[6] ? hd[6] : 1;
    sKind = kind;
    if (!frames)
        StreamEnd();
    return true;
}

static bool Load(u8 kind)                   // ... and its first frame
{
    sWant = NO_KIND;
    if (kind != sKind && !Open(kind))
        return false;
    if (sFrames && !sReady && !FrameIn(0)) {
        Log("areafx: %u short", kind);
        FreeTiles();
        return false;
    }
    return true;
}

// (perf) the file was opened and its first frame unpacked in the frame the blow landed, with all of the hit's
// own work: 9 to 13 ms of the hero's, most of the late frames of a fight. The swing before it has the time.
void AreaFx_Ready(u8 kind) { sWant = kind < AREAFX_COUNT ? kind : NO_KIND; }

static void Start(s32 x0, s32 x1, s32 feetY, bool flip, u8 plays, bool screen)
{
    sScreen = screen;
    sX0 = screen ? x0 - gCamera.x : x0;
    sX1 = screen ? x1 - gCamera.x : x1;
    sTop = (screen ? feetY - gCamera.y : feetY) - GROUND;
    sFlip = flip;
    sPlays = plays ? plays : 1;
    sCur = sTick = 0;
    sPlaying = sFrames > 0;
}

void AreaFx_Play(u8 kind, s32 x0, s32 x1, s32 feetY, bool flip, u8 plays, bool screen)
{
    if (sLocked && sPlaying)                // the boss's telegraph stays where it is
        return;
    sLocked = false;
    if (kind >= AREAFX_COUNT || x1 <= x0 || !Load(kind))
        return;
    // drawn 23 px over the feet, at the glasses: a burner's fire leaves the hand, a poison breath the mouth
    feetY += kind == AREAFX_BREATH_FIRE ? 10 : kind == AREAFX_BREATH_ROT ? 4 : 0;
    Start(x0, x1, feetY, flip, plays, screen);
}

bool AreaFx_PlayLocked(u8 kind, s32 x0, s32 x1, s32 feetY, bool flip, u16 ticks)
{
    sLocked = false;
    if (kind >= AREAFX_COUNT || x1 <= x0)
        return false;
    sWant = NO_KIND;
    if ((kind != sKind && !Open(kind)) || !sFrames)     // (perf) its first picture comes in the next Update, not
        return false;                                   // in the boss's own frame: 9 to 17 ms there. The cast's time is its own
    u32 per = (u32)sFrames * sTicks;
    u32 plays = (ticks + per - 1) / per;
    Start(x0, x1, feetY, flip, (u8)(plays < 1 ? 1 : plays > 255 ? 255 : plays), false);
    sLocked = sPlaying;
    sJustOpen = sPlaying && !sReady;
    return sPlaying;
}

bool AreaFx_Mark(const s16 *y, int n, s32 x0, u16 ticks)
{
    static u32 buf[TILE_BYTES / 4];
    u8 *px = (u8 *)buf;
    int w = (n - 1) * AREA_MARK_STEP + 1, tiles = (w + MARK_W - 1) / MARK_W;
    sPlaying = sLocked = false;
    sWant = NO_KIND;
    HideAll();
    FreeTiles();
    if (n < 2 || !ticks)
        return false;
    if (tiles > AREA_TILES) {                   // (241 px: the last column is no strip of its own)
        tiles = AREA_TILES;
        w = tiles * MARK_W;
    }
    for (int t = 0; t < tiles; t++) {
        s32 top = 1 << 20;
        for (int x = t * MARK_W; x < (t + 1) * MARK_W && x < w; x++)
            if (y[x / AREA_MARK_STEP] < top)
                top = y[x / AREA_MARK_STEP];
        sMarkTop[t] = (s16)(top - 6);
        for (int f = 0; f < 2; f++) {
            sMarkGfx[f][t] = oamAllocateGfx(&oamMain, SpriteSize_64x64, SpriteColorFormat_16Color);
            if (!sMarkGfx[f][t]) {
                Log("areafx: sprite VRAM full (mark %d)", t);
                FreeTiles();
                return false;
            }
            memset(buf, 0, sizeof buf);
            for (int x = t * MARK_W; x < (t + 1) * MARK_W && x < w; x++) {
                int k = x / AREA_MARK_STEP, r = x % AREA_MARK_STEP, u = x - t * MARK_W;
                int d = k + 1 < n ? y[k + 1] - y[k] : 0;
                int g = y[k] + d * r / AREA_MARK_STEP - sMarkTop[t];
                bool edge = x < 2 || x >= w - 2;         // its two ends stand up a little: this far and no further
                for (int q = edge ? -5 : 0; q < 9; q++) {
                    int v = g + q, c = q < (f ? 2 : 1) ? 5 : 6;                  // a thin red line, deep red under it
                    if (v < 0 || v > 63 || (q > 5 && ((x + q) & 1)))
                        continue;
                    u8 *b = &px[(v >> 3) * 256 + (u >> 3) * 32 + (v & 7) * 4 + ((u & 7) >> 1)];
                    *b |= (u8)(u & 1 ? c << 4 : c);
                }
            }
            u32 *dst = (u32 *)sMarkGfx[f][t];
            for (u32 q = 0; q < TILE_BYTES / 4; q++)
                dst[q] = buf[q];
        }
    }
    sMarkX = x0;
    sMarkN = (u8)tiles;
    sMarkT = ticks;
    sMarkHit = false;
    sMarkOver = 0;
    sPlaying = sLocked = true;
    return true;
}

void AreaFx_MarkLanded(void)
{
    if (!sMarkN)
        return;
    sMarkHit = true;
    sMarkT = 6;
}

static void MarkDraw(void)
{
    for (int t = 0; t < AREA_TILES; t++) {
        s32 x = sMarkX + t * MARK_W - gCamera.x - gShakeX, y = sMarkTop[t] - gCamera.y - gShakeY;
        if (t >= sMarkN || x <= -64 || x >= SCREEN_WIDTH || y <= -64 || y >= SCREEN_HEIGHT)
            Gfx_Hide(OAM_AREA_FIRST + t);
        else
            oamSet(&oamMain, OAM_AREA_FIRST + t, x, y, SPRITE_PRIO_WORLD, SPRITE_PAL_FX, SpriteSize_64x64, SpriteColorFormat_16Color,
                   sMarkGfx[sMarkT <= MARK_LAST][t], -1, false, false, false, false, false);
    }
}

void AreaFx_Unlock(void)
{
    if (sMarkN) {
        HideAll();
        sPlaying = sLocked = false;
        MarkFree();
    }
    if (sLocked) {
        sLocked = false;
        sPlaying = false;
        HideAll();
    }
}

bool AreaFx_Active(void) { return sPlaying; }

void AreaFx_Update(void)
{
    if (sMarkN) {                                                   // it stays till the blow lands (AreaFx_MarkLanded) and a
        if (Feel_Frozen())                                          // moment more; the count only lights its last half second
            return;
        if (sMarkHit ? --sMarkT == 0 : sMarkT <= 1 && ++sMarkOver > 60)     // (no blow came after all: off with it)
            AreaFx_Unlock();
        else if (!sMarkHit && sMarkT > 1)
            sMarkT--;
        return;
    }
    if (sJustOpen) {
        sJustOpen = false;
        return;
    }
    if (sWant != NO_KIND && !sPlaying && !sLocked) {               // (one that still plays keeps its frames)
        u8 kind = sWant;
        sWant = NO_KIND;
        if (kind != sKind) {
            Open(kind);                                             // (no room for it now: the blow asks again)
            return;                                                 // (its first picture: the next update)
        }
    }
    if (Streaming() && sReady < sFrames && !FrameIn(sReady)) {     // the next frame in (see sLz)
        Log("areafx: frame %u short", sReady);
        sPlaying = sLocked = false;
        HideAll();
        FreeTiles();
        return;
    }
    // a boss's warning keeps the time of the cast, which waits through a hitstop: it used to run on, and was
    // gone from the ground before the blow landed (the more the hero hit, the sooner)
    if (!sPlaying || (sLocked && Feel_Frozen()) || ++sTick < sTicks + Linger())
        return;
    sTick = 0;
    if (++sCur < sFrames) {
        while (sCur >= sReady && Streaming())      // (never with 3+ game frames a frame; but never show an empty one)
            if (!FrameIn(sReady)) {
                sPlaying = false;
                HideAll();
                FreeTiles();
                return;
            }
        return;
    }
    sCur = 0;
    if (--sPlays == 0) {
        sPlaying = false;                   // the frames stay loaded for the next cast
        sLocked = false;
        HideAll();
    }
}

// one 64x64 tile with its box's top-left at world (bx, top); sx8 = the affine inverse x scale (8.8), 0 = none
static void Put(int oam, int tile, s32 bx, bool hflip, s32 sx8)
{
    s32 x = sScreen ? bx : bx - gCamera.x - gShakeX, y = sScreen ? sTop : sTop - gCamera.y - gShakeY;
    bool wide = sx8 && sx8 < 256;           // stretched: needs the double box
    if (wide) {
        x -= 32;
        y -= 32;
    }
    bool vis = x > (wide ? -128 : -64) && x < SCREEN_WIDTH && y > (wide ? -128 : -64) && y < SCREEN_HEIGHT;
    if (!vis) {
        Gfx_Hide(oam);
        return;
    }
    oamSet(&oamMain, oam, x, y, SPRITE_PRIO_WORLD, SPRITE_PAL_FX, SpriteSize_64x64, SpriteColorFormat_16Color,
           sTile[sCur][tile], sx8 ? AREA_AFFINE : -1, wide, false, sx8 ? false : hflip, false, false);
}

void AreaFx_Draw(void)
{
    if (sMarkN) {
        MarkDraw();
        return;
    }
    if (!sPlaying || !sReady) {             // (sReady 0: PlayLocked's first picture is not in yet; nothing stale in its place)
        if (sPlaying)
            HideAll();
        return;
    }
    s32 w = sX1 - sX0, cx = (sX0 + sX1) / 2;
    int used = 0;
    if (sWhole) {                           // four quarters of one picture, squeezed or stretched to the width:
        if (w > 384)                        // Taunt reaches 384 px, and 64 px on each side of its ring hit without a picture
            w = 384;
        if (w < 32)
            w = 32;
        s32 sx8 = (256 * 256) / w;          // inverse scale: 256 = 1x
        oamRotateScale(&oamMain, AREA_AFFINE, 0, sFlip ? -sx8 : sx8, 1 << 8);
        for (int k = 0; k < 4; k++) {
            s32 tcx = cx - w / 2 + (w * (2 * k + 1)) / 8;          // this quarter's centre
            Put(OAM_AREA_FIRST + used++, sFlip ? 3 - k : k, tcx - 32, false, sx8);
        }
    } else {
        // side by side, each squeezed to its share of the width. They kept their 64 px and lay over each other, so at
        // most reaches a sweep crossed itself and a flame showed the last tile's flat side. Up to 87 px: the small version, stretched
        int n = w < 88 ? 1 : (w + 63) / 64;
        s32 x0 = sX0;
        if (n > AREA_TILES) {               // wider than five tiles: stretched too, to 96 px a tile (Blind: 72)
            n = AREA_TILES;
            if (w > 96 * AREA_TILES) {
                w = 96 * AREA_TILES;
                x0 = cx - w / 2;
            }
        }
        s32 sx8 = n == 1 ? (64 * 256) / (w < 16 ? 16 : w) : (64 * 256 * n) / (w + n);     // (+ n: no seam from rounding)
        if (n > 1 && w == 64 * n)
            sx8 = 0;                        // they fit as they are
        else
            oamRotateScale(&oamMain, AREA_AFFINE, 0, sFlip ? -sx8 : sx8, 1 << 8);
        for (int k = 0; k < n; k++) {
            int first = sFlip ? 2 : 0, last = sFlip ? 0 : 2;              // the hero's edge stays at the hero
            int tile = n == 1 ? 3 : k == 0 ? first : k == n - 1 ? last : 1;
            static const u8 kGone[AREA_TILES] = { 5, 1, 6, 0, 3 };              // frames before the end
            u8 stay = Linger();
            if (stay && n > 1 && Scatters() && sTick + kGone[k] >= sTicks + stay)
                continue;
            Put(OAM_AREA_FIRST + used++, tile, x0 + w * (2 * k + 1) / (2 * n) - 32, sFlip, sx8);
        }
    }
    while (used < AREA_TILES)
        Gfx_Hide(OAM_AREA_FIRST + used++);
}
