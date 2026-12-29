// Test mode powers=<n> (testmode.h). 1 and 2: pieces to work on, for the page. 3: every gear power tried once
// through the game's own functions, without it and with it, a line each in the log (sdroot/dannelshore/log.txt).
#include <stdio.h>
#include <string.h>

#include "ailment.h"
#include "companion.h"
#include "drops.h"
#include "fixed.h"
#include "gearlevel.h"
#include "gearpower.h"
#include "heirloom.h"
#include "inventory.h"
#include "life.h"
#include "log.h"
#include "market.h"
#include "mysterybox.h"
#include "player.h"
#include "skill.h"
#include "storage.h"
#include "testmode.h"
#include "gen/assets.h"
#include "gen/tables.h"

static void Pieces(void)
{
    static const u16 kIt[] = { ITEM_HOLY_SPEAR_OF_THE_WHALE, ITEM_BLOODMOON_DIRK, ITEM_BLOOD_SLAIN_OF_THE_WOLF, ITEM_CLEAVING_AXE,
                               ITEM_BOSSHUNTER_BOOTS_OF_THE_MONKEY, ITEM_QUICKSTEP_TREADS, ITEM_FOX_RING, ITEM_CAT_S_EYE_OF_THE_WOLF,
                               ITEM_ROUND_SPECTACLES, ITEM_ASHEN_VEIL };
    for (unsigned i = 0; i < sizeof kIt / sizeof *kIt; i++)
        Inv_Add(kIt[i], 1);
    for (int i = 0, n = 0; i < ITEM_COUNT && n < 6; i++)     // and a few that are good against something
        if (gItems[i].bane && gItems[i].reqLevel > 20 && gItems[i].reqLevel < 60 && i % 7 == 0)
            n += !Inv_Add((u16)i, 1);
}

// ------------------------------------------------------------------ powers=3

static int sP;                          // the power being tried
static void Wear(bool on)
{
    gPlayer.equipEnh[SLOT_WEAPON].pw = (u8)(on ? sP + 1 : 0);
    Pw_Clear();
    Player_RecalcStats();
    gPlayer.hp = Player_MaxHp();
    gPlayer.mp = Player_MaxMp();
    gPlayer.invuln = 0;
    gPlayer.shieldHp = 0;
}

static void Calm(Mob *m) { m->poison = m->burn = m->bleed = m->chill = m->shock = 0; m->poisonDmg = m->burnDmg = m->bleedDmg = 0; m->stun = 0; }

// the average of 400 weak blows on foe 0, `set` putting it in the right state before each; with: its Mob afterwards
typedef void (*Setup)(Mob *);
static s32 Blows(Setup set, Mob *with, int hpPct)
{
    Mob *m = &gMobs[0];
    AttackSpec a = { .skillPct = 60, .action = 0xFF, .hits = 1, .hitFx = FX_NONE };
    s64 sum = 0;
    int landed = 0;
    for (int i = 0; i < 400; i++) {
        Calm(m);
        s32 hp = m->hp = Mob_MaxHp(m) * hpPct / 100;
        if (set)
            set(m);
        Mobs_ApplyHit(0, &a, 1);
        if (m->state >= MS_DIE)
            return -1;
        if (with && (m->poison | m->burn | m->bleed | m->chill | m->shock)) {
            if (m->poison > with->poison) with->poison = m->poison, with->poisonDmg = m->poisonDmg;
            if (m->burn > with->burn) with->burn = m->burn, with->burnDmg = m->burnDmg;
            if (m->bleed > with->bleed) with->bleed = m->bleed, with->bleedDmg = m->bleedDmg;
            if (m->chill > with->chill) with->chill = m->chill;
            if (m->shock > with->shock) with->shock = m->shock;
            with->timer++;
        }
        if (hp > m->hp)
            sum += hp - m->hp, landed++;
    }
    return landed ? (s32)(sum * 10 / landed) : 0;
}
static void Behind(Mob *m) { m->dir = 1; }
static void Facing(Mob *m) { m->dir = -1; }
static void Burning(Mob *m) { Facing(m); m->burn = 60; m->burnDmg = 1; }
static void Chilled(Mob *m) { Facing(m); m->chill = 60; }
static void Low(Mob *m) { Facing(m); gPlayer.hp = Player_MaxHp() * 3 / 10; }
static void Flying(Mob *m) { Facing(m); }

