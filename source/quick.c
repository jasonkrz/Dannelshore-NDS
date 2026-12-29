#include "quick.h"
#include "gearpower.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "achieve.h"
#include "bossfight.h"
#include "death.h"
#include "errand.h"
#include "farm.h"
#include "fixed.h"
#include "inventory.h"
#include "level.h"
#include "life.h"
#include "mail.h"
#include "minigame.h"
#include "mob.h"
#include "node.h"
#include "npc.h"
#include "player.h"
#include "quest.h"
#include "save.h"
#include "scene.h"
#include "sfx.h"
#include "gen/mg_sfx.h"
#include "text.h"
#include "ui_common.h"
#include "vision.h"

// Fishing spots never run out, so a quick cast is slow: the minigame lands more fish a minute.
#define QUICK_T       (3 * 60)      // frames: ore, timber, herbs
#define QUICK_FISH_T  (12 * 60)     // a cast
#define QUICK_EXP_PCT 30            // of the minigame's base EXP
#define QUICK_FISH_PCT(d) (56 - 6 * (d))    // a bite: 50 % (easy) .. 26 % (the hardest)
#define QUICK_MOVE    10            // px: further than this and it stops
#define QUICK_CRAFT_T (4 * 60)      // frames: one batch of the Life page's Auto make
// a quick gather is
// QUICK_SPEED_PER_LV % faster per level of its life skill past 1: x1.0 at Lv 1, x2 at Lv 50 (LIFE_MAX_LEVEL)
#define QUICK_SPEED_PER_LV 2
// times the tool's `auto` knob (life.c ToolAuto: x1.0 .. x1.6 by tier)
int Quick_SpeedPct(u8 skill)
{
    int lv = 100 + QUICK_SPEED_PER_LV * (gLife.level[skill] > 1 ? gLife.level[skill] - 1 : 0);
    return lv * Life_ToolKnob(skill, LTK_AUTO) / 100;
}

static bool sOn;
static int sCraftR = -1;            // Auto make: the recipe (sOn too), -1 = a gather
static u8 sSkill;
static int sPick;                   // gGather index
static u16 sT, sLen;
static s32 sX, sHp;
static const LevelInfo *sMap;

// the work's sound and its beat, the sound as it comes away; then the tone (MGS_GOOD), or a fish getting off
#define RING_T 120                  // frames they stay in RAM after the last one
static u16 sRing;
static const struct { u8 skill, work, every, got; } kSnd[] = {
    { LIFE_MINING, MGS_PICK, 40, MGS_CRACK }, { LIFE_LOGGING, MGS_AXE, 40, MGS_THUD },
    { LIFE_HERBS, MGS_RUSTLE, 44, MGS_POP }, { LIFE_FISHING, MGS_NIBBLE, 150, MGS_HOOK },
};
static int SndOf(u8 skill)
{
    for (int i = 0; i < (int)(sizeof kSnd / sizeof kSnd[0]); i++)
        if (kSnd[i].skill == skill)
            return i;
    return 0;
}

static void Tone(int got, int tone)     // what came away, and the tone
{
    Sfx_QuickLoad(got);
    Sfx_QuickLoad(tone);
    Sfx_Mg(got);
    Sfx_Mg(tone);
    sRing = RING_T;
}

bool Quick_Is(u8 s)
{
    return s == LIFE_MINING || s == LIFE_LOGGING || s == LIFE_HERBS || s == LIFE_FISHING;
}

int Quick_SkillHere(void)
{
    int n = Node_Near();
    int s = n >= 0 ? Node_Skill(gNodeSpots[n].type) : -1;
    return s >= 0 && Quick_Is((u8)s) ? s : -1;
}

bool Quick_Active(void) { return sOn; }
int Quick_Pct(void) { return sOn && sLen ? sT * 100 / sLen : 0; }

static bool Blocked(void)
{
    return Death_Active() || Npc_Talking() || Scene_Active() || Vision_Active() || BossFight_Casting() ||
           Ui_CurrentPage() == &gPageMinigame;
}

static void Stop(void)
{
    sOn = false;
    sCraftR = -1;
    sRing = RING_T;
    Ui_HeaderDirty();
}

