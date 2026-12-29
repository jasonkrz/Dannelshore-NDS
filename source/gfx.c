#include "areafx.h"
#include "construct.h"
#include "gfx.h"
#include "sfx.h"
#include <stdlib.h>
#include <string.h>
#include "asset.h"
#include "dmgnum.h"
#include "fx.h"
#include "level.h"
#include "mob.h"
#include "skill.h"
#include "feel.h"
#include "hfx.h"
#include "log.h"
#include "testmode.h"
#include "npc.h"

Camera gCamera;
int gBg[4];

static u32 sRng = 0x9E3779B9;
void Rng_Seed(u32 seed) { sRng = seed ? seed : 0x9E3779B9; }
u32 Rng_Next(void)
{
    u32 x = sRng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return sRng = x;
}

// libnds's sprite
// allocator hands out 1024 blocks whatever is mapped: 256 KB with the 256-byte mapping. Only bank B (128 KB) was
// mapped, and since the name plates, portal names and the bigger damage numbers the fixed sprites took ~96 KB of it:
// a map with a dozen monsters, or a long session (a sprite id keeps its cell), got cells past 128 KB. Writes there
// are lost and reads are 0, so those sprites (the last to get a cell: monsters, NPCs, names, summons) were invisible,
// with no error (in melonDS: the second monster's name plate never showed on a 15-monster floor). Mapped now: 0..80 KB (E + G) and 128..256 KB (B); the hole between is taken here once and kept, so
// every block the allocator gives out is real memory, and NULL means full.
#define SPR_BLK   4096                  // one 64x64 8bpp sprite: the allocator's biggest request
#define SPR_LOW   (80 * 1024 / SPR_BLK)
#define SPR_HOLE  (48 * 1024 / SPR_BLK)
static void SpriteVram(void)
{
    u16 *low[SPR_LOW];
    for (int i = 0; i < SPR_LOW; i++)
        low[i] = oamAllocateGfx(&oamMain, SpriteSize_64x64, SpriteColorFormat_256Color);
    for (int i = 0; i < SPR_HOLE; i++) {
        u32 a = (u32)oamAllocateGfx(&oamMain, SpriteSize_64x64, SpriteColorFormat_256Color);
        if (a != 0x06414000u + (u32)i * SPR_BLK)
            Log("sprite VRAM: hole block %d at %08lX", i, (unsigned long)a);
    }
    for (int i = 0; i < SPR_LOW; i++)
        oamFreeGfx(&oamMain, low[i]);
}

// (memory) the shared tiles and the HUD / hills / sky maps go from their file straight into VRAM, 512 bytes at
// a time (they sat in main RAM for good: 24 KB). want: the maps, a bit a BG_ layer; ~0 = the tiles too
static void SharedPiece(void *ctx, const u8 *p, u32 n, u32 at)
{
    static const u8 kMaps[3] = { BG_HUD, BG_HILLS, BG_SKY };
    u32 want = *(const u32 *)ctx;
    u16 *dst;
    if (at < BG_TILES_BYTES) {                      // (a multiple of 512: a piece is all tiles or all map)
        if (want != ~0u)
            return;
        dst = (u16 *)((u8 *)bgGetGfxPtr(gBg[BG_HUD]) + at);
    } else {
        u32 m = (at - BG_TILES_BYTES) / 0x800;
        if (m >= 3 || !(want & BIT(kMaps[m])))
            return;
        // (the hills' and the sky's own blocks 3 and 4: their layers may be pointed elsewhere by now)
        u8 *map = kMaps[m] == BG_HUD ? (u8 *)bgGetMapPtr(gBg[BG_HUD]) : (u8 *)BG_GFX + (kMaps[m] == BG_HILLS ? 3 : 4) * 0x800;
        dst = (u16 *)(map + (at - BG_TILES_BYTES) % 0x800);
    }
    for (u32 i = 0; i < n / 2; i++)                 // VRAM: 16-bit writes
        dst[i] = ((const u16 *)p)[i];
}

static void LoadShared(u32 want)
{
    _Static_assert(BG_TILES_BYTES % 512 == 0, "SharedPiece: a piece would hold tiles and map");
    if (!Asset_LzStream(BG_TILES_FILE, SharedPiece, &want))
        Asset_Fail("shared tiles missing", BG_TILES_FILE);
}

void Gfx_Init(void)
{
    videoSetMode(MODE_0_2D);
    // sprites stream their frames (gfx.c), so bank B alone (128 KB) holds them; bank A (128 KB)
    // takes over the main BGs from bank E at the same address and adds 64 KB: the art maps' own tile base 4.
    // bank B alone had run out (SpriteVram above): E, G and B hold the sprites now, 208 KB.
    vramSetBankA(VRAM_A_MAIN_BG_0x06000000);
    vramSetBankE(VRAM_E_MAIN_SPRITE);               // 0x06400000, 64 KB
    vramSetBankG(VRAM_G_MAIN_SPRITE_0x06410000);    // 16 KB
    vramSetBankB(VRAM_B_MAIN_SPRITE_0x06420000);    // 128 KB
    vramSetBankF(VRAM_F_LCD);           // fill ext palettes first, then map them
    oamInit(&oamMain, SpriteMapping_1D_256, true);
    SpriteVram();
    // Semi-transparent sprites (raised undead) blend over the world layers.
    REG_BLDCNT = BLEND_ALPHA | BLEND_DST_BG1 | BLEND_DST_BG2 | BLEND_DST_BG3 | BLEND_DST_BACKDROP;
    REG_BLDALPHA = 10 | (8 << 8);

    gBg[BG_TERRAIN] = bgInit(1, BgType_Text4bpp, BgSize_T_512x256, 0, 1);
    gBg[BG_HUD]     = bgInit(0, BgType_Text4bpp, BgSize_T_256x256, 2, 1);
    gBg[BG_HILLS]   = bgInit(2, BgType_Text4bpp, BgSize_T_256x256, 3, 1);
    gBg[BG_SKY]     = bgInit(3, BgType_Text4bpp, BgSize_T_256x256, 4, 1);   // Gfx_SetBackdrop reconfigures it
    // Foreground: BG0 HUD 0, BG2 foreground 1 (when on), BG1 terrain 2, BG2 hills / BG3 sky 3.
    // World sprites (SPRITE_PRIO_WORLD 2) draw over the terrain and under the foreground.
    bgSetPriority(gBg[BG_HUD], 0);
    bgSetPriority(gBg[BG_TERRAIN], 2);
    bgSetPriority(gBg[BG_HILLS], 3);
    bgSetPriority(gBg[BG_SKY], 3);

    LoadShared(~0u);
    dmaCopy(gBgPal, BG_PALETTE, sizeof(gBgPal));
    BG_PALETTE[0] = BG_PALETTE[16 + 3];                                // backdrop = mid sky
}

