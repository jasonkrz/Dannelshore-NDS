// Life-skill minigames on the bottom screen. The top screen
// keeps running (auto-hunt included) while you play.
//
// A session is a short list of games played in a row:
//   Recipe skills:     the recipe's steps (chop, heat, stir, grind, pour, hammer, forge, stitch, pry)
//   Fishing:           cast (wait for the bite), reel (keep the fish in the bar)
//   Mining:            strike the glowing cracks before they fade
//   Logging:           tap when the arrow is on the trunk's glowing notch (8 swings)
//   Herbs:             press a plant, drag up slowly (too fast snaps the root)
//   Farming:           water a growing plot (hold to pour, keep the soil in the green)
//   Trapping:          track (follow the trail quietly), snare (spring the trap)
// Each game returns a 0..100 score; the session turns that into items + life EXP.
#pragma once
#include "data_types.h"
#include "ui_common.h"

extern const UiPageDef gPageMinigame;

void Mg_StartRecipe(u16 recipe);    // ingredients are paid when the session starts
// n batches for one play:
// all n paid up front, the one score makes every batch (items, failures, EXP x n; gear rolls each piece)
void Mg_StartRecipeN(u16 recipe, u16 n);
int Mg_RecipeBand(u16 recipe);      // 2 above the craft's level, 1 near it, 0 mastered (10+ over)
u8 Mg_RecipeDifficulty(u16 recipe); // the minigames' 1..5 for this recipe
bool Mg_RecipeRoom(u16 recipe);     // a free slot for what it makes (gear)
u16 Mg_RecipeMax(u16 recipe);       // batches Make all would do: what the bag pays for, gear capped by free Equip slots
void Mg_StartFish(void);
void Mg_StartMine(void);
void Mg_StartGather(u8 skill);      // mining / logging / herbs at the spot you stand on
void Mg_StartWater(int spot, int plot);   // farming: water a growing plot
void Mg_StartTrap(u8 trap);         // bait is paid when the session starts
// Lockpicking: pick a Locked Coffer (mysterybox.h; the level and the key were checked). 40+ opens it
// (Coffer_Open: spent, its prize on the reveal card); less leaves it in the bag.
void Mg_StartLock(u16 coffer);
void Mg_StartPunch(void);           // the carnival's Punch King (eventgame.c; the punch is counted there)
void Mg_TestOpen(const char *name); // test mode mg=<a Guide name> (testmode.h)
void Mg_StartClaw(void);            // the launch event's UFO Catcher: takes a UFO Token (none: a toast), then the claw
bool Mg_EventGame(void);           // the Punch King / UFO Catcher screen is up (music.c: the midway's track)
bool Mg_NavKeys(void);              // the claw is up: the D-pad / A / B drive the page in manual play too (main.c)
void Mg_SceneShow(int scene);       // a minigame backdrop (MGSCENE_*) on sub BG3 from y MG_SCENE_Y, for any page
void Mg_SceneHide(void);            // ... and back to the parchment
void Mg_NavyStrips(int bottomRow);  // the title rows and rows bottomRow..23 in the header's navy, light ink

// ---- for the game modules
typedef struct {
    // hint = how to play:
    // shown on a card the first time you meet the game, then kept in the Journal's Guide tab.
    // Play shows only the title (+ variant name) and the game's own short status flashes (Mg_Flash).
    const char *title, *hint;
    void (*begin)(void);
    int (*update)(const UiTouch *t);    // -1 = still playing, else score 0..100
    // Variants: a twist on the
    // same action, rolled each time the game starts (never the same one twice in a row). Variant 0
    // is the plain game; the others' names show in the title, their hints (how the twist plays) on
    // the card the first time each one comes up. varCount 0 = none.
    u8 varCount;
    const char *const *varNames;
    const char *const *varHints;
    // buttons in the crafting games (minigame.c KeyTouch): fills in the stylus the pressed keys stand for.
    // NULL = A is the stylus (Chop, Hammer, Heat, Forge, Pour, Stitch, Facet). The stylus takes over at once.
    void (*keys)(UiTouch *v, u16 held, u16 down);
} MgGame;
extern u8 gMgVariant;               // the running game's variant (0 = plain)

