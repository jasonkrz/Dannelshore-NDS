// Test mode elements=1 (testmode.h): the elements through the game's own functions, a line each in the log
// (sdroot/dannelshore/log.txt): weak / resisted / neutral damage, bosses' half, how long statuses last, hold, slow, the
// Necromancer's mastery and the powers that turn damage into an element.
#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "combat.h"
#include "fixed.h"
#include "gearpower.h"
#include "log.h"
#include "mob.h"
#include "player.h"
#include "skill.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

static Mob sWas;
static void Fresh(Mob *m)
{
    m->poison = m->burn = m->bleed = m->chill = m->shock = m->stun = m->hold = m->slow = m->expose = m->sporeTicks = 0;
    m->poisonDmg = m->burnDmg = m->bleedDmg = m->sporeDmg = 0;
    m->spores = 0;
    m->hp = Mob_MaxHp(m);
    m->dir = -1;
}

// the average of 300 blows x 10
static long Avg(u8 element)
{
    Mob *m = &gMobs[0];
    AttackSpec a = { .skillPct = 60, .action = 0xFF, .hits = 1, .hitFx = FX_NONE, .element = element };
    s64 sum = 0;
    int n = 0;
    for (int i = 0; i < 300; i++) {
        Fresh(m);
        s32 hp = m->hp;
        Mobs_ApplyHit(0, &a, 1);
        if (m->state >= MS_DIE)
            return -1;
        if (hp > m->hp)
            sum += hp - m->hp, n++;
    }
    return n ? (long)(sum * 10 / n) : 0;
}

static u16 Lasts(u8 status, u8 element, s32 *per)      // the ticks a 4 s status is given
{
    Mob *m = &gMobs[0];
    AttackSpec a = { .skillPct = 60, .action = 0xFF, .hits = 1, .hitFx = FX_NONE, .element = element, .status = status, .statusChance = 100, .statusTicks = 240,
                     .statusPower = status == STATUS_SPORE ? 1 : 20 };
    for (int i = 0; i < 80; i++) {
        Fresh(m);
        Mobs_ApplyHit(0, &a, 1);
        u16 t = status == STATUS_BURN ? m->burn : status == STATUS_CHILL ? m->chill : status == STATUS_SHOCK ? m->shock : status == STATUS_POISON ? m->poison :
                status == STATUS_SPORE ? m->sporeTicks : status == STATUS_BLEED ? m->bleed : status == STATUS_HOLD ? m->hold : m->slow;
        *per = status == STATUS_BURN ? m->burnDmg : status == STATUS_POISON ? m->poisonDmg : status == STATUS_BLEED ? m->bleedDmg : 0;
        if (t)
            return t;
    }
    return 0;
}

static int Find(u8 e, int side)         // a walking monster weak to it (0), that resists it (1), or neither (2)
{
    for (int s = 0; s < MOB_SPECIES_COUNT; s++) {
        bool w = gMobElem[s][0] & ELEM_BIT(e), r = gMobElem[s][1] & ELEM_BIT(e);
        if (gMobHome[s] != 0xFF && !gMobStats[s].boss && gMobStats[s].speed && (side == 0 ? w : side == 1 ? r : !w && !r))
            return s;
    }
    return -1;
}

static long Walked(Mob *m, int hold, int slow, bool calm, int *blows)      // how far it goes toward the hero in 2 s
{
    Fresh(m);
    m->state = MS_WALK;
    m->aggro = 600;
    m->atkCd = 0;
    s32 x0 = m->body.x;
    long far = 0;
    *blows = 0;
    int was = m->state;
    for (int i = 0; i < 120; i++) {
        m->hold = (u16)hold, m->slow = (u16)slow;
        if (calm)
            m->atkCd = 60, m->state = MS_WALK, m->aggro = 0, m->timer = 60;    // (only its feet)
        s32 x = m->body.x;
        Mobs_Update();
        far += abs_s32(m->body.x - x);
        *blows += (m->state == MS_WINDUP || m->state == MS_ACTION) && was != MS_WINDUP && was != MS_ACTION;
        was = m->state;
        gPlayer.hp = Player_MaxHp();
    }
    m->body.x = x0;
    return FX_INT(far);
}

