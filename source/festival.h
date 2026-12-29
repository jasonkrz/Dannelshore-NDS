// Festivals.
//
// A festival is a dated event in content/events.json with a "festival" object (packed by tools/pack_tables.py into
// gFestivals). Every festival shares one spine (WoW holidays / Flyff / RO seasonal events):
//  - the Festival Herald in the six hub towns (npcs.json "opens": "herald", one look per festival, placed with the
//    event's gate): the event's page (ui_herald.c): today's tasks, the community meter, the token shop, the capsule;
//  - a token (an item) paid by tasks and spent at the Herald's stall (shops.json "currency": <token>, zone "*");
//  - festival monsters: while it runs, a share of field respawns are the festival's own monsters (Pie vs Cake: the
//    side you joined; Mob.festHome keeps the spawn's own species for the next respawn);
//  - a boss of the day: one festival boss up in one of its zones, a new zone each day, fought like a world boss;
//  - a capsule (WoW's holiday bags / Maple's gachapon): tokens for a weighted prize, the top prize guaranteed at the
//    pity count.
// ... and each mixes its own signature mechanics from these task kinds (several a day, each paid once a day):
//  - KILLS    defeat N festival monsters;
//  - BOSS     defeat the boss of the day;
//  - OBJECTS  festival objects in the world (npcs.json "opens": "festobj", placed with the event's gate). The
//             festival's object mode says what a touch does:
//               COLLECT  find N different ones today (Sowing Fair's egg caches, the Anniversary stamp card);
//               RELAY    carry a flame: each touch starts a countdown, touching another before it runs out chains it;
//                        a chain of N (Midsummer's bonfires, WoW's torch-tossing / flame-carry);
//               TRICK    knock on N doors: a treat (tokens) or a trick (a token snatched, a monster costume, a
//                        pumpkin-gang ambush toast) (Mischief Night, Bully's Halloween trick-or-treat);
//               OFFER    spend one cost item at it (Night of Veils: a lamp at each shrine for the dead);
//  - HANDIN   bring N of today's wanted item to the Herald (a different one each day: the Harvest Fair's contest);
//  - RUSH     the Gauntlet (Uriyarus' Carnival, Maple's Monster Park): armed at the Herald, it starts in the next
//             hunting field you enter: RUSH_SECS of nothing but carnival monsters respawning fast; score by kills,
//             today's tier N or better;
//  - GAME     a minigame reading of N or better (the Punch King);
//  - SIDE     Pie vs Cake: N kills of your side's monsters (each also counts on the bake-off's board);
//  - CROW     the Harvest Fair's scarecrow contest: dress a scarecrow in up to CROW_PIECES of your Etc drops; the
//             judge has a taste each day (Spooky / Sturdy / Pretty / Silly), and the score (0-100) is N or better;
//  - CROP     the Sowing Fair's prize crop, grown at the Herald's fair allotment over the festival: watered today
//             (the daily task); fed monster drops for quality; ripe after CROP_DAYS watered days, then shown once
//             against the village's entries for a rosette.
// A community meter (WoW's Midsummer bonfires / Brewfest kegs; Flyff's town-wide events) fills on its own over the
// festival (simulated town, seeded by the year) plus yours (tasks, kills, hand-ins); each tier it passes turns on a
// festival-wide perk (stat mods) and mails you a gift once.
//
// Saved in SaveData v68 (FestivalSave). Everything daily resets on the DS-clock day; a new festival window resets
// the window's counters (pity, meter share, gifts).
#pragma once
#include <nds.h>
#include "combat.h"
#include "mob.h"

enum FestTaskKind { FTASK_KILLS, FTASK_BOSS, FTASK_OBJECTS, FTASK_HANDIN, FTASK_RUSH, FTASK_GAME, FTASK_SIDE,
                    FTASK_CROW, FTASK_CROP, FTASK_PRANK, FTASK_TIDE, FTASK_SONG, FTASK_KIND_COUNT };
