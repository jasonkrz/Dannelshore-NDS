// Loadouts (loadout.h).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bossfight.h"
#include "death.h"
#include "demo.h"
#include "inventory.h"
#include "level.h"
#include "loadout.h"
#include "mob.h"
#include "player.h"
#include "scene.h"
#include "skill.h"
#include "gen/assets.h"

_Static_assert(SLOT_COUNT <= LOADOUT_SLOTS, "raise LOADOUT_SLOTS (and SAVE_VERSION)");
_Static_assert(LOADOUT_COUNT == HOTBAR_PRESETS, "a loadout's bar is the hot bar of its number");
_Static_assert(sizeof(LoadoutSave) == 132, "LoadoutSave layout changed");
_Static_assert(sizeof(LoadoutWebSave) == 520 && TALENT_POINTS_MAX <= LOADOUT_WEB, "LoadoutWebSave layout changed (v66)");
_Static_assert(MAX_CLASS_SKILLS <= LOADOUT_WEB, "PackPoints: a row for each class skill");

LoadoutSave gLoadout[LOADOUT_COUNT];
LoadoutWebSave gLoadoutWeb[LOADOUT_COUNT];

static u32 Mix(u32 h, u32 b) { return (h ^ (b & 0xFF)) * 16777619u; }

u16 Loadout_Print(u16 item, const ItemEnh *e)
{
    u32 h = 2166136261u;
    if (e) {                                        // field by field (the save's round trip keeps exactly these)
        h = Mix(h, e->used);
        h = Mix(h, e->ok);
        for (int i = 0; i < ENH_STATS; i++)
            h = Mix(Mix(h, (u16)e->v[i]), (u16)e->v[i] >> 8);
        for (int i = 0; i < ENH_BONUS; i++)
            h = Mix(Mix(h, e->bs[i]), (u8)e->bv[i]);
        if (e->up || e->pw)                         // (a piece without keeps the print it had)
            h = Mix(Mix(h, e->up), e->pw);
    }
    u32 key = item < ITEM_COUNT ? gItemHash[item] : 0;   // (by key, an item's number shifts between versions)
    h = Mix(Mix(h, key), key >> 8);
    return (u16)(h ^ (h >> 16));
}

void Loadout_Reset(void) { memset(gLoadout, 0, sizeof gLoadout); memset(gLoadoutWeb, 0, sizeof gLoadoutWeb); }

static u16 ItemOf(u32 hash)
{
    if (!hash)
        return ITEM_NONE;
    for (int i = 0; i < ITEM_COUNT; i++)
        if (gItemHash[i] == hash)
            return (u16)i;
    return ITEM_NONE;
}

static u32 HashOf(u16 it) { return it < ITEM_COUNT ? gItemHash[it] : 0; }

static bool HasPoints(int k)                    // its points are this class's
{
    return gLoadoutWeb[k].saved && gLoadoutWeb[k].classHash == gClassHash[gPlayer.classId];
}

static bool Stored(int k)                       // something is written down in it
{
    if (gLoadoutWeb[k].saved)
        return true;
    for (int s = 0; s < LOADOUT_SLOTS; s++)
        if (gLoadout[k].item[s])
            return true;
    return false;
}

static bool SameAsNow(int k)                    // an older loadout: is it what is worn and learned?
{
    for (int s = 0; s < SLOT_COUNT; s++)
        if (s != SLOT_BODY && gLoadout[k].item[s] != HashOf(gPlayer.equip[s]))
            return false;
    return !HasPoints(k) || Talent_Same(gLoadoutWeb[k].node, LOADOUT_WEB);
}

static void SetOn(int k) { gLoadoutWeb[0]._p[0] = (u8)(k < 0 ? LOADOUT_COUNT + 1 : k + 1); }

// An older save doesn't say which is on. What its owner saved is never written over: the one that is
// what they wear now, else an empty number (their bar's, if that is empty), else none.
int Loadout_On(void)
{
    u8 v = gLoadoutWeb[0]._p[0];
    if (v)
        return v > LOADOUT_COUNT ? -1 : v - 1;
    int bar = gPlayer.hotbar < LOADOUT_COUNT ? gPlayer.hotbar : 0;
    if (!gLevel.info || Demo_Active())              // (nobody in the world yet)
        return bar;
    int on = -1;
    for (int k = 0; k < LOADOUT_COUNT && on < 0; k++)
        if (Stored(k) && SameAsNow(k))
            on = k;
    if (on < 0 && !Stored(bar))
        on = bar;
    for (int k = 0; k < LOADOUT_COUNT && on < 0; k++)
        if (!Stored(k))
            on = k;
    SetOn(on);
    return on;
}