static void Say(const char *what, long off, long on)
{
    Log("test: %-17s %-22s %ld -> %ld  (%+ld%%)", gGearPowers[sP].name, what, off, on, off ? (on - off) * 100 / off : 0);
}

static void Hits(Setup set, int hpPct, void (*prep)(void))
{
    Wear(false);
    if (prep) prep();
    s32 a = Blows(set, NULL, hpPct);
    Wear(true);
    if (prep) prep();
    Say("average blow x10", a, Blows(set, NULL, hpPct));
}
static void ThreeKills(void) { for (int i = 0; i < 3; i++) Pw_OnKill(); }
static void Dodged(void) { Player_Dodge(); gPlayer.invuln = 0; }

static void Slay(bool burning)         // foe 0 falls to a real blow, and stands again
{
    Mob *m = &gMobs[0], was = *m;
    AttackSpec a = { .skillPct = 3000, .action = 0xFF, .hits = 6, .hitFx = FX_NONE };
    for (int i = 0; i < 60 && m->state < MS_DIE; i++) {
        m->hp = 1;
        if (burning)
            m->burn = 60, m->burnDmg = 7;
        Mobs_ApplyHit(0, &a, 1);
    }
    *m = was;
}

static long Hurt(int n)                 // HP lost to n blows of 100 (a full bar each)
{
    long sum = 0;
    for (int i = 0; i < n; i++) {
        gPlayer.invuln = 0;
        gPlayer.hp = Player_MaxHp();
        Player_TakeHit(100, FX_INT(gPlayer.body.x) + 20);
        sum += Player_MaxHp() - gPlayer.hp;
    }
    return sum;
}

