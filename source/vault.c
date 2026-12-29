#include "vault.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "calendar.h"
#include "collect.h"
#include "drops.h"
#include "inventory.h"
#include "player.h"
#include "save.h"
#include "testmode.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

#define VAULT_BAND_BELOW 6              // the pieces: from this far under the hero's level ...
#define VAULT_BAND_ABOVE 1              // ... to this far over

static VaultSave sV;

static const u8 kGoal[VTRACK_COUNT][3] = {
    { VAULT_DUN_1, VAULT_DUN_2, VAULT_DUN_3 },
    { VAULT_WB_1, VAULT_WB_2, 0 },
    { VAULT_BOARD_1, VAULT_BOARD_2, 0 },
};
static const u8 kFirst[VTRACK_COUNT] = { 0, 3, 5 };                 // the track's first slot bit
// each slot's rarity floor:
// blue, every slot (was green but for two)
static const u8 kFloor[VAULT_SLOTS] = { RARITY_RARE, RARITY_RARE, RARITY_RARE, RARITY_RARE, RARITY_RARE,
                                        RARITY_RARE, RARITY_RARE };

static u32 Today(void) { return (u32)time(NULL) / 86400u; }
bool Vault_Active(void) { return Today() >= 1000 || gTest.vault; }

int Vault_Tiers(int track) { return track == VTRACK_DUNGEON ? 3 : 2; }
u8 Vault_Goal(int track, int tier) { return track >= 0 && track < VTRACK_COUNT && tier >= 0 && tier < 3 ? kGoal[track][tier] : 0; }

static u8 SlotsOf(const u8 count[4])
{
    u8 s = 0;
    for (int t = 0; t < VTRACK_COUNT; t++)
        for (int k = 0; k < Vault_Tiers(t); k++)
            if (count[t] >= kGoal[t][k])
                s |= (u8)(1u << (kFirst[t] + k));
    return s;
}

static void Push(u32 week, u8 slots)
{
    if (!slots)
        return;
    for (int i = 0; i < VAULT_PEND; i++)
        if (!sV.pend[i].week) {
            sV.pend[i] = (VaultPend){ .week = week, .slots = slots };
            return;
        }
    sV.pend[0] = sV.pend[1];                // full: the oldest goes
    sV.pend[1] = (VaultPend){ .week = week, .slots = slots };
}

// The week turned: last week's counts become a set that opens this week (or, weeks skipped, one already a week late);
// sets older than their one week's grace, or opened, are cleared away
static void Check(void)
{
    if (!Vault_Active())
        return;
    u32 now = Cal_Week((u32)time(NULL));
    static bool sTestDone;
    if (gTest.vault && !sTestDone && !Vault_Waiting()) {   // test mode: a full set waits now (once a session)
        sTestDone = true;
        sV.week = sV.week ? sV.week : now;
        Push(now, (u8)((1u << VAULT_SLOTS) - 1));
    }
    if (now == sV.week)
        return;
    if (sV.week && now < sV.week)           // the clock went back: keep counting into the week we had
        return;
    if (sV.week && sV.week + 2 >= now)      // earned in sV.week: opens in sV.week + 1, kept one week more
        Push(sV.week + 1, SlotsOf(sV.count));
    for (int i = 0; i < VAULT_PEND; i++)
        if (sV.pend[i].week && (sV.pend[i].opened || sV.pend[i].week + 1 < now))
            sV.pend[i] = (VaultPend){ 0 };
    if (!sV.pend[0].week && sV.pend[1].week) {
        sV.pend[0] = sV.pend[1];
        sV.pend[1] = (VaultPend){ 0 };
    }
    sV.week = now;
    u8 focus = sV.count[VAULT_FOCUS_BYTE];          // (the focus stays from week to week)
    memset(sV.count, 0, sizeof sV.count);
    sV.count[VAULT_FOCUS_BYTE] = focus;
    Save_RequestSoon();
}

static void Add(int track, int n)
{
    Check();
    if (!Vault_Active())
        return;
    u8 before = SlotsOf(sV.count);
    u32 c = sV.count[track] + (u32)n;
    sV.count[track] = (u8)(c > 255 ? 255 : c);
    u8 after = SlotsOf(sV.count);
    if (after != before) {
        char b[48];
        int got = 0;
        for (int i = 0; i < VAULT_SLOTS; i++)
            got += (after >> i) & 1;
        snprintf(b, sizeof b, "Weekly chest: %d reward%s next week", got, got == 1 ? "" : "s");
        Ui_ToastFor(b, TC_GOLD, 180);
    }
    Save_RequestSoon();
}

