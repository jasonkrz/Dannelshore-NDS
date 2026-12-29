#include "offline.h"
#include "gearpower.h"
#include <string.h>

#include "autohunt.h"
#include "combat.h"
#include "croft.h"
#include "grist.h"
#include "level.h"
#include "rep.h"
#include "market.h"
#include "mob.h"
#include "player.h"
#include "gen/assets.h"

OfflineReport gAway;

// HP while away.
// A kill here costs the touches auto-hunt takes while it fights (OFFLINE_FIGHT_PCT of the time a kill
// takes at the measured rate; a touch every 2.5 s, 5 s with a bow / gun / spell weapon), each one at today's gear
// (combat.c: the WDEF check, the level gap, avoid), less the regen meanwhile. So slow killers and thin armour bleed:
// auto-hunt drinks the bag's HP items at half HP (when the Options let it) and is knocked out when they run dry.
// A touch of half your HP or more is too much to hunt unattended at all (OFFLINE_DANGER_KILLS, then out).
static s32 HpPerKill(u32 rate)
{
    const LevelInfo *li = gLevel.info;
    MobId sp = gLevel.spawns[0].species;
    u32 lv = li->mobLvMin ? (li->mobLvMin + li->mobLvMax) / 2u : 0;
    const MobStats *st = Mob_StatsAt(sp, (u8)lv, false);
    s32 touch = Combat_MobTouch(st, &gPlayer.stats, gPlayer.level, gClasses[gPlayer.classId].armorRefPct);
    s32 maxHp = Player_MaxHp();
    gAway.touch = (u16)(touch > 0xFFFF ? 0xFFFF : touch);
    gAway.danger = touch * 2 >= maxHp;
    s32 eva = gPlayer.stats.v[STAT_EVA] > 0 ? gPlayer.stats.v[STAT_EVA] : 0;
    s32 avoid = 50 * eva / (eva + (st->acc > 1 ? st->acc : 1));
    if (avoid > AVOID_MAX_PCT)
        avoid = AVOID_MAX_PCT;
    bool ranged = gWeaponTypes[Player_WeaponType()].action == ACTION_SHOOT ||
                  gClasses[gPlayer.classId].accKind == ACC_MAGICIAN;     // bows / guns and casters stand back
    s64 secs100 = 360000 / (rate ? rate : 1);                    // seconds a kill takes, x100
    s64 touches100 = secs100 * OFFLINE_FIGHT_PCT / 100 * 10 / (ranged ? 50 : 25);
    s64 dmg = touches100 * touch * (100 - avoid) / 100;          // x100 HP
    // the gear powers worn: Stone Skin, Side Step, Quick Recovery, Blood Price
    dmg = dmg * (100 - gPw[PWX_SKIN]) / 100 * (100 - gPw[PWX_EVADE]) / 100;
    s64 regen = (s64)(1 + maxHp * (2 + gPw[PWX_REGEN]) / 100 + gPlayer.stats.v[STAT_HP_REGEN]) * secs100 / 5;
    s64 net = dmg - regen - (s64)maxHp * gPw[PWX_KILL_HP];
    return net > 0x7FFFFFFF ? 0x7FFFFFFF : (s32)net;
}

// no measured rate on
// this map yet: a conservative pace from today's gear against its monsters — basic-attack damage sampled over the
// hit / crit rolls, ~0.7 s a swing and ~3 s to reach the next spawn. Auto-hunt's skills do better; this underpays.
static u32 EstimateRate(void)
{
    const LevelInfo *li = gLevel.info;
    MobId sp = gLevel.spawns[0].species;
    u32 lv = li->mobLvMin ? (li->mobLvMin + li->mobLvMax) / 2u : 0;
    const MobStats *st = Mob_StatsAt(sp, (u8)lv, false);
    AttackSpec basic = { .skillPct = 100, .action = 0xFF, .hits = 1,
                         .magic = gClasses[gPlayer.classId].accKind == ACC_MAGICIAN };
    s64 sum = 0;
    for (int i = 0; i < 16; i++)
        sum += Combat_PlayerHitsMob(&gPlayer.stats, gPlayer.level, Player_WeaponType(), &basic, st, 1000).damage;
    s32 avg = (s32)(sum / 16) * (100 + Pw_BanePct(sp)) / 100;       // (the pieces worn that are good against it)
    if (avg < 1)
        avg = 1;
    s64 swings = ((s64)st->maxHp + avg - 1) / avg;
    s64 secs10 = swings * 7 + 30;
    u32 rate = (u32)(36000 / secs10);
    return rate < 60 ? 60 : rate > 900 ? 900 : rate;
}

