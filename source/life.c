#include "life.h"
#include "gearpower.h"
#include "wardrobe.h"
#include "minigame.h"
#include "companion.h"
#include "ailment.h"
#include "croft.h"
#include "mail.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "fixed.h"
#include "inventory.h"
#include "level.h"
#include "node.h"
#include "storage.h"
#include "player.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"

_Static_assert(LIFE_COUNT <= LIFE_SAVE_SKILLS, "save holds 16 life skills");
_Static_assert(TRAP_COUNT <= 16, "save holds 16 trap cooldowns");

LifeState gLife;

void Life_Reset(void)
{
    memset(&gLife, 0, sizeof gLife);
    Life_ToolReset();
    Perform_Reset();                                // the songs learned
    for (int i = 0; i < LIFE_COUNT; i++)
        gLife.level[i] = 1;
    Life_ClearBuffs();
}

u32 Life_ExpToNext(u8 level) { return 30 + 15u * level + 2u * level * level; }

const char *Life_RankName(u8 level)
{
    const char *n = gLifeRanks[0].name;
    for (int i = 0; i < LIFE_RANK_COUNT; i++)
        if (level >= gLifeRanks[i].lv)
            n = gLifeRanks[i].name;
    return n;
}

bool Life_AddExp(u8 skill, u32 exp)
{
    bool up = false;
    gLife.exp[skill] += exp;
    while (gLife.level[skill] < LIFE_MAX_LEVEL && gLife.exp[skill] >= Life_ExpToNext(gLife.level[skill])) {
        gLife.exp[skill] -= Life_ExpToNext(gLife.level[skill]);
        gLife.level[skill]++;
        up = true;
    }
    if (up)
        Player_RecalcStats();               // the Homesteader's Handyman grows with every life level (skill.c)
    if (gLife.level[skill] >= LIFE_MAX_LEVEL)
        gLife.exp[skill] = 0;
    return up;
}

// ------------------------------------------------------------------ where

bool Life_UsingKit(u8 skill)
{
    const LifeSkillDef *s = &gLifeSkills[skill];
    bool here = s->station != 0xFF && (gLevel.info->stations >> s->station) & 1;
    return !here && s->kit != ITEM_NONE && Inv_Count(s->kit) > 0;
}

u8 Life_Where(u8 skill)
{
    const LifeSkillDef *s = &gLifeSkills[skill];
    if (s->game == LGAME_NONE)
        return LWHERE_NOT_BUILT;
    if (s->game == LGAME_CARE)                          // Animal Training: wherever a pet is out
        return Companion_Active() < 0 ? LWHERE_NO_NODE : Life_ToolReady(skill) ? LWHERE_OK : LWHERE_NO_TOOL;
    if (s->game == LGAME_LOCK)                          // Lockpicking: a coffer opens anywhere, with a key
        return Life_ToolReady(skill) ? LWHERE_OK : LWHERE_NO_TOOL;
    if (s->game == LGAME_PERFORM)                       // Performance: a town's crowd, or the Croft
        return !(gLevel.info->town || Croft_IsHome()) ? LWHERE_NO_STATION : Life_ToolReady(skill) ? LWHERE_OK : LWHERE_NO_TOOL;
    if (s->station != 0xFF && !((gLevel.info->stations >> s->station) & 1) &&
        !(Croft_IsHome() && Croft_StationBuilt(s->station)) &&       // the Croft's own stations
        !(s->kit != ITEM_NONE && Inv_Count(s->kit) > 0))
        return LWHERE_NO_STATION;
    if (s->node != 0xFF) {
        if (!((Node_Types() >> s->node) & 1))          // none out here today
            return LWHERE_NO_NODE;
        if (Node_NearOfType(s->node) < 0)
            return LWHERE_AWAY;
    }
    if (!Life_ToolReady(skill))                         // every action needs the skill's tool
        return LWHERE_NO_TOOL;
    if (!gLevel.info->town && Node_Chased())
        return LWHERE_CHASED;
    return LWHERE_OK;
}

// ------------------------------------------------------------------ recipes

bool Life_RecipeAllowed(u16 r)
{
    return !gRecipes[r].classMask || (gRecipes[r].classMask >> gPlayer.classId) & 1;
}

