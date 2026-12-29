#include "sfx.h"
#include "lootroom.h"
#include "collect.h"

#include <stdio.h>
#include <string.h>

#include "drops.h"
#include "dungeon.h"
#include "fixed.h"
#include "fx.h"
#include "gadget.h"
#include "game.h"
#include "gfx.h"
#include "inventory.h"
#include "level.h"
#include "mail.h"
#include "player.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

#define MOVE_DELAY  120             // frames between the boss's death and the move to the treasure room
#define OPEN_TICKS  9               // frames per opening frame
#define CHEST_REACH 30              // px from the chest's centre that Up / A opens it

static LootSlot sLoot[LOOT_MAX];
// a clear gave about eight pieces, its boss's included; now
// under one, the weekly clear about two
#define CHEST_SET_PCT  6              // a missing field set piece (35)
#define CHEST_BOSS_SET 5              // a corrupted / iconic piece (35)
#define CHEST_EX_PCT   15             // the named pieces: this share of their dungeons.json chance (the weekly clear x2)
#define CHEST_GEAR_PCT 20             // one piece of the band's gear (four; the weekly clear: one for sure)
#define CHEST_HARD_EX_PCT 150         // a Hard run: the named pieces x1.5
static u8 sLootN;
static s8 sDun = -1;                // dungeon whose chest waits (-1 none)
static u16 sDelay;                  // frames until the move
static enum { LR_NONE, LR_CLOSED, LR_OPENING, LR_OPEN } sState;
static u8 sStep, sTick;
static s32 sChestX, sChestY;        // world px: the chest's feet

static void Add(u16 item, u16 count)
{
    if (item == ITEM_NONE)
        return;
    for (int i = 0; i < sLootN; i++)
        if (sLoot[i].item == item) {
            // (chests shouldn't hold the same piece twice; a Gloomwater chest had two
            // Drowned Corsair's Caps) a second roll of a piece already in the chest is dropped; supplies stack
            if (gItems[item].type != ITYPE_EQUIP)
                sLoot[i].count += count;
            return;
        }
    if (sLootN < LOOT_MAX)
        sLoot[sLootN++] = (LootSlot){ item, count, false };
}

static bool InChest(u16 item)
{
    for (int i = 0; i < sLootN; i++)
        if (sLoot[i].item == item)
            return true;
    return false;
}

// a named piece the account has already gives way to one of its rarity it is missing
static u16 Exclusive(const DungeonDef *D, int i)
{
    u16 it = gDungeonExclusive[D->exFirst + i].item;
    if (Drops_Missing(it) && !InChest(it))
        return it;
    u32 n = 0;
    u16 best = it;
    for (int k = 0; k < D->exCount; k++) {
        u16 o = gDungeonExclusive[D->exFirst + k].item;
        if (!InChest(o) && gItems[o].rarity == gItems[it].rarity && Drops_Missing(o) && Rng_Range(++n) == 0)
            best = o;
    }
    return Drops_Fresh(best, D->lootLo, D->lootHi);     // all of them found: another legendary
}