// after a story film borrowed bank A (film.c): the shared tiles, palette and the HUD / hills / sky maps
// as Gfx_Init wrote them; the map's own (terrain, backdrop, foreground) come back with Level_Load
void Gfx_ResetMain(void)
{
    LoadShared(~0u);
    dmaCopy(gBgPal, BG_PALETTE, sizeof(gBgPal));
    BG_PALETTE[0] = BG_PALETTE[16 + 3];
}

u16 gBackdropW, gBackdropH;

// BG3 = area backdrop (512x256 map at block 5, tiles at base 3) or the generated sky (block 4,
// shared tiles); BG2 hills only with the generated sky.
void Gfx_SetBackdrop(bool on)
{
    if (on) {
        REG_BG3CNT = BG_64x32 | BG_COLOR_16 | BG_MAP_BASE(5) | BG_TILE_BASE(6) | BG_PRIORITY(3);   // 512x256, 96..128 KB
        bgHide(gBg[BG_HILLS]);
    } else {
        REG_BG3CNT = BG_32x32 | BG_COLOR_16 | BG_MAP_BASE(4) | BG_TILE_BASE(1) | BG_PRIORITY(3);
        bgShow(gBg[BG_HILLS]);
        gBackdropW = gBackdropH = 0;
    }
}

// BG2 = the map's foreground (MAP_TEMPLATES.md s5.3): 512x256 at map blocks 3-4 (the hills + generated-sky maps,
// unused while a backdrop shows), the art map's own tiles (base 4), priority 1 = over the world sprites.
// Off: back to the hills, whose maps (and the generated sky's) are rewritten if the foreground overwrote them.
static bool sFgOn;

void Gfx_SetForeground(bool on) { Gfx_SetForegroundLayer(on, false); }

// behind = a town street's buildings layer: BG2 at priority 2 (with the terrain: BG1 draws over it, the
// sprites over both) on its own tiles at base 3 (48..64 KB, past the shared set's 1024; entries 512.. reach base 4)
void Gfx_SetForegroundLayer(bool on, bool behind)
{
    u16 keep = REG_BG2CNT & BG_MOSAIC_ON;
    if (on) {
        REG_BG2CNT = keep | BG_64x32 | BG_COLOR_16 | BG_MAP_BASE(3) | BG_TILE_BASE(behind ? 3 : 4) |
                     BG_PRIORITY(behind ? 2 : 1);
        dmaFillWords(0, (u8 *)BG_GFX + 3 * 0x800, 2 * 0x800);      // Level_Load / Level_Stream fill it
        bgShow(gBg[BG_HILLS]);
    } else if (sFgOn) {
        REG_BG2CNT = keep | BG_32x32 | BG_COLOR_16 | BG_MAP_BASE(3) | BG_TILE_BASE(1) | BG_PRIORITY(3);
        LoadShared(BIT(BG_HILLS) | BIT(BG_SKY));
    }
    sFgOn = on;
}

void Gfx_WriteSpriteExtPalette(u8 palSlot, const u16 *pal, u16 count, u16 offset)
{
    // Ext palettes are only CPU-writable while bank F is in LCD mode.
    vramSetBankF(VRAM_F_LCD);
    u16 *dst = (u16 *)VRAM_F + palSlot * 256 + offset;
    for (u16 i = 0; i < count; i++)
        dst[i] = pal[i];
    vramSetBankF(VRAM_F_SPRITE_EXT_PALETTE);
}

SpriteSize Gfx_SizeFor(u8 w, u8 h)
{
    static const struct { u8 w, h; SpriteSize s; } k[] = {
        {8, 8, SpriteSize_8x8}, {16, 16, SpriteSize_16x16}, {32, 32, SpriteSize_32x32}, {64, 64, SpriteSize_64x64},
        {16, 8, SpriteSize_16x8}, {32, 8, SpriteSize_32x8}, {32, 16, SpriteSize_32x16}, {64, 32, SpriteSize_64x32},
        {8, 16, SpriteSize_8x16}, {8, 32, SpriteSize_8x32}, {16, 32, SpriteSize_16x32}, {32, 64, SpriteSize_32x64},
    };
    for (u32 i = 0; i < sizeof k / sizeof k[0]; i++)
        if (k[i].w == w && k[i].h == h)
            return k[i].s;
    return SpriteSize_64x64;
}

// ------------------------------------------------------------------ OBJ palette pool
// 16-colour sprites pick one of the 16 standard OBJ palettes. 13..15 are fixed (skill effects,
// damage digits, UI); 0..PAL_POOL_COUNT-1 are handed out on demand to whoever loads art: monster
// species (incl. player forms, pets, mounts, townsfolk), NPCs and shiny recolours.
static bool sPalUsed[PAL_POOL_COUNT];
static MobGfx sSlot[MOB_SLOTS];             // (loaded species, below)
static u8 sShinyPal[MOB_SPECIES_COUNT];     // (each species' pooled shiny palette, 0xFF = none)
static u8 sRotPal[MOB_SPECIES_COUNT];       //  its Spellrotted palette (plague zones), 0xFF = none
static u8 sVarCount;                        // (townsfolk looks, below)

u8 Pal_Alloc(void)
{
    for (u8 p = 0; p < PAL_POOL_COUNT; p++)
        if (!sPalUsed[p]) {
            sPalUsed[p] = true;
            return p;
        }
    u8 lent = Construct_GivePal();          // the Tinkerer's machines can do without theirs
    if (lent != 0xFF)
        return lent;
    static const LevelInfo *sSaid;          // whoever asked isn't drawn (or drawn plain): the diary says
    if (gLevel.info && sSaid != gLevel.info) {                          // who has them, once a map
        sSaid = gLevel.info;
        u8 sp = 0, shiny = 0;
        for (u8 i = 0; i < MOB_SLOTS; i++)
            sp += sSlot[i].loaded;
        for (int s = 0; s < MOB_SPECIES_COUNT; s++)
            shiny += sShinyPal[s] != 0xFF;
        Log("palettes: none free (zone %u: %u species, %u npcs, %u shiny, %u looks)", gLevel.info->zone, sp,
            (unsigned)Npc_Count(), shiny, sVarCount);
    }
    return 0xFF;
}