// The Journal's Guide tab lists every minigame met (and each twist met): name, where it's played, how-to.
// bit = its seen flag in gMgSeen (guide.h); variant v is bit + v, or vbit + v - 1 when vbit is set (games whose
// twists came later: their bits are appended after the last one in use). Append only: the bits are saved.
typedef struct { const MgGame *game; const char *name, *where; u8 bit, vbit; } MgGuide;
// the best score per game (index = its gMgGuide row; 0 = none yet) and the perfect crafts in a row, saved (v94)
#define MG_BEST_MAX 36
void Mg_SaveOut(u8 best[MG_BEST_MAX], u16 *streak);
void Mg_LoadIn(const u8 best[MG_BEST_MAX], u16 streak);   // zeroes: an older save, a new hero
extern const MgGuide gMgGuide[];
extern const int gMgGuideCount;
static inline int Mg_GuideBit(const MgGuide *m, int v) { return !v ? m->bit : m->vbit ? m->vbit + v - 1 : m->bit + v; }

extern const MgGame gMgChop, gMgHeat, gMgStir, gMgGrind, gMgPour, gMgHammer, gMgForge, gMgStitch, gMgPry;
extern const MgGame gMgCast, gMgReel, gMgTrack, gMgSnare, gMgMine, gMgLog, gMgHerb, gMgWater;
extern const MgGame gMgCut, gMgSew, gMgStretch;   // tailoring's own (mg_tailor.c)
extern const MgGame gMgPins;      // Lockpicking's Pins (mg_lock.c)
extern const MgGame gMgTumbler;   //  and the lock seen from the front: find the angle, turn the wrench
extern const MgGame gMgFacet;     // Jewelcrafting's Facet (mg_jewel.c)
extern u8 gMgJewelRgb[3];         // ... the stone's colour (0-255), set before it begins
// Mining's Excavate / Fracture (mg_mine2.c) and Logging's Fell / Limb and Buck (mg_log2.c): each gather
// rolls its game among these and the classic one (never the same twice in a row)
extern const MgGame gMgExcavate, gMgFracture, gMgFell, gMgLimb;
const MgGame *Mg_MinePick(void);
const MgGame *Mg_LogPick(void);
extern const MgGame gMgBusk;      // Performance's Busk (mg_perform.c)
extern int gMgSong;               // ... the song (gen/songs.h), set before it begins
int Perform_SongCount(void);       // the songs (mg_perform.c, gen/songs.h)
const char *Perform_SongName(int i);
int Perform_SongLv(int i);
u16 Perform_SongBuff(int i);      // its Inspired buff item
int Perform_SongBpm(int i);
int Perform_SongNotes(int i);
int Perform_SongBand(int i);              // 0 the folk backing, 1 the band, 2 sung with the band
const char *Perform_StyleName(u16 instrument);   // its style: Strum / Breath / Beat / Bow
void Mg_StartPerform(int song);
extern u32 gSongsKnown;            // songs learned from sheet music (bit = song; save.h songsKnown)
void Perform_Reset(void);         // a new hero: the first song only
bool Perform_SongKnown(int i);
u16 Perform_SongSheet(int i);     // its sheet music (ITEM_NONE: the first song)
int Perform_SheetSong(u16 item);  // the song a sheet teaches, -1 = not a sheet
bool Perform_LearnSheet(u16 item);   // play a song (Life_Where checked: a town or the Croft, an instrument)
extern int gMgLockPins;           // ... pins in this lock (3..5) and the set band's half-height in px, set before it begins
extern int gMgLockBand;
extern bool gMgCloth;             // ... the recipe works cloth (a linen hide), else leather
extern int gMgHerbPulled;         // herbs: plants pulled whole this run
extern const MgGame gMgPunch;      // event minigame (mg_punch.c)
extern int gMgPunchReading;       // its machine reading, 0-999
extern const MgGame gMgClaw;       // the launch event's claw machine (mg_claw.c)
extern const MgGame gMgDarts, gMgRings;   // the Carnival's midway booths (mg_midway.c)
extern int gMgMidwayReading;      // ... the throws' total, 0-999
void Mg_StartMidway(int game);     // 0 = Dart Toss, 1 = Ring Toss: the ticket was taken by EventGame_StartMidway
bool Mg_ClawUndropped(void);       // (beta B5) aiming: the claw hasn't gone down this try
void Mg_ClawLeave(void);           // the result card's sprites off (Quit)
extern int gMgClawCapsule;        // the capsule colour it won (gClawCapsules index), -1 = none
extern u16 gMgClawPrize, gMgClawPrizeN;   // ... its prize (paid by mg_claw.c)

