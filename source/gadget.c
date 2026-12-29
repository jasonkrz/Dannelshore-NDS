#include "npc.h"
#include "lootfeed.h"
#include "gadget.h"
#include <stdio.h>

#include "asset.h"
#include "autohunt.h"
#include "feel.h"
#include "fx.h"
#include "gfx.h"
#include "hud.h"
#include "inventory.h"
#include "level.h"
#include "log.h"
#include "mail.h"
#include "mob.h"
#include "player.h"
#include "quest.h"
#include "save.h"
#include "sfx.h"
#include "text.h"
#include "ui_common.h"
#include "gadget_art.h"
#include "gen/assets.h"

#define MAX_GADGETS 8               // per map (tools/pack_assets.py checks it)
#define REACH_X     21              // Up works this close (px from the gadget's middle)
#define PLATFORM_REST 60            // frames a platform rests at each end of its run

typedef struct {
    fx px, py;                      // platform: top-left now
    fx t;                           // platform: progress along its run (fx px)
    s8 dir;
    u8 wait;                        // platform: frames left resting at an end
    bool on;                        // switch pulled / door open / chest opened
} GadgetState;

static const GadgetDef *sDef;
static u8 sCount;
int Gadget_Count(void) { return sCount; }
static GadgetState sG[MAX_GADGETS];
static u8 sPal = 0xFF;              // pooled OBJ palette while this map has gadgets
static u16 sTick;

// VRAM for the placeholder art (allocated once)
static u16 *sGfxChest[2], *sGfxLever[2], *sGfxPlank, *sGfxBelt[4], *sGfxDoor;
static bool sGfxReady;

static const u16 kPal[16] = {
    0, RGB15(3, 2, 4), RGB15(12, 7, 3), RGB15(19, 12, 6), RGB15(25, 18, 10),       // outline, wood ramp
    RGB15(7, 8, 10), RGB15(13, 14, 17), RGB15(21, 22, 25),                          // iron ramp
    RGB15(29, 22, 6), RGB15(31, 29, 16), RGB15(26, 6, 5), RGB15(31, 14, 11),        // gold, red
    RGB15(5, 5, 7), RGB15(9, 9, 12), RGB15(30, 25, 8), RGB15(31, 31, 30),           // belt, arrows, glint
};

static u16 *Upload(const u8 *src, u32 bytes, SpriteSize size)
{
    u16 *dst = oamAllocateGfx(&oamMain, size, SpriteColorFormat_16Color);
    if (!dst)
        Asset_Fail("sprite VRAM full (gadgets)", NULL);
    const u16 *s = (const u16 *)src;
    for (u32 i = 0; i < bytes / 2; i++)     // VRAM: 16-bit writes
        dst[i] = s[i];
    return dst;
}

static void InitGfx(void)
{
    if (sGfxReady)
        return;
    for (int i = 0; i < 2; i++) {
        sGfxChest[i] = Upload(kArtChest + i * 128, 128, SpriteSize_16x16);
        sGfxLever[i] = Upload(kArtLever + i * 128, 128, SpriteSize_16x16);
    }
    sGfxPlank = Upload(kArtPlank, 128, SpriteSize_32x8);
    for (int i = 0; i < 4; i++)
        sGfxBelt[i] = Upload(kArtBelt + i * 128, 128, SpriteSize_32x8);
    sGfxDoor = Upload(kArtDoor, 256, SpriteSize_16x32);
    sGfxReady = true;
}

// ------------------------------------------------------------------ doors: collision

static void DoorTiles(const GadgetDef *d, u8 coll)
{
    u8 *c = (u8 *)gLevel.coll;              // the level buffer is ours (decompressed into RAM)
    for (s32 ty = (d->y - d->h) / TILE_SIZE; ty < d->y / TILE_SIZE; ty++)
        for (s32 tx = d->x / TILE_SIZE; tx <= (d->x + 15) / TILE_SIZE; tx++)
            if (tx >= 0 && ty >= 0 && tx < gLevel.w && ty < gLevel.h)
                c[ty * gLevel.w + tx] = coll;
}