bool LootRoom_OnBossKill(int d, bool weekly, u8 tier)
{
    if (d < 0 || d >= DUNGEON_COUNT || gDungeons[d].lootLevel == 0xFFFF)
        return false;
    const DungeonDef *D = &gDungeons[d];
    sLootN = 0;
    // the dungeon's own loot goes in first so a full chest never crowds it out: its named pieces /
    // exclusives (each its own chance), one of its supplies, then the field gear fills what's left
    for (int i = 0; i < D->exCount; i++)
#ifdef LOOTROOM_ALL_EXCLUSIVES                                  // test builds: every named piece, to look at them
        if (true)
#else
        if ((u32)Rng_Range(10000) < gDungeonExclusive[D->exFirst + i].count * (u32)CHEST_EX_PCT * (weekly ? 2 : 1) *
                                    (tier != DCHEST_NORMAL ? CHEST_HARD_EX_PCT : 100) / 100)
#endif
            Add(Exclusive(D, i), 1);
    if (D->rareCount)                                           // one of its supplies (scrolls, elixirs...)
        Add(gDungeonRare[D->rareFirst + Rng_Range(D->rareCount)], weekly ? 2 : 1);
    if (Rng_Range(100) < CHEST_BOSS_SET)                        // a corrupted / iconic set piece
        Add(Drops_BossSetPiece(gPlayer.level), 1);
    if (Rng_Range(100) < CHEST_SET_PCT) {                       // a field set's piece the account is missing
        u16 it = Drops_MissingSetPiece(D->lootLo, D->lootHi + 3);
        if (it != ITEM_NONE)
            Add(it, 1);
    }
    // gear in the dungeon's band, 2 in 3 for your class (Drops_PickGear); the weekly clear adds a piece.
    // an endless dungeon's chest, every lap: the band rises with the depth, as its monsters do
    int deeper = D->endless ? Dungeon_LevelBonus() : 0;
    // a Hard run: the band rises with its monsters, one piece for sure (green or better); under par one more
    // (blue or better)
    if (tier != DCHEST_NORMAL)
        deeper += Dungeon_HardBonus(d);
    int lo = D->lootLo + deeper, hi = D->lootHi + deeper;
    if (hi > 120) { lo -= hi - 120; hi = 120; }
    int pieces = weekly || tier != DCHEST_NORMAL || Rng_Range(100) < CHEST_GEAR_PCT ? 1 : 0;
    if (tier == DCHEST_PAR)
        pieces++;
    u8 floor = tier == DCHEST_PAR ? RARITY_RARE : tier == DCHEST_HARD ? RARITY_UNCOMMON : 0;
    for (int i = 0; i < pieces; i++) {
        u16 it = ITEM_NONE;
        for (int tries = 0; tries < 6; tries++) {           // (beta 16c B12: three of one katana) no repeats
            it = floor ? Drops_PickGearFloor(lo, hi, floor) : Drops_PickGear(lo, hi);
            bool dup = false;
            for (int k = 0; k < sLootN; k++)
                dup |= sLoot[k].item == it;
            if (!dup)
                break;
        }
        Add(it, 1);
    }
    sDun = (s8)d;
    sDelay = MOVE_DELAY;
    Ui_ToastFor("A hidden door grinds open.", TC_GOLD, 120);
    return true;
}

bool LootRoom_Here(void)
{
    return sDun >= 0 && gLevel.info && (u32)(gLevel.info - gLevels) == gDungeons[sDun].lootLevel;
}

extern const UiPageDef gPageChest;

void LootRoom_OnMapChange(void)
{
#ifdef LOOTROOM_TEST                                    // test builds: arriving in a treasure room fills its chest
    if (sDun < 0 && gLevel.info && gLevel.info->dungeon < DUNGEON_COUNT && gLevel.info->dungeonFloor == 0) {
        LootRoom_OnBossKill(gLevel.info->dungeon, true, DCHEST_NORMAL);
        sDelay = 0;
    }
#endif
    if (sDelay && sDun >= 0) {                               // left in the two seconds before the move: a
        bool any = LootRoom_Left() > 0;                     // fall (the revive), a portal, a scroll. It used to take you
        for (int i = 0; i < sLootN; i++)                    // there from wherever you were; the Maple Post has it
            if (!sLoot[i].taken) {
                Mail_Overflow(sLoot[i].item, sLoot[i].count, MSRC_DUNGEON);
                sLoot[i].taken = true;
            }
        sDelay = 0;
        sDun = -1;
        sState = LR_NONE;
        if (any)
            Ui_ToastFor("The treasure went by mail", TC_GOLD, 180);
        Save_RequestSoon();
    }
    if (!LootRoom_Here()) {
        if (Ui_CurrentPage() == &gPageChest)               // (beta 16c B1) the chest's page shuts with the room
            Ui_PopPage();
        if (sState != LR_NONE && LootRoom_Left())
            Ui_Toast("The treasure stays behind", TC_MUTED);
        if (sDelay == 0) {                                      // left the room (or never went): the chest is gone
            sDun = -1;
            sState = LR_NONE;
        }
        return;
    }
    Gfx_AddMob(MOB_GOO_RUINS_GOLD_CHEST);
    sChestX = gLevel.pixelW / 2 + 24;
    sChestY = gLevel.hdr->playerY;
    sState = LootRoom_Left() ? LR_CLOSED : LR_OPEN;
    sStep = sTick = 0;
    Ui_ToastFor("Treasure!", TC_GOLD, 180);                 // (the "Walk to the chest: Up or A" tip is gone)
}