bool Loadout_Used(int k) { return k == Loadout_On() || Stored(k); }

void Loadout_Name(int k, char *b, int n)
{
    static const char *const kName[2] = { "Farming", "Boss" };
    if (gLoadout[k].name[0])
        snprintf(b, n, "%.*s", LOADOUT_NAME, gLoadout[k].name);
    else if (k < 2 && !(Stored(k) && gLoadoutWeb[k].saved < 2))
        snprintf(b, n, "%s", kName[k]);
    else                                            // (an older save's own keeps the name it had)
        snprintf(b, n, "Loadout %d", k + 1);
}

void Loadout_SetName(int k, const char *name)
{
    memset(gLoadout[k].name, 0, LOADOUT_NAME);
    snprintf(gLoadout[k].name, LOADOUT_NAME, "%.*s", LOADOUT_NAME - 1, name);
}

u16 Loadout_Item(int k, int slot) { return k == Loadout_On() ? gPlayer.equip[slot] : ItemOf(gLoadout[k].item[slot]); }

int Loadout_Pieces(int k)
{
    int n = 0;
    bool on = k == Loadout_On();
    for (int s = 0; s < SLOT_COUNT; s++)
        n += s != SLOT_BODY && (on ? gPlayer.equip[s] != ITEM_NONE : gLoadout[k].item[s] != 0);
    return n;
}

const char *Loadout_SpecName(int k)
{
    u8 sp = k == Loadout_On() ? Talent_SpecIdx() : HasPoints(k) ? Talent_SnapSpec(gLoadoutWeb[k].node, LOADOUT_WEB) : 0xFF;
    return sp != 0xFF ? gSpecs[sp].name : NULL;
}

void Loadout_Clear(int k)
{
    if (k == Loadout_On())
        return;
    u8 on = gLoadoutWeb[0]._p[0];
    memset(&gLoadout[k], 0, sizeof gLoadout[k]);
    memset(&gLoadoutWeb[k], 0, sizeof gLoadoutWeb[k]);
    gLoadoutWeb[0]._p[0] = on;
}

// ------------------------------------------------------------------ where a piece is

// the bag's Equip cell holding this piece: its print first, else (not exact) the same item, changed since (the most
// scrolled of them); -1 none.
// used[] = cells already given to another slot (two of the same ring), NULL = none
static int BagCell(u16 it, u16 print, const u8 *used, bool exact)
{
    int any = -1;
    for (int i = 0; i < gInv.capacity[ITYPE_EQUIP]; i++) {
        if (gInv.slot[ITYPE_EQUIP][i].item != it || (used && used[i]))
            continue;
        if (Loadout_Print(it, &gInv.enh[i]) == print)
            return i;
        if (!exact && (any < 0 || gInv.enh[i].ok > gInv.enh[any].ok))
            any = i;
    }
    return any;
}

// each slot's piece of loadout k: 0 none named, 1 + slot worn there, 64 + cell in the bag, 255 missing. Exact pieces are
// given out first, so a changed copy never takes the place of the right one.
#define AT_BAG  64
#define AT_MISS 255
_Static_assert(AT_BAG + INV_CAP < AT_MISS && SLOT_COUNT < AT_BAG, "Find: a byte a slot");
static void Find(int k, u8 at[LOADOUT_SLOTS])
{
    const LoadoutSave *l = &gLoadout[k];
    u8 used[INV_CAP];
    memset(used, 0, sizeof used);
    memset(at, 0, LOADOUT_SLOTS);
    u32 worn = 0;
    for (int exact = 1; exact >= 0; exact--)
        for (int s = 0; s < SLOT_COUNT; s++) {
            if (!l->item[s] || s == SLOT_BODY || (at[s] && at[s] != AT_MISS))
                continue;
            u16 it = ItemOf(l->item[s]);
            at[s] = AT_MISS;
            if (it == ITEM_NONE)                    // (gone from the game's content)
                continue;
            for (int d = 0; d < SLOT_COUNT && at[s] == AT_MISS; d++) {
                int t = (s + d) % SLOT_COUNT;       // (its own slot first)
                if (gPlayer.equip[t] == it && !((worn >> t) & 1) &&
                    (!exact || Loadout_Print(it, &gPlayer.equipEnh[t]) == l->print[s])) {
                    worn |= BIT(t);
                    at[s] = (u8)(1 + t);
                }
            }
            if (at[s] != AT_MISS)
                continue;
            int c = BagCell(it, l->print[s], used, exact);
            if (c >= 0) {
                used[c] = 1;
                at[s] = (u8)(AT_BAG + c);
            }
        }
}