// PRANK: the Mischief List. TIDE (Pie vs Cake's second daily, plan 3.1): N more of your side's
// bakes past the first SIDE task's count, paid only while your side is behind on the board.
// what a festival's own-mechanic feat counts, lifetime (FestLifeSave.sig; = pack_tables.py FEST_SIG):
// OBJECTS a new find / door / stamp; RELAY the longest chain; RUSH the best Gauntlet; CROW the best scarecrow; CROP the
// best rosette (1st = 4 .. 3rd = 2, no place = 1); SIDE your side's bakes; LETTERS letters from the dead received.
enum FestSig { FSIG_NONE, FSIG_OBJECTS, FSIG_RELAY, FSIG_RUSH, FSIG_CROW, FSIG_CROP, FSIG_SIDE, FSIG_LETTERS };
enum FestObjMode { FOBJ_NONE, FOBJ_COLLECT, FOBJ_RELAY, FOBJ_TRICK, FOBJ_OFFER };
enum FestMeterHow { FMETER_NONE, FMETER_KILLS, FMETER_TOKENS, FMETER_HANDIN, FMETER_OBJECTS };

#define FEST_TASKS     4        // tasks a festival may list
#define FEST_TIERS     4        // community meter tiers
#define FEST_RUSH_TIERS 3
#define RUSH_SECS      90       // the Gauntlet's length
#define RUSH_ARM_SECS  600      // armed at the Herald: start it in a field within this long

// capsule pool (item = key hash). year: the festival year
// (the year its window opened) the prize belongs to, 0 = every year: last year's top prizes are gone
typedef struct { u32 item; u16 n, w; bool top; u16 year; } FestPrize;
typedef struct { u32 at; const StatMod *mods; u8 modCount; u32 gift; u16 giftN; const char *perk; } FestTier;
// a wrapped gift's recipient: their name, what they'd like (hash), the keepsake that comes back, the letter
typedef struct { const char *name; u32 want, keep; u16 keepN; const char *subject, *body;
                 const char *thenName, *thenSubject, *thenBody; u8 thenFlag; } FestGift;   // once this story flag is
                                                    // set someone else answers (the King has fled); thenName NULL none
#define FEST_GIFT_THEN 0x80     // a MAIL_GIFT's param: it was sent after that
bool Festival_GiftThen(const FestGift *g);
#define GIFT_RIBBONS 3          // tokens a wrapping
#define FEST_GIFTS   16
typedef struct {
    u8 kind;                    // FestTaskKind
    u16 n;                      // the goal (kills, objects, hand-ins, rush tier, minigame reading)
    u16 pay;                    // tokens when it is claimed
    u8 pickCount;               // HANDIN: one of these item hashes is wanted each day
    const u32 *pick;
    const char *text;           // "Light 5 bonfires in a row"
} FestTask;

