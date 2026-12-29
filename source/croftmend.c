#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "croftmend.h"
#include "croft.h"
#include "daylight.h"
#include "gfx.h"
#include "level.h"
#include "log.h"
#include "patch.h"

#define PATH "croft_mend.bin"
#define BANK 12                             // croft_mend_art.py OWN: the pond water's colours, which this map doesn't use
#define TILES ((u8 *)BG_GFX + 4 * 0x4000)   // level.c ART_TILE_BASE_BG
#define SMOKE_TICKS 10

typedef struct { char magic[4]; u16 artTiles; u8 cells, recs, frames, smoke, _p[2]; u16 pal[2][16]; } Head;
typedef struct { u8 cell, need, all, bank, px[32]; } Rec;

static u8 sDone, sFrames, sSmoke, sFrame, sTick;    // sDone: what is mended on the map now (a bit a CroftKind)
static u16 sSmokeAt;                        // the first of the smoke's tiles: the ones shown, then every frame's

static u8 Mended(void)
{
    u8 m = 0;
    for (u8 k = 0; k < CROFT_KIND_COUNT && k < 8; k++)
        if (Croft_Owned() && Croft_Tier(k) > 0)
            m |= BIT(k);
    return m;
}

static void Lay(u8 want, bool load)
{
    FILE *f = fopen(Patch_Path(PATH), "rb");
    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    u8 *b = n > (long)sizeof(Head) ? malloc((size_t)n) : NULL;
    bool ok = b && fread(b, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    const Head *h = (const Head *)b;
    if (!ok || memcmp(h->magic, "CMD1", 4) || h->artTiles != gLevel.hdr->artTiles ||
        h->artTiles + h->cells + (h->frames + 1) * h->smoke > 1024) {
        Log("croft: the cottage isn't mended (%s)", !b ? "no memory" : !ok ? "not read" : "another map");
        free(b);
        return;
    }
    const u8 *at = b + sizeof *h, *smokeAt = at + h->cells * 2;
    const Rec *r = (const Rec *)(b + ((sizeof *h + (h->cells + h->smoke) * 2 + 3) & ~3u));
    const u8 *puffs = (const u8 *)(r + h->recs);
    DC_FlushRange(b, (u32)n);
    u16 *map = (u16 *)gLevel.map;           // (the copy in memory: read again with the map)
    for (int i = 0; i < h->recs; i++, r++) {
        if ((want & r->all) != r->need)
            continue;
        u16 t = (u16)(h->artTiles + r->cell);
        dmaCopy(r->px, TILES + t * 32, 32);
        map[at[r->cell * 2 + 1] * gLevel.w + at[r->cell * 2]] = t | r->bank << 12;
    }
    sFrames = sSmoke = 0;
    if (want & BIT(CROFT_STATIONS)) {
        sSmokeAt = (u16)(h->artTiles + h->cells);
        sSmoke = h->smoke;
        sFrames = h->frames;
        dmaCopy(puffs, TILES + sSmokeAt * 32, h->smoke * 32u);
        dmaCopy(puffs, TILES + (sSmokeAt + h->smoke) * 32, h->smoke * h->frames * 32u);
        for (int i = 0; i < h->smoke; i++)
            map[smokeAt[i * 2 + 1] * gLevel.w + smokeAt[i * 2]] = (u16)(sSmokeAt + i) | BANK << 12;
    }
    if (load) {                             // (the hour's grade is laid over it right after)
        dmaCopy(h->pal[0] + 1, BG_PALETTE + BANK * 16 + 1, 30);
        dmaCopy(h->pal[1] + 1, BG_PALETTE + 1, 30);     // (bank 0: FLW)
        gDayLamps = BIT(BANK) | BIT(0);     // the lamplight's four in each: the night leaves them alone (daylight.c)
    }
    sDone = want;
    free(b);
}

void CroftMend_OnMapLoad(void)
{
    sDone = sSmoke = sFrame = sTick = 0;
    gDayLamps = 0;
    if (Croft_IsHome() && gLevel.hdr->artTiles)
        Lay(Mended(), true);
}

void CroftMend_Update(void)
{
    if (!Croft_IsHome())
        return;
    if (Mended() != sDone && gLevel.hdr->artTiles) {        // the Ledger, just now
        Lay(Mended(), false);
        sDone = Mended();                                   // (not read: not asked for again and again)
        Level_Repaint();
    }
    if (!sSmoke || ++sTick < SMOKE_TICKS)
        return;
    sTick = 0;
    sFrame = (u8)((sFrame + 1) % sFrames);
    dmaCopy(TILES + (sSmokeAt + (sFrame + 1) * sSmoke) * 32, TILES + sSmokeAt * 32, sSmoke * 32u);
}
