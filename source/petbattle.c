// Pet battles: the fight's simulation, the pay and the save. petbattle.h; docs/PET_BATTLES.md.
#include "quest.h"
#include "petbattle.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "companion.h"
#include "petcare.h"
#include "inventory.h"
#include "lootfeed.h"
#include "mail.h"
#include "save.h"
#include "ui_common.h"
#include "text.h"
#include "fixed.h"
#include "log.h"
#include "gen/assets.h"
#include "gen/tables.h"

_Static_assert(sizeof(PetBattleSave) == 64, "PetBattleSave (save v88)");
_Static_assert(PB_TAMER_COUNT <= 16, "PetBattleSave.tamerDay / beaten hold 16 tamers");

const char *const gPbFamilyNames[PBF_COUNT] = { "Beast", "Critter", "Flier", "Aquatic", "Spirit", "Dragon" };

PbBattle gPb;
static PetBattleSave S;
static bool sPaid;                  // this fight's pay is done

static u16 Today(void) { return (u16)((u32)time(NULL) / 86400u); }

extern const UiPageDef gPagePetBattle;

static void Begin(void)
{
    gPb.teamN = 0;
    for (int i = 0; i < PB_TEAM; i++)                    // the last team, if they're still yours
        if (S.team[i] && Companion_Owned(S.team[i] - 1))
            gPb.team[gPb.teamN++] = (u8)(S.team[i] - 1);
    gPb.evN = 0;
    sPaid = true;                                       // nothing to pay until a fight
    Ui_PushPage(&gPagePetBattle);
}

void Pb_BeginTamer(int t)
{
    if (t < 0 || t >= PB_TAMER_COUNT)
        return;
    gPb.tamer = (s8)t;
    gPb.wild = -1;
    gPb.foeN = gPbTamers[t].count;
    memcpy(gPb.foe, gPbTamers[t].team, sizeof gPb.foe);
    Begin();
}

void Pb_BeginWild(int w)
{
    if (w < 0 || w >= PB_WILD_COUNT)
        return;
    gPb.tamer = -1;
    gPb.wild = (s8)w;
    gPb.foeN = gPbWild[w].count;
    memcpy(gPb.foe, gPbWild[w].team, sizeof gPb.foe);
    Begin();
}

int Pb_TamerForNpc(int npc)
{
    for (int t = 0; t < PB_TAMER_COUNT; t++)
        if (gPbTamers[t].npc == npc)
            return t;
    return -1;
}

int Pb_WildForNpc(int npc)
{
    for (int w = 0; w < PB_WILD_COUNT; w++)
        if (gPbWild[w].npc == npc)
            return w;
    return -1;
}

// ------------------------------------------------------------------ stats
void Pb_PetStats(int pet, int lv, bool mine, PbStats *o)
{
    const s8 *tilt = gPbTilt[gPbPetFamily[pet]];
    int rar = 100 + 4 * gCompanions[pet].rarity;
    int hp = (90 + 14 * lv) * rar / 100 * (100 + tilt[0]) / 100;
    int pw = (16 + 3 * lv) * rar / 100 * (100 + tilt[1]) / 100;
    int sp = (20 + lv) * (100 + tilt[2]) / 100 + (int)(gCompanions[pet].hash % 5) - 2;
    if (mine) {                                         // small edges: bond and personality
        pw = pw * (100 + PetCare_Bond(pet) / 64) / 100;
        switch (PetCare_Personality(pet)) {
        case PERS_PLAYFUL: sp += 2; break;
        case PERS_SHY:     hp = hp * 105 / 100; break;
        case PERS_LAZY:    hp = hp * 108 / 100; sp -= 2; break;
        case PERS_PROUD:   pw = pw * 105 / 100; break;
        default: break;
        }
    }
    o->pet = (u8)pet;
    o->lv = (u8)lv;
    o->maxHp = (s16)hp;
    o->power = (s16)pw;
    o->speed = (s16)(sp < 1 ? 1 : sp);
}

// ------------------------------------------------------------------ the fight
typedef struct {
    u8 slot;
    s16 hp;
    u8 cd[3];
    u8 stun, shield, rally, dot;
    s16 dotDmg;
    bool undying;               // used
    u8 crit;                    // %
    bool gentle;
} Fighter;

static u32 sSeed;
static int R(int n) { sSeed = sSeed * 1664525u + 1013904223u; return (int)(((u64)(sSeed >> 8) * (u32)n) >> 24); }

static Fighter sF[2][PB_TEAM];
static u8 sCur[2], sN[2];