void Pal_Free(u8 p)
{
    if (p < PAL_POOL_COUNT)
        sPalUsed[p] = false;
}

u8 Pal_FreeCount(void)
{
    u8 n = 0;
    for (u8 p = 0; p < PAL_POOL_COUNT; p++)
        n += !sPalUsed[p];
    return n;
}

void Pal_Write(u8 p, const u16 *pal16)
{
    for (int i = 0; i < 16; i++)            // CPU copy: callers may pass DTCM stack buffers
        SPRITE_PALETTE[16 * p + i] = pal16[i];
}

// ------------------------------------------------------------------ frame streaming
// Sprite art stays in main RAM; VRAM only holds what is on screen. Every OAM entry that shows
// streamed art owns one VRAM cell (allocated the first time, re-allocated if it needs a bigger
// shape). When the frame it shows changes, the copy is queued and done at the next vblank,
// together with the OAM update that points at it, so nothing tears. VRAM use therefore grows with
// the number of sprites on screen, not with how many frames or how big the loaded art is.
typedef struct { u16 *vram; SpriteSize size; const u8 *shown; } StreamCell;
static StreamCell sCell[128];
typedef struct { u16 *dst; const u8 *src; u16 bytes; bool sparse; } Upload;   // sparse: a MOB2 chunk (Gfx_Unsparse)
static Upload sQueue[64];
static u8 sQueued;
u32 gStreamFrame;                           // vblanks that uploaded: what was unpacked for one is done with
u32 gStreamBytes;                           // uploaded at the last vblank (debug page)

static u16 BytesFor(SpriteSize s)           // 4bpp
{
    return (u16)(SPRITE_SIZE_PIXELS(s) / 2);
}

// a cell given back: nothing queued may land there any more (the block may be another sprite's the same frame, and a
// queued copy kept its old length: a 2 KB copy into a 512-byte cell ran over the next ones)
static void CellFree(StreamCell *c)
{
    if (!c->vram)
        return;
    u8 n = 0;
    for (u8 i = 0; i < sQueued; i++)
        if (sQueue[i].dst != c->vram)
            sQueue[n++] = sQueue[i];
    sQueued = n;
    oamFreeGfx(&oamMain, c->vram);
    *c = (StreamCell){0};
}

// no block left: the cells of sprites not showing go back (they take a new one when drawn). Not the mount's: its
// cell may be drawn by another id (mount.c).
static bool Reclaim(int keep)
{
    int n = 0;
    for (int i = 0; i < 128; i++)
        if (i != keep && i != OAM_MOUNT && sCell[i].vram && !oamMain.oamMemory[i].isRotateScale &&
            oamMain.oamMemory[i].isHidden) {
            CellFree(&sCell[i]);
            n++;
        }
    Log("sprite VRAM full: %d hidden cells given back", n);
    return n > 0;
}

void Gfx_DropCell(int oamId) { CellFree(&sCell[oamId & 127]); }

static u16 *StreamAny(int oamId, const u8 *src, SpriteSize size, bool sparse)
{
    StreamCell *c = &sCell[oamId & 127];
    if (!c->vram || c->size != size) {
        CellFree(c);
        c->vram = oamAllocateGfx(&oamMain, size, SpriteColorFormat_16Color);
        if (!c->vram && Reclaim(oamId & 127))
            c->vram = oamAllocateGfx(&oamMain, size, SpriteColorFormat_16Color);
        for (int mark = 0; mark < 2 && !c->vram; mark++)
            if (AreaFx_GiveVram(mark))
                c->vram = oamAllocateGfx(&oamMain, size, SpriteColorFormat_16Color);
        if (!c->vram)
            Asset_Fail("sprite VRAM full (stream)", NULL);
        c->size = size;
        c->shown = NULL;
    }
    if (c->shown != src) {
        for (u8 i = 0; i < sQueued; i++)        // already queued for this cell this frame: replace it
            if (sQueue[i].dst == c->vram) {
                sQueue[i].src = src;
                sQueue[i].sparse = sparse;
                c->shown = src;
                return c->vram;
            }
        if (sQueued < sizeof sQueue / sizeof sQueue[0]) {
            sQueue[sQueued++] = (Upload){ c->vram, src, BytesFor(size), sparse };
            c->shown = src;
        } else {                                // not queued = not `shown`: asked again when next drawn.
            static bool sSaid;                  // (39 sprite ids stream at most, the queue holds 64: the diary says
            if (!sSaid)                         // if that ever changes)
                Log("stream queue full");
            sSaid = true;
        }
    }
    return c->vram;
}

// A sprite drawn hidden this frame (off screen, a blink) needs no new pixels: once it has a cell of the right shape,
// it keeps it and nothing is queued (perf: off-screen monsters on a big map were re-uploading every
// animation frame, up to 2 KB each, all in the vblank window). The frame it should show is queued the first frame
// it is drawn visible, and lands in VRAM at the same vblank as the OAM entry that shows it, as any frame change.
u16 *Gfx_Stream(int oamId, const u8 *src, SpriteSize size) { return StreamAny(oamId, src, size, false); }

u16 *Gfx_StreamIf(int oamId, const u8 *src, SpriteSize size, bool shown)
{
    const StreamCell *c = &sCell[oamId & 127];
    if (!shown && c->vram && c->size == size)
        return c->vram;
    return StreamAny(oamId, src, size, false);
}

u16 *Gfx_StreamSparse(int oamId, const u8 *blk, SpriteSize size, bool shown)
{
    const StreamCell *c = &sCell[oamId & 127];
    if (!shown && c->vram && c->size == size)
        return c->vram;
    return StreamAny(oamId, blk, size, true);
}

// art packed in RAM (construct.c): the cell shows `name`, its unpacked copy `src` lives only till the vblank
bool Gfx_StreamHas(int oamId, const u8 *name, SpriteSize size)
{
    const StreamCell *c = &sCell[oamId & 127];
    return c->vram && c->size == size && c->shown == name;
}
void Gfx_StreamName(int oamId, const u8 *src, const u8 *name)
{
    if (sCell[oamId & 127].shown == src)
        sCell[oamId & 127].shown = name;
}
u16 *Gfx_StreamCell(int oamId, SpriteSize size)          // what it shows now, NULL = nothing yet
{
    const StreamCell *c = &sCell[oamId & 127];
    return c->vram && c->size == size && c->shown ? c->vram : NULL;
}

