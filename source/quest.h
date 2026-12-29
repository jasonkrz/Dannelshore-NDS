// Quests (chains): accepted from NPCs and bulletin boards (content/quests.json),
// tracked in the Quests page, turned in to the giver or another NPC (turn_in). Goals: kill, boss (boss kills
// only), item (in the bag, taken on turn-in), visit a zone, use an item in a zone, life-skill jobs, reach a
// dungeon floor, talk to an NPC (last). Chains: requires (all of a list) / next (a list, starts at once) / auto (no giver), class-only
// quests, story flags (flags_if / flags_unless / sets), choices at the turn-in that set flags and pick the next
// quest, and a story letter by mail. Counters count up per goal from when you accept.
//
// Daily stamp card: one task a day (by the DS date). Finishing it stamps the card; rewards
// at 3, 7, 14 and 28 stamps; after 28 the card starts over. Missing a day never loses stamps.
#pragma once
#include <nds.h>
#include "data_types.h"
#include "gen/assets.h"

// an item that is a mount's deed (mounts.json, "deed_<key>"): the hero owns the mount (a toast); true =
// it was a deed (owned already or not), so it never goes in the bag. Quest rewards and festival shops use it.
bool Quest_GrantMountDeed(u16 item);
bool Quest_IsMountDeed(u16 item, bool *owned);

enum { QS_NONE, QS_ACTIVE, QS_DONE };
enum { QNPC_NONE, QNPC_OFFER, QNPC_TURNIN, QNPC_PROGRESS, QNPC_TALK };
#define QUEST_SAVE_MAX 1024         // v73: 1024 (64 v11 + 192 v26 + 256 v36 + 256 v54 + 256 v73); quest indices are u16
#define QUEST_FLAG_SAVE 256          // story flags a save holds (v40: 64 + 64 more; v74: + 128 more)
// story flags held in RAM (QFLAG_* 0..223). Flag indices are u8 in the packed tables (0xFF = none), and
// QUEST_FLAG_MAX + a rep town is that town's whole arc finished (Quest_ZoneDone; pack_assets ZONE_FLAG_BASE)
#define QUEST_FLAG_MAX 224

typedef struct {
    u8 state[QUEST_COUNT];
    u16 kills[QUEST_COUNT][3];      // per goal (all but item goals), counted since accepting
} QuestState;
extern QuestState gQuest;

void Quest_Reset(void);
bool Quest_Available(int q);        // can be accepted now (level, prerequisite)
int  Quest_Have(int q, int g);      // progress toward goal g
bool Quest_Ready(int q);
bool Quest_BossDone(int q);         // its boss goal met, or done (the Story tab's films) // every goal met
int  Quest_ForNpc(int npc, u8 *mode);   // the quest this NPC wants to talk about, -1 none
int  Quest_ForNpcAt(int npc, u16 zone, u8 *mode);   // ... standing in that zone (a bulletin board: its own notices)
bool Quest_WaitsForLevel(int q);    // only the hero's level keeps it from being offered (a board's faded notice)
int  Quest_StoryRank(int q);           // 2 moves the plot (flags / a choice / a prologue), 1 a chain step, 0 a one-off
void Quest_Accept(int q);
bool Quest_TalkDone(int q, int npc);    // a talk goal met (QNPC_TALK)
bool Quest_TurnIn(int q, int choice, int pick);   // takes items, gives rewards, flags, letter, follow-up;
                                                // choice = option (or -1); pick = reward picked (or -1)
