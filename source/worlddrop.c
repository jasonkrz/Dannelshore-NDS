#include "sfx.h"
#include "worlddrop.h"
#include "collect.h"
#include "areatitle.h"
#include "gearlevel.h"
#include "lootfeed.h"
#include "quest.h"
#include "mail.h"
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "fixed.h"
#include "fx.h"
#include "gfx.h"
#include "level.h"
#include "npc.h"
#include "player.h"
#include "gen/assets.h"
#include "inventory.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"
#include <stdio.h>

#define WD_MAX    5                       // (was 6; OAM 117 went to the field signpost, sign.c)
#define WD_OAM    OAM_MARK_EXTRA          // 112..116: free on maps with monsters
#define WD_PAL0   10                      // main OBJ ext palettes 10..15
#define MESO_BYTES (32 + 32 * 32 + 4)
#define WD_GRAVITY   FX(0.22)
#define LAUNCH_VY FX(-3.1)
#define FLIGHT    28                      // frames from launch to landing (vx = spread / FLIGHT)
#define REST      48                      // frames on the ground before it flies to you
#define BOUNCE    7                       // tenths: 0.7 restitution (MS DS ItemHelper's 0xB33)

typedef enum { WD_OFF, WD_FLY, WD_REST, WD_PICK } WdState;
typedef struct {
    u8 state, tier, frame, bounced;        // tier: 0..3 meso look, 0xFF = item
    u8 boost;                              // gear: Enh_DropRoll boost (0 field, 1 boss / dungeon, ...)
    u16 item, t;
    u32 amount;                            // meso: how much (the loot feed says it on arrival)
    fx x, y, vx, vy, ground;
    u16 shown;                             // what the gfx holds (tier*4+frame | 0x8000, or item)
} WDrop;

static WDrop sD[WD_MAX];
static u16 *sGfx[WD_MAX];
static u8 *sMeso;                          // fx/meso.bin
static s32 sOx, sOy;
static u8 sFan;                            // drops from this kill so far (spread pattern)
static u8 sPx[32 * 32] ALIGN(4);

void WorldDrop_Init(void)
{
    for (int i = 0; i < WD_MAX; i++)
        sGfx[i] = oamAllocateGfx(&oamMain, SpriteSize_32x32, SpriteColorFormat_256Color);
    sMeso = Asset_Load("fx/meso.bin", NULL);
    if (sMeso && memcmp(sMeso, "MSO1", 4)) {
        free(sMeso);
        sMeso = NULL;
    }
    WorldDrop_Clear();
}

// A drop reaching the hero: it goes into the bag / purse now and the loot feed (lootfeed.c) names it.
// One that never gets there (a map change, recycled for a newer drop) is credited at once.
static void Credit(u16 item, u32 meso, u8 boost)
{
    if (item != ITEM_NONE) {
        bool full;
        GearCmp up = { 0 };                         // against what is worn, before it goes into the bag
        if (gItems[item].type == ITYPE_EQUIP) {     // dropped gear rolls its bonus lines as it lands
            ItemEnh e;
            memset(&e, 0, sizeof e);
            Enh_DropRoll(item, boost, &e, Rng_Range);
            Gear_Compare(item, &e, &up);
            full = Inv_AddEquip(item, &e) < 0;
        } else
            full = Inv_Add(item, 1) != 0;
        if (full) {                 // the bag filled up while it was flying
            char b[96];
            if (Quest_HuntItem(item)) {         // a hunt's one piece isn't lost: it waits at the mailbox, as rewards do
                Mail_Overflow(item, 1, MSRC_QUEST);
                snprintf(b, sizeof b, "Bag full: %s mailed", gItems[item].name);
                Ui_Toast(b, TC_GOLD);
                return;
            }
            snprintf(b, sizeof b, "Bag full: %s lost", gItems[item].name);
            Ui_Toast(b, TC_RED);
            return;
        }
        Collect_Drop(item);                     // the Collection log counts it (collect.h)
        LootFeed_Gear(item, up.dir > 0 ? 1 + up.big : 0, up.dir > 0 && up.num ? up.lv : 0);
        Quest_OnItemGained(item);               // a quest's item: its count under it
        Sfx_Play(gItems[item].type == ITYPE_EQUIP && gItems[item].rarity >= RARITY_EPIC ? SND_CHEST : SND_PICKUP);
    } else {
        gPlayer.meso += meso;
        LootFeed_Meso(meso);
        Sfx_Play(SND_MESO);
    }
    Save_RequestSoon();
}