u32 Life_RecipeBatches(u16 r)
{
    const RecipeDef *d = &gRecipes[r];
    u32 n = 0xFFFFFFFF;
    bool vault = Storage_Here();                 // at a keeper / the Croft Chest: the vault counts too
    for (int i = 0; i < d->inCount; i++) {
        const ItemStack *in = &gRecipeIn[d->inFirst + i];
        u32 have = Inv_CountKin(in->item) + (vault ? Storage_CountKin(in->item) : 0);
        u32 k = have / in->count;
        if (k < n)
            n = k;
    }
    return n;
}

bool Life_RecipePay(u16 r)
{
    const RecipeDef *d = &gRecipes[r];
    if (!Life_RecipeBatches(r))
        return false;
    bool vault = Storage_Here();
    for (int i = 0; i < d->inCount; i++) {
        const ItemStack *in = &gRecipeIn[d->inFirst + i];
        u32 bag = Inv_CountKin(in->item), fromBag = bag < in->count ? bag : in->count;
        if (fromBag)
            Inv_TakeKin(in->item, (u16)fromBag);
        if (vault && in->count > fromBag)
            Storage_TakeKin(in->item, (u16)(in->count - fromBag));
    }
    return true;
}

// learned recipes: rare / legendary ones come from recipe books (quest rewards, boss drops)
bool Life_RecipeKnown(u16 r) { return gRecipes[r].book == ITEM_NONE || (gLife.known[r >> 5] >> (r & 31)) & 1; }

bool Life_LearnRecipe(u16 r)
{
    if (r >= RECIPE_COUNT || Life_RecipeKnown(r))
        return false;
    gLife.known[r >> 5] |= 1u << (r & 31);
    return true;
}

bool Life_UseRecipeBook(u16 item)
{
    u16 r = gItems[item].use->useRecipe;
    if (r >= RECIPE_COUNT || !Inv_Count(item))
        return false;
    char b[64];
    if (!Life_LearnRecipe(r)) {
        Ui_Toast("Already known", TC_MUTED);
        return false;
    }
    Inv_Take(item, 1);
    snprintf(b, sizeof b, "Learned: %s", gItems[gRecipes[r].out].name);
    Ui_Toast(b, Text_RarityColor(gItems[item].rarity));
    return true;
}

// The recipe list's order: by level; at one level, the plain recipes before the learned ones, then by name
int Life_RecipeCmp(u16 a, u16 b)
{
    const RecipeDef *x = &gRecipes[a], *y = &gRecipes[b];
    if (x->lv != y->lv)
        return x->lv - y->lv;
    if ((x->book != ITEM_NONE) != (y->book != ITEM_NONE))
        return x->book != ITEM_NONE ? 1 : -1;
    int c = strcmp(gItems[x->out].name, gItems[y->out].name);
    return c ? c : a - b;
}

void Life_CaptureKnown(u32 out[LIFE_SAVE_RECIPES])
{
    int n = 0;
    memset(out, 0, LIFE_SAVE_RECIPES * sizeof(u32));
    for (int r = 0; r < RECIPE_COUNT && n < LIFE_SAVE_RECIPES; r++)
        if (gRecipes[r].book != ITEM_NONE && Life_RecipeKnown(r))
            out[n++] = gRecipes[r].hash;
}

void Life_ApplyKnown(const u32 in[LIFE_SAVE_RECIPES])
{
    memset(gLife.known, 0, sizeof gLife.known);
    for (int k = 0; k < LIFE_SAVE_RECIPES; k++)
        for (int r = 0; in[k] && r < RECIPE_COUNT; r++)
            if (gRecipes[r].book != ITEM_NONE && gRecipes[r].hash == in[k])
                gLife.known[r >> 5] |= 1u << (r & 31);
}

bool Life_RecipeMade(u16 r) { return r < RECIPE_COUNT && (gLife.made[r >> 5] >> (r & 31) & 1); }

void Life_MarkMade(u16 r)
{
    if (r >= RECIPE_COUNT)
        return;
    for (int k = 0; k < RECIPE_COUNT; k++)
        if (gRecipes[k].out == gRecipes[r].out)
            gLife.made[k >> 5] |= 1u << (k & 31);
}