int Loadout_Missing(int k, u16 *first)
{
    if (first)
        *first = ITEM_NONE;
    if (k == Loadout_On())
        return 0;
    u8 at[LOADOUT_SLOTS];
    Find(k, at);
    int miss = 0;
    for (int s = 0; s < SLOT_COUNT; s++)
        if (at[s] == AT_MISS && miss++ == 0 && first)
            *first = ItemOf(gLoadout[k].item[s]);
    return miss;
}

// copies of a piece, worn and in the bag; exact: with that print
static int Copies(u16 item, u16 print, bool exact)
{
    int n = 0;
    for (int t = 0; t < SLOT_COUNT; t++)
        n += gPlayer.equip[t] == item && (!exact || Loadout_Print(item, &gPlayer.equipEnh[t]) == print);
    for (int i = 0; i < gInv.capacity[ITYPE_EQUIP]; i++)
        n += gInv.slot[ITYPE_EQUIP][i].item == item && (!exact || Loadout_Print(item, &gInv.enh[i]) == print);
    return n;
}

// How many a loadout needs against how many there are: a spare is free to go.
int Loadout_Holds(u16 item, const ItemEnh *e)
{
    if (item >= ITEM_COUNT || gItems[item].type != ITYPE_EQUIP)
        return -1;
    u32 h = gItemHash[item];
    u16 p = Loadout_Print(item, e);
    int on = Loadout_On();
    for (int k = 0; k < LOADOUT_COUNT; k++) {
        if (k == on)                                // (what is worn is on the hero, not in the bag)
            continue;
        int need = 0, needP = 0;
        bool lost = false;                          // it names a copy that is gone: any like it will do
        for (int s = 0; s < SLOT_COUNT; s++)
            if (gLoadout[k].item[s] == h) {
                need++;
                needP += gLoadout[k].print[s] == p;
                lost |= gLoadout[k].print[s] != p && !Copies(item, gLoadout[k].print[s], true);
            }
        if ((needP && Copies(item, p, true) <= needP) || (lost && Copies(item, p, false) <= need))
            return k;
    }
    return -1;
}

void Loadout_HeldText(int k, const char *what, char *b, int n)
{
    char nm[LOADOUT_NAME + 4];
    Loadout_Name(k, nm, sizeof nm);
    snprintf(b, n, "%s uses it: %s", nm, what);
}

void Loadout_Repoint(u16 item, u16 before, u16 after)
{
    if (item >= ITEM_COUNT || before == after)
        return;
    for (int k = 0; k < LOADOUT_COUNT; k++)
        for (int s = 0; s < SLOT_COUNT; s++)
            if (gLoadout[k].item[s] == gItemHash[item] && gLoadout[k].print[s] == before) {
                gLoadout[k].print[s] = after;
                break;                              // (one piece changed: one slot of each)
            }
}

// ------------------------------------------------------------------ points

// The class skills in the web rows' three spare bytes: row i = class skill i, the low half of its key hash (unique within
// a class; by key, so new skills don't shift it), its level (a class skill's own; a subclass's is in the talents) and in
// bit 7 whether auto-hunt leaves it alone.
static u16 KeyOf(u8 i)
{
    u16 h = (u16)gSkillHash[gClasses[gPlayer.classId].skills[i]];
    return h ? h : 1;
}

