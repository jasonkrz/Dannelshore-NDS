#include "level.h"
#include "croft.h"
#include "daylight.h"
#include "croftmend.h"
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include "asset.h"
#include "gfx.h"
#include "prof.h"
#include "gen/assets.h"

static bool sViewOnly;                 // Level_LoadView: no monster sheets
static bool sViewFailed;               // Level_LoadView: no block for the map (the caller shows another)

Level gLevel;

#define ART_TILE_BASE_BG 4                  // art maps' own tiles: 64..96 KB of the main BG (bank A)

// ------------------------------------------------------------------ map streaming
// Maps bigger than the 64x32-tile BG are drawn through it as a ring: map tile (x, y) lives at BG
// cell (x & 63, y & 31), and the BG scroll wraps the same way. sWin is the block of map tiles the
// BG holds right now; when the camera moves, only the columns / rows that enter it are written,
// a few tiles outside the screen, so the writes never show.
#define RING_W   64
#define RING_H   32
#define MARGIN_X 8                          // tiles kept beyond each side of the screen
#define MARGIN_Y 3
// the camera goes two rows past the bottom, where the HUD lies. A cutscene takes the HUD off, and those rows
// showed whatever the map before had left there (green ground under the Staffing Agency's floor): they carry on the floor.
#define UNDER    2
static bool sWinValid;
static s32 sWinX, sWinY, sWinW, sWinH;     // tiles

// The foreground (MAP_TEMPLATES.md s5.3): BG2 as a second 512x256 ring at map blocks 3-4 (the hills and
// generated-sky maps, idle while a backdrop shows), same cells as the terrain's.
#define FG_MAP_BASE 3
static inline u16 *FgMap(void) { return (u16 *)((u8 *)BG_GFX + FG_MAP_BASE * 0x800); }

static inline void PutTile(u16 *bg, u16 *fg, s32 x, s32 y)
{
    u32 rx = (u32)x & (RING_W - 1), ry = (u32)y & (RING_H - 1);
    u32 cell = (rx >> 5) * 1024 + ry * 32 + (rx & 31);
    u32 i = (y < gLevel.h ? y : gLevel.h - 1) * gLevel.w + x;       // (under the map: its bottom row again)
    bg[cell] = gLevel.map[i];
    if (fg)
        fg[cell] = gLevel.fg[i];
}

static void PutBlock(u16 *bg, s32 x0, s32 y0, s32 x1, s32 y1)    // [x0, x1) x [y0, y1), clipped
{
    u16 *fg = gLevel.fg ? FgMap() : NULL;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > gLevel.w) x1 = gLevel.w;
    if (y1 > gLevel.h + UNDER) y1 = gLevel.h + UNDER;
    for (s32 y = y0; y < y1; y++)
        for (s32 x = x0; x < x1; x++)
            PutTile(bg, fg, x, y);
}

void Level_Stream(s32 camX, s32 camY)
{
    if (gLevel.w <= RING_W && gLevel.h <= RING_H - UNDER)
        return;                             // the whole map is already in the BG
    s32 w = SCREEN_WIDTH / TILE_SIZE + 1 + 2 * MARGIN_X, h = SCREEN_HEIGHT / TILE_SIZE + 1 + 2 * MARGIN_Y;
    if (w > RING_W) w = RING_W;
    if (h > RING_H) h = RING_H;
    s32 x = (camX >> TILE_SHIFT) - MARGIN_X, y = (camY >> TILE_SHIFT) - MARGIN_Y;
    if (sWinValid && x == sWinX && y == sWinY)
        return;
    u16 *bg = bgGetMapPtr(gBg[BG_TERRAIN]);
    if (!sWinValid || abs(x - sWinX) >= w || abs(y - sWinY) >= h) {
        PutBlock(bg, x, y, x + w, y + h);   // first frame on the map, or a jump: everything
    } else {
        // columns that entered (full new height), then rows that entered (full new width)
        if (x > sWinX) PutBlock(bg, sWinX + w, y, x + w, y + h);
        if (x < sWinX) PutBlock(bg, x, y, sWinX, y + h);
        if (y > sWinY) PutBlock(bg, x, sWinY + h, x + w, y + h);
        if (y < sWinY) PutBlock(bg, x, y, x + w, sWinY);
    }
    sWinX = x;
    sWinY = y;
    sWinW = w;
    sWinH = h;
    sWinValid = true;
}

void Level_Repaint(void) { sWinValid = false; }      // map entries changed: all of them again at the next Level_Stream