extern u16 gMgItem;         // item shown by the game (main ingredient / fish)
extern u8 gMgDifficulty;    // 1..5
extern MobId gMgSpecies;    // trapping: the creature
extern u8 gMgTrackType;     // trapping: its prints (frame of UISPR_PRINT_*, life.json trap "track")
extern bool gMgTame;        // trapping: the creature is ready to tame (snare shows the tame trap)
extern u8 gMgSkill;         // recipe skill (props: pot for cooking / alchemy)

#define MG_OAM_FIRST 1      // sub OAM ids the games use for props (the coin range; no coins fly here)
#define MG_OAM_LAST  8
#define MG_OAM_X_FIRST 88  // extra prop sprites for games that need many (Track's leaf piles): the bag wells'
#define MG_OAM_X_LAST 119  // neighbours, free while a minigame page is up
extern int gMgGather;       // fishing / mining: gGather index once something bites / is found (-1 before)
extern bool gMgTwin;         // (fork CC) the legendary rod landed a second fish on a perfect reel
extern const char *gMgNote; // a game can leave a one-line note for the result screen

// The title row (y 40..55: item icon, title + variant, Ready / Go / grade, Quit) is all that sits above the
// game since the hint line went to the Guide: the scene shows from y 56, and taps count from
// MG_AREA_Y (just under the Quit button).
#define MG_TITLE_Y 40       // the title row: prop sprites are hidden here (window 1, set as each game starts)
#define MG_SCENE_Y 56
#define MG_AREA_Y 60
// A short status line a game sets itself ("Too early: it swam off", "Now! Tap!"): a toast-like chip at the
// top of the play area that fades after ~1.5 s (or is replaced by the next one). Feedback, not instructions.
#define MG_FLASH_Y 58
void Mg_Flash(const char *msg, u8 color);
void Mg_Grade(int s);               // a graded tap's flash: Perfect (gold, chime) / Great / Good / Poor / Miss
void Mg_Bar(int x, int y, int w, int h, int pct, u8 color);
u8 Mg_Angle(int dx, int dy);        // binary angle 0..255 (0 = +x, 64 = +y)
void Mg_Sparkle(int x, int y, int size, u8 c);   // a four-point glint on the text layer (size 0 erases)
// flecks thrown from an impact (text layer: splashes, crushed bits, sparks), 4 text colours to pick from;
// reset with the area they live in when a game begins, tick every frame (true = some still flying)
void Mg_ChipsReset(int x0, int x1, int y1);
void Mg_Glint(int x, int y, int size);       // a light glint over a scene (size 0 erases)
void Mg_Chips(int x, int y, int n, bool bothWays, const u8 cols[4]);
bool Mg_ChipsTick(void);
// a game whose text-layer art changes every frame: Undraw at the frame's start, its drawing, then Tick last
// (a fleck puts back the pixels it covered: taken off after new art went down, it would paste old art over it)
void Mg_ChipsUndraw(void);