static void Ev(u8 kind, u8 side, u8 a, u8 flags, int v, int hp)
{
    if (gPb.evN >= PB_EVENTS)
        return;
    gPb.ev[gPb.evN++] = (PbEvent){ kind, side, a, flags, (s16)v, (s16)hp };
}

static Fighter *Cur(int s) { return &sF[s][sCur[s]]; }
static const PbStats *St(int s) { return &gPb.st[s][sCur[s]]; }
static int Fam(int s) { return gPbPetFamily[St(s)->pet]; }

static int Wheel(int atkFam, int defFam, u8 *flags)
{
    if ((atkFam + 1) % PBF_COUNT == defFam) { *flags |= PBEF_STRONG; return 150; }
    if ((defFam + 1) % PBF_COUNT == atkFam) { *flags |= PBEF_WEAK; return 67; }
    return 100;
}

static bool Alive(int s) { return sCur[s] < sN[s] && Cur(s)->hp > 0; }

// deals the blow; true = the target fainted
static bool Hurt(int s, int dmg, u8 flags, bool dot)
{
    Fighter *t = Cur(s);
    if (dmg < 1) dmg = 1;
    if (dmg >= t->hp && Fam(s) == PBF_SPIRIT && !t->undying) {
        t->undying = true;
        dmg = t->hp - 1;
        t->hp = 1;
        Ev(dot ? PBE_DOT : PBE_DMG, (u8)s, 0, flags, dmg, 1);
        Ev(PBE_UNDYING, (u8)s, 0, 0, 0, 1);
        return false;
    }
    t->hp = (s16)(t->hp > dmg ? t->hp - dmg : 0);
    Ev(dot ? PBE_DOT : PBE_DMG, (u8)s, 0, flags, dmg, t->hp);
    return t->hp <= 0;
}

static int Damage(int a, int pct, u8 *flags)
{
    const PbStats *as = St(a);
    Fighter *af = Cur(a), *df = Cur(1 - a);
    const PbStats *ds = St(1 - a);
    int d = as->power * pct / 100;
    if (af->rally) d = d * 3 / 2;
    if (Fam(a) == PBF_BEAST && af->hp * 2 < as->maxHp) d = d * 5 / 4;
    if (Fam(a) == PBF_DRAGON && df->hp * 2 < ds->maxHp) d = d * 5 / 4;
    d = d * Wheel(Fam(a), Fam(1 - a), flags) / 100;
    d = d * (90 + R(21)) / 100;
    if (R(100) < af->crit) { d = d * 3 / 2; *flags |= PBEF_CRIT; }
    if (df->shield) d /= 2;
    return d;
}

static int PickMove(int a)
{
    Fighter *f = Cur(a), *o = Cur(1 - a);
    const PbStats *s = St(a);
    const u8 *mv = gPbPetMoves[s->pet];
    int best = 0, bestScore = -1;
    for (int i = 0; i < 3; i++) {
        if (f->cd[i])
            continue;
        const PbMove *m = &gPbMoves[mv[i]];
        int sc;
        switch (m->kind) {
        case PBK_HEAL:   sc = f->hp * 100 < s->maxHp * 45 ? 1000 : -1; break;
        case PBK_SHIELD: sc = !f->shield && f->hp * 100 < s->maxHp * 70 ? 900 : -1; break;
        case PBK_STUN:   sc = !o->stun && Fam(1 - a) != PBF_CRITTER ? 800 : m->pct; break;
        case PBK_RALLY:  sc = !f->rally ? 700 : -1; break;
        case PBK_DOT:    sc = !o->dot ? 600 : m->pct; break;
        case PBK_MULTI:  sc = m->pct * m->extra; break;
        default:         sc = m->pct; break;
        }
        if (sc > bestScore) { bestScore = sc; best = i; }
    }
    return best;
}

