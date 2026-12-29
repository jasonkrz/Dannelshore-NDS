#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "construct.h"
#include "gfx.h"
#include "skill.h"
#include "patch.h"
#include "level.h"
#include "log.h"

#define PATH "constructs.bin"
typedef struct {                            // construct_art.py
    u8 w, h, pad, swing;
    u8 first[CM_COUNT], count[CM_COUNT];    // frames of each mode
    u8 frames, top;
    u32 off, bytes;                         // u16 [frames] offsets in words, then the frames: the first standing
                                            // one a MOB2 chunk (gfx.h), the others packed against it (Unpack)
} Head;
#define TURRETS (CST_SHOCK - CST_GUN + 1)   // these three grow with the Workshop: construct_art.py LOOKS
typedef struct { char magic[4]; u16 pal[16]; Head h[CST_COUNT + 2 * TURRETS]; } File;     // one palette for the whole family
_Static_assert(sizeof(Head) == 24, "constructs.bin");

static File *sFile;                         // its head, kept while any is loaded
static u8 *sArt[CST_COUNT];
#define ROOM (2056 + 2 * 520)               // unpacked this frame: a golem and two machines; more wait a frame
static u8 *sRoom;
static u16 sRoomUsed;
static u32 sRoomAt;
static u8 sPal = 0xFF;                      // the family's; SPRITE_PAL_FX: the pool ran out, drawn in the effects palette's nearest
static const u8 kFx[16] = { 0, 15, 12, 14, 14, 13, 6, 4, 3, 1, 11, 13, 11, 4, 5, 7 };
static u32 sFailAt;                         // the last time one didn't fit: asked again two seconds later

static bool ReadPart(u32 off, void *dst, u32 n)
{
    FILE *f = fopen(Patch_Path(PATH), "rb");
    if (!f)
        return false;
    bool ok = fseek(f, (long)off, SEEK_SET) == 0 && fread(dst, 1, n, f) == n;
    fclose(f);
    return ok;
}

// bare iron at first, brass from tier 1, twin barrels and a pennant from 4.
// The file has the brass ones in the family's own places, then the iron ones, then the full ones.
static u8 sLook = 1;                        // what sArt's turrets are loaded as
static u8 LookNow(void) { u8 t = Skill_GadgetTier(); return t >= 4 ? 2 : t ? 1 : 0; }
static u32 At(u32 id) { return id > CST_SHOCK || id < CST_GUN || sLook == 1 ? id : CST_COUNT + (sLook ? TURRETS : 0) + id - CST_GUN; }

static bool Head_(void)
{
    if (sFile)
        return true;
    sFile = malloc(sizeof *sFile);
    if (sFile && ReadPart(0, sFile, sizeof *sFile) && !memcmp(sFile->magic, "CST2", 4))
        return true;
    free(sFile);
    sFile = NULL;
    return false;
}

static void Tidy(void)                      // what nobody uses any more goes back
{
    for (int i = 1; i < CST_COUNT; i++)
        if (sArt[i])
            return;
    Pal_Free(sPal);                         // (not one of the pool's: nothing)
    sPal = 0xFF;
    free(sFile);
    sFile = NULL;
    free(sRoom);
    sRoom = NULL;
}

bool Construct_Ready(u8 id) { return id > CST_NONE && id < CST_COUNT && sArt[id]; }

static void TakePal(void)
{
    if (sPal != 0xFF && sPal != SPRITE_PAL_FX)
        return;
    u8 p = Pal_FreeCount() ? Pal_Alloc() : 0xFF;
    if (p != 0xFF) {
        Pal_Write(p, sFile->pal);
        if (sPal == SPRITE_PAL_FX)
            Gfx_StreamForget();
        sPal = p;
    } else if (sPal == 0xFF) {
        sPal = SPRITE_PAL_FX;
        Log("constructs: no palette left on this map, the effects' is used");
    }
}

