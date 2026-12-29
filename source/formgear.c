// Gear on the Mob class form (see formgear.h; data: tools/form_gear.py -> ui/formgear.raw).
#include "evolve.h"
#include "formgear.h"
#include "patch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx.h"
#include "player.h"

#define FG_PATH   "ui/formgear.raw"
#define FORM_BANK 224               // ext palette 0 bank 14: the form's 16 colours
#define GEAR_BANK 240               // bank 15: top 0-4, hat 5-9, weapon 10-15
#define TOP_AT 0
#define HAT_AT 5
#define WEAPON_AT 10
#define MAX_BYTES (64 * 32)         // 8bpp frame; streamed as a 64x64 4bpp-sized cell (2 KB)

enum { KIND_HAT = 1, KIND_TOP = 2, KIND_WEAPON = 3 };
enum { FL_WEAPON_BEHIND = 1, FL_NO_HAT = 2, FL_NO_CLOTH = 4, FL_NO_WEAPON = 8 };
enum { P_HAT, P_TOP, P_WEAPON, P_COUNT };
static const u8 kSlot[P_COUNT] = { SLOT_CAP, SLOT_COAT, SLOT_WEAPON };

typedef struct {
    u8 headX, headY, backX, backY, mouthX, mouthY, flags, _p;
    u8 clothX, clothY, clothW, clothH;
    u32 mapOff;                     // from the form block's start
} FormFrame;

typedef struct {
    u8 kind, w, h, ax, ay, n, _p[2];
    u16 pal[8];
    u8 px[];                        // w*h, 0 = clear, 1..n
} PropRec;

static struct {
    MobId species;                  // MOB_NONE = nothing loaded
    u8 frameCount, w, h;
    u8 *block;                      // FormFrame[frameCount] + cloth maps
} sForm = { MOB_NONE };
static bool sNoData;                // the file is missing / has no such form: stop asking
static u16 sItem[P_COUNT] = { ITEM_NONE, ITEM_NONE, ITEM_NONE };
static PropRec *sProp[P_COUNT];
static u8 sBuf[2][MAX_BYTES] ALIGN(4);
static u8 sCur, sShownFrame = 0xFF;
static MobId sShownSpecies = MOB_NONE;
static bool sPalDirty = true;

static bool ReadAt(FILE *f, u32 off, void *dst, u32 n)
{
    return fseek(f, (long)off, SEEK_SET) == 0 && fread(dst, 1, n, f) == n;
}

static bool LoadForm(MobId species)
{
    if (sForm.species == species)
        return sForm.block != NULL;
    free(sForm.block);
    sForm.block = NULL;
    sForm.species = species;
    FILE *f = fopen(Patch_Path(FG_PATH), "rb");
    if (!f)
        return false;
    u8 h[8];
    bool ok = false;
    if (ReadAt(f, 0, h, 8) && !memcmp(h, "FGR1", 4)) {
        u16 n = h[4] | (h[5] << 8);
        for (u16 i = 0; i < n && !ok; i++) {
            u8 d[12];
            if (!ReadAt(f, 8 + 12u * i, d, 12) || d[0] != species)
                continue;
            u32 off, bytes;
            memcpy(&off, d + 4, 4);
            memcpy(&bytes, d + 8, 4);
            if (d[2] * d[3] > MAX_BYTES || !(sForm.block = malloc(bytes)))
                break;
            if (!ReadAt(f, off, sForm.block, bytes)) {
                free(sForm.block);
                sForm.block = NULL;
                break;
            }
            sForm.frameCount = d[1];
            sForm.w = d[2];
            sForm.h = d[3];
            ok = true;
        }
    }
    fclose(f);
    return ok;
}

// The prop record of an item's icon (NULL = none / unreadable).
static PropRec *LoadProp(u16 item)
{
    if (item == ITEM_NONE)
        return NULL;
    FILE *f = fopen(Patch_Path(FG_PATH), "rb");
    if (!f)
        return NULL;
    PropRec *r = NULL;
    u8 h[8];
    u32 off = 0;
    if (ReadAt(f, 0, h, 8) && !memcmp(h, "FGR1", 4)) {
        u16 nForms = h[4] | (h[5] << 8), nIcons = h[6] | (h[7] << 8);
        u16 icon = gItems[item].icon;
        PropRec hdr;
        if (icon < nIcons && ReadAt(f, 8 + 12u * nForms + 4u * icon, &off, 4) && off &&
            ReadAt(f, off, &hdr, sizeof hdr) && (r = malloc(sizeof hdr + hdr.w * hdr.h))) {
            memcpy(r, &hdr, sizeof hdr);
            if (!ReadAt(f, off + sizeof hdr, r->px, hdr.w * hdr.h)) {
                free(r);
                r = NULL;
            }
        }
    }
    fclose(f);
    return r;
}