bool Quick_Start(u8 skill)
{
    if (sOn || !Quick_Is(skill) || Blocked())
        return false;
    u8 w = Life_Where(skill);
    if (w != LWHERE_OK) {
        if (w == LWHERE_CHASED)
            Ui_Toast("Being chased", TC_RED);
        else if (w == LWHERE_NO_TOOL) {
            char b[40];
            snprintf(b, sizeof b, "Needs a %s", gLifeSkills[skill].tool);
            Ui_Toast(b, TC_RED);
        }
        return false;
    }
    sPick = Life_PickGather(skill);
    if (sPick < 0) {
        Ui_Toast("Nothing you can gather here", TC_RED);
        return false;
    }
    sOn = true;
    sSkill = skill;
    sT = 0;
    sLen = (u16)((skill == LIFE_FISHING ? QUICK_FISH_T : QUICK_T) * 100 / Quick_SpeedPct(skill));
    sX = FX_INT(gPlayer.body.x);
    sHp = gPlayer.hp;
    sMap = gLevel.info;
    int q = SndOf(skill);
    Sfx_QuickLoad(kSnd[q].work);
    Sfx_QuickLoad(kSnd[q].got);
    Sfx_QuickLoad(MGS_GOOD);
    if (skill == LIFE_FISHING) {
        Sfx_QuickLoad(MGS_CAST);
        Sfx_QuickLoad(MGS_BOBBER);
        Sfx_QuickLoad(MGS_ESCAPE);
        Sfx_Mg(MGS_CAST);
    } else {
        Sfx_Mg(kSnd[q].work);
    }
    sRing = 0;
    Ui_HeaderDirty();
    return true;
}

static void Exp(u8 skill, u32 exp, const char *got, u8 color)
{
    char b[64];
    if (Life_AddExp(skill, exp))
        snprintf(b, sizeof b, "%s  %s Lv %u", got, gLifeSkills[skill].name, gLife.level[skill]);
    else
        snprintf(b, sizeof b, "%s  +%lu EXP", got, (unsigned long)exp);
    Ui_Toast(b, color);
}

static void Counted(u8 skill)                       // what every finished life session counts for
{
    Daily_OnLife();
    Errand_OnLife();
    Quest_OnLife(skill);
    Save_RequestSoon();
}

static void Done(void)
{
    const GatherDef *g = &gGather[sPick];
    char b[40];
    Stop();
    if (sSkill == LIFE_FISHING && (int)Rng_Range(100) >= QUICK_FISH_PCT(g->difficulty)) {
        Tone(MGS_ESCAPE, MGS_ESCAPE);
        Exp(sSkill, 1, "It got away", TC_MUTED);
        Save_RequestSoon();
        return;
    }
    Tone(kSnd[SndOf(sSkill)].got, MGS_GOOD);
    u32 base = sSkill == LIFE_FISHING ? 8 + 6u * g->difficulty : 6 + 5u * g->difficulty;
    int n = 1 + Pw_Chance(PWX_GATHER);              // Full Basket
    Mail_Overflow(g->item, Inv_Add(g->item, n), MSRC_CRAFT);
    snprintf(b, sizeof b, "+%d %s", n, gItems[g->item].name);
    Exp(sSkill, base * QUICK_EXP_PCT / 100, b, Text_RarityColor(gItems[g->item].rarity));
    Feat_Add(FEAT_GATHERED, 1);
    Counted(sSkill);
    if (sSkill == LIFE_MINING)
        Boss_OnMine();
    u8 node = gLifeSkills[sSkill].node;
    if (node != 0xFF && Node_Gathered(node)) {
        static const char *const kSpent[3] = { "The vein is spent", "The timber is spent", "The patch is picked clean" };
        Ui_Toast(kSpent[node < 3 ? node : 0], TC_MUTED);
    }
}

// Auto make
int Quick_CraftRecipe(void) { return sOn ? sCraftR : -1; }

void Quick_CraftStop(void)
{
    if (sOn && sCraftR >= 0)
        Stop();
}