// the pool is empty and somebody asks (gfx.c Pal_Alloc): the family's goes to them, it does without. 0xFF: it has none
u8 Construct_GivePal(void)
{
    u8 p = sPal;
    if (p == 0xFF || p == SPRITE_PAL_FX)
        return 0xFF;
    sPal = SPRITE_PAL_FX;
    Gfx_StreamForget();
    Log("constructs: palette %d given up on this map, the effects' is used", p);
    return p;
}

static void Relook(void)                    // the Workshop went up (or another hero came): the turrets' pictures again, standing ones too
{
    u8 now = LookNow();
    if (now == sLook)
        return;
    u32 had = 0;
    for (int i = CST_GUN; i <= CST_SHOCK; i++)
        if (sArt[i]) {
            free(sArt[i]);
            sArt[i] = NULL;
            had |= BIT(i);
        }
    sLook = now;
    if (!had)
        return;
    Gfx_StreamForget();
    for (int i = CST_GUN; i <= CST_SHOCK; i++)
        if (had >> i & 1)
            Construct_Want((u8)i);
    Tidy();
}

bool Construct_Want(u8 id)
{
    if (id == CST_NONE || id >= CST_COUNT)
        return false;
    if (sArt[id])
        return true;
    if (!Head_())
        return false;
    const Head *h = &sFile->h[At(id)];
    if (sFailAt && gStreamFrame - sFailAt < 120)
        return false;
    TakePal();
    if (!sRoom)
        sRoom = malloc(ROOM);
    u8 *b = sRoom ? malloc(h->bytes) : NULL;
    if (!b || !ReadPart(h->off, b, h->bytes)) {
        Log("construct %d: %s, heap free %lu KB", id, b ? "not read" : "no memory", (unsigned long)Log_HeapFreeKb());
        free(b);
        b = NULL;
        sFailAt = gStreamFrame | 1;
    }
    sArt[id] = b;
    if (!b)
        Tidy();
    return b != NULL;
}

static bool sPeace;                         // a map without monsters (a town): its townsfolk need the palettes

void Construct_Map(bool monsters) { sPeace = !monsters; }

void Construct_Sync(bool now)
{
    Relook();
    static u32 sWas;
    u32 want = sPeace ? 0 : Skill_ConstructsWanted();     // (placed there all the same, it loads then)
    if (want == sWas && !now)
        return;
    sFailAt = 0;
    if (now && sFile)
        TakePal();
    sWas = want;
    bool gone = false;
    for (int i = 1; i < CST_COUNT; i++)
        if (sArt[i] && !(want >> i & 1) && !Skill_ConstructOut((u8)i)) {
            free(sArt[i]);
            sArt[i] = NULL;
            gone = true;
        }
    if (gone) {
        Gfx_StreamForget();                 // a cell may remember a frame's address that another block now has
        Tidy();
    }
    for (int i = 1; i < CST_COUNT; i++)
        if (want >> i & 1)
            Construct_Want((u8)i);
}

// memory or a palette is short for a monster, a boss or the companion: the machines that aren't standing go (cast, they load again)
bool Construct_GiveRoom(void)
{
    bool gone = false;
    for (int i = 1; i < CST_COUNT; i++)
        if (sArt[i] && !Skill_ConstructOut((u8)i)) {
            free(sArt[i]);
            sArt[i] = NULL;
            gone = true;
        }
    if (gone) {
        Gfx_StreamForget();
        Tidy();
    }
    return gone;
}

static void Unpack(const u8 *s, const u8 *dic, u32 dicLen, u8 *out)      // construct_art.py lz()
{
    u32 n = s[0] | s[1] << 8, at = 0;
    s += 2;
    while (at < n) {
        u32 flags = *s++;
        for (int b = 0; b < 8 && at < n; b++, flags >>= 1) {
            if (!(flags & 1)) {
                out[at++] = *s++;
                continue;
            }
            u32 v = s[0] | s[1] << 8, len = (v >> 12) + 3;
            s32 from = (s32)at - (s32)(v & 4095) - 1;
            s += 2;
            for (; len && at < n; len--, from++, at++)
                out[at] = from < 0 ? dic[(s32)dicLen + from] : out[from];
        }
    }
}

