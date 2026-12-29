// Life skills: Cooking, Fishing, Alchemy, Trapping first;
// Mining / Logging / Herbs / Farming listed as "coming soon". Content lives in
// content/life.json (recipes, fish, trap targets). The minigames themselves
// run on the bottom screen (minigame.c) while the top screen keeps playing.
#pragma once
#include <nds.h>
#include "gen/assets.h"
#include "combat.h"

typedef struct {
    u8 level[LIFE_COUNT];           // 1..LIFE_MAX_LEVEL
    u32 exp[LIFE_COUNT];            // towards the next level
    u32 trapReady[TRAP_COUNT];      // time() when the target can be tracked again (0 = ready)
    u16 trapCatches[TRAP_COUNT];    // times caught (Hunter taming criteria, planned)
    u32 known[(RECIPE_COUNT + 31) / 32];   // learned recipes (bit = gRecipes index; recipe books)
    u32 made[(RECIPE_COUNT + 31) / 32];    // recipes whose output was made once (the Life page's Auto)
} LifeState;

#define LIFE_SAVE_RECIPES 128       // save v56: learned recipes, by hash
#define LIFE_SAVE_MADE 512          // save v84: outputs made once, by item hash (recipes sharing an output share it)

#define LIFE_SAVE_SKILLS 16

extern LifeState gLife;

void Life_Reset(void);
u32 Life_ExpToNext(u8 level);
const char *Life_RankName(u8 level);
bool Life_AddExp(u8 skill, u32 exp);    // true = levelled up

// Can the skill be used on the current map? (station / kit / gathering node)
// NO_NODE: this zone has none of the spots; AWAY: it has them, walk to one;
// CHASED: a mob is after you (clear the area first). Towns are always calm.
enum { LWHERE_OK, LWHERE_NO_STATION, LWHERE_NO_NODE, LWHERE_AWAY, LWHERE_CHASED, LWHERE_NOT_BUILT,
       LWHERE_NO_TOOL };   // no tool for the skill in the bag (gLifeSkills[].tool names it)
u8 Life_Where(u8 skill);
bool Life_UsingKit(u8 skill);           // usable here only because of the kit in the bag

// Recipes
bool Life_RecipeAllowed(u16 recipe);    // class-locked recipes (e.g. Tinkerer salvage)
bool Life_RecipeKnown(u16 recipe);      // known by level, or learned from its recipe book
bool Life_LearnRecipe(u16 recipe);      // false = known already
bool Life_UseRecipeBook(u16 item);      // the bag's Use: learns it (toast), takes the book
int Life_RecipeCmp(u16 a, u16 b);       // list order: level, then learned ones after the basics, then name
u32 Life_RecipeBatches(u16 recipe);     // how many times the bag can pay for it (0 for a bag already sewn)
bool Life_RecipePay(u16 recipe);        // takes one batch of ingredients

// Fishing / mining: weighted pick from this zone's pool (region, level; dedicated
// zones favour hard finds). -1 = none
int Life_PickGather(u8 skill);
bool Life_GatherHere(u16 g);            // in this zone's pool (any level)

// Trapping
bool Life_TrapHere(u8 trap);            // tracks live in this region
u32 Life_TrapWait(u8 trap);             // seconds until it can be tracked again
bool Life_TrapBaitOk(u8 trap);
void Life_TrapPayBait(u8 trap);
void Life_TrapWaitStart(u8 trap);       // starts the cooldown
void Life_TrapCaught(u8 trap);          // ... and counts the catch
void Life_GiveTrapLoot(u8 trap);        // loot straight into the bag (+ toast)
bool Life_TrapTrophy(u8 trap);          // rolls the creature's trophy into the bag (true = got it)

// Food / tonic buffs (items.json use.buff): two at a time; a new one replaces the one with the same stat,
// else the one closer to running out. Not saved (like skill buffs).
#define LIFE_BUFFS 2
typedef struct { u16 item; u32 ticks, total; } LifeBuff;
extern LifeBuff gLifeBuff[LIFE_BUFFS];
void Life_StartBuff(u16 item);
void Life_StartBuffFor(u16 item, u32 secs);   // the same, for secs (0 = the item's own)
void Life_BuffTick(void);               // once a frame
void Life_AddBuffMods(StatBlock *s);    // Player_RecalcStats
void Life_ClearBuffs(void);

// Save v56: learned recipes as hashes (0 = none)
void Life_CaptureKnown(u32 out[LIFE_SAVE_RECIPES]);
void Life_ApplyKnown(const u32 in[LIFE_SAVE_RECIPES]);
// a crafted output, by item
bool Life_RecipeMade(u16 recipe);
void Life_MarkMade(u16 recipe);         // and every recipe with the same output
void Life_CaptureMade(u32 out[LIFE_SAVE_MADE]);
void Life_ApplyMade(const u32 in[LIFE_SAVE_MADE]);