bool Quest_ChoiceOpen(const QuestChoice *c, char *buf, int n);   // its stat / standing requirement met (else why)
int  Quest_FlagChoice(int q);       // the option whose story flag is set: the outcome, no question (-1 none)
int  Quest_ChoicesShown(int q);     // ... the options offered when there's none (those without a flag: the first ones)
// (content/steward.json) someone who takes over another's quests once a story flag is set (King August fled:
// Ambassador Corvane). Who gives a quest, takes it in and is its talk goal NOW, and what they say: ask these, never the
// QuestDef's own giver / turnIn / text / done / talkText / scene (a quest already done keeps its own names and text).
u16    Quest_GiverNpc(int q);           // 0xFFFF none
u16    Quest_HandInNpc(int q);
u16    Quest_GoalTalkNpc(int q, int g); // goal g is a talk goal: with whom
TextId Quest_Text(int q);
TextId Quest_TalkText(int q);
bool   Quest_DoneFirst(int q);          // its done text comes before its choice's question (no option would show it)
TextId Quest_AskText(int q);            // its choice's question
const char *Quest_OptionLabel(int q, int choice);
TextId Quest_SaidText(int q, int choice);   // what is said at the hand-in (choice -1: no choice made)
u8     Quest_TurnInScene(int q);        // 0xFF none (or the one who left is in it)
bool Quest_AnyWantsBoss(MobId species);   // some quest under way still wants this boss (the Wyrmbinder Net)
void Quest_Tick(void);              // once a second: auto quests start
void Quest_GoalText(int q, int g, char *out, int n);
const QuestSecret *Quest_Secret(int q);             // its boss is one nobody has met: how to call it; NULL = none, or met
const char *Quest_Refill(int npc);                  // the giver hands over another of what calls it: what they say, NULL = nothing to do
void Quest_BossMoved(void);                         // a boss came or went: the goal lines are written again
bool Quest_HuntItem(u16 item);                          // a rare hunt's piece
void Quest_FinishOld(void);         // a save from before 1.0.23 (v59) just loaded: what it had finished stays finished
bool Quest_Flag(int f);
bool Quest_Nameless(void);          // the Toll took your name ({name} reads "the Nameless")
void Quest_SetFlag(int f);
void Quest_ClearFlag(int f);      // (tower.c)
void Quest_OnKill(MobId species, bool boss);
bool Quest_KillsMet(int q);           // taken, and every kill goal met
bool Quest_WantsBoss(int q, MobId species);   // q is under way with a boss goal for this species not yet met
bool Quest_BossOpen(int q, MobId species);      // its quest is taken and wants it beaten, a past battle here or not
void Quest_OnVisit(u32 level);
void Quest_OnLife(u8 skill);
void Quest_OnSong(int song, int level, int score);   // a Performance song played (QGOAL_SONG)
void Quest_OnDungeon(int dungeon, int floor);
bool Quest_UseItemHere(u16 item);   // an active quest wants this item used here (the Bag shows Use)
bool Quest_OnUse(u16 item);         // counts it (true = the item is spent)
// Capture goals (the Beginner's net): a monster netted here. Quest_ShinyWanted: an active quest wants a
// shiny of this species netted on this map (its spawns are forced shiny until it is).
void Quest_OnCapture(MobId species, bool shiny);
void Quest_OnSkill(u16 skill);
MobId Quest_Follower(void);         // who walks with you (an active quest's follower), MOB_NONE none      // a skill was cast (SkillId): practice goals (the Academy's entrance trial)
bool Quest_ShinyWanted(MobId species);
bool Quest_ClassWanted(void);
// where a quest wants you next (level index, -1 = nowhere in particular): the turn-in NPC's place when it's ready,
// else the first goal not met: the zone to visit / use in, the NPC to talk to, the monster's home, the dungeon door
int Quest_TargetLevel(int q);
int Quest_Tracked(void);
int Quest_GuideLevel(int q);            // the level its pin leads to (a dungeon: its floors, not the door's map)
u8 Quest_GoalNode(int q);               // the gathering spot its next goal wants, 0xFF none
bool Quest_GoalMob(int q, MobId s);     // its next goal wants this monster (or what it drops)
bool Quest_GoalNpc(int q, int npc);     // ... this person now: a talk, the hand-in, the trainer
// the quest the player tracks (the Quests page's Track): the tracker, the map
// pin and the portal marks follow it while it's under way; -1 = none, Quest_Tracked picks
int  Quest_Pinned(void);
// drop a quest under way: its progress is gone and its
// giver offers it again. Not a main-story quest (QTYPE_MAIN), nor one only a choice / the story itself starts.
bool Quest_CanAbandon(int q);
void Quest_Abandon(int q);
u16  Quest_TypeIcon(int q);
u16  Quest_KindIcon(int q);         // festival / work order / weekly / daily icon, 0 = none of those
int  Quest_NpcZone(int npc);
// the zone of the board a notice belongs to: its own (quests.json "board"), else, once taken, the board it was
// taken at (a notice on every board: the seasonal ones); 0 = every board (not taken yet). Quest_NpcLevelFor: where that
// person is for this quest (a board: the quest's own board; else Quest_NpcZone).
u16  Quest_BoardZone(int q);
int  Quest_NpcLevelFor(int q, int npc);
// the order quests under way were taken in: higher = taken later
// (saved v92; older saves: in quest order, below anything taken since)
u16  Quest_Seq(int q);
// Uri's Dawn-Glass: used where a dawn quest wants you, it brings the dawn
// there for DAWN_GLASS_SECS (the dawn quests count, the light turns rose); real dawn on the DS clock still works
// without it, and a dawn quest finished then pays +1 Lathander more at the turn-in
#define DAWN_GLASS_SECS 180
bool Quest_DawnGlassUse(void);
bool Quest_DawnGlassActive(void);         // where that NPC stands now (level index), -1 nowhere / a vision         // its type's icon (UiIcon: ui_icons.json "quest")
void Quest_SetPinned(int q);
void Quest_OnItemGained(u16 item);  // a picked-up item a quest wants: its count on the top screen (loot feed)
int Quest_MainOffers(u16 *out, int max);   // the main story's steps not taken yet (quest.c)
int Quest_MainNow(void);               // the main quest you are on, -1 none
int Quest_MainLevel(int q);            // where it wants you (a map level), -1 none
int Quest_NextOffer(int *at);       // nothing in progress: the quest an NPC offers now (-1 none), *at = the giver's level
int Quest_NextGoal(int q);          // the goal to show next (first not met; a dungeon before its own boss), -1 all met            // the quest the hub tracker shows, -1 none      // a quest waits on a class and you're a Beginner (trainers get a "!")
int  Quest_ActiveCount(void);
// where q stands in its chain: step *part of *total (the chain followed back through what started it and on
// through each step's first follow-up). False: not part of a chain (a one-off).
bool Quest_ChainPos(int q, int *part, int *total);