void Life_CaptureMade(u32 out[LIFE_SAVE_MADE])
{
    int n = 0;
    memset(out, 0, LIFE_SAVE_MADE * sizeof(u32));
    for (int r = 0; r < RECIPE_COUNT && n < LIFE_SAVE_MADE; r++) {
        if (!Life_RecipeMade(r))
            continue;
        bool dup = false;                       // an output shared with an earlier recipe is written once
        for (int k = 0; k < r && !dup; k++)
            dup = gRecipes[k].out == gRecipes[r].out;
        if (!dup)
            out[n++] = gItemHash[gRecipes[r].out];
    }
}

void Life_ApplyMade(const u32 in[LIFE_SAVE_MADE])
{
    memset(gLife.made, 0, sizeof gLife.made);
    for (int r = 0; r < RECIPE_COUNT; r++)
        for (int k = 0; k < LIFE_SAVE_MADE && in[k]; k++)
            if (in[k] == gItemHash[gRecipes[r].out]) {
                gLife.made[r >> 5] |= 1u << (r & 31);
                break;
            }
}

// ------------------------------------------------------------------ food / tonic buffs

LifeBuff gLifeBuff[LIFE_BUFFS];

void Life_ClearBuffs(void)
{
    memset(gLifeBuff, 0, sizeof gLifeBuff);
    Ward_Clear();                                            // boss prep's wards go with them
}

// (one dish at a time as in an MMO) a
// cooked dish: some cooking recipe makes it
static bool IsFood(u16 item)
{
    u16 base = gItems[item].base;
    for (int r = 0; r < RECIPE_COUNT; r++)
        if (gRecipes[r].skill == LIFE_COOKING && gRecipes[r].out == base)
            return true;
    return false;
}

void Life_StartBuff(u16 item) { Life_StartBuffFor(item, 0); }

void Life_StartBuffFor(u16 item, u32 secs)
{
    const ItemData *it = &gItems[item];
    if (item >= ITEM_COUNT || !it->use->buffSec)
        return;
    int slot = -1;
    if (IsFood(item))                                        // a dish: the dish already eaten is replaced
        for (int i = 0; i < LIFE_BUFFS && slot < 0; i++)
            if (gLifeBuff[i].ticks && IsFood(gLifeBuff[i].item))
                slot = i;
    for (int i = 0; i < LIFE_BUFFS && slot < 0; i++)         // the same stat: that one is replaced
        if (gLifeBuff[i].ticks && gLifeBuff[i].item < ITEM_COUNT && gItems[gLifeBuff[i].item].use->buffStat[0] == it->use->buffStat[0])
            slot = i;
    for (int i = 0; i < LIFE_BUFFS && slot < 0; i++)         // else a free slot
        if (!gLifeBuff[i].ticks)
            slot = i;
    if (slot < 0)                                            // else the one closer to running out
        slot = gLifeBuff[0].ticks <= gLifeBuff[1].ticks ? 0 : 1;
    gLifeBuff[slot].item = gItems[item].base;
    u32 t = secs ? secs : (u32)it->use->buffSec;
    gLifeBuff[slot].total = gLifeBuff[slot].ticks = (secs || !IsFood(item) ? t : (u32)Pw_Plus(PWX_FOOD, (s32)t)) * 60;
    Player_RecalcStats();
}

void Life_BuffTick(void)
{
    bool ended = false;
    for (int i = 0; i < LIFE_BUFFS; i++)
        if (gLifeBuff[i].ticks && --gLifeBuff[i].ticks == 0)
            ended = true;
    if (ended)
        Player_RecalcStats();
}

void Life_AddBuffMods(StatBlock *s)
{
    for (int i = 0; i < LIFE_BUFFS; i++) {
        if (!gLifeBuff[i].ticks || gLifeBuff[i].item >= ITEM_COUNT)
            continue;
        const ItemData *it = &gItems[gLifeBuff[i].item];
        for (int k = 0; k < 2; k++)
            if (it->use->buffStat[k] < STAT_COUNT)
                s->v[it->use->buffStat[k]] += it->use->buffAmt[k];
    }
}

// ------------------------------------------------------------------ fishing

// the higher ore / timber / herb / fish tiers grow only in zones whose monsters are at that level (a
// zone without monsters, the Croft: your own level)
static bool GatherTierHere(u16 g)
{
    u8 zl = gLevel.info->mobLvMin ? gLevel.info->mobLvMin : (gPlayer.level > 255 ? 255 : (u8)gPlayer.level);
    return zl >= gGather[g].zoneLv;
}

bool Life_GatherHere(u16 g) { return ((gGather[g].regionMask >> gLevel.info->regionId) & 1) && GatherTierHere(g); }