static void Hunt(u32 secs)
{
    const s32 lv = gLevel.info - gLevels;
    gAway.level = (u16)lv;
    if (gLevel.info->town || !gLevel.hdr->spawnCount) {
        gAway.hunt = AWAY_TOWN;
        return;
    }
    u32 rate = AutoHunt_RateFor(lv);
    if (!rate) {
        rate = EstimateRate();
        gAway.estimated = true;
    }
    if (!rate) {
        gAway.hunt = AWAY_NO_RATE;
        return;
    }
    gAway.hunt = AWAY_HUNTED;
    gAway.rate = rate;
    s32 base = OFFLINE_PCT + OFFLINE_PCT_STEP * gGristRank[GU_OFFLINE_SHARE];
    gAway.pct = clamp_s32(base * (100 + gPlayer.stats.v[STAT_OFFLINE_MULT]) / 100, 1, OFFLINE_PCT_MAX);
    if (gAway.lid)                                 // (1.0.13) the lid shut on the running game: 4x the share
        gAway.pct = clamp_s32((s32)gAway.pct * OFFLINE_LID_SHARE_X, 1, OFFLINE_LID_PCT_MAX);
    bool shinies = gGristRank[GU_OFFLINE_SHINY] > 0;
    // (after a short lid close: "it didnt progress at all") kills in thousandths; with the lid the
    // part of a kill left over is kept for the next close (sLidCarry, this run only) instead of rounding to nothing
    static u32 sLidCarry;
    u64 milli = (u64)rate * secs * gAway.pct / 360 + (gAway.lid ? sLidCarry : 0);
    u64 kills = milli / 1000;
    if (gAway.lid)
        sLidCarry = (u32)(milli % 1000);
    if (kills > OFFLINE_MAX_KILLS)
        kills = OFFLINE_MAX_KILLS;

    u16 startLevel = gPlayer.level;
    u64 exp = 0, meso = 0;
    s32 net = HpPerKill(rate);                     // x100 HP a kill costs past regen (<= 0: free)
    s64 maxHp = (s64)Player_MaxHp() * 100, hp = maxHp;
    bool drink = !(gAutoUse & AUTOUSE_NO_HP);
    Drops_SetTally(&gAway.loot);
    Drops_SetPlay(PLAY_OFFLINE);                   // nobody there: items at the unattended rate (drops.h)
    for (u32 k = 0; k < kills; k++) {
        if (net > 0) {                             // the fight: HP down, a potion at half, as auto-hunt does
            hp -= net;
            while (drink && hp * 2 < maxHp) {
                s32 h = Player_OfflineDrink((s32)((maxHp - hp) / 100));
                if (!h) {
                    drink = false;
                    gAway.dry = true;
                    break;
                }
                gAway.potions++;
                hp = hp + (s64)h * 100 > maxHp ? maxHp : hp + (s64)h * 100;
            }
            if (hp <= 0 || (gAway.danger && k >= OFFLINE_DANGER_KILLS)) {
                gAway.ko = true;                   // knocked out: the rest of the time is lost
                kills = k;
                break;
            }
        }
        // the map's spawn list doubles as the species mix (more spawn points = more kills)
        MobId sp = gLevel.spawns[Rng_Range(gLevel.hdr->spawnCount)].species;
        u32 e, m;
        bool shiny = shinies && Mob_RollShiny();     // only with Glimmer Lure; never lucky kills
        Mob_Reward(sp, Mob_ZoneLevel(), false, shiny, false, &e, &m);
        exp += (u64)e * DROP_AUTO_EXP_PCT / 100;     // auto-hunt's EXP (drops.json play.auto_exp_pct)
        meso += m * MESO_AWAY_PCT / 100;
        gAway.shinies += shiny;
        Drops_OnKill(sp, Mob_DropPct(shiny, false));      // offline kills never count for quests or the bestiary
        Drops_GearRoll(sp, Mob_ZoneLevel() ? Mob_ZoneLevel() : gMobStats[sp].level, false);
    }
    Drops_SetTally(NULL);
    Drops_SetPlay(PLAY_ATTENDED);
    gAway.kills = (u32)kills;
    gPlayer.offlineKills += (u32)kills;
    // away hunting earns no standing: the field pays none now (rep.h), and a delve is played by hand
    if (gAway.lid)
        exp = exp * OFFLINE_LID_EXP_PCT / 100;
    // (levelling is too fast) one absence gives half a level at most; its loot and meso stay whole
    if (gPlayer.level < PLAYER_LEVEL_CAP && exp > Player_ExpToNext(gPlayer.level) / 2)
        exp = Player_ExpToNext(gPlayer.level) / 2;
    gAway.meso = meso > 0xFFFFFFFF ? 0xFFFFFFFF : (u32)meso;
    gPlayer.meso += gAway.meso;
    gAway.exp = exp > 0xFFFFFFFF ? 0xFFFFFFFF : (u32)exp;
    // add the EXP in level-sized bites (Player_AddExp takes u32)
    while (exp) {
        u32 bite = exp > 0x7FFFFFFF ? 0x7FFFFFFF : (u32)exp;
        Player_AddExp(bite);
        exp -= bite;
    }
    gAway.levels = gPlayer.level - startLevel;
}

bool Offline_Run(u32 secs, bool autoWasOn, bool lidShut)
{
    memset(&gAway, 0, sizeof gAway);
    gAway.lid = lidShut;
    gAway.secs = secs;
    u32 cap = OFFLINE_CAP_SECS + OFFLINE_CAP_STEP * gGristRank[GU_OFFLINE_CAP];
    gAway.counted = secs > cap ? cap : secs;
    gAway.hunt = AWAY_NOT_HUNTING;
    MarketSales ms = Market_Advance(false);          // works for any absence length
    gAway.sold = ms.units;
    gAway.soldMeso = ms.meso;
    if (secs < OFFLINE_MIN_SECS)
        return gAway.sold > 0;
    gAway.rested = Croft_Rest(secs);                // logged off at your Croft: rested EXP (croft.c)
    if (autoWasOn && !gAway.rested)
        Hunt(gAway.counted);
    return gAway.hunt == AWAY_HUNTED || gAway.sold > 0 || gAway.rested || (autoWasOn && secs >= 5 * 60);
}