static void PackPoints(LoadoutWebSave *w)
{
    for (u8 i = 0; i < Skill_Count(); i++) {
        u16 h = KeyOf(i);
        u8 lv = Skill_Def(i)->spec == 0xFF ? gPlayer.skillLv[i] : 0;
        w->node[i]._p[0] = (u8)h;
        w->node[i]._p[1] = (u8)(h >> 8);
        w->node[i]._p[2] = (u8)((lv & 0x7F) | (Skill_AutoOn(i) ? 0 : 0x80));
    }
}

// Loadout k's points onto the hero. Never more than the hero has earned: a set with more (a change to the rules since)
// comes back unspent, as an overspent save does. Fewer: the rest show as free.
static bool TakePoints(int k)                   // false = it held too many
{
    const LoadoutWebSave *w = &gLoadoutWeb[k];
    if (!HasPoints(k))
        return true;
    bool ok = Talent_Switch(w->node, LOADOUT_WEB);
    if (w->saved < 2)                               // (an older one: talents alone, the class skills stay)
        return ok;
    u32 sum = 0;
    u64 off = 0;
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *d = Skill_Def(i);
        u16 h = KeyOf(i);
        u8 v = 0;
        for (int r = 0; r < LOADOUT_WEB; r++)
            if ((w->node[r]._p[0] | w->node[r]._p[1] << 8) == h) {
                v = w->node[r]._p[2];
                break;
            }
        if (v & 0x80)
            off |= 1ull << i;
        if (d->spec != 0xFF)
            continue;
        u8 lv = v & 0x7F;
        gPlayer.skillLv[i] = lv > d->maxLevel ? d->maxLevel : lv;
        sum += gPlayer.skillLv[i];
    }
    if (sum > Skill_SpTotal()) {
        for (u8 i = 0; i < Skill_Count(); i++)
            if (Skill_Def(i)->spec == 0xFF)
                gPlayer.skillLv[i] = 0;
        ok = false;
    }
    gPlayer.autoOff = off;
    gPlayer.stance = w->_p[1] <= Skill_Count() ? w->_p[1] : 0;
    return ok;
}

// ------------------------------------------------------------------ the switch

static bool NamedElsewhere(int k, int slot, u16 it)
{
    for (int o = 0; o < LOADOUT_COUNT; o++)
        if (o != k && gLoadout[o].item[slot] == HashOf(it))
            return true;
    return false;
}

// What is worn and learned now, into loadout k. follow: it is the one that is on; a piece it names that couldn't go on (in
// the vault) keeps its place while the slot is empty or still holds what another loadout left there.
static void Store(int k, bool follow)
{
    LoadoutSave *l = &gLoadout[k];
    LoadoutWebSave *w = &gLoadoutWeb[k];
    if (Stored(k) && w->saved < 2 && !l->name[0])   // (an older save's: its name doesn't change under it)
        snprintf(l->name, LOADOUT_NAME, "Loadout %c", '1' + k);
    u8 at[LOADOUT_SLOTS];
    memset(at, 0, sizeof at);
    if (follow)
        Find(k, at);
    for (int s = 0; s < LOADOUT_SLOTS; s++) {
        u16 it = s < SLOT_COUNT && s != SLOT_BODY ? gPlayer.equip[s] : ITEM_NONE;
        if (at[s] == AT_MISS && ItemOf(l->item[s]) != ITEM_NONE && (it == ITEM_NONE || NamedElsewhere(k, s, it)))
            continue;
        l->item[s] = HashOf(it);
        l->print[s] = it != ITEM_NONE ? Loadout_Print(it, &gPlayer.equipEnh[s]) : 0;
    }
    WebSave all[WEB_SAVE_MAX];
    Talent_Capture(all);
    u8 on = gLoadoutWeb[0]._p[0];
    memset(w, 0, sizeof *w);
    memcpy(w->node, all, sizeof w->node);           // (at most 60 rows: TALENT_POINTS_MAX)
    PackPoints(w);
    w->classHash = gClassHash[gPlayer.classId];
    w->saved = 2;
    w->_p[1] = gPlayer.stance;
    gLoadoutWeb[0]._p[0] = on;
}

static int OtherRing(int s, u16 want, u16 print, u32 done, bool exact)   // worn on the other finger, not one already set
{
    int t = s == SLOT_RING1 ? SLOT_RING2 : s == SLOT_RING2 ? SLOT_RING1 : -1;
    return t >= 0 && !((done >> t) & 1) && gPlayer.equip[t] == want &&
           (!exact || Loadout_Print(want, &gPlayer.equipEnh[t]) == print) ? t : -1;
}