// a pet acts; true = the foe's pet fainted
static bool Act(int a)
{
    Fighter *f = Cur(a);
    if (f->stun) {
        f->stun--;
        Ev(PBE_STUNNED, (u8)a, 0, 0, 0, f->hp);
        return false;
    }
    const PbStats *s = St(a);
    int i = PickMove(a);
    u8 id = gPbPetMoves[s->pet][i];
    const PbMove *m = &gPbMoves[id];
    for (int k = 0; k < 3; k++)
        if (f->cd[k]) f->cd[k]--;
    f->cd[i] = m->cd;
    Ev(PBE_MOVE, (u8)a, id, 0, 0, f->hp);
    int d = 1 - a;
    u8 fl = 0;
    switch (m->kind) {
    case PBK_HIT:
        return Hurt(d, Damage(a, m->pct, &fl), fl, false);
    case PBK_MULTI:
        for (int h = 0; h < m->extra; h++) {
            fl = 0;
            if (Hurt(d, Damage(a, m->pct, &fl), fl, false))
                return true;
        }
        return false;
    case PBK_DOT: {
        bool dead = Hurt(d, Damage(a, m->pct, &fl), fl, false);
        if (!dead) {
            u8 f2 = 0;
            Cur(d)->dot = 3;
            Cur(d)->dotDmg = (s16)(s->power * m->extra / 100 * Wheel(Fam(a), Fam(d), &f2) / 100);
            Ev(PBE_STATUS, (u8)d, PBS_DOT, 0, 0, Cur(d)->hp);
        }
        return dead;
    }
    case PBK_STUN: {
        bool dead = Hurt(d, Damage(a, m->pct, &fl), fl, false);
        if (!dead && Fam(d) != PBF_CRITTER && !Cur(d)->stun) {
            Cur(d)->stun = 1;
            Ev(PBE_STATUS, (u8)d, PBS_STUN, 0, 0, Cur(d)->hp);
        }
        return dead;
    }
    case PBK_DRAIN: {
        int dmg = Damage(a, m->pct, &fl);
        int before = Cur(d)->hp;
        bool dead = Hurt(d, dmg, fl, false);
        int dealt = before - Cur(d)->hp, h = dealt / 2;
        if (h > s->maxHp - f->hp) h = s->maxHp - f->hp;
        if (h > 0) {
            f->hp = (s16)(f->hp + h);
            Ev(PBE_HEAL, (u8)a, 0, 0, h, f->hp);
        }
        return dead;
    }
    case PBK_HEAL: {
        int h = s->maxHp * m->pct / 100;
        if (f->gentle) h = h * 6 / 5;
        if (h > s->maxHp - f->hp) h = s->maxHp - f->hp;
        f->hp = (s16)(f->hp + h);
        Ev(PBE_HEAL, (u8)a, 0, 0, h, f->hp);
        return false;
    }
    case PBK_SHIELD:
        f->shield = 2;
        Ev(PBE_STATUS, (u8)a, PBS_SHIELD, 0, 0, f->hp);
        return false;
    case PBK_RALLY:
        f->rally = 2;
        Ev(PBE_STATUS, (u8)a, PBS_RALLY, 0, 0, f->hp);
        return false;
    }
    return false;
}

static int Speed(int s)
{
    int v = St(s)->speed;
    if (Fam(s) == PBF_FLIER && Cur(s)->hp * 2 > St(s)->maxHp)
        v = v * 3 / 2;
    return v;
}

// the side's pet fainted: the next steps in; false = none left
static bool Next(int s)
{
    Ev(PBE_FAINT, (u8)s, sCur[s], 0, 0, 0);
    sCur[s]++;
    if (sCur[s] >= sN[s])
        return false;
    Ev(PBE_IN, (u8)s, sCur[s], 0, 0, Cur(s)->hp);
    return true;
}

static int HpPct(int s)
{
    int h = 0, m = 0;
    for (int i = 0; i < sN[s]; i++) {
        h += sF[s][i].hp > 0 ? sF[s][i].hp : 0;
        m += gPb.st[s][i].maxHp;
    }
    return m ? h * 1000 / m : 0;
}

void Pb_Sim(void)
{
    memset(sF, 0, sizeof sF);
    gPb.evN = 0;
    sSeed = Rng_Next() | 1;
    sN[0] = gPb.teamN;
    sN[1] = gPb.foeN;
    for (int i = 0; i < sN[0]; i++) {
        int p = gPb.team[i];
        Pb_PetStats(p, Companion_Level(p), true, &gPb.st[0][i]);
        int tl = 0;
        for (int t = 0; t < TRICK_COUNT; t++)
            tl += PetCare_Trick(p, t);
        sF[0][i].crit = (u8)(5 + (tl / 3 > 6 ? 6 : tl / 3) + (PetCare_Personality(p) == PERS_GREEDY ? 3 : 0));
        sF[0][i].gentle = PetCare_Personality(p) == PERS_GENTLE;
    }
    for (int i = 0; i < sN[1]; i++) {
        Pb_PetStats(gPb.foe[i].pet, gPb.foe[i].lv, false, &gPb.st[1][i]);
        sF[1][i].crit = 5;
    }
    for (int s = 0; s < 2; s++)
        for (int i = 0; i < sN[s]; i++) {
            sF[s][i].slot = (u8)i;
            sF[s][i].hp = gPb.st[s][i].maxHp;
        }
    sCur[0] = sCur[1] = 0;
    Ev(PBE_IN, 0, 0, 0, 0, Cur(0)->hp);
    Ev(PBE_IN, 1, 0, 0, 0, Cur(1)->hp);
    int winner = -1;
    for (int round = 0; round < PB_ROUNDS && winner < 0; round++) {
        int first = Speed(1) > Speed(0) ? 1 : 0;
        for (int k = 0; k < 2 && winner < 0; k++) {
            int a = k ? 1 - first : first;
            if (!Alive(a))
                continue;
            if (Act(a) && !Next(1 - a))
                winner = a;
        }
        for (int s = 0; s < 2 && winner < 0; s++) {        // the round's end: damage over time, statuses wear off
            Fighter *f = Cur(s);
            if (f->dot && f->hp > 0) {
                f->dot--;
                int d = f->dotDmg;
                if (Fam(s) == PBF_AQUATIC) d /= 2;
                if (Hurt(s, d, 0, true) && !Next(s))
                    winner = 1 - s;
            }
            f = Cur(s);
            if (sCur[s] < sN[s]) {
                if (f->shield) f->shield--;
                if (f->rally) f->rally--;
            }
        }
    }
    if (winner < 0)                                    // out of rounds: more HP left (a share of the team's) wins
        winner = HpPct(0) >= HpPct(1) ? 0 : 1;
    gPb.winner = (u8)winner;
    Ev(PBE_END, 0, (u8)winner, 0, 0, 0);
    sPaid = false;
    for (int i = 0; i < PB_TEAM; i++)
        S.team[i] = (u8)(i < gPb.teamN ? gPb.team[i] + 1 : 0);
    Log("petbattle: %d vs %d, %d events, winner %d", sN[0], sN[1], gPb.evN, winner);
}