// (memory) a MOB2 chunk: u32 mask[2], then the tiles whose bit is set (32 bytes each); the rest are clear.
// Word reads and writes only (dst may be VRAM, which takes no byte writes). ~2 KB of VRAM writes for a 64x64 cell,
// about what the DMA copy of the dense frame cost.
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) void Gfx_Unsparse(const u8 *blk, u32 *dst, u32 tiles)
{
    const u32 *m = (const u32 *)blk;
    const u32 *src = m + 2;
    u32 bits = m[0];
    for (u32 t = 0; t < tiles; t++) {
        if (t == 32)
            bits = m[1];
        if (bits & 1) {
            dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = src[3];
            dst[4] = src[4]; dst[5] = src[5]; dst[6] = src[6]; dst[7] = src[7];
            src += 8;
        } else {
            dst[0] = 0; dst[1] = 0; dst[2] = 0; dst[3] = 0; dst[4] = 0; dst[5] = 0; dst[6] = 0; dst[7] = 0;
        }
        bits >>= 1;
        dst += 8;
    }
}

static const u32 kClearChunk[2] = { 0, 0 };      // every all-clear chunk (offset 0)

const u8 *Gfx_MobChunk(const MobGfx *g, u8 frame, u8 chunk)
{
    if (frame >= g->hdr.frameCount)
        frame = 0;
    if (!g->chunkOff)
        return NULL;
    u16 o = g->chunkOff[frame * g->chunks + chunk];
    return o ? g->buf + (u32)o * 4 : (const u8 *)kClearChunk;
}

u16 *Gfx_MobStream(int oamId, const MobGfx *g, u8 frame, u8 chunk, SpriteSize size, bool shown)
{
    if (frame >= g->hdr.frameCount)
        frame = 0;
    if (!g->chunkOff)
        return Gfx_StreamIf(oamId, g->tiles + frame * g->hdr.frameBytes + chunk * 2048u, size, shown);
    return Gfx_StreamSparse(oamId, Gfx_MobChunk(g, frame, chunk), size, shown);
}

bool Gfx_MobDense(const MobGfx *g, u8 frame, u32 *dst)
{
    if (frame >= g->hdr.frameCount)
        frame = 0;
    if (!g->chunkOff) {
        memcpy(dst, g->tiles + frame * g->hdr.frameBytes, g->hdr.frameBytes);
        return true;
    }
    u32 cb = g->hdr.frameBytes / g->chunks;
    for (u8 c = 0; c < g->chunks; c++)
        Gfx_Unsparse(Gfx_MobChunk(g, frame, c), dst + c * cb / 4, cb / 32);
    return true;
}

void Gfx_StreamForget(void)
{
    for (int i = 0; i < 128; i++)
        sCell[i].shown = NULL;              // art buffers were freed: never trust a stale pointer
    sQueued = 0;
}

void Gfx_StreamVblank(void)
{
    gStreamFrame++;
    gStreamBytes = 0;
    for (u8 i = 0; i < sQueued; i++) {
        if (sQueue[i].sparse)
            Gfx_Unsparse(sQueue[i].src, (u32 *)sQueue[i].dst, sQueue[i].bytes / 32);
        else
            dmaCopy(sQueue[i].src, sQueue[i].dst, sQueue[i].bytes);
        gStreamBytes += sQueue[i].bytes;
    }
    sQueued = 0;
}

// ------------------------------------------------------------------ the scanline's sprite budget
//  The sprite hardware has so many cycles a scanline:
// a sprite's width, 10 + twice the box's width for an affine one (a squashed monster or a big crit: 266). Once they're
// spent the sprites later in OAM lose that line, monsters and NPCs among them (damage numbers and effects come first).
// Emulators draw everything. Measured: a Necromancer with summons on a 15-monster floor asked for 3,472 on one line.
// GBATEK gives the GBA's 1,210 (304 dots x 4 cycles - 6); the DS has 6 cycles a dot, 355 dots: ~2,120, not documented.
// Over LINE_BUDGET the oldest damage numbers on those lines are left out, then effects; from LINE_TIGHT on monsters
// don't squash (Gfx_LineTight: the last frame's). Worked out in 8-line bands.
#define LINE_BUDGET 1900
#define LINE_TIGHT  1500
static bool sTight;
bool Gfx_LineTight(void) { return sTight; }

static int SpriteLines(const SpriteEntry *e, int *y0, int *y1)      // its cost a line (0: not shown) and its bands
{
    static const u8 kW[3][4] = { { 8, 16, 32, 64 }, { 16, 32, 32, 64 }, { 8, 8, 16, 32 } };
    static const u8 kH[3][4] = { { 8, 16, 32, 64 }, { 8, 8, 16, 32 }, { 16, 32, 32, 64 } };
    if ((!e->isRotateScale && e->isHidden) || e->shape > 2)
        return 0;
    int w = kW[e->shape][e->size], h = kH[e->shape][e->size], c = w;
    if (e->isRotateScale) {
        if (e->isSizeDouble)
            w *= 2, h *= 2;
        c = 10 + 2 * w;
    }
    int y = e->y >= 192 ? (int)e->y - 256 : e->y;
    *y0 = y < 0 ? 0 : y >> 3;
    *y1 = (y + h - 1) >> 3;
    if (*y1 > 23)
        *y1 = 23;
    return *y1 < *y0 ? 0 : c;
}