static void Announce(const WDrop *d)
{
    Credit(d->tier == 0xFF ? d->item : ITEM_NONE, d->amount, d->boost);
}

void WorldDrop_Clear(void)
{
    for (int i = 0; i < WD_MAX; i++) {
        if (sD[i].state != WD_OFF) {
            Gfx_Hide(WD_OAM + i);
            Announce(&sD[i]);
        }
        sD[i].state = WD_OFF;
    }
}

static bool Allowed(void)
{
    return gLevel.info && !gLevel.info->town && !Npc_ExtraMarksInUse() && !AreaTitle_Active();
}

void WorldDrop_Begin(s32 x, s32 groundY)
{
    sOx = x;
    sOy = groundY;
    sFan = 0;
}

static WDrop *Spawn(void)
{
    if (!Allowed())
        return NULL;
    WDrop *d = NULL;
    for (int i = 0; i < WD_MAX && !d; i++)
        if (sD[i].state == WD_OFF)
            d = &sD[i];
    if (!d) {                                    // all busy: recycle the one closest to being picked up
        d = &sD[0];
        for (int i = 1; i < WD_MAX; i++)
            if (sD[i].state > d->state || (sD[i].state == d->state && sD[i].t > d->t))
                d = &sD[i];
        Announce(d);                             // it won't arrive now: say it
    }
    static const s8 kFan[] = { 0, 12, -12, 24, -24, 36, -36 };     // MapleStory: alternate right / left
    s32 spread = kFan[sFan % sizeof kFan] + (s32)Rng_Range(5) - 2;
    sFan++;
    memset(d, 0, sizeof *d);
    d->state = WD_FLY;
    d->x = FX_FROM(sOx);
    d->y = d->ground = FX_FROM(sOy);
    d->vy = LAUNCH_VY - (fx)Rng_Range(FX_ONE / 2);
    d->vx = FX_FROM(spread) / FLIGHT;
    d->shown = 0xFFFF;
    return d;
}

void WorldDrop_Meso(u32 amount)
{
    if (!amount)
        return;
    WDrop *d = sMeso ? Spawn() : NULL;
    if (!d) {                                    // not shown flying (towns, no art): credited now
        Credit(ITEM_NONE, amount, 0);
        return;
    }
    d->amount = amount;
    d->tier = amount < 50 ? 0 : amount < 100 ? 1 : amount < 1000 ? 2 : 3;   // MapleStory's meso looks
}

void WorldDrop_Item(u16 item) { WorldDrop_ItemBoost(item, 0); }

void WorldDrop_ItemBoost(u16 item, u8 boost)
{
    if (item >= ITEM_COUNT)
        return;
    WDrop *d = Spawn();
    if (!d) {
        Credit(item, 0, boost);
        return;
    }
    d->tier = 0xFF;
    d->item = item;
    d->boost = boost;
    if (gItems[item].type == ITYPE_EQUIP && gItems[item].rarity >= RARITY_RARE) {   // a blue and up shines
        Fx_Spawn(FX_SPARKLE, sOx, sOy - 12, false);
        if (gItems[item].rarity >= RARITY_EPIC)
            Fx_Spawn(FX_AURA_GOLD, sOx, sOy - 4, false);
    }
}

// ------------------------------------------------------------------ gfx

static void Upload(int i, const u16 *pal16, const u8 *px, int w)    // w: 32 (meso) or 16 (icon, centred)
{
    Gfx_WriteSpriteExtPalette(WD_PAL0 + i, pal16, 16, 0);
    memset(sPx, 0, sizeof sPx);
    int o = (32 - w) / 2;
    for (int y = 0; y < w; y++)
        for (int x = 0; x < w; x++) {
            int X = x + o, Y = y + o + (w < 32 ? 8 : 0);     // icons sit on the ground line, like meso
            if (Y < 32)
                sPx[((Y >> 3) * 4 + (X >> 3)) * 64 + (Y & 7) * 8 + (X & 7)] = px[y * w + x];
        }
    DC_FlushRange(sPx, sizeof sPx);
    dmaCopy(sPx, sGfx[i], sizeof sPx);
}