// ------------------------------------------------------------------ pay
bool Pb_TamerPaidToday(int t) { return t >= 0 && t < PB_TAMER_COUNT && S.tamerDay[t] == Today(); }

int Pb_WildMedalsLeft(void)
{
    int paid = S.wildDay == Today() ? S.wildPaid : 0;
    return PB_WILD_MEDALS_DAY > paid ? PB_WILD_MEDALS_DAY - paid : 0;
}

u32 Pb_Wins(void) { return S.wins; }
int Pb_TamersBeaten(void) { return __builtin_popcount(S.beaten); }
const u8 *Pb_LastTeam(void) { return S.team; }

int Pb_MaxLevelPets(void)
{
    int n = 0;
    for (int i = 0; i < COMPANION_COUNT; i++)
        n += Companion_Owned(i) && Companion_Level(i) >= COMP_LEVEL_MAX;
    return n;
}

void Pb_Pay(PbPay *o)
{
    memset(o, 0, sizeof *o);
    if (sPaid)
        return;
    sPaid = true;
    Daily_On(DAILY_PETBATTLE);
    bool won = gPb.winner == 0;
    int top = 1;
    for (int i = 0; i < gPb.foeN; i++)
        if (gPb.foe[i].lv > top) top = gPb.foe[i].lv;
    int xp = gPb.tamer >= 0 ? PB_TAMER_XP_BASE + PB_TAMER_XP_LV * top : PB_WILD_XP_BASE + PB_WILD_XP_LV * top;
    if (!won)
        xp /= PB_LOSS_DIV;
    o->xp = (u16)xp;
    for (int i = 0; i < gPb.teamN; i++)
        o->levelled[i] = Companion_GainXp(gPb.team[i], xp);
    PetCare_SkillExp((u32)(PB_TRAINING_EXP * top * (won ? 3 : 1)));
    if (won) {
        S.wins++;
        u16 day = Today();
        if (gPb.tamer >= 0) {
            int t = gPb.tamer;
            o->first = !(S.beaten >> t & 1);
            S.beaten |= (u16)(1u << t);
            if (S.tamerDay[t] != day) {
                S.tamerDay[t] = day;
                o->medals = (u16)(gPbTamers[t].medals * (o->first ? 2 : 1));
            } else
                o->paidToday = true;
        } else if (Pb_WildMedalsLeft() > 0) {
            if (S.wildDay != day) { S.wildDay = day; S.wildPaid = 0; }
            S.wildPaid++;
            o->medals = 1;
        }
        if (o->medals) {
            u16 left = Inv_Add(ITEM_PB_MEDAL, o->medals);
            if (o->medals > left)
                LootFeed_Item(ITEM_PB_MEDAL, (u16)(o->medals - left));
            Mail_Overflow(ITEM_PB_MEDAL, left, MSRC_PRIZE);     // no room: mailed (they were lost)
        }
    }
    Save_RequestSoon();
}

// ------------------------------------------------------------------ save
void Pb_Capture(PetBattleSave *s) { *s = S; }
void Pb_Apply(const PetBattleSave *s) { S = *s; }
void Pb_Reset(void) { memset(&S, 0, sizeof S); }