void Gfx_LineBudget(void)
{
    static u16 band[24];
    memset(band, 0, sizeof band);
    int y0, y1, worst = 0;
    for (int i = 0; i < 128; i++) {
        int c = SpriteLines(&oamMain.oamMemory[i], &y0, &y1);
        for (int b = y0; c && b <= y1; b++) {
            band[b] = (u16)(band[b] + c);
            if (band[b] > worst)
                worst = band[b];
        }
    }
    static u8 sCalm;                            // and half a second on: without the squash the line has
    if (worst > LINE_TIGHT)                     // room again, so it came and went every other frame
        sCalm = 30;
    else if (sCalm)
        sCalm--;
    sTight = sCalm != 0;
    if (worst <= LINE_BUDGET)
        return;
    static u16 sOver;                           // the diary: the first time a session, then every ~minute of it
    if ((sOver++ & 2047) == 0)
        Log("sprites: a line wants %d cycles, %u monsters", worst, gMobCount);
    // a number / effect left out is over for good: hidden this frame and back the next, it flickered
    for (int guard = 0; guard < 2 * (OAM_FX_LAST - OAM_FX_FIRST + 1 + DMG_NUMS); guard++) {
        int best = -1;
        u8 bestAge = 0;
        for (int i = 0; i <= OAM_DMG2_LAST; i++) {          // the oldest damage number on a line that's over
            u8 age;
            if ((i > OAM_DMG_LAST && i < OAM_DMG2_FIRST) || !DmgNum_AgeAt(i, &age))
                continue;
            int c = SpriteLines(&oamMain.oamMemory[i], &y0, &y1);
            bool over = false;
            for (int b = y0; c && b <= y1; b++)
                over |= band[b] > LINE_BUDGET;
            if (over && (best < 0 || age > bestAge)) {
                best = i;
                bestAge = age;
            }
        }
        int fxLast = AreaFx_Active() ? OAM_AREA_FIRST - 1 : OAM_FX_LAST;  // the area effect stays
        for (int i = OAM_FX_FIRST; i <= fxLast && best < 0; i++) {          // ... then an effect
            int c = SpriteLines(&oamMain.oamMemory[i], &y0, &y1);
            for (int b = y0; c && b <= y1; b++)
                if (band[b] > LINE_BUDGET)
                    best = i;
        }
        if (best < 0)
            break;
        int c = SpriteLines(&oamMain.oamMemory[best], &y0, &y1);
        for (int b = y0; b <= y1; b++)
            band[b] = (u16)(band[b] - c);
        Gfx_Hide(best);
        if (best <= OAM_DMG2_LAST)
            DmgNum_DropAt(best);
        else
            Fx_DropAt(best);
    }
}

// the diary's sprite line, 2 s into each map and at midnight: monsters alive, on screen, and of those
// hidden (should be 0); cells and their VRAM; palettes free.
void Gfx_LogSprites(const char *when)
{
    u32 b = 0, n = Gfx_StreamCells(&b), alive = 0, on = 0, hid = 0;
    for (u32 i = 0; i < gMobCount; i++) {
        s32 sx, sy;
        if (!Mobs_Alive(i))
            continue;
        alive++;
        if (!Gfx_ToScreen(FX_INT(gMobs[i].body.x) - 4, FX_INT(gMobs[i].body.y) - 16, 8, 8, &sx, &sy))
            continue;
        on++;
        int o = Mobs_OamOf((int)i);                 // (sprites go to the monsters on screen)
        if (o < 0) {
            hid++;
            continue;
        }
        const SpriteEntry *e = &oamMain.oamMemory[o];
        hid += (!e->isRotateScale && e->isHidden) || !sCell[o].vram;
    }
    Log("%s: %lu/%u monsters alive, %lu on screen, %lu hidden, %lu cells %lu KB, %u palettes free", when,
        (unsigned long)alive, gMobCount, (unsigned long)on, (unsigned long)hid, (unsigned long)n,
        (unsigned long)(b / 1024), Pal_FreeCount());
}

u32 Gfx_StreamCells(u32 *vramBytes)
{
    u32 n = 0, b = 0;
    for (int i = 0; i < 128; i++)
        if (sCell[i].vram) {
            n++;
            b += (BytesFor(sCell[i].size) + 255) & ~255u;   // 1D_256 mapping: 256-byte granules
        }
    if (vramBytes)
        *vramBytes = b;
    return n;
}

// ------------------------------------------------------------------ loaded monster species
// Loaded species live in MOB_SLOTS slots (a map's species + the always-resident player forms +
// pet / mount / townsfolk / bosses added later). Each keeps its decompressed file in RAM and owns
// one pooled palette. Shinies borrow one more pooled palette per species, per map.
static MobId sSlotSpecies[MOB_SLOTS];           // species in each slot, MOB_NONE = free
static u8 sSpeciesSlot[MOB_SPECIES_COUNT];      // slot of each species, 0xFF = not loaded
static bool sSlotsInit;

static void InitSlots(void)
{
    if (sSlotsInit)
        return;
    memset(sSlotSpecies, 0xFF, sizeof sSlotSpecies);
    memset(sSpeciesSlot, 0xFF, sizeof sSpeciesSlot);
    memset(sShinyPal, 0xFF, sizeof sShinyPal);
    memset(sRotPal, 0xFF, sizeof sRotPal);
    sSlotsInit = true;
}

static void UnloadSlot(u8 slot)
{
    MobGfx *g = &sSlot[slot];
    if (!g->loaded)
        return;
    MobId s = sSlotSpecies[slot];
    if (sShinyPal[s] != 0xFF) {
        Pal_Free(sShinyPal[s]);
        sShinyPal[s] = 0xFF;
    }
    if (sRotPal[s] != 0xFF) {
        Pal_Free(sRotPal[s]);
        sRotPal[s] = 0xFF;
    }
    Pal_Free(g->pal);
    free(g->buf);
    Gfx_StreamForget();
    g->loaded = false;
    g->buf = NULL;
    sSpeciesSlot[s] = 0xFF;
    sSlotSpecies[slot] = MOB_NONE;
    Sfx_MobUnload(s);                   // its hit / death cries leave RAM with its art (sfx.c)
}

#define BIG_BODY (48 * 1024)
u32 Gfx_BigNext(MobId s)
{
    const BossFightDef *bf = Mob_BossFight(s);
    u32 n = bf && bf->becomes != MOB_NONE ? Asset_RawSize(gMobFiles[bf->becomes]) : 0;
    return n > BIG_BODY ? n : 0;
}

// false = no palette left (nothing changed)
static bool LoadMob(MobId s, u8 slot)
{
    u8 pal = Pal_Alloc();
    if (pal == 0xFF)
        return false;
    u32 bytes = 0;
    Asset_NextAtLeast(Gfx_BigNext(s));
    u8 *buf = Asset_Load(gMobFiles[s], &bytes);
    if (!buf) {                         // no memory: the palette back, the caller decides
        Pal_Free(pal);
        return false;
    }
    bool sparse = memcmp(buf, "MOB2", 4) == 0;
    if (!sparse && memcmp(buf, "MOB1", 4) != 0)
        Asset_Fail("mob gfx missing or corrupt", gMobFiles[s]);
    MobGfx *g = &sSlot[slot];
    memcpy(&g->hdr, buf, sizeof g->hdr);
    sassert(g->hdr.seqLen <= sizeof g->seq, "mob anim too long");
    const u8 *p = buf + sizeof(MobFileHeader);
    memcpy(g->seq, p, g->hdr.seqLen);
    memcpy(g->delay, p + g->hdr.seqLen, g->hdr.seqLen);
    const u8 *body = buf + ((sizeof(MobFileHeader) + 2 * g->hdr.seqLen + 3) & ~3u);
    g->chunkOff = sparse ? (const u16 *)body : NULL;
    g->tiles = sparse ? NULL : body;
    g->shift = sparse && g->hdr.shiftOff4 ? (const s8 *)(buf + g->hdr.shiftOff4 * 4) : NULL;
    g->chunks = g->hdr.frameBytes > 2048 ? (u8)(g->hdr.frameBytes / 2048) : 1;
    if (!sparse)                        // MOB1's dense frames go by DMA, which reads RAM
        DC_FlushRange(buf, (body - buf) + g->hdr.frameCount * g->hdr.frameBytes);
    g->size = Gfx_SizeFor(g->hdr.w, g->hdr.h);
    g->bytes = bytes;
    g->buf = buf;                       // frames stay in RAM, tile-sparse: expanded into VRAM per sprite (no DMA)
    g->pal = pal;
    Pal_Write(pal, g->hdr.pal);
    g->loaded = true;
    sSlotSpecies[slot] = s;
    sSpeciesSlot[s] = slot;
    Sfx_MobLoad(s);                     // and its hit / death cries (sfx.c)
    return true;
}