void Vault_OnDungeonClear(bool hard) { Add(VTRACK_DUNGEON, hard ? 2 : 1); }
void Vault_OnWorldBoss(void) { Add(VTRACK_WORLDBOSS, 1); }
void Vault_OnBoard(void) { Add(VTRACK_BOARD, 1); }

u8 Vault_Count(int track)
{
    Check();
    return track >= 0 && track < VTRACK_COUNT ? sV.count[track] : 0;
}

u32 Vault_SecsToReset(void) { return Cal_SecsToNextWeek((u32)time(NULL)); }

static VaultPend *Waiting(void)
{
    u32 now = Cal_Week((u32)time(NULL));
    for (int i = 0; i < VAULT_PEND; i++) {
        VaultPend *p = &sV.pend[i];
        if (p->week && !p->opened && p->week <= now && now <= p->week + 1)
            return p;
    }
    return NULL;
}

const VaultPend *Vault_Waiting(void)
{
    if (!Vault_Active())
        return NULL;
    return Waiting();
}

int Vault_WaitingSets(void)
{
    if (!Vault_Active())
        return 0;
    u32 now = Cal_Week((u32)time(NULL));
    int n = 0;
    for (int i = 0; i < VAULT_PEND; i++)
        n += sV.pend[i].week && !sV.pend[i].opened && sV.pend[i].week <= now && now <= sV.pend[i].week + 1;
    return n;
}

bool Vault_Roll(void)
{
    Check();
    VaultPend *p = Vault_Active() ? Waiting() : NULL;
    if (!p)
        return false;
    if (p->rolled)
        return true;
    int lv = gPlayer.level;
    for (int s = 0; s < 8; s++) {
        p->item[s] = ITEM_NONE;
        if (s >= VAULT_SLOTS || !((p->slots >> s) & 1))
            continue;
        u16 it = ITEM_NONE;
        u32 kinds = Vault_KindSlots(), fav = Vault_FavSlots(Vault_Fav());
        for (int tries = 0; tries < 6; tries++) {        // seven different pieces where the band allows it
            it = Drops_PickGearFloorIn(lv - VAULT_BAND_BELOW, lv + VAULT_BAND_ABOVE, kFloor[s], kinds, fav);
            bool dup = false;
            for (int k = 0; k < s; k++)
                dup |= p->item[k] == it;
            if (!dup)
                break;
        }
        p->item[s] = it;
    }
    p->rolled = 1;
    Save_RequestSoon();
    return true;
}

bool Vault_Take(int slot)
{
    VaultPend *p = Vault_Active() ? Waiting() : NULL;
    if (!p || !p->rolled || slot < 0 || slot >= VAULT_SLOTS || !((p->slots >> slot) & 1) || p->item[slot] == ITEM_NONE)
        return false;
    u16 it = p->item[slot];
    if (!Inv_HasRoomFor(it) || Inv_Add(it, 1)) {
        Ui_Toast("Bag full", TC_RED);
        return false;
    }
    Collect_Drop(it);
    p->opened = 1;
    p->pick = (u8)slot;
    char b[48];
    snprintf(b, sizeof b, "Took %s", gItems[it].name);
    Ui_Toast(b, Text_RarityColor(gItems[it].rarity));
    Save_RequestSoon();
    return true;
}

const char *Vault_SlotName(int slot)
{
    static const char *const kTrack[VTRACK_COUNT] = { "Dungeons", "World bosses", "Notices" };
    static char b[24];
    b[0] = 0;
    for (int t = 0; t < VTRACK_COUNT; t++)
        if (slot >= kFirst[t] && slot < kFirst[t] + Vault_Tiers(t))
            snprintf(b, sizeof b, "%s %u", kTrack[t], kGoal[t][slot - kFirst[t]]);
    return b;
}

_Static_assert(sizeof(VaultPend) == 24 && sizeof(VaultSave) == 56, "VaultSave layout changed: bump SAVE_VERSION");

void Vault_Capture(VaultSave *out) { *out = sV; }

void Vault_Apply(const VaultSave *in)
{
    sV = *in;                               // (older saves: zero = nothing counted, nothing waiting)
    Check();
}

// ------------------------------------------------------------------ what is at stake

u8 Vault_SlotFloor(int slot) { return slot >= 0 && slot < VAULT_SLOTS ? kFloor[slot] : 0; }