void Elem_Test(void)
{
    if (!gMobCount || !Player_MaxHp()) {
        Log("test: elements: a map with monsters is needed");
        return;
    }
    sWas = gMobs[0];
    Mob *m = &gMobs[0];
    if (m->state >= MS_DIE)
        m->state = MS_WALK;
    static const char *const kSide[3] = { "weak", "resists", "neither" };
    ItemEnh keep = gPlayer.equipEnh[SLOT_WEAPON];
    gPlayer.equipEnh[SLOT_WEAPON].pw = 0;
    Player_RecalcStats();
    u8 pierce = gNecroPierce;
    gNecroPierce = 0;
    for (u8 e = 1; e < ELEM_COUNT; e++)
        for (int side = 0; side < 3; side++) {
            int s = Find(e, side);
            if (s < 0) {
                Log("test: element %s, %s: no monster", Ui_ElemName(e), kSide[side]);
                continue;
            }
            m->species = (MobId)s;
            m->boss = false;
            long a = Avg(ELEM_NONE), b = Avg(e);
            m->boss = true;
            long c = Avg(ELEM_NONE), d = Avg(e);
            m->boss = false;
            static const u8 kSt[ELEM_COUNT] = { 0, STATUS_BURN, STATUS_CHILL, STATUS_SHOCK, STATUS_POISON, STATUS_SPORE, STATUS_BURN, STATUS_BLEED };
            s32 p1 = 0, p2 = 0;
            u16 t1 = Lasts(kSt[e], e, &p1), t2 = Lasts(kSt[e], ELEM_NONE, &p2);
            Log("test: %-9s %-7s %-18s hit x%ld%%, boss x%ld%%; its status of 240 lasts %u (element-less blow %u)", Ui_ElemName(e), kSide[side], gMobNames[s],
                a ? b * 100 / a : 0, c ? d * 100 / c : 0, t1, t2);
        }
    int n = Find(ELEM_NECROTIC, 1);
    if (n >= 0) {
        m->species = (MobId)n;
        long a = Avg(ELEM_NONE);
        for (int p = 0; p <= 90; p += 45) {
            gNecroPierce = (u8)p;
            Log("test: Necrotic on %s, %d%% of the resistance ignored: x%ld%%", gMobNames[n], p, a ? Avg(ELEM_NECROTIC) * 100 / a : 0);
        }
    }
    gNecroPierce = pierce;
    for (int p = 0; p < GEAR_POWER_COUNT; p++) {
        u8 fx = gGearPowers[p].fx, e = fx == PWX_HOLY ? ELEM_HOLY : fx == PWX_COLD ? ELEM_COLD : fx == PWX_LIGHTNING ? ELEM_LIGHTNING : fx == PWX_FIRE ? ELEM_FIRE :
                    fx == PWX_NECROTIC ? ELEM_NECROTIC : ELEM_NONE;
        long v[3][2] = { 0 };
        for (int side = 0; e && side < 3; side++) {
            m->species = (MobId)Find(e, side);
            for (int k = 0; k < 2; k++) {
                gPlayer.equipEnh[SLOT_WEAPON].pw = (u8)(k ? p + 1 : 0);
                Player_RecalcStats();
                v[side][k] = Avg(ELEM_NONE);
            }
        }
        if (e)
            Log("test: %-14s a plain attack: weak x%ld%%, resists x%ld%%, neither x%ld%%", gGearPowers[p].name, v[0][1] * 100 / (v[0][0] + !v[0][0]),
                v[1][1] * 100 / (v[1][0] + !v[1][0]), v[2][1] * 100 / (v[2][0] + !v[2][0]));
    }
    gPlayer.equipEnh[SLOT_WEAPON] = keep;
    Player_RecalcStats();
    *m = sWas;
    if (m->state >= MS_DIE)
        m->state = MS_WALK;
    // hold and slow: how far it walks in 2 s, and whether it still strikes the hero beside it
    s32 px = gPlayer.body.x, py = gPlayer.body.y;
    gPlayer.body.x = m->body.x + FX_FROM(200);
    gPlayer.body.y = m->body.y;
    int b0, b1, b2, b3, b4;
    long w0 = Walked(m, 0, 0, true, &b0), w1 = Walked(m, 60, 0, true, &b1), w2 = Walked(m, 0, 60, true, &b2);
    m->boss = true;
    long w3 = Walked(m, 60, 0, true, &b3);
    m->boss = false;
    gPlayer.body.x = m->body.x + FX_FROM(14);
    long w4 = Walked(m, 60, 0, false, &b4);
    Log("test: %s walks %ld px in 2 s; held %ld, slowed %ld, a boss held %ld; the hero beside it: held %ld px, %d attacks", Mob_Name(m), w0, w1, w2, w3, w4, b4);
    s32 dummy;
    Log("test: hold given 240: %u; slow given 240: %u", Lasts(STATUS_HOLD, ELEM_NONE, &dummy), Lasts(STATUS_SLOW, ELEM_NONE, &dummy));
    Fresh(m);
    bool a0 = Mob_HasStatus(m, STATUS_HOLD);
    m->stun = 30;
    bool a1 = Mob_HasStatus(m, STATUS_HOLD);
    m->stun = 0, m->hold = 30;
    Log("test: counts as held: free %d, stunned %d, held %d", a0, a1, Mob_HasStatus(m, STATUS_HOLD));
    cpuStartTiming(2);                          // what the look-up costs, once a target hit
    u32 t0 = cpuGetTiming();
    volatile s32 sum = 0;
    for (int i = 0; i < 1000; i++)
        sum += Pw_ElemPm((MobId)(i % MOB_SPECIES_COUNT), i & 1, (u8)(1 + i % 7));
    u32 t1 = cpuGetTiming();
    cpuEndTiming();
    (void)sum;
    Log("test: 1000 look-ups: %lu us", (unsigned long)timerTicks2usec(t1 - t0));
    Log("test: this hero's element skills:");
    for (int i = 0; i < Skill_Count(); i++)
        if (gPlayer.skillLv[i] && Skill_Element(Skill_Def((u8)i)))
            Log("test:   %s: %s", Skill_Def((u8)i)->name, Ui_ElemName(Skill_Element(Skill_Def((u8)i))));
    gPlayer.body.x = px, gPlayer.body.y = py;
    *m = sWas;
    Log("test: elements done");
}