void Gfx_LoadMobSet(const MobId *species, u8 count)
{
    InitSlots();
    MobId want[MOB_SLOTS + 8];
    u8 n = 0;
    for (u8 c = 0; c < CLASS_COUNT; c++) {          // the classes' own forms (the pig): always resident (character
        MobId f = gClasses[c].form;                 // select draws any slot's hero before its class is known)
        bool dup = false;
        for (u8 i = 0; i < n; i++)
            dup |= want[i] == f;
        if (f < MOB_SPECIES_COUNT && !dup)
            want[n++] = f;
    }
    {                                               // + this hero's other forms: its evolution stage, a buff form
        MobId more[4];                              // (no longer every form of every class)
        u8 k = Skill_FormsWanted(more, 4);
        for (u8 j = 0; j < k; j++) {
            bool dup = false;
            for (u8 i = 0; i < n; i++)
                dup |= want[i] == more[j];
            if (!dup)
                want[n++] = more[j];
        }
    }
    // (bughunt) bound in entries, not bytes: MobId is u16, "n < sizeof want" allowed 40 into a 20-entry
    // array (latent: maps have at most 8 species today)
    for (u8 i = 0; i < count && n < sizeof want / sizeof want[0]; i++)
        if (species[i] < MOB_SPECIES_COUNT)
            want[n++] = species[i];
    Gfx_DropLooks();                                // townsfolk looks are per map
    for (int s = 0; s < MOB_SPECIES_COUNT; s++) {   // shiny and Spellrotted recolours are per map
        if (sShinyPal[s] != 0xFF) {
            Pal_Free(sShinyPal[s]);
            sShinyPal[s] = 0xFF;
        }
        if (sRotPal[s] != 0xFF) {
            Pal_Free(sRotPal[s]);
            sRotPal[s] = 0xFF;
        }
    }
    // free slots whose species this map doesn't use (species already loaded keep their slot)
    for (u8 slot = 0; slot < MOB_SLOTS; slot++) {
        if (sSlotSpecies[slot] == MOB_NONE)
            continue;
        bool keep = false;
        for (u8 i = 0; i < n; i++)
            keep |= want[i] == sSlotSpecies[slot];
        if (!keep)
            UnloadSlot(slot);
    }
    Construct_Map(count > 0);
    Construct_Sync(false);                          // what another class's hero left goes first
    for (u8 i = 0; i < n; i++) {
        if (sSpeciesSlot[want[i]] != 0xFF)
            continue;
        u8 slot = 0;
        while (slot < MOB_SLOTS && sSlotSpecies[slot] != MOB_NONE)
            slot++;
        if (slot == MOB_SLOTS)
            Asset_Fail("too many mob species on this map", gMobFiles[want[i]]);
        if (!LoadMob(want[i], slot))
            Asset_Fail("no palette or memory for this map's monsters", gMobFiles[want[i]]);
    }
    Construct_Sync(true);                           // the hero's own machines, after the map's monsters have theirs
}

bool Gfx_AddMob(MobId s)
{
    InitSlots();
    if (s >= MOB_SPECIES_COUNT)
        return false;
    if (sSpeciesSlot[s] != 0xFF)
        return true;                            // already on this map
    u8 slot = 0;
    while (slot < MOB_SLOTS && sSlotSpecies[slot] != MOB_NONE)
        slot++;
    if (slot < MOB_SLOTS && (LoadMob(s, slot) || (Construct_GiveRoom() && LoadMob(s, slot))))
        return true;
    static MobId sSaid = MOB_NONE;              // false: no slot or palette left (asked every frame while a boss is
    if (sSaid != s)                             // due: one line)
        Log("no room for species %u (%s): %s, heap free %lu KB", (unsigned)s, gMobFiles[s],
            slot < MOB_SLOTS ? "palette or memory" : "slot", (unsigned long)Log_HeapFreeKb());
    sSaid = s;
    return false;
}

void Gfx_DropVariants(MobId s, bool shiny, bool rot)
{
    InitSlots();
    if (s >= MOB_SPECIES_COUNT)
        return;
    if (shiny && sShinyPal[s] != 0xFF) {
        Pal_Free(sShinyPal[s]);
        sShinyPal[s] = 0xFF;
    }
    if (rot && sRotPal[s] != 0xFF) {
        Pal_Free(sRotPal[s]);
        sRotPal[s] = 0xFF;
    }
}

void Gfx_LogMobs(void)                          // test runs: whose pictures are in RAM
{
    for (u8 i = 0; gTest.on && i < MOB_SLOTS; i++)
        if (sSlotSpecies[i] != MOB_NONE)
            Log("test: in RAM %s, %lu B", gMobFiles[sSlotSpecies[i]], (unsigned long)Asset_RawSize(gMobFiles[sSlotSpecies[i]]));
}

void Gfx_DropMob(MobId s)
{
    InitSlots();
    if (s < MOB_SPECIES_COUNT && sSpeciesSlot[s] != 0xFF)
        UnloadSlot(sSpeciesSlot[s]);
}

const MobGfx *Gfx_Mob(MobId species)
{
    u8 slot = species < MOB_SPECIES_COUNT ? sSpeciesSlot[species] : 0xFF;
    return slot == 0xFF ? NULL : &sSlot[slot];
}

u8 Gfx_MobPal(MobId species)
{
    const MobGfx *g = Gfx_Mob(species);
    return g ? g->pal : 0;
}