static void Refresh(int i)
{
    WDrop *d = &sD[i];
    if (d->tier != 0xFF) {
        u16 key = 0x8000 | (d->tier * 4 + d->frame);
        if (d->shown == key)
            return;
        const u8 *e = sMeso + 4 + (d->tier * 4 + d->frame) * MESO_BYTES;
        Upload(i, (const u16 *)e, e + 32, 32);
        d->shown = key;
        return;
    }
    if (d->shown == d->item)
        return;
    const u8 *ic = Asset_Icon(gItems[d->item].icon);
    if (!ic) {
        Announce(d);
        d->state = WD_OFF;
        return;
    }
    Upload(i, (const u16 *)ic, ic + 32, 16);
    d->shown = d->item;
}

// ------------------------------------------------------------------ motion

void WorldDrop_Update(void)
{
    fx px = gPlayer.body.x, py = gPlayer.body.y - FX_FROM(gPlayer.body.h / 2);
    for (int i = 0; i < WD_MAX; i++) {
        WDrop *d = &sD[i];
        if (d->state == WD_OFF)
            continue;
        d->t++;
        if (d->tier != 0xFF && (d->t % 6) == 0)
            d->frame = (d->frame + 1) & 3;                // coins spin, the bag glints
        switch (d->state) {
        case WD_FLY:
            d->x += d->vx;
            d->vy += WD_GRAVITY;
            d->y += d->vy;
            if (d->vy > 0 && d->y >= d->ground) {
                d->y = d->ground;
                if (!d->bounced && d->vy > FX(1)) {         // one bounce, then it settles
                    d->vy = -d->vy * BOUNCE / 10;
                    d->vx /= 3;
                    d->bounced = 1;
                } else {
                    d->state = WD_REST;
                    d->t = 0;
                }
            }
            break;
        case WD_REST:
            if (d->t >= REST) {
                d->state = WD_PICK;
                d->t = 0;
                d->vx = d->vy = 0;
            }
            break;
        case WD_PICK: {                                     // drawn to the hero, faster and faster
            fx dx = px - d->x, dy = py - d->y;
            s32 dist = abs(FX_INT(dx)) + abs(FX_INT(dy));
            if (dist < 6) {                                 // picked up: now it's yours
                Announce(d);
                d->state = WD_OFF;
                Gfx_Hide(WD_OAM + i);
                break;
            }
            fx sp = FX(0.6) + (fx)d->t * FX(0.18);
            if (sp > FX(6)) sp = FX(6);
            d->x += (fx)((s64)dx * sp / FX_FROM(dist));
            d->y += (fx)((s64)dy * sp / FX_FROM(dist));
            break;
        }
        }
    }
}

void WorldDrop_Draw(void)
{
    for (int i = 0; i < WD_MAX; i++) {
        WDrop *d = &sD[i];
        if (d->state == WD_OFF)
            continue;
        if (WD_PAL0 + i == 10 && AreaTitle_Active()) {  // the area title / a boss sign uses palette 10 meanwhile
            Gfx_Hide(WD_OAM + i);                       // this one waits, then reloads its colours
            d->shown = 0xFFFF;
            continue;
        }
        Refresh(i);
        if (d->state == WD_OFF)
            continue;
        s32 bob = d->state == WD_REST ? ((d->t >> 3) & 3) == 1 ? -1 : ((d->t >> 3) & 3) == 3 ? 1 : 0 : 0;
        s32 bottom = d->tier != 0xFF ? sMeso[4 + (d->tier * 4 + d->frame) * MESO_BYTES + 32 + 1024] : 31;
        s32 sx, sy;
        bool vis = Gfx_ToScreen(FX_INT(d->x) - 16, FX_INT(d->y) - bottom - 1 + bob, 32, 32, &sx, &sy);
        oamSet(&oamMain, WD_OAM + i, sx, sy, SPRITE_PRIO_WORLD, WD_PAL0 + i, SpriteSize_32x32,
               SpriteColorFormat_256Color, sGfx[i], -1, false, !vis, false, false, false);
    }
}