static long Measure(int kind)             // one number for a power that isn't an average blow
{
    Mob *m = &gMobs[0], *o = &gMobs[1];
    switch (kind) {
    case PWX_POISON: case PWX_BURN: case PWX_SHOCK: case PWX_CRIT_CHILL: case PWX_CRIT_BLEED: {
        Mob w = { 0 };
        Blows(Facing, &w, 100);
        Log("test:   %u of 400 blows; longest poison %u (%ld a s), burn %u (%ld), bleed %u (%ld), chill %u, shock %u", w.timer, w.poison,
            (long)w.poisonDmg, w.burn, (long)w.burnDmg, w.bleed, (long)w.bleedDmg, w.chill, w.shock);
        return w.timer;
    }
    case PWX_DOT_TIME: {
        AttackSpec a = { .skillPct = 60, .action = 0xFF, .hits = 1, .hitFx = FX_NONE, .status = STATUS_POISON, .statusChance = 100, .statusTicks = 180, .statusPower = 10 };
        for (int i = 0; i < 50 && !(Calm(m), m->hp = Mob_MaxHp(m), Mobs_ApplyHit(0, &a, 1), m->poison); i++)
            ;
        return m->poison;
    }
    case PWX_CHAIN: {                   // what foe 1, beside it, loses to 200 blows on foe 0
        long sum = 0;
        Body was = o->body;
        o->body.x = m->body.x + FX_FROM(30);
        o->body.y = m->body.y;
        for (int i = 0; i < 40; i++) {
            o->hp = Mob_MaxHp(o);
            Blows(Facing, NULL, 100);
            sum += Mob_MaxHp(o) - o->hp;
            for (int k = 0; k < 25; k++)
                Mobs_Update();
        }
        o->body = was;
        return sum;
    }
    case PWX_WILDFIRE: {
        Body was = o->body;
        o->body.x = m->body.x + FX_FROM(30);
        o->body.y = m->body.y;
        Calm(o);
        Slay(true);
        o->body = was;
        return o->burn;
    }
    case PWX_KILL_HP: gPlayer.hp = Player_MaxHp() / 2; Slay(false); return gPlayer.hp;
    case PWX_KILL_MP: gPlayer.mp = Player_MaxMp() / 2; Slay(false); return gPlayer.mp;
    case PWX_ECHO:    gPlayer.skillCd[0] = 600; Slay(false); return gPlayer.skillCd[0];
    case PWX_WIND:    Slay(false); return 100 + gPlayer.stats.v[STAT_SPEED];
    case PWX_SECOND_WIND: gPlayer.hp = Player_MaxHp() * 31 / 100; Player_TakeHit(Player_MaxHp() / 20, 0); return gPlayer.hp;
    case PWX_DEFY: {
        if (!gPw[PWX_DEFY])
            return 0;                   // (without it the hero falls: not tried)
        Player_TakeHit(Player_MaxHp() * 9, 0);
        long hp = gPlayer.hp;
        gPlayer.hp = Player_MaxHp();
        return hp;
    }
    case PWX_SKIN: case PWX_EVADE: return Hurt(400);
    case PWX_WARD:
        for (int i = 0; i < 60 * 9; i++)
            Pw_Update();
        return Hurt(1);
    case PWX_THORNS: {                  // the touch of a real foe
        long sum = 0;
        for (int i = 0; i < 60; i++) {
            Calm(m);
            m->hp = Mob_MaxHp(m);
            m->body.x = gPlayer.body.x;
            m->body.y = gPlayer.body.y;
            gPlayer.invuln = 0;
            gPlayer.hp = Player_MaxHp();
            m->state = MS_WALK;
            Mobs_Update();
            Mobs_Update();
            sum += Mob_MaxHp(m) - m->hp;
        }
        return sum;
    }
    case PWX_REGEN: {
        gPlayer.hp = Player_MaxHp() / 2;
        long was = gPlayer.hp;
        for (int i = 0; i < 600; i++)
            Skill_Update();
        return gPlayer.hp - was;
    }
    case PWX_IFRAMES: Player_TakeHit(5, 0); return gPlayer.invuln;
    case PWX_AILMENT: {
        int n = 0;
        for (int i = 0; i < 300; i++) {
            Ailment_Clear();
            Ailment_Give(AIL_POISON, 5);
            n += Ailment_Has(AIL_POISON);
        }
        Ailment_Clear();
        return n;
    }
    case PWX_POTION: Inv_Add(ITEM_RED_POTION, 1); gPlayer.hp = 1; Player_UseItem(ITEM_RED_POTION); return gPlayer.hp - 1;
    case PWX_PET_BONUS: {
        const CompanionDef *d = &gCompanions[0];
        for (int id = 0; id < COMPANION_COUNT; id++)
            if (gCompanions[id].modCount && gCompanions[id].mods[0].value > d->mods[0].value)
                d = &gCompanions[id];
        Companion_Give((int)(d - gCompanions), false);
        Companion_SetActive((int)(d - gCompanions));
        long on = gPlayer.stats.v[d->mods[0].stat];
        Companion_SetActive(-1);
        return on - gPlayer.stats.v[d->mods[0].stat];
    }
    case PWX_SUMMON_TIME: case PWX_MP_COST:
        for (int i = 0; i < Skill_Count(); i++) {
            const SkillData *s = Skill_Def((u8)i);
            if (!gPlayer.skillLv[i] || (kind == PWX_SUMMON_TIME ? s->kind != SK_SUMMON : s->kind == SK_PASSIVE || !s->mp.hi))
                continue;
            gPlayer.skillCd[i] = 0;
            s32 mp = gPlayer.mp;
            Skill_Begin((u8)i);
            if (kind == PWX_SUMMON_TIME)
                Skill_Execute((u8)i);           // (the log line above it: skill.c "summon stays")
            else
                return mp - gPlayer.mp;
        }
        return 0;
    case PWX_COFFER: {
        u32 now = 0;
        Inv_Clear();
        static DropTally t;
        Drops_SetTally(&t);
        for (int i = 0; i < 24000; i++) {
            Drops_OnKill(m->species, 100);
        }
        Drops_SetTally(NULL);
        for (int k = 1; k <= 3; k++)
            now += Inv_Count(Coffer_OfTier(k));
        return now;
    }
    case PWX_DUST:  return Pw_Dust(ITEM_HOLY_SPEAR_OF_THE_WHALE);
    case PWX_REEL:  return Life_ToolKnob(LIFE_FISHING, LTK_BAR);
    case PWX_GLINT: return Life_ToolKnob(LIFE_MINING, LTK_GLINT);
    case PWX_CUT:   return Life_ToolKnob(LIFE_LOGGING, LTK_CUT);
    case PWX_ZONE:  return Life_ToolKnob(LIFE_HERBS, LTK_ZONE);
    case PWX_DISH: case PWX_GATHER: { int n = 0; for (int i = 0; i < 1000; i++) n += Pw_Chance(kind); return n; }
    case PWX_FOOD:
        for (int i = 0; i < ITEM_COUNT; i++)
            if (gItems[i].use->buffSec && !gItems[i].stars) {
                u32 most = 0;
                memset(gLifeBuff, 0, sizeof gLifeBuff);
                Life_StartBuff((u16)i);
                for (int k = 0; k < LIFE_BUFFS; k++)
                    most = gLifeBuff[k].ticks > most ? gLifeBuff[k].ticks : most;
                memset(gLifeBuff, 0, sizeof gLifeBuff);
                if (Pw_Plus(PWX_FOOD, gItems[i].use->buffSec) * 60 == (s32)most)
                    return most / 60;
            }
        return 0;
    case PWX_CLIMB: case PWX_MOUNT: case PWX_PET_DMG: return Pw_Plus(kind, 100);
    }
    return -1;
}