// RGB15 hue rotation by `deg` with a small saturation boost; dark outlines and greys barely move.
static u16 HueShift(u16 c, int deg)
{
    int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    int d = mx - mn;
    if (d == 0)
        return c;
    int h;                                          // 0..359
    if (mx == r)      h = 60 * (g - b) / d + (g < b ? 360 : 0);
    else if (mx == g) h = 60 * (b - r) / d + 120;
    else              h = 60 * (r - g) / d + 240;
    h = (h + deg) % 360;
    d = d * 9 / 8;                                  // a touch more saturated
    if (d > mx) d = mx;
    mn = mx - d;
    int x = d * (60 - abs(h % 120 - 60)) / 60;      // chroma ramp within the sextant
    int rr, gg, bb;
    switch (h / 60) {
    case 0:  rr = mx; gg = mn + x; bb = mn; break;
    case 1:  rr = mn + x; gg = mx; bb = mn; break;
    case 2:  rr = mn; gg = mx; bb = mn + x; break;
    case 3:  rr = mn; gg = mn + x; bb = mx; break;
    case 4:  rr = mn + x; gg = mn; bb = mx; break;
    default: rr = mx; gg = mn; bb = mn + x; break;
    }
    return (u16)(rr | (gg << 5) | (bb << 10) | (c & 0x8000));
}

u8 Gfx_ShinyPal(MobId species)
{
    const MobGfx *g = Gfx_Mob(species);
    if (!g)
        return 0xFF;
    if (sShinyPal[species] != 0xFF)
        return sShinyPal[species];
    u8 p = Pal_Alloc();
    if (p == 0xFF)
        return 0xFF;                                     // every palette in use: no shiny this time
    // one of three looks per species (like a shiny form): +120, +180 or +240 degrees
    static const u16 kDeg[3] = { 120, 180, 240 };
    int deg = kDeg[gMobHash[species] % 3];
    u16 pal[16];
    const u16 *src = g->hdr.pal;
    pal[0] = src[0];
    for (int i = 1; i < 16; i++)
        pal[i] = HueShift(src[i], deg);
    Pal_Write(p, pal);
    sShinyPal[species] = p;
    return p;
}

// the Spellrotted look, for the plague zones (mob.c): every tone
// drained three quarters of the way to its grey and pulled toward rot green (the grade daylight.c puts over a plagued
// zone, in the same family), a little darker; outlines stay. The brightest strongly coloured tone (eyes, a gem, a
// glow) turns a sick yellow, so the face still reads.
static u16 RotTone(u16 c, bool glow)
{
    int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    int L = (r * 77 + g * 150 + b * 29) >> 8;
    if (glow)
        return (u16)(27 | (29 << 5) | (9 << 10) | (c & 0x8000));
    if (L < 4)
        return c;
    r = (r + 3 * L) / 4 + 1;
    g = (g + 3 * L) / 4 + 3;
    b = (b + 3 * L) / 4 - 2;
    r = r * 29 / 32, g = g * 29 / 32, b = b * 29 / 32;
    r = r < 0 ? 0 : r > 31 ? 31 : r;
    g = g < 0 ? 0 : g > 31 ? 31 : g;
    b = b < 0 ? 0 : b > 31 ? 31 : b;
    return (u16)(r | (g << 5) | (b << 10) | (c & 0x8000));
}

u8 Gfx_RotPal(MobId species)
{
    const MobGfx *g = Gfx_Mob(species);
    if (!g)
        return 0xFF;
    if (sRotPal[species] != 0xFF)
        return sRotPal[species];
    if (Pal_FreeCount() < 2)                        // one stays free (a shiny, an aura, a portal): rot is common
        return 0xFF;
    u8 p = Pal_Alloc();
    if (p == 0xFF)
        return 0xFF;
    const u16 *src = g->hdr.pal;
    int glow = -1, best = 0;                        // the brightest strongly coloured tone
    for (int i = 1; i < 16; i++) {
        int r = src[i] & 31, gg = (src[i] >> 5) & 31, b = (src[i] >> 10) & 31;
        int mx = r > gg ? (r > b ? r : b) : (gg > b ? gg : b), mn = r < gg ? (r < b ? r : b) : (gg < b ? gg : b);
        int score = (mx - mn) * 2 + mx;
        if (mx >= 20 && mx - mn >= 12 && score > best)
            best = score, glow = i;
    }
    u16 pal[16];
    pal[0] = src[0];
    for (int i = 1; i < 16; i++)
        pal[i] = RotTone(src[i], i == glow);
    Pal_Write(p, pal);
    sRotPal[species] = p;
    return p;
}

// ------------------------------------------------------------------ townsfolk looks
// A recoloured copy of a species' palette: skin tones (warm, mid-saturated, fairly light) move along a
// skin ramp, every other clearly coloured entry (hair, clothes) turns by a hue; greys, whites and outlines
// stay. One pooled palette per (species, look), freed with the map like shiny palettes.
#define VAR_MAX 8
static struct { MobId species; u8 look, pal; } sVar[VAR_MAX];

static void ToHsv(u16 c, int *h, int *s, int *v)
{
    int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b), d = mx - mn;
    *v = mx;
    *s = mx ? d * 100 / mx : 0;
    if (!d) { *h = 0; return; }
    int hh = mx == r ? 60 * (g - b) / d : mx == g ? 60 * (b - r) / d + 120 : 60 * (r - g) / d + 240;
    *h = (hh + 360) % 360;
}

static u16 Scale(u16 c, int pct)                // brighter / darker, keeps hue
{
    int r = (c & 31) * pct / 100, g = ((c >> 5) & 31) * pct / 100, b = ((c >> 10) & 31) * pct / 100;
    return (u16)((r > 31 ? 31 : r) | ((g > 31 ? 31 : g) << 5) | ((b > 31 ? 31 : b) << 10));
}