int Life_PickGather(u8 skill)
{
    u32 w[GATHER_COUNT], total = 0;
    u8 k = gLevel.info->kind;
    bool special = (skill == LIFE_FISHING && k == ZKIND_FISH) || (skill != LIFE_FISHING && k == ZKIND_GATHER);
    for (int i = 0; i < GATHER_COUNT; i++) {
        w[i] = 0;
        if (gGather[i].skill == skill && Life_GatherHere(i) && gLife.level[skill] >= gGather[i].lv)
            w[i] = gGather[i].weight * (special && gGather[i].difficulty >= 3 ? 2 : 1);
        total += w[i];
    }
    if (!total)
        return -1;
    u32 r = Rng_Range(total);
    for (int i = 0; i < GATHER_COUNT; i++) {
        if (r < w[i])
            return i;
        r -= w[i];
    }
    return -1;
}

// ------------------------------------------------------------------ trapping

// the higher creatures track only where the zone's monsters are at their level (the Croft: yours)
bool Life_TrapHere(u8 t)
{
    u8 zl = gLevel.info->mobLvMin ? gLevel.info->mobLvMin : (gPlayer.level > 255 ? 255 : (u8)gPlayer.level);
    return ((gTraps[t].regionMask >> gLevel.info->regionId) & 1) && zl >= gTraps[t].zoneLv;
}

bool Life_TrapTrophy(u8 t)
{
    const TrapDef *d = &gTraps[t];
    if (d->trophy == ITEM_NONE || !Companion_EggWanted(d->trophy) || (int)Rng_Range(100) >= d->trophyPct)
        return false;
    Mail_Overflow(d->trophy, Inv_Add(d->trophy, 1), MSRC_TRAP);
    return true;
}

u32 Life_TrapWait(u8 t)
{
    u32 now = (u32)time(NULL), max = gTraps[t].cooldownMin * 60u;
    if (gLife.trapReady[t] > now + max)     // the clock went back: never wait longer than one cooldown
        gLife.trapReady[t] = now + max;
    return gLife.trapReady[t] > now ? gLife.trapReady[t] - now : 0;
}

bool Life_TrapBaitOk(u8 t)
{
    const TrapDef *d = &gTraps[t];
    for (int i = 0; i < d->baitCount; i++)
        if (Inv_Count(gTrapItems[d->baitFirst + i].item) < gTrapItems[d->baitFirst + i].count)
            return false;
    return true;
}

void Life_TrapPayBait(u8 t)
{
    const TrapDef *d = &gTraps[t];
    for (int i = 0; i < d->baitCount; i++)
        Inv_Take(gTrapItems[d->baitFirst + i].item, gTrapItems[d->baitFirst + i].count);
}

void Life_TrapWaitStart(u8 t) { gLife.trapReady[t] = (u32)time(NULL) + gTraps[t].cooldownMin * 60u; }

void Life_TrapCaught(u8 t)
{
    Life_TrapWaitStart(t);
    if (gLife.trapCatches[t] < 0xFFFF)
        gLife.trapCatches[t]++;
}

void Life_GiveTrapLoot(u8 t)
{
    const TrapDef *d = &gTraps[t];
    char b[48];
    bool full = false;
    for (int i = 0; i < d->lootCount; i++) {
        const ItemStack *s = &gTrapItems[d->lootFirst + i];
        u16 left = Inv_Add(s->item, s->count);
        full |= left != 0;
        Mail_Overflow(s->item, left, MSRC_TRAP);
    }
    const ItemStack *first = &gTrapItems[d->lootFirst];
    bool trophy = Life_TrapTrophy(t);
    if (full)
        snprintf(b, sizeof b, "Bag full! The rest was mailed to you");
    else if (trophy)
        snprintf(b, sizeof b, "+1 %s", gItems[d->trophy].name);
    else
        snprintf(b, sizeof b, "+%u %s%s", first->count, gItems[first->item].name, d->lootCount > 1 ? " ..." : "");
    Ui_Toast(b, full ? TC_RED : Text_RarityColor(gItems[trophy ? d->trophy : first->item].rarity));
}

// ------------------------------------------------------------------ save