static void OpenDoor(int i, bool loud)
{
    const GadgetDef *d = &sDef[i];
    sG[i].on = true;
    DoorTiles(d, COLL_NONE);
    if (loud) {
        Feel_Shake(2, 14);
        Fx_Spawn(FX_DUST, d->x + 8, d->y - 6, false);
        Fx_Spawn(FX_DUST, d->x + 8, d->y - d->h / 2, true);
        AutoHunt_OnMapChange();             // the way through is open: rebuild the nav graph
        Hud_OnMapChange();                  // and the minimap
    }
}

void Gadget_FreePal(void)
{
    if (sPal != 0xFF)
        Pal_Free(sPal);
    sPal = 0xFF;
}

void Gadget_OnMapChange(void)
{
    InitGfx();
    Gadget_FreePal();
    const LevelInfo *li = gLevel.info;
    sCount = li ? li->gadgetCount : 0;
    if (sCount > MAX_GADGETS)
        sCount = MAX_GADGETS;
    sDef = li ? &gGadgets[li->gadgetFirst] : NULL;
    if (sCount && (sPal = Pal_Alloc()) != 0xFF)
        Pal_Write(sPal, kPal);
    else if (sCount)
        Log("gadgets: no sprite palette (zone %u)", li->zone);
    for (int i = 0; i < sCount; i++) {
        const GadgetDef *d = &sDef[i];
        GadgetState *g = &sG[i];
        *g = (GadgetState){ .px = FX_FROM(d->x), .py = FX_FROM(d->y), .dir = 1 };
        g->on = d->flag != 0xFF && Quest_Flag(d->flag);
        if (d->kind == GK_DOOR && !g->on)
            DoorTiles(d, COLL_SOLID);       // closed: a wall
    }
}

// ------------------------------------------------------------------ physics

static s32 PlatTop(int i) { return FX_INT(sG[i].py); }

bool Gadget_FloorBetween(s32 left, s32 right, s32 oldFeet, s32 newFeet, s32 skipTop, s32 *top)
{
    for (int i = 0; i < sCount; i++) {
        if (sDef[i].kind != GK_PLATFORM)
            continue;
        s32 x = FX_INT(sG[i].px), t = PlatTop(i);
        if (t == skipTop || right < x || left >= x + sDef[i].w)
            continue;
        if (t >= oldFeet && t <= newFeet) {
            *top = t;
            return true;
        }
    }
    return false;
}

s32 Gadget_PlatformUnder(s32 left, s32 right, s32 feet)
{
    for (int i = 0; i < sCount; i++) {
        if (sDef[i].kind != GK_PLATFORM)
            continue;
        s32 x = FX_INT(sG[i].px);
        if (right >= x && left < x + sDef[i].w && abs_s32(PlatTop(i) - feet) <= 1)
            return PlatTop(i);
    }
    return -1;
}

static bool Rides(const Body *b, s32 x, s32 w, s32 top)
{
    s32 bx = FX_INT(b->x);
    return b->grounded && abs_s32(FX_INT(b->y) - top) <= 1 && bx + b->halfW > x && bx - b->halfW < x + w;
}

static void Carry(Body *b, fx dx, s32 newTop)
{
    fx nx = b->x + dx;
    s32 edge = FX_INT(nx) + (dx > 0 ? b->halfW : -b->halfW);
    if (dx == 0 || Level_CollAt(edge, FX_INT(b->y) - 4) != COLL_SOLID)
        b->x = nx;                          // never shoved into a wall
    b->y = FX_FROM(newTop);
}

static void Push(Body *b, s32 x, s32 w, s32 floorY, fx v)
{
    if (!Rides(b, x, w, floorY))
        return;
    s32 edge = FX_INT(b->x + v) + (v > 0 ? b->halfW : -b->halfW);
    if (Level_CollAt(edge, FX_INT(b->y) - 4) != COLL_SOLID)
        b->x += v;
}