static bool Near(void)
{
    s32 px = FX_INT(gPlayer.body.x);
    return px > sChestX - CHEST_REACH && px < sChestX + CHEST_REACH && gPlayer.body.grounded;
}


bool LootRoom_Tick(u16 down)
{
    if (sDelay && --sDelay == 0 && sDun >= 0) {
        gMapCause = "lootroom";
        Game_ChangeMap(gDungeons[sDun].lootLevel);
        return true;
    }
    if (!LootRoom_Here())
        return false;
    const MobGfx *g = Gfx_Mob(MOB_GOO_RUINS_GOLD_CHEST);
    if (sState == LR_OPENING && g) {
        const AnimRange *r = &g->hdr.anims[ANIM_DIE];
        if (++sTick >= OPEN_TICKS) {
            sTick = 0;
            if (++sStep >= r->count) {                         // open: the loot bursts out, the chest page opens
                sState = LR_OPEN;
                for (int i = 0; i < 4; i++)
                    Fx_Spawn(FX_SPARKLE, sChestX - 18 + i * 12, sChestY - 24 - (i & 1) * 10, i & 1);
                Ui_PushPage(&gPageChest);
            }
        }
    }
    if (!(down & (KEY_UP | KEY_A)) || !Near() || Ui_CurrentPage() == &gPageChest)
        return false;
    if (sState == LR_CLOSED) {
        sState = g && g->hdr.anims[ANIM_DIE].count ? LR_OPENING : LR_OPEN;
        Sfx_Play(SND_CHEST);
        sStep = sTick = 0;
        Fx_Spawn(FX_SPARKLE, sChestX, sChestY - 20, false);
        if (sState == LR_OPEN)
            Ui_PushPage(&gPageChest);
        return true;
    }
    if (sState == LR_OPEN) {
        if (LootRoom_Left())
            Ui_PushPage(&gPageChest);
        else
            Ui_Toast("The chest is empty", TC_MUTED);
        return true;
    }
    return false;
}

void LootRoom_Draw(void)
{
    // (on a 3DS: a chest "stuck" after the frost dungeon, in another palette) the chest is
    // hidden here once, the first frame after the room: Gadget_Draw hides the gadget sprites only when a map's gadgets
    // go (no map has any), so the chest's last frame stayed on screen on the next map, its palette slot reused.
    static bool sShown;
    const MobGfx *g = LootRoom_Here() ? Gfx_Mob(MOB_GOO_RUINS_GOLD_CHEST) : NULL;
    if (!g) {
        if (sShown && !Gadget_Count())              // (a map with gadgets draws its own there)
            Gfx_Hide(OAM_GADGET_FIRST);
        sShown = false;
        return;                                     // (the gadget sprites own OAM_GADGET_FIRST elsewhere)
    }
    sShown = true;
    u8 frame;
    if (sState == LR_CLOSED) {
        const AnimRange *r = &g->hdr.anims[ANIM_STAND];
        frame = r->count ? g->seq[r->first] : 0;
    } else {
        const AnimRange *r = &g->hdr.anims[ANIM_DIE];
        u8 k = sState == LR_OPENING ? sStep : (r->count ? r->count - 1 : 0);
        frame = r->count ? g->seq[r->first + (k < r->count ? k : r->count - 1)] : 0;
    }
    s32 sx, sy;
    bool vis = Gfx_ToScreen(sChestX - g->hdr.originX, sChestY - g->hdr.originY, g->hdr.w, g->hdr.h, &sx, &sy);
    oamSet(&oamMain, OAM_GADGET_FIRST, sx, sy, SPRITE_PRIO_WORLD, Gfx_MobPal(MOB_GOO_RUINS_GOLD_CHEST), g->size,
           SpriteColorFormat_16Color, Gfx_MobFrameIf(OAM_GADGET_FIRST, MOB_GOO_RUINS_GOLD_CHEST, frame, vis), -1, false, !vis,
           false, false, false);
}