typedef struct {
    u8 event;                   // gEvents index
    u32 token;                  // its token (item key hash)
    u32 shop;                   // its stall (shops.json key hash)
    const char *blurb;          // the Herald's line about it
    u8 mobCount;                // festival monsters (MobSpecies hashes)
    const u32 *mobs;
    u8 sideSplit;               // Pie vs Cake: mobs[0 .. sideSplit) are Pie's, the rest Cake's (0 = no sides)
    u8 mobPct;                  // % of field respawns a festival monster stands in for
    u32 boss;                   // boss of the day (MobSpecies hash, 0 = none)
    const char *bossName;
    u8 bossZoneCount;           // the zones (LevelInfo.zone) it turns up in: one a day
    const u16 *bossZones;
    u8 taskCount;
    const FestTask *tasks;
    const char *meterName;      // NULL = no community meter
    u16 meterPerHour;           // the town's share an hour (x 0.75 .. 1.25, the day's swing)
    u8 meterHow;                // FestMeterHow: what of yours fills it
    u8 meterMult;               // each of yours counts this many
    u8 tierCount;
    const FestTier *tiers;
    u16 capCost, capPity;       // capsule: tokens a pull; the top prize at the latest on this pull (0 = no pity)
    u8 capCount;
    const FestPrize *cap;
    u8 rushTier[FEST_RUSH_TIERS];   // Gauntlet kills for tier 1 / 2 / 3 (0 = no Gauntlet)
    u8 rushPay[FEST_RUSH_TIERS];    // tokens for reaching each tier (once a day, the best run)
    u8 objMode;                 // FestObjMode
    u32 objCost;                // OFFER: the item spent (hash)
    u8 objPay;                  // tokens a touch (a treat)
    u8 relaySecs;               // RELAY: seconds to reach the next one
    const char *objVerb;        // "Lit", "Found", "Knocked", "Offered"
    bool throwback;             // (the Anniversary) the boss of the day rotates through every festival's
                                // boss: its own, then each other festival's, a day each
    u8 letterCount;             // (Night of Veils) letters from the dead: the first touch of each object
    const char *const *letters; // in a window mails the next one (from, subject, body; x letterCount)
    u8 sig;                     // FestSig: what its own-mechanic feat counts
    u8 giftCount;               // (Frostfall, plan 3.2) wrap a gift for a named townsperson: GIFT_RIBBONS
    const FestGift *gifts;      // tokens + the one thing they'd like; a thank-you letter comes back with a keepsake
    // (the Anniversary, plan 2.8) the stamp card: a stamp for each day you claim a task, cardN boxes; at
    // cardAt[k] stamps cardItem[k] x cardItemN[k] comes by mail. dayOne: mailed the first time you're on in the window
    u8 cardN, cardAt[2];
    u32 cardItem[2];
    u8 cardItemN[2];
    u32 dayOne[2];
    u8 dayOneN[2];
    bool fires;                 // (Midsummer, plan 2.3) the bonfire map: which of its objects you lit
} FestivalDef;

// (plan 2.2 / 2.3) between festivals: the Festival Mark. The Herald trades any festival's leftover tokens
// for Marks (rate : 1), sells past festivals' cosmetics and mounts for them, and runs an off-season capsule.
typedef struct {
    u32 token;                  // the Mark (item hash)
    u8 rate;                    // festival tokens a Mark
    u32 shop;                   // the Mark stall (shops.json hash)
    u16 capCost, capPity;
    u8 capCount;
    const FestPrize *cap;
} FestOffDef;
extern const FestOffDef gFestOff;

// (plan 2.7) lifetime counts per festival for its feats (save v72): daily tasks claimed, bosses of the day
// beaten, its own mechanic (FestSig)
#define FEST_LIFE 16
typedef struct {
    u16 tasks[FEST_LIFE];
    u16 sig[FEST_LIFE];
    u8 boss[FEST_LIFE];
    u16 offPity;                // off-season capsule pulls since its top prize
    u16 giftsEver;              // bit k: you have sent Frostfall's gifts[k] a gift (any year)
} FestLifeSave;                 // 84 B
extern FestLifeSave gFestLife;