void Gadget_Update(void)
{
    sTick++;
    for (int i = 0; i < sCount; i++) {
        const GadgetDef *d = &sDef[i];
        GadgetState *g = &sG[i];
        switch (d->kind) {
        case GK_PLATFORM: {
            s32 dx = d->x2 - d->x, dy = d->y2 - d->y;
            s32 len = abs_s32(dx) > abs_s32(dy) ? abs_s32(dx) : abs_s32(dy);
            if (!len)
                break;
            s32 oldTop = PlatTop(i), oldX = FX_INT(g->px);
            fx oldPx = g->px;
            if (g->wait) {                  // resting at an end: time to step on or off
                g->wait--;
                break;
            }
            g->t += g->dir * abs_s32(d->speed) * (FX_ONE / 16);
            if (g->t >= FX_FROM(len)) { g->t = FX_FROM(len); g->dir = -1; g->wait = PLATFORM_REST; }
            if (g->t <= 0) { g->t = 0; g->dir = 1; g->wait = PLATFORM_REST; }
            g->px = FX_FROM(d->x) + (fx)((s64)dx * g->t / len);
            g->py = FX_FROM(d->y) + (fx)((s64)dy * g->t / len);
            fx mdx = g->px - oldPx;
            if (Rides(&gPlayer.body, oldX, d->w, oldTop))
                Carry(&gPlayer.body, mdx, PlatTop(i));
            for (u32 m = 0; m < gMobCount; m++)
                if (gMobs[m].state < MS_DIE && Rides(&gMobs[m].body, oldX, d->w, oldTop))
                    Carry(&gMobs[m].body, mdx, PlatTop(i));
            break;
        }
        case GK_CONVEYOR: {
            fx v = d->speed * (FX_ONE / 16);
            Push(&gPlayer.body, d->x, d->w, d->y, v);
            for (u32 m = 0; m < gMobCount; m++)
                if (gMobs[m].state < MS_DIE)
                    Push(&gMobs[m].body, d->x, d->w, d->y, v);
            break;
        }
        case GK_DOOR:
            if (!g->on && d->flag != 0xFF && Quest_Flag(d->flag))
                OpenDoor(i, true);          // a switch here, or a quest / cutscene set its flag
            break;
        default:
            break;
        }
    }
}

// ------------------------------------------------------------------ Up: switches and chests

static bool Near(const GadgetDef *d)
{
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    return gPlayer.body.grounded && abs_s32(px - (d->x + 8)) <= REACH_X && py <= d->y + 2 && py >= d->y - 24;
}

static void OpenChest(int i)
{
    const GadgetDef *d = &sDef[i];
    char b[56];
    if (d->item != ITEM_NONE) {
        u16 left = Inv_Add(d->item, d->count);
        if (left == d->count) {
            Ui_Toast("Your bag is full", TC_RED);
            return;                         // stays shut: come back with room
        }
        if (d->count > 1)
            snprintf(b, sizeof b, "Found %u x %s!", d->count, gItems[d->item].name);
        else
            snprintf(b, sizeof b, "Found %s!", gItems[d->item].name);
        Ui_Toast(b, TC_GOLD);
        Mail_Overflow(d->item, left, MSRC_QUEST);       // the part with no room: mailed (it was lost)
    }
    if (d->meso) {
        gPlayer.meso += d->meso;
        LootFeed_Meso(d->meso);                         // the loot feed, top screen (was a toast)
    }
    Sfx_Play(SND_CHEST);
    sG[i].on = true;
    if (d->flag != 0xFF)
        Quest_SetFlag(d->flag);
    Fx_Spawn(FX_SPARKLE, d->x + 8, d->y - 12, false);
    Fx_Spawn(FX_AURA_GOLD, d->x + 8, d->y - 4, false);
    Save_RequestSoon();
}