u8 LootRoom_Count(void) { return sLootN; }
const LootSlot *LootRoom_Slot(u8 i) { return i < sLootN ? &sLoot[i] : NULL; }
const char *LootRoom_Name(void) { return sDun >= 0 ? gDungeons[sDun].name : ""; }

u8 LootRoom_Left(void)
{
    u8 n = 0;
    for (int i = 0; i < sLootN; i++)
        n += !sLoot[i].taken;
    return n;
}

bool LootRoom_Exclusive(u16 item)
{
    if (sDun < 0)
        return false;
    const DungeonDef *D = &gDungeons[sDun];
    for (int i = 0; i < D->exCount; i++)
        if (gDungeonExclusive[D->exFirst + i].item == item)
            return true;
    return false;
}

bool LootRoom_Take(u8 i)
{
    if (i >= sLootN || sLoot[i].taken || !LootRoom_Here())   // (beta 16c B1: only in the room)
        return false;
    if (!Inv_HasRoomFor(sLoot[i].item)) {
        Ui_Toast("Bag full: make room first", TC_RED);
        return false;
    }
    u16 left;
    if (gItems[sLoot[i].item].type == ITYPE_EQUIP) {   // a treasure room's gear rolls boost-2 bonus lines
        ItemEnh e;
        memset(&e, 0, sizeof e);
        Enh_DropRoll(sLoot[i].item, 2 + Dungeon_Hard(), &e, Rng_Range);
        left = Inv_AddEquip(sLoot[i].item, &e) < 0 ? sLoot[i].count : 0;
    } else
        left = Inv_Add(sLoot[i].item, sLoot[i].count);
    if (left) {                                     // a stack only partly fit: keep the rest in the chest
        sLoot[i].count = left;
        Ui_Toast("Bag full: make room first", TC_RED);
        return false;
    }
    sLoot[i].taken = true;
    Collect_Drop(sLoot[i].item);                    // the Collection log counts it (collect.h)
    Save_RequestSoon();
    return true;
}

int LootRoom_TakeAll(void)
{
    // room for everything first (blocked otherwise): equips take a slot each; others a slot unless they
    // stack onto a stack already in the bag
    u8 need[INV_TABS] = { 0 };
    for (int i = 0; i < sLootN; i++) {
        const LootSlot *s = &sLoot[i];
        if (s->taken)
            continue;
        u8 tab = Inv_TabOf(s->item);
        need[tab] += gItems[s->item].type == ITYPE_EQUIP || !Inv_Count(s->item) ? 1 : 0;
    }
    for (int t = 0; t < INV_TABS; t++)
        if (need[t] && gInv.capacity[t] - Inv_Used((u8)t) < need[t]) {
            char b[48];
            snprintf(b, sizeof b, "Bag full: %u more slot%s needed", need[t] - (gInv.capacity[t] - Inv_Used((u8)t)),
                     need[t] - (gInv.capacity[t] - Inv_Used((u8)t)) == 1 ? "" : "s");
            Ui_Toast(b, TC_RED);
            return 0;
        }
    int n = 0;
    for (int i = 0; i < sLootN; i++)
        if (!sLoot[i].taken && LootRoom_Take((u8)i))
            n++;
    return n;
}