void Life_Capture(u8 level[16], u32 exp[16], u32 mob[16], u32 ready[16], u16 catches[16])
{
    for (int i = 0; i < 16; i++) {
        level[i] = i < LIFE_COUNT ? gLife.level[i] : 0;
        exp[i] = i < LIFE_COUNT ? gLife.exp[i] : 0;
        mob[i] = i < TRAP_COUNT ? gMobHash[gTraps[i].species] : 0;
        ready[i] = i < TRAP_COUNT ? gLife.trapReady[i] : 0;
        catches[i] = i < TRAP_COUNT ? gLife.trapCatches[i] : 0;
    }
}

void Life_Apply(const u8 level[16], const u32 exp[16], const u32 mob[16], const u32 ready[16], const u16 catches[16])
{
    Life_Reset();
    for (int i = 0; i < LIFE_COUNT; i++) {
        if (level[i]) {                 // 0 = pre-v8 save: stays Lv 1
            gLife.level[i] = level[i] > LIFE_MAX_LEVEL ? LIFE_MAX_LEVEL : level[i];
            gLife.exp[i] = exp[i];
        }
    }
    // Jewelcrafting took the jewels from Smithing and the rings / pendants / earrings from Crafting: a save
    // from before it (its level 0, never saved) starts it at the higher of the two, once
    if (!level[LIFE_JEWELCRAFTING] && (level[LIFE_BLACKSMITHING] || level[LIFE_CRAFTING]))
        gLife.level[LIFE_JEWELCRAFTING] = gLife.level[LIFE_BLACKSMITHING] > gLife.level[LIFE_CRAFTING] ?
                                          gLife.level[LIFE_BLACKSMITHING] : gLife.level[LIFE_CRAFTING];
    for (int k = 0; k < 16; k++)
        for (int i = 0; i < TRAP_COUNT && mob[k]; i++)
            if (gMobHash[gTraps[i].species] == mob[k]) {
                gLife.trapReady[i] = ready[k];
                gLife.trapCatches[i] = catches[k];
            }
}

// ---- life skill tools ----
#include "gen/life_tools.h"
#define LT_COUNT ((int)(sizeof kLifeTools / sizeof kLifeTools[0]))
static u16 sTool[LIFE_SAVE_SKILLS];
// a tool
// equipped from the bag leaves it: worn on the hero (bit s). One picked from the Wardrobe stays there (bit clear).
// The save keeps the bits in the 16th tool row (no skill uses it): WORN_MAGIC in the top half.
static u16 sWorn;
#define WORN_MAGIC 0x57A10000u
_Static_assert(LIFE_COUNT < LIFE_SAVE_SKILLS, "the worn bits need the 16th tool row free");

static const LifeToolDef *ToolDef(u16 item)
{
    for (int i = 0; i < LT_COUNT; i++)
        if (kLifeTools[i].item == item)
            return &kLifeTools[i];
    return NULL;
}

// the `auto` knob (docs/LIFE_TOOLS.md): quick gather speed from the tool's tier, for the four skills that
// have a quick gather (quick.c Quick_Is): tier 1 x1.0, +20 % a tier, a legendary x1.6
static int ToolAuto(const LifeToolDef *d)
{
    if (d->skill != LIFE_MINING && d->skill != LIFE_LOGGING && d->skill != LIFE_HERBS && d->skill != LIFE_FISHING)
        return 100;
    int a = 100 + 20 * (d->tier - 1);
    return a > 160 ? 160 : a < 100 ? 100 : a;
}

int Life_ToolSkill(u16 item)
{
    const LifeToolDef *d = item ? ToolDef(item) : NULL;
    return d ? d->skill : -1;
}

bool Life_ToolEquipped(u16 item)
{
    int s = Life_ToolSkill(item);
    return s >= 0 && sTool[s] == item;
}

// a tool the Wardrobe keeps is still
// the hero's: it works from there as from the bag
static bool ToolWorn(u16 item)
{
    int s = Life_ToolSkill(item);
    return s >= 0 && sTool[s] == item && ((sWorn >> s) & 1);
}
static bool ToolOwned(u16 item) { return ToolWorn(item) || Inv_Count(item) || Wardrobe_Has(item); }