#define DAILY_LOOK_GRIST 50        // a look's stamp when all 48 are owned
typedef struct {
    u32 day;                        // days since 1970 of the current task
    u8 stamps;                      // 0..28 on the current card
    u8 task;                        // gDailyTasks index
    bool done;                      // today's stamp earned
    u16 progress;
    bool popup;                     // show the card (new day)
    u8 card;                        // the month whose looks this card gives: 1..12 (saved in DailySave.month)
    u8 gift;                        // ... coffers that came with the lockpicking task: say so
} DailyState;
extern DailyState gDaily;

// the board's recurring notices (quests.json "repeat": daily / weekly) and a town's whole arc finished.
// The day / week they last came back and the towns paid are saved (v60), so a reload never offers them twice.
void Quest_RepeatCheck(void);       // call at boot and now and then, as Daily_Check
void Quest_RepeatCapture(u32 *day, u32 *week, u32 *zoneDone);
void Quest_RepeatApply(u32 day, u32 week, u32 zoneDone);
u32 Quest_EndPending(void);             // towns whose ending plays when you next walk in (saved)
void Quest_SetEndPending(u32 towns);
// seasonal notices (quests.json "season": offered while its event runs) and work orders ("work": by the
// life level, on the board's daily rotation; "life_exp" pays EXP in that skill; "exp_pm" pays EXP by the hero's level)
u32 Quest_Exp(int q);               // the EXP its turn-in pays now
u32 Quest_LifeExp(int q);           // ... and life-skill EXP (0 none)
void Quest_Touch(void);             // an event began / ended: what NPCs offer changes (event.c)
bool Quest_ZoneDone(int town);      // that town's whole arc finished (titles.h)
void Quest_ZoneCheck(int town);     // a turn-in: every quest of that town's arc done -> REP_ZONE, once

void Daily_Check(void);             // call at boot and now and then: rolls a new day
void Daily_OnKill(void);
void Daily_OnDrop(void);
void Daily_OnLife(void);
void Daily_On(u8 kind);             // DAILY_*, once per action, where it really happens
u16 Daily_N(void);                  // today's amount: fixed by the date
void Daily_Text(char *out, int n);  // "Pick 7 herbs"
u16 Daily_Look(int week);           // the look stamp 7 * (week + 1) gives this hero (ITEM_NONE: every one is owned)

// save v11
typedef struct { u32 hash; u8 state, flags; u16 kills[3]; } QuestSave;   // flags bit 0: tracked (was padding, 0)
typedef struct { u32 day; u8 stamps, task, done, month; u16 progress, _p2; } DailySave;
typedef QuestSave *(*QuestRowFn)(void *save, int i);     // row i of QUEST_SAVE_MAX, where the save keeps it
void Quest_Capture(QuestRowFn row, void *save, DailySave *d, u32 flags[QUEST_FLAG_SAVE]);
void Quest_Apply(QuestRowFn row, void *save, const DailySave *d, const u32 flags[QUEST_FLAG_SAVE]);
// save v92: per QuestSave row, the order it was taken in (Quest_Seq, 0 = not under way / unknown) and the
// board it was taken at (a zone, 0 = none). Quest_ApplyOrder after Quest_Apply, with the same rows.
typedef struct { u16 seq, board; } QuestOrderSave;
void Quest_CaptureOrder(QuestOrderSave o[QUEST_SAVE_MAX]);
void Quest_ApplyOrder(const QuestOrderSave o[QUEST_SAVE_MAX]);