bool Vault_SlotOpen(int slot)               // unlocked by this week's counts
{
    Check();
    return slot >= 0 && slot < VAULT_SLOTS && ((SlotsOf(sV.count) >> slot) & 1);
}

void Vault_LevelRange(int *lo, int *hi)
{
    int lv = gPlayer.level;
    *lo = lv - VAULT_BAND_BELOW < 1 ? 1 : lv - VAULT_BAND_BELOW;
    *hi = lv + VAULT_BAND_ABOVE;
}

// The chest's choices, in VaultSave.count[VAULT_FOCUS_BYTE] (kept across weeks): bits 0-2 the kinds of gear it may give
// (VKIND_*; none ticked = all), bits 3-6 the favoured piece (0 = none), weighted far more (drops.c FAV_X)
static u8 *Choice(void) { return &sV.count[VAULT_FOCUS_BYTE]; }

static const u32 kKindSlots[VKIND_COUNT] = {
    1u << SLOT_WEAPON,
    (1u << SLOT_CAP) | (1u << SLOT_COAT) | (1u << SLOT_PANTS) | (1u << SLOT_SHOES) | (1u << SLOT_GLOVES) |
        (1u << SLOT_CAPE) | (1u << SLOT_SHIELD),
    (1u << SLOT_FACE_ACC) | (1u << SLOT_EYE_ACC) | (1u << SLOT_EARRINGS) | (1u << SLOT_PENDANT) | (1u << SLOT_BELT) |
        (1u << SLOT_MEDAL) | (1u << SLOT_SHOULDER) | (1u << SLOT_RING1) | (1u << SLOT_RING2),
};
static const char *const kKindName[VKIND_COUNT] = { "Weapon", "Armor", "Jewelry" };
static const char *const kFavName[VAULT_FAV_COUNT] = { "None", "Weapon", "Hat", "Top", "Bottom", "Shoes", "Gloves",
                                                        "Cape", "Shield", "Earrings", "Pendant", "Ring" };
static const u8 kFavSlot[VAULT_FAV_COUNT] = { 0xFF, SLOT_WEAPON, SLOT_CAP, SLOT_COAT, SLOT_PANTS, SLOT_SHOES, SLOT_GLOVES,
                                              SLOT_CAPE, SLOT_SHIELD, SLOT_EARRINGS, SLOT_PENDANT, SLOT_RING1 };

bool Vault_KindOn(int k) { u8 b = *Choice() & 7; return !b || ((b >> k) & 1); }

void Vault_ToggleKind(int k)
{
    u8 b = *Choice() & 7;
    if (!b)
        b = 7;
    b ^= (u8)(1u << k);
    if (!b)                                 // never none: the last one stays
        return;
    *Choice() = (u8)((*Choice() & ~7) | (b == 7 ? 0 : b));
    int f = Vault_Fav();                    // a favoured piece of a kind no longer ticked: none
    if (f && !(Vault_FavSlots((u8)f) & Vault_KindSlots()))
        Vault_SetFav(0);
    Save_RequestSoon();
}

const char *Vault_KindName(int k) { return kKindName[k]; }

u32 Vault_KindSlots(void)
{
    u32 m = 0;
    for (int k = 0; k < VKIND_COUNT; k++)
        if (Vault_KindOn(k))
            m |= kKindSlots[k];
    return m;
}

u8 Vault_Fav(void) { u8 f = (u8)(*Choice() >> 3); return f < VAULT_FAV_COUNT ? f : 0; }

void Vault_SetFav(u8 f)
{
    f = f < VAULT_FAV_COUNT ? f : 0;
    *Choice() = (u8)((*Choice() & 7) | (f << 3));
    for (int k = 0; f && k < VKIND_COUNT; k++)      // its kind ticked
        if ((kKindSlots[k] & Vault_FavSlots(f)) && !Vault_KindOn(k))
            *Choice() = (u8)(*Choice() | (1u << k));
    Save_RequestSoon();
}

const char *Vault_FavName(u8 f) { return kFavName[f < VAULT_FAV_COUNT ? f : 0]; }

u32 Vault_FavSlots(u8 f)
{
    if (!f || f >= VAULT_FAV_COUNT)
        return 0;
    u32 m = 1u << kFavSlot[f];
    if (kFavSlot[f] == SLOT_RING1)
        m |= 1u << SLOT_RING2;
    return m;
}