typedef struct {
    u32 window;                 // the festival window these count for (its start, DS-clock seconds; 0 = none)
    u8 fest;                    // gFestivals index + 1
    u8 tasksDone;               // bit k: today's task k was paid
    u8 dayFlags;                // FDAY_*
    u8 relayBest;               // today's longest flame relay
    u32 day;                    // the DS-clock day the daily counts are for
    u16 kills;                  // festival monsters today
    u16 rushBest;               // today's best Gauntlet (kills)
    u32 objBits;                // festival objects touched today (a bit per placement)
    u32 contrib;                // your share of the community meter, this window
    u16 capPity;                // capsule pulls since the top prize
    u8 tiersGifted;             // bit k: tier k's gift was mailed
    u8 handin;                  // today's hand-ins
    u16 pulls;                  // capsules opened this window
    u16 earned;                 // tokens from tasks this window
    u16 sideKills;              // today's kills of your side's monsters (Pie vs Cake)
    u8 rushPaid;                // today's Gauntlet tiers paid (bit k)
    u8 gameBest;                // today's best minigame reading / 4 (GAME)
    u8 crowBest;                // today's best scarecrow (score)
    u8 _r8;
    u16 letters;                // objects (a bit each, by rank) that mailed a letter this window
    u8 cropDays, cropQual;      // the prize crop: days watered, quality (0-100) ...
    u8 cropFed, cropShown;      // ... drops fed today; its rosette once shown (1st..3rd = 1..3, 4 = no place)
    u8 pranks;                  // today's Mischief List: bit k = its k-th townsperson egged
    u8 eggLast;                 // the last NPC egged (gNpcs index + 1): the Hooligan feat counts a new face
    u8 eggStreak;               // eggs in this town inside a minute (3: the watch walks you out)
    u8 eggTown;                 // ... the town (level index & 0xFF)
    u32 eggAt;                  // ... the last one (DS-clock seconds)
    u16 gifts;                  // bit k: a gift went to gifts[k] this window
    u16 fires;                  // bit k: the k-th of its objects was lit this window (fires)
    u32 stamps;                 // bit d: a stamp on the card for window day d (card)
    u8 cardPaid;                // ... bit k: the cardAt[k] prize was mailed
    u8 dayOneSent;              // ... the day-one gift was mailed
    u16 _r16;
} FestivalSave;                 // 64 B
enum { FDAY_BOSS = 1, FDAY_WATER = 2 };     // the boss of the day fell to you; the prize crop was watered
#define FDAY_SONGS_SHIFT 2                  // bits 2..4: today's songs played well for the fair (FTASK_SONG)
#define FDAY_SONGS_MASK  0x1C

extern FestivalSave gFest;
extern const FestivalDef gFestivals[];

int Festival_Current(void);             // gFestivals index running now, -1 none
int Festival_Next(u32 *secs);           // the next to start: gFestivals index, *secs until it does (-1 none)
const FestivalDef *Festival_Def(void);  // the running one's def, NULL none
u16 Festival_Token(void);               // the running one's token item (ITEM_NONE none)
void Festival_Tick(void);               // once a second (Events_Tick): windows, days, meter gifts, the Gauntlet clock
void Festival_OnMapChange(void);        // (mob.c Boss_OnMapChange) loads its monsters' art here, the boss, the Gauntlet
void Festival_Update(void);             // once a frame (mob.c Boss_Update)
void Festival_Respawn(Mob *m);          // (mob.c Respawn) maybe a festival monster stands in for this spawn
void Festival_OnKill(const Mob *m);     // (mob.c Kill)
void Festival_OnSong(int score);       // (minigame.c Busk) a song for the fair: 60+ counts toward FTASK_SONG
const char *Festival_BossName(void);    // the boss of the day's name (Mob_Name), NULL none
void Festival_AddMods(StatBlock *s);    // the meter tiers' perks (Player_RecalcStats, via Events_AddMods)
void Festival_GameReading(int game, int reading);   // (eventgame.c) a minigame result for GAME tasks
void Festival_TouchObject(int npc, int place);      // a festival object (npc.c, "opens": "festobj")