// put on the hero: from the bag (it leaves the bag) or the Wardrobe (it stays there). The tool worn before goes back
// to the bag; false = no room for it
static bool Wear(int s, u16 item)
{
    u16 old = sTool[s];
    bool oldWorn = old && ((sWorn >> s) & 1), fromBag = Inv_Count(item) > 0;
    if (!fromBag && !Wardrobe_Has(item))
        return false;
    if (fromBag)
        Inv_Take(item, 1);
    if (oldWorn && Inv_Add(old, 1)) {                   // no room for the old one: undo
        if (fromBag)
            Inv_Add(item, 1);
        return false;
    }
    sTool[s] = item;
    sWorn = (u16)(fromBag ? sWorn | (1u << s) : sWorn & ~(1u << s));
    return true;
}

static int ToolKnob(int skill, LifeToolKnob k)
{
    const LifeToolDef *d = NULL;
    if (skill >= 0 && skill < LIFE_SAVE_SKILLS && sTool[skill] && ToolOwned(sTool[skill]))
        d = ToolDef(sTool[skill]);
    if (!d)
        return k == LTK_HITS ? 1 : k >= LTK_TWIN ? 0 : 100;
    switch (k) {
    case LTK_BAR: return d->bar;
    case LTK_REEL: return d->reel;
    case LTK_HITS: return d->hits;
    case LTK_GLINT: return d->glint;
    case LTK_NOTCH: return d->notch;
    case LTK_ZONE: return d->zone;
    case LTK_PACE: return d->pace;
    case LTK_WINDOW: return d->window;
    case LTK_CARE: return d->care;
    case LTK_AUTO: return ToolAuto(d);
    case LTK_TWIN: return d->twin;
    case LTK_SING: return d->sing;
    case LTK_REGROW: return d->regrow;
    case LTK_LEGEND: return d->legend;
    default: return d->cut;
    }
}

// a tool's card (ui_slots.c UiCard_Tool): each knob's change from no tool, read from the same kLifeTools
// rows the minigames use. Percent, except hits (counted hits per strike).
int Life_ToolDelta(u16 item, int k)
{
    const LifeToolDef *d = item ? ToolDef(item) : NULL;
    if (!d)
        return 0;
    switch (k) {
    case LTK_BAR: return d->bar - 100;
    case LTK_REEL: return d->reel - 100;
    case LTK_HITS: return d->hits - 1;
    case LTK_GLINT: return d->glint - 100;
    case LTK_NOTCH: return d->notch - 100;
    case LTK_ZONE: return d->zone - 100;
    case LTK_PACE: return d->pace - 100;
    case LTK_WINDOW: return d->window - 100;
    case LTK_CARE: return d->care - 100;
    case LTK_AUTO: return ToolAuto(d) - 100;
    case LTK_TWIN: return d->twin;
    case LTK_SING: return d->sing;
    case LTK_REGROW: return d->regrow;
    case LTK_LEGEND: return d->legend;
    default: return d->cut - 100;
    }
}

// (fork CE) the gold line for the other nine legendaries (LTK_LEGEND)
const char *Life_ToolLegendLabel(u16 item)
{
    static const char *const kLeg[] = { "", "A broken pull still gives one herb", "1 dish in 10 comes out Inspired",
        "A forge of 80+ counts as perfect", "A brew never fails", "Sewing after dark makes one more",
        "A perfect craft makes a second piece", "Watering never drowns the roots", "Your first miss still catches",
        "Your pets' mood holds while you're away",
        "The crowd sings along: tips x2, the song's buff 30 min" };   // LEG_LARK
    int v = Life_ToolDelta(item, LTK_LEGEND);
    return v > 0 && v < (int)(sizeof kLeg / sizeof *kLeg) ? kLeg[v] : "";
}

int Life_ToolKnob(int skill, LifeToolKnob k)            // the tool in use, and the gear powers worn
{
    return ToolKnob(skill, k) * (100 + Pw_Knob(skill, k)) / 100;
}

const char *Life_ToolKnobLabel(int k)
{
    static const char *const kLabel[LTK_COUNT] = { "Reel bar", "Catch speed", "Hits per strike", "Glint time", "Aim window", "Cut depth", "Green zone", "Work speed", "Snare window", "Care EXP", "Quick gather", "Perfect reel: two fish", "Strikes show the next vein", "A felled tree regrows once a day", "" };
    return k >= 0 && k < LTK_COUNT ? kLabel[k] : "";
}