bool Gadget_Interact(u16 keysDown)
{
    if (!(keysDown & KEY_UP))
        return false;
    for (int i = 0; i < sCount; i++) {
        const GadgetDef *d = &sDef[i];
        GadgetState *g = &sG[i];
        if ((d->kind != GK_SWITCH && d->kind != GK_CHEST) || g->on || !Near(d))
            continue;
        if (d->kind == GK_CHEST) {
            OpenChest(i);
            return true;
        }
        g->on = true;                       // a lever: stays pulled
        if (d->flag != 0xFF)
            Quest_SetFlag(d->flag);
        Feel_Hitstop(4);
        Fx_Spawn(FX_HIT, d->x + 8, d->y - 10, false);
        bool door = false;
        for (int j = 0; j < sCount; j++)
            door |= sDef[j].kind == GK_DOOR && sDef[j].flag == d->flag;
        Ui_Toast(door ? "Click. A gate grinds open." : "Click.", TC_GREEN);
        Save_RequestSoon();
        return true;
    }
    return false;
}

// ------------------------------------------------------------------ draw

void Gadget_Draw(void)
{
    int id = OAM_GADGET_FIRST;
    const int last = OAM_GADGET_LAST;
    u8 pal = sPal;
    for (int i = 0; i < sCount && pal != 0xFF; i++) {
        const GadgetDef *d = &sDef[i];
        const GadgetState *g = &sG[i];
        s32 sx, sy;
        switch (d->kind) {
        case GK_PLATFORM:
            for (int p = 0; p < d->w / 32 && id <= last; p++, id++) {
                bool vis = Gfx_ToScreen(FX_INT(g->px) + p * 32, FX_INT(g->py), 32, 8, &sx, &sy);
                oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_WORLD, pal, SpriteSize_32x8, SpriteColorFormat_16Color,
                       sGfxPlank, -1, false, !vis, false, false, false);
            }
            break;
        case GK_CONVEYOR: {
            int f = (sTick / 4) % 4;
            if (d->speed < 0)
                f = 3 - f;                  // the chevrons run the way it pushes
            for (int p = 0; p < d->w / 32 && id <= last; p++, id++) {
                bool vis = Gfx_ToScreen(d->x + p * 32, d->y - 8, 32, 8, &sx, &sy);
                oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_WORLD, pal, SpriteSize_32x8, SpriteColorFormat_16Color,
                       sGfxBelt[f], -1, false, !vis, d->speed < 0, false, false);
            }
            break;
        }
        case GK_SWITCH:
        case GK_CHEST:
            if (id > last)
                break;
            {
                u16 *gfx = d->kind == GK_SWITCH ? sGfxLever[g->on] : sGfxChest[g->on];
                bool vis = Gfx_ToScreen(d->x, d->y - 16, 16, 16, &sx, &sy);
                oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_WORLD, pal, SpriteSize_16x16, SpriteColorFormat_16Color,
                       gfx, -1, false, !vis, false, false, false);
                id++;
            }
            break;
        case GK_DOOR:
            if (g->on)
                break;                      // open: gone
            for (s32 top = d->y - d->h; top < d->y && id <= last; top += 32, id++) {
                s32 y = top + 32 > d->y ? d->y - 32 : top;   // the last piece sits on the floor
                bool vis = Gfx_ToScreen(d->x, y, 16, 32, &sx, &sy);
                oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_WORLD, pal, SpriteSize_16x32, SpriteColorFormat_16Color,
                       sGfxDoor, -1, false, !vis, false, false, false);
            }
            break;
        default:
            break;
        }
    }
    // with no gadgets the sprites are lent out (skill.c: summon HP bars; npc.c: a board's garland in the
    // last): hidden once, when the map's gadgets go, not every frame
    static bool sLent;
    if (!sCount) {
        if (sLent)
            return;
        sLent = true;
    } else {
        sLent = false;
    }
    for (; id <= last - (Npc_DecorOn() ? 1 : 0); id++)   // the board's garland keeps the last (npc.c)
        Gfx_Hide(id);
}
