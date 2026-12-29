// Reputation per town (roadmap item 5). Every town (maps.json town: true) is a faction;
// each area belongs to its town (an area with no town of its own goes to the first town of its region), so
// LevelInfo.rep says whose ground a zone is. Hunting there, life skills there, its quests, its bosses all
// raise that town's standing. Tiers unlock the town shop's discount and its rep-locked stock (shops.json
// line [item, cap, minutes, "honored"]), and later its mount. Saved by town hash (v22).
#pragma once
#include <nds.h>

#define REP_SAVE_MAX 32
typedef struct { u32 hash; u32 pts; } RepSave;   // pts: an s32 since v76 (negative standing)

enum RepTier { REP_STRANGER, REP_FRIENDLY, REP_HONORED, REP_REVERED, REP_EXALTED, REP_TIER_COUNT };

// the field no longer pays standing for every
// kill: a town's standing comes from its quests, its errands, its dungeons and the daily / weekly board work.
#define REP_KILL     0      // a monster in the open field (was 1: 200 kills bought Friendly)
#define REP_DUNGEON  2      // a monster on a dungeon floor: the delve is the town's work
#define REP_BOSS     25     // a field boss
#define REP_DBOSS    60     // a dungeon boss
#define REP_WORLDBOSS 100   // a world boss (worldboss.h), to its zone's town
#define REP_LIFE     1      // one life-skill session (gather / fish / craft) in the town's area (was 2)
#define REP_QUEST    100
#define REP_MAIN     150    // a main-story quest: the zone's arc
#define REP_DELVE    120    // a delve quest
#define REP_REPEAT   40     // a board notice that comes back (daily / weekly)
#define REP_WEEKLY   150    // a dungeon's first clear of the week
#define REP_ZONE     250    // every quest of a town's arc finished (its zone completion)

// standing below Stranger. RepTier stays the
// positive ladder (shops, mounts, choices, titles index it; a town you're on bad terms with reads Stranger there);
// how bad it is comes from Rep_Bad. Disliked: shops charge more; Hostile: its guards fight you in the town, shops
// charge more still; Hated: they won't trade, the guards are out in force. Named people never fight (they go cold).
enum RepBad { REP_BAD_NONE, REP_BAD_DISLIKED, REP_BAD_HOSTILE, REP_BAD_HATED, REP_BAD_COUNT };
#define REP_DISLIKED_AT  (-500)
#define REP_HOSTILE_AT   (-2500)
#define REP_HATED_AT     (-6000)
#define REP_FLOOR        (-9000)    // max Hated: a betrayal's "rep_set" lands here, whatever you had
#define REP_CEIL         0x7FFFFFFF
// quests.json "rep_set" packs into a loss's points (QuestChoice / QuestDef lossPts): these two aren't amounts
#define REP_LOSS_TO_HATED    0xFFFF // straight to REP_FLOOR
#define REP_LOSS_TO_STRANGER 0xFFFE // up to 0 if below it (an atonement)
#define REP_LOSS_TO_HOSTILE  0xFFFD // down to REP_HOSTILE_AT if above it (the council's fall: guards, trade still open)
#define REP_GUARD_KILL   150        // a town guard you cut down: that town's standing

int Rep_Here(void);                 // town whose ground you stand on, -1 = none
void Rep_Add(int town, u32 pts);    // toasts a tier change
void Rep_Lose(int town, u32 pts);   // standing lost (a betrayal): down to REP_FLOOR (or a REP_LOSS_TO_*)
s32 Rep_Points(int town);
u8 Rep_Tier(int town);              // the positive ladder (Stranger for anything at or below 0)
u8 Rep_Bad(int town);               // RepBad
bool Rep_Hostile(int town);         // Hostile or Hated: its guards fight you
const char *Rep_StandingName(int town);   // "Hated" / "Disliked" / "Exalted"...
const char *Rep_BadName(u8 bad);
u8 Rep_Markup(int town);            // shop price markup %, by how bad (Hated: no trade at all)
bool Rep_TownLevel(int level);      // the town's street, a district or one of its rooms (not the fields around it)
bool Rep_HostileLevel(int level);   // a hostile town's street, district or room: no reviving or arriving there
u32 Rep_Epoch(void);                // bumps when any town's tier or badness changes (caches)
// an equip / title requirement (items.json "req_rep"): tier >= REP_TIER_COUNT means a bad standing at least that bad
// (REP_TIER_COUNT + RepBad), else that positive tier at least
bool Rep_Meets(int town, u8 req);
const char *Rep_ReqName(u8 req);
u32 Rep_TierAt(u8 tier);            // points needed for a tier
const char *Rep_TierName(u8 tier);
u8 Rep_Discount(int town);          // shop discount %, by tier

void Rep_Capture(RepSave out[REP_SAVE_MAX]);
void Rep_Apply(const RepSave in[REP_SAVE_MAX]);