bool Quick_CraftStart(u16 r)
{
    if (sOn || r >= RECIPE_COUNT || Blocked() || !Life_RecipeMade(r))
        return false;
    u8 skill = gRecipes[r].skill;
    if (Life_Where(skill) != LWHERE_OK)
        return false;
    if (!Mg_RecipeMax(r)) {
        Ui_Toast("Not enough materials", TC_RED);
        return false;
    }
    sOn = true;
    sCraftR = r;
    sSkill = skill;
    sT = 0;
    sLen = (u16)(QUICK_CRAFT_T * 100 / Quick_SpeedPct(skill));
    sX = FX_INT(gPlayer.body.x);
    sHp = gPlayer.hp;
    sMap = gLevel.info;
    Sfx_QuickLoad(MGS_GOOD);
    sRing = 0;
    Ui_HeaderDirty();
    return true;
}

static void CraftDone(void)
{
    u16 r = (u16)sCraftR;
    const RecipeDef *d = &gRecipes[r];
    if (!Mg_RecipeMax(r) || !Life_RecipePay(r)) {
        Stop();
        Ui_Toast("Out of materials", TC_MUTED);
        return;
    }
    u16 n = d->yieldMin ? d->yieldMin : 1, got = n;
    if (Inv_TabOf(d->out) == ITYPE_EQUIP) {
        ItemEnh e;
        memset(&e, 0, sizeof e);
        for (got = 0; got < n && Inv_AddEquip(d->out, &e) >= 0; got++)
            ;
    } else {
        if (d->skill == LIFE_COOKING && Pw_Chance(PWX_DISH))    // Extra Helping
            got = ++n;
        Mail_Overflow(d->out, Inv_Add(d->out, n), MSRC_CRAFT);     // no room: mailed
    }
    char b[40];
    snprintf(b, sizeof b, "+%u %s", got, gItems[d->out].name);
    u32 exp = (u32)d->exp * QUICK_EXP_PCT / 100;
    Tone(MGS_GOOD, MGS_GOOD);
    Exp(d->skill, exp ? exp : 1, b, Text_RarityColor(gItems[d->out].rarity));
    if (got)
        Feat_Add(FEAT_CRAFTED, got);
    Counted(d->skill);
    sT = 0;                                         // the next batch
    if (!Mg_RecipeMax(r))
        Stop();                                     // (the bag can't pay another: done)
    else
        Ui_HeaderDirty();
}

void Quick_Update(void)
{
    if (!sOn) {
        if (sRing && --sRing == 0)
            Sfx_QuickDone();
        return;
    }
    if (Blocked() || gLevel.info != sMap || gPlayer.hp < sHp || !gPlayer.body.grounded ||
        abs_s32(FX_INT(gPlayer.body.x) - sX) > QUICK_MOVE || Life_Where(sSkill) != LWHERE_OK) {
        Stop();
        return;
    }
    sHp = gPlayer.hp;                               // (healed meanwhile: a hit counts from there)
    int q = SndOf(sSkill);
    if (sSkill == LIFE_FISHING && sT == 40)
        Sfx_Mg(MGS_BOBBER);                         // the float lands
    if (sT && sT % kSnd[q].every == 0 && sT + 20 < sLen)
        Sfx_Mg(kSnd[q].work);
    if (++sT >= sLen) {
        if (sCraftR >= 0)
            CraftDone();
        else
            Done();
    }
    else if ((sT & 7) == 0)
        Ui_HeaderDirty();
}

void Quick_Water(int spot, int plot) { Quick_WaterAt(gLevel.info->zone, spot, plot); }

void Quick_WaterAt(u16 zone, int spot, int plot)
{
    Farm_WaterAt(zone, spot, plot, 30);
    Tone(MGS_WATER, MGS_GOOD);
    Exp(LIFE_FARMING, 2, "Watered", TC_GREEN);
    Counted(LIFE_FARMING);
}