// Backdrop (an area's, or a boss arena's own; BKD2): tiles to BG tile base 6 (96..128 KB of bank A, up
// to 1024), a 512x256 map at blocks 5-6, palettes to banks 8-11, 13-15 and 1-2. Kept loaded while the next zone uses
// the same file; its palettes are rewritten on every load (banks 1-2 are the theme's sky / hills).
#define BD_TILE_BASE 6
static const u8 kBdBanks[] = { 8, 9, 10, 11, 13, 14, 15, 1, 2 };
static const char *sBackdrop;
static u16 sBackdropSky;
static u16 sBdPal[sizeof kBdBanks * 16];
static u8 sBdPals;

static void LoadBackdrop(const char *file)
{
    if (!file) {
        sBackdrop = NULL;
        Gfx_SetBackdrop(false);
        return;
    }
    if (file != sBackdrop) {
        u8 *buf = Asset_Load(file, NULL);
        const BackdropHeader *h = (const BackdropHeader *)buf;
        if (!buf || memcmp(h->magic, "BKD2", 4) || h->pals > sizeof kBdBanks || h->tiles > 1024) {
            free(buf);
            sBackdrop = NULL;
            Gfx_SetBackdrop(false);
            return;
        }
        const u16 *pal = (const u16 *)(buf + sizeof *h);
        const u8 *tiles = (const u8 *)(pal + h->pals * 16);
        const u16 *map = (const u16 *)(tiles + h->tiles * 32);
        sBdPals = h->pals;
        memcpy(sBdPal, pal, h->pals * 32);
        DC_FlushRange(buf, sizeof *h + h->pals * 32 + h->tiles * 32 + h->w * h->h * 2);
        dmaCopy(tiles, (u8 *)BG_GFX + BD_TILE_BASE * 0x4000, h->tiles * 32);
        u16 *dst = (u16 *)((u8 *)BG_GFX + 5 * 0x800);           // map blocks 5 (left) + 6 (right)
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 64; x++)
                dst[(x >> 5) * 1024 + y * 32 + (x & 31)] = (x < h->w && y < h->h) ? map[y * h->w + x] : 0;
        gBackdropW = (u16)(h->w * 8);
        gBackdropH = (u16)(h->h * 8);
        sBackdropSky = h->sky;
        free(buf);
        sBackdrop = file;
    }
    for (int i = 0; i < sBdPals; i++)
        for (int c = 0; c < 16; c++)
            BG_PALETTE[kBdBanks[i] * 16 + c] = sBdPal[i * 16 + c];
    Gfx_SetBackdrop(true);
    BG_PALETTE[0] = sBackdropSky;           // behind any gap: the backdrop's own sky
}

// (after a story film) the film wiped bank A, so the next load must
// send the backdrop's tiles and map again even on the same map
void Level_ForgetBackdrop(void) { sBackdrop = NULL; }

// Character select: a picture behind the hero instead of the map (the charter boat's deck), and back.
void Level_ShowScene(const char *file)
{
    LoadBackdrop(file);
    bgHide(gBg[BG_TERRAIN]);
}

void Level_EndScene(void)
{
    LoadBackdrop(gLevel.info ? gLevel.info->backdrop : NULL);
    bgShow(gBg[BG_TERRAIN]);
}

// the
// map streams in: its core (header .. the buildings layer's entries: what the game reads while the map is up) into a
// block of its own size, and its tail (the art tiles, palettes and the buildings' tiles, VRAM's) straight from the
// unpacking ring into VRAM / a palette stage. A two-layer street held a 61 KB block for a moment (core + tail, then cut
// back to the core); it needs its ~25 KB core now, and 4 KB of ring beside it.
typedef struct {
    u8 *core;
    u32 coreN, raw;
    MapFileHeader h;
    bool bad;
    u16 pal[8 * 16] __attribute__((aligned(4)));    // (word-copied into: TailTo)
} MapStream;

static void TailTo(const u8 *p, u32 n, u32 at, u32 from, u32 len, void *dst)    // the part of a piece in [from, from+len)
{
    u32 a = at > from ? at : from, b = at + n < from + len ? at + n : from + len;
    if (a >= b)
        return;
    const u32 *s = (const u32 *)(p + (a - at));                     // (4-aligned: pieces start on 512 B, regions on 4)
    u32 *d = (u32 *)((u8 *)dst + (a - from));
    for (u32 i = 0; i < (b - a) / 4; i++)                           // (VRAM takes 16 / 32-bit writes only)
        d[i] = s[i];
}