static u32 Wear(int k, LoadoutResult *r)        // its gear; the slots that changed
{
    const LoadoutSave *l = &gLoadout[k];
    u32 done = 0, changed = 0;
    for (int pass = 0; pass < 3; pass++) {          // a piece's stats can let the next one on: try again
        bool last = pass == 2;
        for (int s = 0; s < SLOT_COUNT; s++) {
            if (s == SLOT_BODY || ((done >> s) & 1))
                continue;
            u16 want = ItemOf(l->item[s]), cur = gPlayer.equip[s], print = l->print[s];
            if (!l->item[s]) {                        // empty in the loadout: off, into the bag
                if (cur != ITEM_NONE) {
                    if (!Inv_HasRoomFor(cur)) {
                        if (last)
                            r->blocked++, done |= BIT(s);
                        continue;
                    }
                    ItemEnh e;
                    u16 off = Player_TakeOffEnh((u8)s, false, &e);
                    Inv_AddEquip(off, &e);
                    changed |= BIT(s);
                }
                done |= BIT(s);
                continue;
            }
            if (want == ITEM_NONE) {                  // the item left the game
                r->missing++;
                done |= BIT(s);
                continue;
            }
            bool same = cur == want;
            if (same && Loadout_Print(cur, &gPlayer.equipEnh[s]) == print) {
                done |= BIT(s);
                continue;
            }
            // the right copy: on the other finger, in the bag; else (one changed since) the one worn, or any like it
            int w = OtherRing(s, want, print, done, true), c = w >= 0 ? -1 : BagCell(want, print, NULL, true);
            if (w < 0 && c < 0 && !same) {
                w = OtherRing(s, want, print, done, false);
                c = w >= 0 ? -1 : BagCell(want, print, NULL, false);
            }
            if (w >= 0) {
                ItemEnh te = gPlayer.equipEnh[w];
                gPlayer.equip[w] = cur;
                gPlayer.equipEnh[w] = gPlayer.equipEnh[s];
                gPlayer.equip[s] = want;
                gPlayer.equipEnh[s] = te;
                changed |= BIT(s) | BIT(w);
                done |= BIT(s);
                continue;
            }
            if (c < 0) {
                if (!same && !r->missing++)
                    r->missItem = want;
                done |= BIT(s);
                continue;
            }
            if (!Player_CanEquip(want)) {
                if (last)
                    r->blocked++, done |= BIT(s);
                continue;
            }
            ItemStack *st = &gInv.slot[ITYPE_EQUIP][c];
            ItemEnh in = gInv.enh[c];
            ItemEnh outE = gPlayer.equipEnh[s];
            gPlayer.equip[s] = want;                 // the worn piece takes its bag cell (a swap: nothing lost)
            gPlayer.equipEnh[s] = in;
            *st = cur != ITEM_NONE ? (ItemStack){ cur, 1 } : (ItemStack){ ITEM_EMPTY, 0 };
            if (cur != ITEM_NONE)
                gInv.enh[c] = outE;
            else
                memset(&gInv.enh[c], 0, sizeof gInv.enh[c]);
            changed |= BIT(s);
            done |= BIT(s);
            Player_RecalcStats();
        }
    }
    return changed;
}

#define BOSS_NEAR 400                       // px

const char *Loadout_No(void)
{
    if (!gLevel.info || Demo_Active() || Scene_Active())
        return "Busy";
    if (Death_Active())
        return "Knocked out";
    if (Player_InCombat() || BossFight_Casting())
        return "In a fight";
    for (u32 i = 0; i < gMobCount; i++)             // a boss near, already hurt, though it hasn't hit you lately
        if (gMobs[i].boss && abs(FX_INT(gMobs[i].body.x) - FX_INT(gPlayer.body.x)) < BOSS_NEAR && gMobs[i].state < MS_DIE && gMobs[i].hp < Mob_MaxHp(&gMobs[i]))
            return "In a fight";
    return NULL;
}