// ---- the Herald's page (ui_herald.c)
int Festival_TaskProgress(int k, int *goal);        // today's progress on task k (goal in *goal)
bool Festival_TaskDone(int k);                      // paid today
bool Festival_TaskReady(int k);
u16 Festival_TaskWant(int k);                       // HANDIN: today's wanted item (ITEM_NONE)
int Festival_Claim(int k);                          // pays task k (HANDIN: takes the items); tokens paid, 0 = not ready
u16 Festival_BossZone(void);                        // today's boss zone (LevelInfo.zone), 0 none
u32 Festival_Meter(int *tier);                      // the meter now (town + yours); *tier = tiers passed
u32 Festival_SecsLeft(void);
int Festival_Pull(u16 *item, u16 *n, bool *top);    // a capsule: 1 = pulled, 0 = short of tokens, -1 = bag full
bool Festival_ArmRush(void);                        // the Gauntlet: armed for the next field
bool Festival_RushArmed(void);
bool Festival_RushOn(int *secsLeft, int *score);
int Festival_RushTierOf(int score);                 // 0 .. FEST_RUSH_TIERS
int Festival_RelayNow(int *secsLeft);               // the flame you are carrying: chain length (0 none)
const char *Festival_DebugText(void);
// between festivals (gFestOff)
u16 Festival_MarkItem(void);                        // the Festival Mark (ITEM_NONE if missing)
int Festival_Exchange(int *tokensUsed);             // every festival token held, rate : 1: Marks made (0 = none)
int Festival_OffPull(u16 *item, u16 *n, bool *top); // as Festival_Pull, paid in Marks
bool Festival_OffStall(void);                       // the Mark stall exists (Shop_ById)
bool Festival_TideBehind(void);                     // Pie vs Cake: your side trails on the board (TIDE pays)
// Frostfall's gifts: 1 = wrapped and sent (GIFT_RIBBONS tokens + one want item taken; the letter is in
// the mail), 0 = short of the ribbons or the item, -1 = already sent them one this festival
int Festival_GiftCount(void);
// the stamp card (the Anniversary) and the bonfire map (Midsummer)
int Festival_CardStamps(void);          // stamps so far (0 when the festival has no card)
bool Festival_CardStamped(int day);     // window day d
int Festival_CardToday(void);           // today's window day
typedef struct { u16 level; u8 lit; } FestFire;
int Festival_Fires(FestFire *out, int max);   // the festival's objects in level order (0 when it has no fires)
int Festival_FiresLit(u8 regionId, int *total);   // lit this window in that region (0 = any)
int Festival_SendGift(int k);
bool Festival_GiftSent(int k);
// Mischief Night's costumes (items.json use.use->costume): drawn as a festival monster for a while; in costume
// a trick-or-treat door always treats, and treats double. False = can't now (none loaded here / no festival).
bool Festival_PutOnCostume(MobId species, u16 secs);
MobId Festival_Costume(void);           // the costume worn now, MOB_NONE none
// the scarecrow contest (FTASK_CROW; the Herald's builder, ui_herald.c)
#define CROW_PIECES 5
enum { CROW_SPOOKY, CROW_STURDY, CROW_PRETTY, CROW_SILLY, CROW_STYLES };
extern const char *const gCrowStyle[CROW_STYLES];
bool Festival_HasCrow(void);                        // the running festival holds a contest
bool Festival_CrowPiece(u16 item);                  // an Etc drop that can go on a scarecrow
int Festival_CrowStyleOf(u16 item);
int Festival_CrowTaste(void);                       // today's judge's taste
int Festival_CrowScore(const u16 *items, int n);    // 0..100
int Festival_CrowEnter(const u16 *items, int n);    // takes one of each, records the score; -1 = can't
// the prize crop (FTASK_CROP)
#define CROP_DAYS 7
#define CROP_FEED 3                                 // drops a day
bool Festival_HasCrop(void);
const char *Festival_CropName(void);                // this year's: "Fair Marrow" ...
bool Festival_CropWater(void);                      // false = already today
int Festival_CropFeed(u16 item);                    // quality gained, 0 = can't (not a drop / fed enough today)
int Festival_CropShow(int *rival);                  // ripe: judged, 1..3 a rosette, 4 none, 0 = not ripe / shown;
                                                    // *rival = the winning villager's score

// Mischief Night's eggs and the Mischief List
bool Festival_ThrowEgg(void);           // a Rotten Egg at the townsperson in reach: true = it was thrown (used up)
// today's k-th (0..2) on the Mischief List: a gNpcs index (egg them), PRANK_BOARD (swap a bulletin board's notices),
// PRANK_BELL (ring the Pantheon Bell after dark), -1 none. Slots 0 and 1 are always townsfolk.
#define PRANK_BOARD (-2)
#define PRANK_BELL  (-3)
int Festival_PrankNpc(int k);
bool Festival_BoardSwapOn(void);        // Mischief Night: the board's Swap pill shows (ui_talk.c)
void Festival_SwapNotices(void);        // the pill: the Mischief List's board prank
void Festival_RingBell(void);           // the Pantheon Bell (npc.c, opens "bell")
void Festival_PrankText(char *out, int n);   // "Egg Marlow, Shawn, Marta"
int Festival_TakeEscort(int *from);     // the watch walks you out: the level to go to, -1 none; *from = the town (main.c)