static void MapPiece(void *ctx, const u8 *p, u32 n, u32 at)
{
    MapStream *m = ctx;
    if (m->bad)
        return;
    if (at == 0) {                                                  // the first piece holds the 64-byte header
        if (n < sizeof m->h || memcmp(p, "MAP1", 4)) {
            m->bad = true;
            return;
        }
        memcpy(&m->h, p, sizeof m->h);
        m->coreN = m->h.artTiles ? m->h.artTilesOff : m->raw;
        m->core = Asset_Alloc(m->coreN);
        if (!m->core) {
            m->bad = true;
            return;
        }
    }
    if (at < m->coreN)
        memcpy(m->core + at, p, (at + n < m->coreN ? at + n : m->coreN) - at);
    if (!m->h.artTiles)
        return;
    const MapFileHeader *h = &m->h;
    TailTo(p, n, at, h->artTilesOff, h->artTiles * 32u, (u8 *)BG_GFX + ART_TILE_BASE_BG * 0x4000);
    u32 pals = h->artPals < 8 ? h->artPals : 8;
    TailTo(p, n, at, h->artPalOff, pals * 32u, m->pal);
    if (h->bldOff4 && h->bldTiles && gBackdropW)                    // (BG tile base 3; only with a backdrop, as below)
        TailTo(p, n, at, h->bldTilesOff, h->bldTiles * 32u, (u8 *)BG_GFX + 3 * 0x4000);
}

void Level_Drop(void)
{
    free(gLevel.buf);
    gLevel.buf = NULL;
}