int Construct_Frames(u8 id, ConstructMode mode) { return Construct_Ready(id) ? sFile->h[At(id)].count[mode] : 0; }
int Construct_Top(u8 id) { return Construct_Ready(id) ? sFile->h[At(id)].top : 0; }
u8 Construct_Swing(u8 id) { return Construct_Ready(id) ? sFile->h[At(id)].swing : 0; }

void Construct_DrawAt(int oamId, u8 id, ConstructMode mode, int step, s32 x, s32 feet, bool faceLeft, bool show)
{
    if (!Construct_Ready(id) || !sFile->h[At(id)].count[mode]) {
        Gfx_Hide(oamId);
        return;
    }
    const Head *h = &sFile->h[At(id)];
    if (step < 0) step = 0;
    if (step >= h->count[mode]) step = h->count[mode] - 1;
    const u16 *off = (const u16 *)sArt[id];
    const u8 *key = sArt[id] + off[h->first[CM_IDLE]] * 4, *blk = sArt[id] + off[h->first[mode] + step] * 4;
    s32 sx, sy;
    bool vis = Gfx_ToScreen(x - h->w / 2, feet - h->h, h->w, h->h, &sx, &sy) && show;
    SpriteSize size = Gfx_SizeFor(h->w, h->h);
    bool fx = sPal == SPRITE_PAL_FX;        // (its colours put in as it is unpacked)
    const u8 *src = blk == key && !fx ? key : NULL;
    if (vis && !src && !Gfx_StreamHas(oamId, blk, size)) {
        if (sRoomAt != gStreamFrame)
            sRoomAt = gStreamFrame, sRoomUsed = 0;
        const u32 *m = (const u32 *)key;
        u32 keyLen = 8 + 32 * (__builtin_popcount(m[0]) + __builtin_popcount(m[1]));
        u32 len = blk == key ? keyLen : (u32)(blk[0] | blk[1] << 8);
        if (sRoomUsed + len <= ROOM) {      // else its turn is the next frame
            u8 *out = sRoom + sRoomUsed;
            if (blk == key)
                memcpy(out, key, len);
            else
                Unpack(blk, key, keyLen, out);
            for (u32 i = 8; fx && i < len; i++)
                out[i] = kFx[out[i] & 15] | kFx[out[i] >> 4] << 4;
            src = out;
            sRoomUsed += (len + 3) & ~3u;
        }
    }
    u16 *gfx = src ? Gfx_StreamSparse(oamId, src, size, vis) : Gfx_StreamCell(oamId, size);
    if (src && src != blk)
        Gfx_StreamName(oamId, src, blk);
    if (!gfx) {
        Gfx_Hide(oamId);
        return;
    }
    oamSet(&oamMain, oamId, sx, sy, SPRITE_PRIO_WORLD, sPal, size, SpriteColorFormat_16Color,
           gfx, -1, false, !vis, faceLeft, false, false);
    oamMain.oamMemory[oamId].blendMode = OBJMODE_NORMAL;
}

bool Construct_Picture(u8 id, u8 *px, u16 *col)
{
    Relook();
    bool had = Construct_Ready(id), mine = !sFile;
    if (id == CST_NONE || id >= CST_COUNT || !Head_())
        return false;
    const Head *h = &sFile->h[At(id)];
    u8 *b = had ? sArt[id] : malloc(h->bytes);
    bool ok = h->w == 32 && h->h == 32 && b && (had || ReadPart(h->off, b, h->bytes));
    if (ok) {
        static u32 t[128];
        Gfx_Unsparse(b + ((const u16 *)b)[h->first[CM_IDLE]] * 4, t, 16);
        for (int i = 0; i < 32 * 32; i++) {
            int x = i % 32, y = i / 32, n = (y / 8 * 4 + x / 8) * 8 + y % 8;
            px[i] = t[n] >> (x % 8 * 4) & 15;
        }
        memcpy(col, sFile->pal, 32);
    }
    if (!had)
        free(b);
    if (mine)
        Tidy();
    return ok;
}