static void Bane(void)                  // a piece good against foe 0, one on and two on
{
    int g = gMobSlay[gMobs[0].species][0], n = 0;
    s32 a = Blows(Facing, NULL, 50);
    for (int i = 0; i < ITEM_COUNT && n < 2; i++) {
        int s = Player_SlotFor((u16)i);
        if (gItems[i].type != ITYPE_EQUIP || gItems[i].bane != g || s == SLOT_WEAPON)
            continue;
        u16 was = gPlayer.equip[s];
        ItemEnh e = gPlayer.equipEnh[s];
        long v[2];
        for (int k = 0; k < 2; k++) {
            gPlayer.equip[s] = k ? (u16)i : was;
            memset(&gPlayer.equipEnh[s], 0, sizeof e);
            Player_RecalcStats();
            v[k] = Pw_BanePct(gMobs[0].species);
        }
        Log("test: good against      %s: %ld%% -> %ld%%, average blow x10 now %ld (was %ld, other stats too)", gItems[i].name, v[0], v[1],
            (long)Blows(Facing, NULL, 50), (long)a);
        n++;
        (void)was;
    }
}

static void SelfTest(void)
{
    for (int i = 0; i < 2 && i < (int)gMobCount; i++)
        if (gMobs[i].state >= MS_DIE)
            gMobs[i].state = MS_WALK, gMobs[i].hp = Mob_MaxHp(&gMobs[i]);
    if (gMobCount < 2) {
        Log("test: powers: a map with monsters is needed");
        return;
    }
    ItemEnh keep = gPlayer.equipEnh[SLOT_WEAPON];
    Log("test: gear powers, foe %s Lv %u, %ld HP", Mob_Name(&gMobs[0]), gMobs[0].lv, (long)Mob_MaxHp(&gMobs[0]));
    for (sP = 0; sP < GEAR_POWER_COUNT; sP++) {
        const GearPower *d = &gGearPowers[sP];
        Mob was[2] = { gMobs[0], gMobs[1] };
        switch (d->fx) {
        case PWX_STAT: {
            Wear(false);
            long a = gPlayer.stats.v[d->stat];
            Wear(true);
            Say(gStatLabel[d->stat], a, gPlayer.stats.v[d->stat]);
            if (d->stat == STAT_BOSS_PCT || d->stat == STAT_CRIT_RATE || d->stat == STAT_CRIT_DMG) {
                gMobs[0].boss = d->stat == STAT_BOSS_PCT;
                Hits(Facing, 50, NULL);
            }
            break;
        }
        case PWX_FINISH:   Hits(Facing, 25, NULL); break;
        case PWX_FIRST:    Hits(Facing, 100, NULL); break;
        case PWX_CORNERED: Hits(Low, 50, NULL); break;
        case PWX_STREAK:   Hits(Facing, 50, ThreeKills); break;
        case PWX_BEHIND:   Hits(Behind, 50, NULL); break;
        case PWX_VS_BURN:  Hits(Burning, 50, NULL); break;
        case PWX_VS_CHILL: Hits(Chilled, 50, NULL); break;
        case PWX_RIPOSTE:  Hits(Facing, 50, Dodged); break;
        case PWX_FLIERS:
            for (int s = 0; s < MOB_SPECIES_COUNT && !Mob_IsFlier(&gMobs[0]); s++)
                gMobs[0].species = (MobId)s;
            Hits(Flying, 50, NULL);
            break;
        default: {
            Wear(false);
            long a = Measure(d->fx);
            gMobs[0] = was[0];
            gMobs[1] = was[1];
            Wear(true);
            Say(d->line, a, Measure(d->fx));
        }
        }
        gMobs[0] = was[0];
        gMobs[1] = was[1];
    }
    sP = 0;
    Wear(false);
    // two at most, and the same twice counts once
    static const u8 kS[4] = { SLOT_WEAPON, SLOT_CAP, SLOT_COAT, SLOT_SHOES };
    ItemEnh e4[4];
    for (int k = 0; k < 4; k++) {
        e4[k] = gPlayer.equipEnh[kS[k]];
        gPlayer.equipEnh[kS[k]].pw = (u8)(k < 2 ? 1 : k + 1);
    }
    Player_RecalcStats();
    Log("test: four pieces carry powers (1, 1, 3, 4), %d worn; working: %d %d %d %d", Pw_WornPieces(), Pw_Working(kS[0]), Pw_Working(kS[1]),
        Pw_Working(kS[2]), Pw_Working(kS[3]));
    for (int k = 0; k < 4; k++)
        gPlayer.equipEnh[kS[k]] = e4[k];
    Player_RecalcStats();
    Bane();
    gPlayer.equipEnh[SLOT_WEAPON] = keep;
    Player_RecalcStats();
    Log("test: powers done");
}