static u16 Visible(u8 slot)
{
    if (!(gPlayer.equipMask & BIT(slot)))
        return ITEM_NONE;
    return Player_ShownItem(slot);
}

// Reload the props when the visible hat / top / weapon changed. True if any prop is worn.
static bool SyncProps(void)
{
    bool any = false;
    for (int k = 0; k < P_COUNT; k++) {
        u16 it = Visible(kSlot[k]);
        if (it != sItem[k]) {
            sItem[k] = it;
            free(sProp[k]);
            sProp[k] = LoadProp(it);
            sShownFrame = 0xFF;
            sPalDirty = true;
        }
        any |= sProp[k] != NULL;
    }
    return any;
}

static inline u32 Px(int x, int y, int w)      // 8bpp 1D tile layout
{
    return (u32)(((y >> 3) * (w >> 3) + (x >> 3)) * 64 + (y & 7) * 8 + (x & 7));
}

// Stamp a prop with (ax, ay) on (X, Y). behindFrom: columns >= it (prop space) only fill clear pixels.
static void Stamp(u8 *dst, int w, int h, const PropRec *r, int X, int Y, u8 base, int behindFrom)
{
    for (int y = 0; y < r->h; y++) {
        int ty = Y - r->ay + y;
        if (ty < 0 || ty >= h)
            continue;
        for (int x = 0; x < r->w; x++) {
            u8 v = r->px[y * r->w + x];
            int tx = X - r->ax + x;
            if (!v || tx < 0 || tx >= w)
                continue;
            u8 *d = &dst[Px(tx, ty, w)];
            if (x >= behindFrom && *d)
                continue;               // behind the body
            *d = (u8)(base + v - 1);
        }
    }
}

static void Compose(u8 frame, const u8 *src, const u16 *formPal, PropRec *const prop[P_COUNT], u8 *dst, u16 *pal32);

bool FormGear_Compose(MobId species, u8 frame, u8 *dst, u16 *pal32)
{
    const MobGfx *g = Gfx_Mob(species);
    if (!g || !LoadForm(species) || frame >= sForm.frameCount || frame >= g->hdr.frameCount ||
        g->hdr.w != sForm.w || g->hdr.h != sForm.h)
        return false;
    SyncProps();
    static u32 sDense[64 * 64 / 8];     // the form's frame expanded from its MOB2 chunk (forms are <= 64x64)
    if (g->hdr.frameBytes > sizeof sDense)
        return false;
    Gfx_MobDense(g, frame, sDense);
    Compose(frame, (const u8 *)sDense, g->hdr.pal, sProp, dst, pal32);
    return true;
}

// Class page preview (classprev.c): explicit hat / top / weapon items and the caller's own copy of
// the form's 4bpp frame + palette; the worn-gear cache above is left alone.
bool FormGear_ComposeItems(MobId species, u8 frame, const u8 *src4, const u16 *formPal, const u16 items[3],
                           u8 *dst, u16 *pal32)
{
    if (!LoadForm(species) || frame >= sForm.frameCount)
        return false;
    PropRec *prop[P_COUNT];
    for (int k = 0; k < P_COUNT; k++)
        prop[k] = LoadProp(items[k]);
    Compose(frame, src4, formPal, prop, dst, pal32);
    for (int k = 0; k < P_COUNT; k++)
        free(prop[k]);
    return true;
}

bool FormGear_Size(MobId species, u8 *w, u8 *h)
{
    if (!LoadForm(species))
        return false;
    *w = sForm.w;
    *h = sForm.h;
    return true;
}