void Loadout_Switch(int k, LoadoutResult *r)
{
    memset(r, 0, sizeof *r);
    r->missItem = ITEM_NONE;
    int on = Loadout_On();
    if (k == on || k < 0 || k >= LOADOUT_COUNT)
        return;
    if (on >= 0)
        Store(on, true);
    if (!Stored(k)) {
        Store(k, false);
        r->copied = true;
    } else {
        s32 hp = gPlayer.hp, mp = gPlayer.mp;       // (never a refill; less only where the new maximum is less)
        r->over = !TakePoints(k);
        u32 changed = Wear(k, r);
        changed |= Talent_SettleGear();             // (a weapon the subclass can't hold, where the set's own is missing)
        Skill_SetChanged();                         // buffs and summons of skills it doesn't have
        gInvStamp++;
        Player_RefreshLooks(changed);               // (stats again, the hero redrawn once)
        gPlayer.hp = hp < Player_MaxHp() ? hp : Player_MaxHp();
        gPlayer.mp = mp < Player_MaxMp() ? mp : Player_MaxMp();
    }
    SetOn(k);
    if (r->copied && Hotbar_Empty((u8)k))
        Hotbar_Copy((u8)k);
    Hotbar_Select((u8)k);                           // its bar (a copy too: that number's own bar stays, unless it has none)
}

// ------------------------------------------------------------------ side by side

static void Read(LoadoutFacts *f)
{
    f->st = gPlayer.stats;
    if (gClasses[gPlayer.classId].magic)
        Combat_MagicRange(&f->st, &f->lo, &f->hi);
    else
        Combat_DamageRange(&f->st, Player_WeaponType(), &f->lo, &f->hi);
}

void Loadout_Peek(int k, LoadoutFacts *f)
{
    if (k == Loadout_On() || !Stored(k)) {
        Read(f);
        return;
    }
    struct {                                        // the hero as they are, put back below
        u16 equip[SLOT_COUNT];
        ItemEnh enh[SLOT_COUNT];
        u8 lv[MAX_CLASS_SKILLS];
        u16 buff[MAX_CLASS_SKILLS];
    } was;
    u8 ranks[WEB_NODE_COUNT];
    s32 hp = gPlayer.hp, mp = gPlayer.mp;
    u64 off = gPlayer.autoOff;
    u8 stance = gPlayer.stance, at[LOADOUT_SLOTS];
    memcpy(was.equip, gPlayer.equip, sizeof was.equip);
    memcpy(was.enh, gPlayer.equipEnh, sizeof was.enh);
    memcpy(was.lv, gPlayer.skillLv, sizeof was.lv);
    memcpy(was.buff, gPlayer.buffTicks, sizeof was.buff);
    Find(k, at);
    Talent_Stash(ranks);
    gStatsPeek = true;
    TakePoints(k);
    for (int s = 0; s < SLOT_COUNT; s++) {
        if (s == SLOT_BODY || at[s] == AT_MISS)     // (missing: what is worn there stays)
            continue;
        if (!at[s]) {
            gPlayer.equip[s] = ITEM_NONE;
            memset(&gPlayer.equipEnh[s], 0, sizeof gPlayer.equipEnh[s]);
        } else if (at[s] >= AT_BAG) {
            gPlayer.equip[s] = gInv.slot[ITYPE_EQUIP][at[s] - AT_BAG].item;
            gPlayer.equipEnh[s] = gInv.enh[at[s] - AT_BAG];
        } else {
            gPlayer.equip[s] = was.equip[at[s] - 1];
            gPlayer.equipEnh[s] = was.enh[at[s] - 1];
        }
    }
    for (u8 i = 0; i < Skill_Count(); i++)
        if (!Skill_EffLv(i))
            gPlayer.buffTicks[i] = 0;
    Player_RecalcStats();
    Read(f);
    Talent_Unstash(ranks);
    memcpy(gPlayer.equip, was.equip, sizeof was.equip);
    memcpy(gPlayer.equipEnh, was.enh, sizeof was.enh);
    memcpy(gPlayer.skillLv, was.lv, sizeof was.lv);
    memcpy(gPlayer.buffTicks, was.buff, sizeof was.buff);
    gPlayer.autoOff = off;
    gPlayer.stance = stance;
    Player_RecalcStats();
    gStatsPeek = false;
    gPlayer.hp = hp;
    gPlayer.mp = mp;
}