// a piece's row through the save's form and back, for every level and power, with the largest stats
static void RoundTrip(void)
{
    int bad = 0;
    for (int up = 0; up <= 120; up++)
        for (int pw = 0; pw <= 128; pw++) {
            ItemEnh a = { .used = 9, .ok = 7, .up = (u8)up, .pw = (u8)pw, .rf = 3, .tier = 0x1B }, b;
            a.v[0] = (s16)(pw * 13 - 900), a.v[1] = (s16)(700 - up * 12), a.v[5] = -31000;
            a.bs[0] = STAT_STR, a.bv[0] = 9;
            ItemEnhSave s;
            CraftSave c;
            Enh_ToSave(&a, &s, &c);
            Enh_FromSave(&b, &s, &c, a.tier);
            b.rf = a.rf;
            b.tier = a.tier;
            bad += memcmp(&a, &b, sizeof a) != 0;
        }
    Log("test: a piece saved and read back: %d of %d differ", bad, 121 * 129);
}

// what can't be broken down, and that a break gives exactly its dust and its power
static void Rules(void)
{
    int told = 0, broke = 0, heir = 0;
    for (int i = 0; i < INV_CAP && broke < 4; i++) {
        u16 it = gInv.slot[ITYPE_EQUIP][i].item;
        if (it >= ITEM_COUNT || Pw_WhyNotBreak(i))
            continue;
        bool learned;
        if (!told++) {
            gInv.enh[i].fav = 1;
            const char *why = Pw_WhyNotBreak(i);
            bool did = Pw_Break(i, &learned);
            Log("test: break a favourite: %s, broken %d", why ? why : "(allowed)", did);
            gInv.enh[i].fav = 0;
            continue;
        }
        u32 dust = gStorage.dust;
        bool ask = Pw_BreakAsk(i);
        int want = Pw_Dust(it), p = Pw_Teaches(it);
        bool ok = Pw_Break(i, &learned);
        Log("test: break %s (rarity %d, asked %d): %d, dust +%lu of %d, power %d learned %d known %d", gItems[it].name,
            gItems[it].rarity, ask, ok, (unsigned long)(gStorage.dust - dust), want, p, learned, p >= 0 && Pw_Known(p));
        broke++;
    }
    for (int it = 0; it < ITEM_COUNT; it++) {
        ItemEnh e = { 0 };
        if (gItems[it].type == ITYPE_EQUIP && Heirloom_Of(it) >= 0 && Gear_RaiseTo(it, &e))
            heir++;
    }
    Log("test: heirlooms that can be raised: %d", heir);
}