// Save v8
void Life_Capture(u8 level[16], u32 exp[16], u32 mob[16], u32 ready[16], u16 catches[16]);
void Life_Apply(const u8 level[16], const u32 exp[16], const u32 mob[16], const u32 ready[16], const u16 catches[16]);

// Life skill tools (docs/LIFE_TOOLS.md): one tool per skill, picked by
// using it from the Bag. The tool stays in the Bag; the slot remembers which (selling or dropping it unequips).
// Save v83: LifeToolSave. Knobs are percent (100 = no change) except hits (counted hits per strike, 1 = base).
// ZONE = the green zone's width (herbs' pull band, the heat / stir greens); PACE = progress per
// frame in the green (heat, stir). Both percent.
// SING = legendary pick: a mining gather shows the nearest other vein on the minimap for 60 s (node.c);
// REGROW = legendary axe: once a day a timber spot about to be spent grows back instead (node.c). 1 = on.
// TWIN = legendary rod: a perfect reel lands a second fish (1 = on, 0 = off).
// WINDOW = the snare's tap window (trapping); CARE = Animal Training EXP from care (petcare.c). Percent.
typedef enum { LTK_BAR, LTK_REEL, LTK_HITS, LTK_GLINT, LTK_NOTCH, LTK_CUT, LTK_ZONE, LTK_PACE, LTK_WINDOW, LTK_CARE, LTK_AUTO, LTK_TWIN, LTK_SING, LTK_REGROW, LTK_LEGEND, LTK_COUNT } LifeToolKnob;
// work kinds: one per
// crafting step game and tailoring's own games. A tool has up to two specialties (work1 / work2, pct1 / pct2 = +percent)
// on top of its zone / pace knobs; each game reads its own (docs/LIFE_TOOLS.md "Specialties").
typedef enum { LW_NONE, LW_CHOP, LW_HEAT, LW_STIR, LW_GRIND, LW_POUR, LW_HAMMER, LW_FORGE, LW_CUT, LW_SEW, LW_STRETCH,
               LW_PRY, LW_FACET, LW_COUNT } LifeWork;
#define LW_MAX_PCT 50                            // a specialty never gives more than +50% (nothing gets automatic)
typedef struct { u16 item; u8 skill, tier; u16 bar, reel, hits, glint, notch, cut, zone, pace, window, care, twin, sing, regrow, legend;
                 u8 work1, pct1, work2, pct2; } LifeToolDef;
// (fork CE) the other legendaries' qualities: Life_ToolKnob(skill, LTK_LEGEND) == one of these, 0 = none
enum { LEG_THORNLESS = 1, LEG_HEARTH, LEG_STARFALL, LEG_WEEPING, LEG_MOONTHREAD, LEG_WRENCH, LEG_CRESCENT, LEG_GHOSTWIRE, LEG_CROOK,
       LEG_LARK };   // LARK: the Lark's Lyre: double tips, a song's buff for 30 minutes, the crowd twice the size
const char *Life_ToolLegendLabel(u16 item);
typedef struct { u32 tool[LIFE_SAVE_SKILLS]; } LifeToolSave;     // 64 B: item hashes (gItemHash), 0 = none
int Life_ToolKnob(int skill, LifeToolKnob k);     // the equipped tool's value, or the no-tool value
int Life_ToolDelta(u16 item, int k);             // a knob's change from no tool (percent; hits: +hits)
const char *Life_ToolKnobLabel(int k);           // "Reel bar"
int Life_ToolWork(int skill, int work);          // 100 + the equipped tool's bonus for that work kind (else 100)
int Life_ToolWorkDelta(u16 item, int work);      // a tool's bonus for a work kind (percent, 0 = none)
const char *Life_ToolWorkLabel(int work);        // "Sewing"
u16 Life_ToolOn(int skill);                      // the tool picked for a skill, or 0
// the skill has a tool:
// the one picked if it's in the bag, else the best one in the bag, picked now. False = none in the bag.
bool Life_ToolReady(int skill);
int Life_ToolSkill(u16 item);                     // the skill a tool is for, or -1 (not a tool)
bool Life_ToolUse(u16 item);                      // from the Bag: equip it (or unequip it if it's on)
bool Life_ToolEquipped(u16 item);
void Life_ToolCapture(LifeToolSave *o);
void Life_ToolApply(const LifeToolSave *in);
void Life_ToolReset(void);