void Level_Load(u32 levelId)
{
    const LevelInfo *info = &gLevels[levelId];
    // The old map goes before the new one loads: the heap peak of a map change is one map plus
    // its packed copy, not two maps. Nothing reads gLevel until it is set again below (IRQs never do).
    free(gLevel.buf);
    gLevel = (Level){0};
    // zone theme: swap the terrain / sky / hills palettes (same tiles, different look)
    const u16 *pal = &gThemePal[info->theme * 48];
    dmaCopy(pal, BG_PALETTE, 48 * 2);
    BG_PALETTE[0] = pal[16 + 3];            // backdrop = mid sky
    // The backdrop before the map: its buffer is freed once it is in VRAM, so loading it while no
    // map is held keeps a map change's peak at the bigger of the two instead of both (the boss-mechanics build
    // left Oakhaven's 31 KB backdrop no block next to its map).
    LoadBackdrop(info->backdrop);
    PROF_LOAD(PLOAD_BACKDROP);
    static MapStream ms;                    // (static: the palette stage is 256 B, off the small stack)
    memset(&ms, 0, sizeof ms);
    ms.raw = Asset_RawSize(info->file);
    bool streamed = ms.raw >= sizeof(MapFileHeader) && Asset_LzStream(info->file, MapPiece, &ms) && !ms.bad;
    u8 *buf = streamed ? ms.core : NULL;
    if (!buf) {
        if (ms.core)
            free(ms.core);
        if (ms.coreN && !ms.core)
            Asset_NoMem(info->file, ms.coreN);   // (the block it could not get: Asset_Fail says "not enough memory")
    }
    if (!buf && sViewOnly) {                // only a look at it: no block is no reason to stop the game
        sViewFailed = true;
        return;
    }
    if (!buf || memcmp(buf, "MAP1", 4) != 0)
        Asset_Fail("map missing or corrupt", info->file);
    PROF_LOAD(PLOAD_FILE);

    const MapFileHeader *h = (const MapFileHeader *)buf;
    gLevel = (Level){
        .info = info, .buf = buf, .hdr = h,
        .coll = buf + h->collOff, .map = (const u16 *)(buf + h->mapOff),
        .spawns = (const MobSpawn *)(buf + h->spawnsOff),
        .w = h->w, .h = h->h,
        .pixelW = h->w * TILE_SIZE, .pixelH = h->h * TILE_SIZE,
    };

    // 512x256 text BG = two 32x32 screen blocks side by side. Maps up to 64x32 tiles are written
    // whole; bigger ones are streamed through it as a ring buffer (Level_Stream).
    sWinValid = false;

    // foreground: only while a backdrop frees BG2 (the generated sky keeps its hills there)
    // a street's buildings layer takes BG2 (behind the ground) where the foreground would be
    bool bld = h->bldOff4 && h->bldTiles && gBackdropW;
    gLevel.fg = bld ? (const u16 *)(buf + h->bldOff4 * 4u)
                    : (h->fgOff4 && gBackdropW) ? (const u16 *)(buf + h->fgOff4 * 4u) : NULL;
    Gfx_SetForegroundLayer(gLevel.fg != NULL, bld);
    if (gLevel.w <= RING_W && gLevel.h <= RING_H - UNDER)
        PutBlock(bgGetMapPtr(gBg[BG_TERRAIN]), 0, 0, gLevel.w, gLevel.h + UNDER);
    dmaCopy(gWaterPal, BG_PALETTE + WATER_PAL_BANK * 16, 32);   // fishing ponds' water tiles (pack_assets.py)

    // per-map art: its own tileset at tile base 4 (blank + the theme tiles it uses + art),
    // own palettes; procedural maps use the shared set at tile base 1.
    if (h->artTiles) {
        // the art tiles, and a street's buildings' own (BG tile base 3, 48..64 KB), went to VRAM as the
        // file streamed in (MapPiece); the palettes wait in ms.pal
        // palettes 5-6 of a street (buildings layer): banks 0 and 12, the theme's ground and the pond
        // water, which a street doesn't use (both rewritten above on every load; pack_assets.py ART_PAL_BANKS)
        static const u8 kArtPalBanks[] = { ART_PAL_BASE, ART_PAL_BASE + 1, ART_PAL_BASE + 2, ART_PAL_BASE + 3, 0, 12 };
        for (u32 k = 0; k < h->artPals && k < sizeof kArtPalBanks; k++)
            for (int c = 1; c < 16; c++)        // (colour 0 of bank 0 is the backdrop: never written)
                BG_PALETTE[kArtPalBanks[k] * 16 + c] = ms.pal[k * 16 + c];
        bgSetTileBase(gBg[BG_TERRAIN], ART_TILE_BASE_BG);
        // (the tail was never held: the block is the core; the header keeps artTiles / artPals for anyone asking,
        // the offsets just must not be read)
    } else {
        bgSetTileBase(gBg[BG_TERRAIN], 1);
    }

    PROF_LOAD(PLOAD_TERRAIN);
    MobId croftMobs[CROFT_MOBS];             // the Croft's grounds: its spawn points take the monsters
    int croftN = Croft_IsGroundsLevel(levelId)  // picked at the Croft Ledger (the map's own until one is)
        ? Croft_GroundsSpecies((MobSpawn *)gLevel.spawns, h->spawnCount, croftMobs) : 0;
    if (sViewOnly)                          // a look at the map (character select): no monster sheets
        Gfx_LoadMobSet(NULL, 0);
    else if (croftN)
        Gfx_LoadMobSet(croftMobs, (u8)croftN);
    else
        Gfx_LoadMobSet(h->species, h->speciesCount);
    if (!sViewOnly)
        CroftMend_OnMapLoad();              // the Croft's cottage as its upgrades have mended it
    else
        gDayLamps = 0;
    Daylight_OnMapLoad();                   // the map's palettes, graded for the hour (daylight.c)
    PROF_LOAD(PLOAD_SPRITES);
}

// character select's stage: the map and its backdrop only. Its monsters' sheets (tens of KB on a big
// zone) stayed loaded with nothing to draw and left a geared hero's outfit no room ("gear layer skipped"). The next
// Level_Load / Game_ChangeMap loads them as usual.
// false: no block for it (a big town's 63 KB map beside the select screen's art and a late outfit; the
// "map missing or corrupt maps/z400.bin (63 KB free)"): nothing is loaded, the caller shows another
bool Level_LoadView(u32 levelId)
{
    sViewOnly = true;
    sViewFailed = false;
    Level_Load(levelId);
    sViewOnly = false;
    return !sViewFailed;
}

u8 Level_CollAt(s32 px, s32 py)
{
    if (px < 0 || px >= gLevel.pixelW || py >= gLevel.pixelH)
        return COLL_SOLID;
    if (py < 0)
        return COLL_NONE;
    return COLL_TYPE(gLevel.coll[(py >> TILE_SHIFT) * gLevel.w + (px >> TILE_SHIFT)]);
}

u8 Level_FlagsAt(s32 tx, s32 ty)
{
    if (tx < 0 || ty < 0 || tx >= gLevel.w || ty >= gLevel.h)
        return 0;
    return gLevel.coll[ty * gLevel.w + tx] >> 4;
}