void Pw_TestStart(int n)
{
    if (n == 1 || n == 2 || n == 4) {
        if (n != 2) {
            memset(gStorage.powers, 0xFF, sizeof gStorage.powers);
            gStorage.dust = 5000;
        }
        Pieces();
        if (n == 2)
            Rules();
        if (n == 4) {
            static const u8 kS[3] = { SLOT_WEAPON, SLOT_COAT, SLOT_SHOES };
            for (int k = 0; k < 3; k++) {
                bool ok = Pw_Set(gPlayer.equip[kS[k]], &gPlayer.equipEnh[kS[k]], k * 7 + 3);
                bool up = Pw_Raise(gPlayer.equip[kS[k]], &gPlayer.equipEnh[kS[k]]);
                Log("test: slot %d set %d, raised %d", kS[k], ok, up);
            }
            for (int i = 0, n2 = 0; i < INV_CAP && n2 < 8; i++) {
                u16 it = gInv.slot[ITYPE_EQUIP][i].item;
                if (it < ITEM_COUNT && Pw_Raise(it, &gInv.enh[i]))
                    Pw_Set(it, &gInv.enh[i], n2++ * 5);
            }
            for (int i = 0, n2 = 0; i < INV_CAP && n2 < 2; i++)      // two of them into the vault
                if (gInv.slot[ITYPE_EQUIP][i].item < ITEM_COUNT && gInv.enh[i].pw)
                    n2 += Storage_Deposit(ITYPE_EQUIP, (u8)i, 1);
            for (int i = INV_CAP - 1; i >= 0; i--)                  // and one on the Free Market
                if (gInv.slot[ITYPE_EQUIP][i].item < ITEM_COUNT && gInv.enh[i].pw) {
                    int l = Market_List(gInv.slot[ITYPE_EQUIP][i].item, 1, 9999999, &gInv.enh[i]);
                    Log("test: %s on the market: %d", gItems[gInv.slot[ITYPE_EQUIP][i].item].name, l);
                    if (l >= 0)
                        Inv_RemoveAt(ITYPE_EQUIP, (u8)i, 1);
                    break;
                }
        }
    } else if (n == 5) {
        Log("test: account: %lu dust, %d powers known", (unsigned long)gStorage.dust, Pw_KnownCount());
        for (int s = 0; s < SLOT_COUNT; s++)
            if (gPlayer.equipEnh[s].pw || gPlayer.equipEnh[s].up)
                Log("test: worn %s: power %d, raised to %d", gItems[gPlayer.equip[s]].name, gPlayer.equipEnh[s].pw, gPlayer.equipEnh[s].up);
        for (int i = 0; i < INV_CAP; i++)
            if (gInv.slot[ITYPE_EQUIP][i].item < ITEM_COUNT && (gInv.enh[i].pw || gInv.enh[i].up))
                Log("test: bag %s: power %d, raised to %d", gItems[gInv.slot[ITYPE_EQUIP][i].item].name, gInv.enh[i].pw, gInv.enh[i].up);
        for (int i = 0; i < (int)(sizeof gMarket.list / sizeof gMarket.list[0]); i++)
            if (gMarket.list[i].item < ITEM_COUNT && gMarket.list[i].enh.pw)
                Log("test: market %s: power %d, raised to %d", gItems[gMarket.list[i].item].name, gMarket.list[i].enh.pw, gMarket.list[i].enh.up);
        for (int i = 0; i < STORAGE_MAX; i++)
            if (gStorage.slot[i].item < ITEM_COUNT && (gStorage.enh[i].pw || gStorage.enh[i].up))
                Log("test: vault %s: power %d, raised to %d", gItems[gStorage.slot[i].item].name, gStorage.enh[i].pw, gStorage.enh[i].up);
    } else if (n == 3) {
        RoundTrip();
        SelfTest();
    }
}