// a tool's specialty for one work kind (life.h LifeWork): +percent, capped at LW_MAX_PCT
int Life_ToolWorkDelta(u16 item, int work)
{
    const LifeToolDef *d = item && work > LW_NONE && work < LW_COUNT ? ToolDef(item) : NULL;
    if (!d)
        return 0;
    int v = (d->work1 == work ? d->pct1 : 0) + (d->work2 == work ? d->pct2 : 0);
    return v > LW_MAX_PCT ? LW_MAX_PCT : v;
}

int Life_ToolWork(int skill, int work)
{
    if (skill < 0 || skill >= LIFE_SAVE_SKILLS || !sTool[skill] || !ToolOwned(sTool[skill]))
        return 100;
    return 100 + Life_ToolWorkDelta(sTool[skill], work);
}

const char *Life_ToolWorkLabel(int work)
{
    static const char *const kWork[LW_COUNT] = { "", "Chopping", "Heat", "Stirring", "Grinding", "Pouring", "Hammering",
        "Forging", "Cutting", "Sewing", "Stretching", "Prying", "Faceting" };
    return work > LW_NONE && work < LW_COUNT ? kWork[work] : "";
}

u16 Life_ToolOn(int skill) { return skill >= 0 && skill < LIFE_SAVE_SKILLS ? sTool[skill] : 0; }

bool Life_ToolReady(int skill)
{
    if (skill < 0 || skill >= LIFE_SAVE_SKILLS)
        return false;
    if (sTool[skill] && ToolOwned(sTool[skill]))
        return true;
    int best = -1;                                  // none picked (or it left the bag): the highest tier in the bag
    for (int i = 0; i < LT_COUNT; i++)
        if (kLifeTools[i].skill == skill && ToolOwned(kLifeTools[i].item) &&
            (best < 0 || kLifeTools[i].tier > kLifeTools[best].tier))
            best = i;
    if (best < 0)
        return false;
    return Wear(skill, kLifeTools[best].item);      // put on: out of the bag
}

bool Life_ToolUse(u16 item)
{
    int s = Life_ToolSkill(item);
    if (s < 0 || !ToolOwned(item))
        return false;
    char b[48];
    if (sTool[s] == item) {
        if (((sWorn >> s) & 1) && Inv_Add(item, 1)) {   // worn: back into the bag
            Ui_Toast("Bag full", TC_RED);
            return false;
        }
        sTool[s] = 0;
        sWorn = (u16)(sWorn & ~(1u << s));
        snprintf(b, sizeof b, "%s unequipped", gItems[item].name);
    } else {
        if (!Wear(s, item)) {
            Ui_Toast("Bag full", TC_RED);
            return false;
        }
        snprintf(b, sizeof b, "%s equipped", gItems[item].name);
    }
    Ui_Toast(b, TC_GOLD);
    Save_RequestSoon();                                 // it moved between the bag and the hero
    return true;
}

void Life_ToolCapture(LifeToolSave *o)
{
    for (int s = 0; s < LIFE_SAVE_SKILLS; s++)
        o->tool[s] = sTool[s] ? gItemHash[sTool[s]] : 0;
    o->tool[LIFE_SAVE_SKILLS - 1] = WORN_MAGIC | (sWorn & 0x7FFFu);   // the worn bits
}

void Life_ToolApply(const LifeToolSave *in)
{
    Life_ToolReset();
    for (int i = 0; i < LT_COUNT; i++) {        // only tools are looked for: a hash no tool has is dropped
        int s = kLifeTools[i].skill;
        if (s < LIFE_SAVE_SKILLS - 1 && in->tool[s] && in->tool[s] == gItemHash[kLifeTools[i].item])
            sTool[s] = kLifeTools[i].item;
    }
    u32 m = in->tool[LIFE_SAVE_SKILLS - 1];
    if ((m & 0xFFFF0000u) == WORN_MAGIC) {
        sWorn = (u16)(m & 0x7FFFu);
        for (int s = 0; s < LIFE_SAVE_SKILLS - 1; s++)
            if (!sTool[s])
                sWorn = (u16)(sWorn & ~(1u << s));
        return;
    }
    for (int s = 0; s < LIFE_SAVE_SKILLS - 1; s++)    // a save from before: the tool picked was in the bag; on now
        if (sTool[s] && Inv_Count(sTool[s])) {
            Inv_Take(sTool[s], 1);
            sWorn = (u16)(sWorn | (1u << s));
        }
}

void Life_ToolReset(void)
{
    memset(sTool, 0, sizeof sTool);
    sWorn = 0;
}