// one bed's ripe plots (plot >= 0: that one alone) into h; afar: a plot stays ripe unless all of it fits the bag
int Quick_FarmTake(u16 zone, int spot, int plot, bool afar, FarmHaul *h)
{
    int got = 0;
    for (int p = 0; p < FARM_BED; p++) {
        u16 it, c, sd;
        u32 e, left;
        int crop;
        u8 pct;
        if ((plot >= 0 && p != plot) || Farm_StateAt(zone, spot, p, &crop, &left, &pct) != PLOT_RIPE)
            continue;
        if (afar && !Farm_HarvestFits(crop)) {
            h->kept++;
            continue;
        }
        if (Farm_HarvestAt(zone, spot, p, &it, &c, &sd, &e)) {
            if (!h->plots)
                h->item = it;
            else if (it != h->item)
                h->mixed = true;
            if (Pw_Chance(PWX_GATHER)) {            // Full Basket
                Mail_Overflow(it, Inv_Add(it, 1), MSRC_CRAFT);
                h->n++;
            }
            h->n += c;
            h->seeds += sd;
            h->exp += e;
            h->plots++;
            got++;
        }
    }
    return got;
}

void Quick_FarmGain(const FarmHaul *h, int beds)     // the EXP, the word of it, and what a finished job counts for (a bed each)
{
    bool up = Life_AddExp(LIFE_FARMING, h->exp);
    char b[64];
    if (h->mixed)
        snprintf(b, sizeof b, "Harvested %d plots%s", h->plots, up ? "  Farming Lv up" : "");
    else
        snprintf(b, sizeof b, up ? "+%u %s  Farming Lv up" : "+%u %s%s", h->n, gItems[h->item].name,
                 up ? "" : h->seeds ? " +seeds" : "");
    Ui_Toast(b, TC_GOLD);
    for (int i = 0; i < beds; i++)
        Counted(LIFE_FARMING);
    Save_RequestSoon();
}

bool Quick_FarmHarvest(int spot)
{
    FarmHaul h = { .item = ITEM_NONE };
    if (!Quick_FarmTake(gLevel.info->zone, spot, -1, false, &h))
        return false;
    Quick_FarmGain(&h, 1);
    return true;
}

void Quick_FarmReplant(int spot)
{
    int best = -1;
    for (int c = 0; c < CROP_COUNT; c++)
        if (Inv_Count(gCrops[c].seed) && (best < 0 || gCrops[c].lv > gCrops[best].lv))
            best = c;
    if (best < 0) {
        Ui_Toast("No seeds", TC_MUTED);
        return;
    }
    int planted = 0;
    for (int p = 0; p < FARM_BED; p++) {
        int crop;
        u32 left;
        u8 pct;
        if (Farm_State(spot, p, &crop, &left, &pct) == PLOT_EMPTY && Farm_Plant(spot, p, best))
            planted++;
    }
    char b[48];
    if (planted) {
        snprintf(b, sizeof b, "Planted %s x%d", gItems[gCrops[best].seed].name, planted);
        Ui_Toast(b, TC_GREEN);
        Counted(LIFE_FARMING);
        Save_RequestSoon();
    } else {
        Ui_Toast("No empty plots", TC_MUTED);
    }
}

void Quick_Trap(u8 t)
{
    if (!Life_TrapBaitOk(t) || Life_TrapWait(t))
        return;
    Life_TrapPayBait(t);
    Life_TrapWaitStart(t);
    Tone(MGS_TRAP, MGS_GOOD);
    const TrapDef *d = &gTraps[t];
    char b[40] = "Snared";
    for (int i = 0; i < d->lootCount; i++) {        // half of each; the first rounds up, so it's never nothing
        const ItemStack *s = &gTrapItems[d->lootFirst + i];
        u16 n = (u16)((s->count + (i == 0)) / 2);
        if (!n)
            continue;
        Mail_Overflow(s->item, Inv_Add(s->item, n), MSRC_TRAP);
        if (i == 0)
            snprintf(b, sizeof b, "+%u %s", n, gItems[s->item].name);
    }
    Exp(LIFE_TRAPPING, (20 + 3u * d->lv) * (120u + d->cooldownMin) / 120 * QUICK_EXP_PCT / 100, b, TC_WHITE);
    Counted(LIFE_TRAPPING);
}

void Quick_FarmPlanted(int beds)
{
    for (int i = 0; i < beds; i++)
        Counted(LIFE_FARMING);
    Save_RequestSoon();
}