u8 Gfx_LookPal(MobId species, u8 look)
{
    const MobGfx *g = Gfx_Mob(species);
    if (!g || !look)
        return g ? g->pal : 0xFF;
    for (u8 i = 0; i < sVarCount; i++)
        if (sVar[i].species == species && sVar[i].look == look)
            return sVar[i].pal;
    if (sVarCount >= VAR_MAX || Pal_FreeCount() <= 1)    // keep one palette spare for whoever loads next
        return g->pal;
    static const s16 kSkin[5] = { 100, 112, 82, 64, 92 };    // % brightness: base, fair, tan, deep, olive-ish
    static const s16 kHue[5] = { 0, 70, 150, 220, 300 };     // hair / clothes hue turn
    u16 pal[16];
    pal[0] = g->hdr.pal[0];
    for (int i = 1; i < 16; i++) {
        u16 c = g->hdr.pal[i];
        int h, s, v;
        ToHsv(c, &h, &s, &v);
        bool skin = h >= 8 && h <= 45 && s >= 18 && s <= 70 && v >= 16;
        if (skin)
            pal[i] = Scale(c, kSkin[look % 5]);
        else if (s >= 30 && v >= 8)
            pal[i] = HueShift(c, kHue[look % 5]);
        else
            pal[i] = c;                             // greys, whites, outlines
    }
    u8 p = Pal_Alloc();
    if (p == 0xFF)
        return g->pal;
    Pal_Write(p, pal);
    sVar[sVarCount++] = (typeof(sVar[0])){ species, look, p };
    return p;
}

void Gfx_DropLooks(void)
{
    for (u8 i = 0; i < sVarCount; i++)
        Pal_Free(sVar[i].pal);
    sVarCount = 0;
}

u16 *Gfx_MobFrame(int oamId, MobId species, u8 frame)
{
    const MobGfx *g = Gfx_Mob(species);
    if (frame >= g->hdr.frameCount)
        frame = 0;
    return Gfx_MobStream(oamId, g, frame, 0, g->size, true);
}

u16 *Gfx_MobFrameIf(int oamId, MobId species, u8 frame, bool shown)
{
    const MobGfx *g = Gfx_Mob(species);
    if (frame >= g->hdr.frameCount)
        frame = 0;
    return Gfx_MobStream(oamId, g, frame, 0, g->size, shown);
}

#define HUD_STRIP_PX 16
// The camera's height while it follows the hero.
// It doesn't move with every step of the ground or a jump.
// Nor does it
// stay behind: it held the feet up to 40 px above centre for good, so after Peridot's first stairs half the screen
// was ground. On the ground, a change of height past CAM_BUMP px starts one glide that ends with the hero
// centred. In the air it keeps to the ground last stood on, inside a band; a rope or a fall past it is followed.
#define CAM_BUMP    12
#define CAM_DZ_UP   40
#define CAM_DZ_DOWN 20
#define CAM_GLIDE_MAX (3 << 8)          // px a frame, 24.8: a walk up stairs is kept up with
void Camera_Follow(s32 targetX, s32 targetY, bool hero, bool grounded)
{
    static s32 sY;                      // 24.8
    static bool sGlide;
    // Look slightly above the feet; ease toward the target (1/8 per frame).
    s32 tx = clamp_s32(targetX - SCREEN_WIDTH / 2, 0, gLevel.pixelW - SCREEN_WIDTH);
    // the bottom 16 px are the opaque HUD strip: let the camera run that far past the floor so feet on the
    // lowest platform stay in view (the hero vanished under the HUD in Eastern Barrens)
    s32 ty = clamp_s32(targetY - 36 - SCREEN_HEIGHT / 2, 0, gLevel.pixelH - SCREEN_HEIGHT + HUD_STRIP_PX);
    gCamera.x += (tx - gCamera.x + (tx > gCamera.x ? 7 : -7)) / 8;
    if (sY >> 8 != gCamera.y) {         // placed by something else (a new map, a scene)
        sY = gCamera.y << 8;
        sGlide = false;
    }
    s32 dy = ty - gCamera.y;
    if (!hero || (!grounded && (dy > CAM_DZ_DOWN || dy < -CAM_DZ_UP))) {
        if (hero)
            dy += dy > 0 ? -CAM_DZ_DOWN : CAM_DZ_UP;
        if (dy)
            gCamera.y += (dy + (dy > 0 ? 7 : -7)) / 8;
        sY = gCamera.y << 8;
        sGlide = false;
        return;
    }
    if (!grounded)
        return;
    if (dy > CAM_BUMP || dy < -CAM_BUMP)
        sGlide = true;
    if (!sGlide)
        return;
    s32 d = (ty << 8) - sY, step = clamp_s32(d / 12, -CAM_GLIDE_MAX, CAM_GLIDE_MAX);
    if (d > -128 && d < 128) {
        sY = ty << 8;
        sGlide = false;
    } else {
        sY += step > -64 && step < 64 ? (d > 0 ? 64 : -64) : step;
    }
    gCamera.y = sY >> 8;
}

void Camera_Apply(void)
{
    // Parallax: hills at 1/2, sky at 1/4. The hills' +32 offset keeps their
    // base hidden behind the ground at every camera height. Screen shake (feel.c) moves every
    // world layer by the same amount; hfx.c bends them per scanline on top of these bases.
    s32 cx = gCamera.x + gShakeX, cy = gCamera.y + gShakeY;
    Level_Stream(gCamera.x, gCamera.y);     // big maps: fill in what the camera is about to show
    bgSetScroll(gBg[BG_TERRAIN], cx, cy);
    Hfx_SetBase(BG_TERRAIN, cx);
    if (gBackdropW) {                       // area backdrop: slow parallax, never past its edges
        s32 sx = clamp_s32(gCamera.x / 6, 0, gBackdropW > SCREEN_WIDTH ? gBackdropW - SCREEN_WIDTH : 0);
        s32 sy = clamp_s32(gCamera.y / 8, 0, gBackdropH > SCREEN_HEIGHT ? gBackdropH - SCREEN_HEIGHT : 0);
        REG_BG3HOFS = (u16)sx;              // bypass the bg library: BG3's config was set by hand
        REG_BG3VOFS = (u16)sy;
        Hfx_SetBase(BG_SKY, sx);
        if (sFgOn) {                        // the foreground moves with the terrain (and its HBlank waves)
            bgSetScroll(gBg[BG_HILLS], cx, cy);
            Hfx_SetBase(BG_HILLS, cx);
        }
        return;
    }
    bgSetScroll(gBg[BG_HILLS], gCamera.x / 2, gCamera.y / 2 + 32);
    bgSetScroll(gBg[BG_SKY], gCamera.x / 4, gCamera.y / 4);
    Hfx_SetBase(BG_HILLS, gCamera.x / 2);
    Hfx_SetBase(BG_SKY, gCamera.x / 4);
}

bool Gfx_ToScreen(s32 worldX, s32 worldY, s32 w, s32 h, s32 *sx, s32 *sy)
{
    *sx = worldX - gCamera.x - gShakeX;
    *sy = worldY - gCamera.y - gShakeY;
    return *sx > -w && *sx < SCREEN_WIDTH && *sy > -h && *sy < SCREEN_HEIGHT;
}