static void Compose(u8 frame, const u8 *src, const u16 *formPal, PropRec *const prop[P_COUNT], u8 *dst, u16 *pal32)
{
    PropRec *const *sProp = prop;                       // (the body below predates the explicit-items entry)
    int w = sForm.w, h = sForm.h;
    const FormFrame *ff = (const FormFrame *)sForm.block + frame;
    for (u32 i = 0; i < (u32)(w * h / 2); i++) {        // 4bpp -> 8bpp: same tile order, two pixels a byte
        u8 v = src[i];
        dst[2 * i] = (v & 15) ? (u8)(FORM_BANK + (v & 15)) : 0;
        dst[2 * i + 1] = (v >> 4) ? (u8)(FORM_BANK + (v >> 4)) : 0;
    }
    if (sProp[P_TOP] && !(ff->flags & FL_NO_CLOTH)) {   // the top as a coat over the back
        const u8 *m = sForm.block + ff->mapOff;
        for (int y = 0; y < ff->clothH; y++)
            for (int x = 0; x < ff->clothW; x++) {
                u8 v = m[y * ff->clothW + x];
                int tx = ff->clothX + x, ty = ff->clothY + y;
                if (v && tx < w && ty < h)
                    dst[Px(tx, ty, w)] = (u8)(GEAR_BANK + TOP_AT + v - 1);
            }
    }
    const PropRec *wp = sProp[P_WEAPON];
    if (wp && !(ff->flags & FL_NO_WEAPON))              // in the mouth: the handle end tucks behind the head
        Stamp(dst, w, h, wp, ff->mouthX, ff->mouthY, GEAR_BANK + WEAPON_AT,
              (ff->flags & FL_WEAPON_BEHIND) ? 0 : wp->ax + 2);
    if (sProp[P_HAT] && !(ff->flags & FL_NO_HAT))
        Stamp(dst, w, h, sProp[P_HAT], ff->headX, ff->headY, GEAR_BANK + HAT_AT, 255);
    if (pal32) {
        memcpy(pal32, formPal, 32);
        memset(pal32 + 16, 0, 32);
        static const u8 at[P_COUNT] = { HAT_AT, TOP_AT, WEAPON_AT }, cap[P_COUNT] = { 5, 5, 6 };
        for (int k = 0; k < P_COUNT; k++)
            if (sProp[k])
                memcpy(pal32 + 16 + at[k], sProp[k]->pal, 2 * (sProp[k]->n < cap[k] ? sProp[k]->n : cap[k]));
    }
}

static u16 *Frame(int oamId, MobId species, u8 frame, SpriteSize *size);

u16 *FormGear_Frame(int oamId, MobId species, u8 frame, SpriteSize *size)
{
    u16 *v = Frame(oamId, species, frame, size);
    if (!v)
        sPalDirty = true;               // plain frames meanwhile: write bank 14/15 again when gear comes back
    return v;
}

static u16 *Frame(int oamId, MobId species, u8 frame, SpriteSize *size)
{
    if (sNoData || (species != gClasses[gPlayer.classId].form && species != Evolve_Form()))
        return NULL;                    // only the class's own form or its evolution stage (not buff forms)
    if (!SyncProps())
        return NULL;
    const MobGfx *g = Gfx_Mob(species);
    if (!g || g->hdr.w * g->hdr.h > MAX_BYTES)
        return NULL;
    if (sForm.species != species && !LoadForm(species))
        return NULL;                    // no props for this form (the tall evolution stages): plain frames
    if (frame != sShownFrame || species != sShownSpecies || sPalDirty) {
        u16 pal[32];
        u8 *dst = sBuf[sCur ^ 1];       // a fresh pointer, so the stream cell queues the upload
        if (!FormGear_Compose(species, frame, dst, pal))
            return NULL;
        sCur ^= 1;
        sShownFrame = frame;
        if (sPalDirty || species != sShownSpecies)
            Gfx_WriteSpriteExtPalette(0, pal, 32, FORM_BANK);
        sShownSpecies = species;
        sPalDirty = false;
        DC_FlushRange(dst, MAX_BYTES);
    }
    *size = Gfx_SizeFor(g->hdr.w, g->hdr.h);
    // the 8bpp frame has the bytes of a 4bpp sprite twice as tall: 64x32 8bpp = a 64x64 4bpp stream cell
    return Gfx_Stream(oamId, sBuf[sCur], Gfx_SizeFor(g->hdr.w, (u8)(g->hdr.h * 2)));
}
