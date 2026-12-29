#include "tower.h"
#include "companion.h"
#include "market.h"
#include "croft.h"
#include "collect.h"
#include "wardrobe.h"
#include "mysterybox.h"
#include "enhance.h"
#include "log.h"
#include "testmode.h"
#include "achieve.h"
#include "sfx.h"
#include "lootfeed.h"
#include "questfeed.h"
#include "quest.h"
#include "recall.h"
#include "minigame.h"
#include "vault.h"
#include "storage.h"
#include "expfeed.h"
#include "scene.h"
#include "rep.h"
#include "mail.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "calendar.h"
#include "event.h"
#include "life.h"
#include "mount.h"
#include "death.h"
#include "trainer.h"
#include "world.h"
#include "gen/tables.h"

#include "inventory.h"
#include "loadout.h"
#include "npc.h"
#include "onramp.h"
#include "favor.h"
#include "fixed.h"
#include "fx.h"
#include "worlddrop.h"
#include "level.h"
#include "mob.h"
#include "drops.h"
#include "player.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"

_Static_assert(QUEST_COUNT <= QUEST_SAVE_MAX, "save holds QUEST_SAVE_MAX quests: raise it (append a save block, bump SAVE_VERSION)");
_Static_assert(QUEST_COUNT < QUEST_NONE, "quest indices are u16 with QUEST_NONE = none");

QuestState gQuest;
DailyState gDaily;
static u32 sFlags[QUEST_FLAG_MAX / 32];     // story flags: bit = QFLAG_* (content order); saved by name hash
_Static_assert(QUEST_FLAG_MAX % 32 == 0 && QUEST_FLAG_MAX + REP_TOWN_COUNT < 0xFF, "flag indices are u8 (0xFF = none)");
_Static_assert(QUEST_FLAG_COUNT <= QUEST_FLAG_MAX, "raise QUEST_FLAG_MAX (pack_assets FLAG_MAX)");
// Bumps on every change to quest states, goal counts or story flags (gQuest / sFlags are only written in this
// file): Quest_ForNpc's cache (below) is valid while it, the bag and the hero's level / class stay put.
static u32 sStamp;
static inline void Changed(void) { sStamp++; }

static u32 sGlassUntil;                             // DS-clock second the glass's dawn ends (0 = none)
static u8 sTrueDawn[(QUEST_COUNT + 7) / 8];         // dawn quests finished at the real dawn (the turn-in bonus)
static s16 sPinned = -1;                            // the quest the player tracks (Quest_SetPinned)
// the order quests under way were taken in (1 = the first; 0 = not under way), the next number, and the
// board a notice that every board pins was taken at (its zone; 0 = none). Saved v92 (Quest_CaptureOrder).
static u16 sSeq[QUEST_COUNT], sSeqNext = 1;
static u16 sAtBoard[QUEST_COUNT];
static s16 sFromSave[QUEST_SAVE_MAX];               // Quest_Apply: each save row's quest (-1 none), for Quest_ApplyOrder

void Quest_Reset(void)
{
    Changed();
    sPinned = -1;
    memset(sSeq, 0, sizeof sSeq);
    memset(sAtBoard, 0, sizeof sAtBoard);
    sSeqNext = 1;
    memset(sTrueDawn, 0, sizeof sTrueDawn);
    sGlassUntil = 0;
    memset(&gQuest, 0, sizeof gQuest);
    memset(&gDaily, 0, sizeof gDaily);
    memset(sFlags, 0, sizeof sFlags);
}

// ------------------------------------------------------------------ story flags

// (zone endings) QUEST_FLAG_MAX (128) + a town: that town's whole arc finished
// (pack_assets "zone_done_<zone>": no saved flag)
bool Quest_ZoneDone(int town);
bool Quest_Flag(int f)
{
    if (f >= QUEST_FLAG_MAX && f < QUEST_FLAG_MAX + REP_TOWN_COUNT)
        return Quest_ZoneDone(f - QUEST_FLAG_MAX);
    return f >= 0 && f < QUEST_FLAG_MAX && ((sFlags[f >> 5] >> (f & 31)) & 1);
}

void Quest_SetFlag(int f)
{
    if (f >= 0 && f < QUEST_FLAG_MAX)
        sFlags[f >> 5] |= 1u << (f & 31);
    Changed();
}

void Quest_ClearFlag(int f)
{
    if (f >= 0 && f < QUEST_FLAG_MAX)
        sFlags[f >> 5] &= ~(1u << (f & 31));
    Changed();
}

static u32 sEndPending;                 // a finished arc's ending, held until you walk into the town

static bool FlagsAll(u16 first, u8 n, bool want)
{
    for (int i = 0; i < n; i++)
        if (Quest_Flag(gQuestFlagRefs[first + i]) != want)
            return false;
    return true;
}

static void SetFlags(u16 first, u8 n)
{
    for (int i = 0; i < n; i++)
        Quest_SetFlag(gQuestFlagRefs[first + i]);
}

static void ClearFlags(u16 first, u8 n)         // (quests.json "clears")
{
    for (int i = 0; i < n; i++) {
        int f = gQuestFlagRefs[first + i];
        if (f >= 0 && f < QUEST_FLAG_MAX)
            sFlags[f >> 5] &= ~(1u << (f & 31));
    }
    if (n)
        Changed();
}

// (the Toll) "the Nameless": the hero's name in dialogue ({name}) while the Toll keeps it
bool Quest_Nameless(void)
{
#ifdef QFLAG_TOLL_NAME
    return Quest_Flag(QFLAG_TOLL_NAME);
#else
    return false;
#endif
}

// the weapon a "take: weapon" option gives away: the one in your hands, else the best in the bag (highest
// level, then rarity); -1 none. *inBag: it's a bag slot (else the equipped one).
static int TollWeapon(bool *inBag)
{
    *inBag = false;
    if (gPlayer.equip[SLOT_WEAPON] != ITEM_NONE)
        return 0;
    int best = -1;
    const ItemStack *bag = gInv.slot[ITYPE_EQUIP];
    for (int i = 0; i < gInv.capacity[ITYPE_EQUIP]; i++) {
        u16 it = bag[i].item;
        if (it >= ITEM_COUNT || gItems[it].slot != SLOT_WEAPON || gInv.enh[i].fav ||   // (never a favourite)
            Loadout_Holds(it, &gInv.enh[i]) >= 0)      // (nor what a loadout needs)
            continue;
        if (best < 0 || gItems[it].reqLevel > gItems[bag[best].item].reqLevel ||
            (gItems[it].reqLevel == gItems[bag[best].item].reqLevel && gItems[it].rarity > gItems[bag[best].item].rarity))
            best = i;
    }
    *inBag = best >= 0;
    return best;
}

// ------------------------------------------------------------------ state

// every quest it requires is turned in (a branch rejoins); reqAny: one of them is (a chain step that several
// quests' next start: the packer gates such a step on its predecessors, so its giver doesn't offer it early)
static bool RequiresDone(const QuestDef *d)
{
    for (int i = 0; i < d->reqCount; i++) {
        bool done = gQuest.state[gQuestLinks[d->reqFirst + i]] == QS_DONE;
        if (d->reqAny && done)
            return true;
        if (!d->reqAny && !done)
            return false;
    }
    return !d->reqAny || d->reqCount == 0;
}

static u32 Today(void);
bool Quest_GrantMountDeed(u16 item);
#define GrantMount Quest_GrantMountDeed

// a seasonal notice only while its event runs (event.h); a work order only for the life level it was written
// for, and only on its days of the board's rotation
static bool Posted(const QuestDef *d)
{
    if (d->season && !Event_Active(d->season - 1))
        return false;
    if (d->workSkill) {
        int lv = d->workSkill - 1 < LIFE_COUNT ? gLife.level[d->workSkill - 1] : 0;
        if (lv < 1)
            lv = 1;
        if (lv < d->workMin || lv > d->workMax)
            return false;
    }
    return d->rotaN < 2 || (Today() + d->boardZone) % d->rotaN == d->rotaI;
}

bool Quest_Available(int q)
{
    const QuestDef *d = &gQuests[q];
    return gQuest.state[q] == QS_NONE && !d->choiceOnly && (d->early || gPlayer.level >= d->lv) && Posted(d) && RequiresDone(d) &&
           (d->classId == 0xFF || d->classId == gPlayer.classId) &&
           FlagsAll(d->flagIf, d->flagIfCount, true) && FlagsAll(d->flagNot, d->flagNotCount, false);
}

static const QuestGoal *Goal(int q, int g) { return &gQuestGoals[gQuests[q].goalFirst + g]; }

// An item goal counts the bag, so its own (saved) counter is free: a hunt's kills since the quest began, or, with the top
// bit, pieces credited (Quest_FinishOld): not asked for at the hand-in.
#define CREDITED 0x8000
static int Credit(int q, int g)
{
    u16 k = gQuest.kills[q][g];
    return k & CREDITED ? k & ~CREDITED : 0;
}

int Quest_Have(int q, int g)
{
    const QuestGoal *goal = Goal(q, g);
    if (goal->kind == QGOAL_ITEM)
        return (int)Inv_CountKin(goal->target) + Credit(q, g);     // starred food / potions count too
    if (goal->kind == QGOAL_CLASS)
        return gPlayer.classId != CLASS_BEGINNER;   // a trainer's class, whenever it was taken
    if (goal->kind == QGOAL_MASTERY)                // the life skill's level, whenever it was reached
        return goal->target < LIFE_COUNT ? gLife.level[goal->target] : 0;
    return gQuest.kills[q][g];                      // every other goal counts up
}

bool Quest_Ready(int q)
{
    if (gQuest.state[q] != QS_ACTIVE)
        return false;
    for (int g = 0; g < gQuests[q].goalCount; g++)
        if (Quest_Have(q, g) < Goal(q, g)->n)
            return false;
    return true;
}

// ------------------------------------------------------------------ the steward (content/steward.json)
// Once a story flag is set, one NPC takes over a handful of another's quests: gives them, takes them in, is their talk
// goal, with their own words. A small table instead of fields in QuestDef (its rows sit in main RAM).
static bool StewardOn(void) { return Quest_Flag(gSteward.flag) || Quest_Flag(gSteward.flag2); }

static const StewardQuest *StewardRow(int q)
{
    for (int i = 0; i < (int)gSteward.count; i++)
        if (gStewardQuests[i].quest == q)
            return StewardOn() ? &gStewardQuests[i] : NULL;
    return NULL;
}

static u16 StandIn(int q, u16 npc)
{
    return npc == gSteward.forNpc && gQuest.state[q] != QS_DONE && StewardRow(q) ? gSteward.npc : npc;
}

u16 Quest_GiverNpc(int q)           { return StandIn(q, gQuests[q].giver); }
u16 Quest_HandInNpc(int q)          { return StandIn(q, gQuests[q].turnIn); }
u16 Quest_GoalTalkNpc(int q, int g) { return StandIn(q, Goal(q, g)->target); }

TextId Quest_Text(int q)
{
    const StewardQuest *s = gQuest.state[q] != QS_DONE ? StewardRow(q) : NULL;
    return s && s->text ? s->text : gQuests[q].text;
}

TextId Quest_SaidText(int q, int choice)        // (asked when it's done already: the hand-in's words)
{
    const StewardQuest *s = StewardRow(q);
    if (choice >= 0 && choice < gQuests[q].choiceCount) {   // the option's own reply
        for (int i = 0; i < SAID_WHILE_COUNT; i++)
            if (gSaidWhile[i].choice == gQuests[q].choiceFirst + choice && Quest_Flag(gSaidWhile[i].flagIf) &&
                !Quest_Flag(gSaidWhile[i].flagNot))
                return gSaidWhile[i].said;          // (she waits for your pardon before she goes)
        TextId t = s && s->said != 0xFF ? gStewardOpts[s->said + choice].said : 0;
        if (!t)
            t = gQuestChoices[gQuests[q].choiceFirst + choice].done;
        if (t)
            return t;
    }
    return s && s->done ? s->done : gQuests[q].done;
}

bool Quest_DoneFirst(int q)                     // quests.json "done_first": false = its words don't fit there
{
    const QuestDef *d = &gQuests[q];
    for (int i = 0; i < d->choiceCount; i++)
        if (!gQuestChoices[d->choiceFirst + i].done)
            return false;                           // that option's reply is the done text
    for (int i = 0; i < NO_DONE_FIRST_COUNT; i++)
        if (gNoDoneFirst[i] == q)
            return false;
    return d->choiceCount && d->done;
}

const char *Quest_OptionLabel(int q, int choice)
{
    const StewardQuest *s = StewardRow(q);
    const char *l = s && s->said != 0xFF ? gStewardOpts[s->said + choice].label : NULL;
    return l ? l : gQuestChoices[gQuests[q].choiceFirst + choice].label;
}

TextId Quest_AskText(int q)
{
    const StewardQuest *s = StewardRow(q);
    return s && s->ask ? s->ask : gQuests[q].ask;
}

TextId Quest_TalkText(int q)
{
    const StewardQuest *s = StewardRow(q);
    return s && s->talkText ? s->talkText : gQuests[q].talkText;
}

u8 Quest_TurnInScene(int q)
{
    const StewardQuest *s = StewardRow(q);
    return s && s->noScene ? 0xFF : gQuests[q].scene;
}

// the talk goal this NPC can complete for an active quest (its other goals done first), -1 none
static int TalkGoal(int q, int npc)
{
    int talk = -1;
    for (int g = 0; g < gQuests[q].goalCount; g++) {
        const QuestGoal *goal = Goal(q, g);
        if (goal->kind == QGOAL_TALK) {
            if (Quest_GoalTalkNpc(q, g) == npc && gQuest.kills[q][g] < goal->n)
                talk = g;
        } else if (Quest_Have(q, g) < goal->n) {
            return -1;                              // talk last: after everything else
        }
    }
    return talk;
}

// How story-like a quest is: 2 = it moves the plot (sets story flags, ends in a choice) or is a class prologue,
// 1 = a chain step (leads on / follows another), 0 = a one-off. The hub's tracker and an NPC's offers both use it.
int Quest_StoryRank(int q)
{
    const QuestDef *d = &gQuests[q];
    if (d->type == QTYPE_MAIN)                  // (the main quest never lost among the side quests)
        return 3;
    if (d->setCount || d->choiceCount || d->classId != 0xFF)
        return 2;
    return d->nextCount || d->reqCount ? 1 : 0;
}

// An NPC with a side quest in progress still offers a plot quest (qa3: Sister Aubade offered her
// Morning Vigil before The Highest Morning, and once it was taken the story offer hid behind its progress)
static bool OfferFirst(int offer, int progress)
{
    int r = offer >= 0 ? Quest_StoryRank(offer) : -1;   // a main-quest step shows over a main quest still
    return r >= 2 && (Quest_StoryRank(progress) < r || r == 3);   // under way (Brann's, under Standard Issue)
}

// The plain scan (what Quest_ForNpc answers): every quest, the bag for item goals.
static int ForNpcScan(int npc, u8 *mode)
{
    int progress = -1;
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)
            continue;
        if (TalkGoal(q, npc) >= 0) { *mode = QNPC_TALK; return q; }
        if (Quest_Ready(q) && Quest_HandInNpc(q) == npc) { *mode = QNPC_TURNIN; return q; }
        if (progress < 0 && (Quest_GiverNpc(q) == npc || Quest_HandInNpc(q) == npc))
            progress = q;
    }
    int offer = -1, rank = -1;                      // the most story-like offer, the first of its rank
    for (int q = 0; q < QUEST_COUNT && rank < 3; q++)
        if (Quest_GiverNpc(q) == npc && !gQuests[q].autoStart && Quest_Available(q) && Quest_StoryRank(q) > rank)
            offer = q, rank = Quest_StoryRank(q);
    if (progress >= 0 && !OfferFirst(offer, progress)) { *mode = QNPC_PROGRESS; return progress; }
    if (offer >= 0) { *mode = QNPC_OFFER; return offer; }
    *mode = QNPC_NONE;
    return -1;
}

// ------------------------------------------------------------------ Quest_ForNpc cache (perf)
// Quest_ForNpc runs for every NPC on the map every frame (quest marks, npc.c), for the minimap marks (hud.c, in
// vblank) and, every 32 frames, for every NPC on every map a portal here leads to (portal marks). The plain scan
// walks all QUEST_COUNT quests (QuestDef is ~100 bytes: ~20 KB of reads, mostly cache misses) and counts the bag
// for item goals: ~10-25k cycles per NPC, so a town spent 10-20 % of a frame on it and the portal sweep could take
// a whole frame (a hitch twice a second). Same answers, from:
//  - a per-NPC memo, cleared when anything the scan reads changes: quest states / goal counts / flags (sStamp), the
//    bag (gInvStamp), the hero's level and class (Quest_Available, QGOAL_CLASS);
//  - per memo epoch, the active quests in order with "ready" and "every non-talk goal met" (TalkGoal >= 0 exactly
//    when the latter holds and a talk goal for this NPC is still open);
//  - each NPC's quests as giver, in quest order (gQuests is constant: built once, and again when the steward takes over).
static struct { u32 quest, inv; u16 level; u8 classId; bool valid; } sKey;
static u16 sActive[QUEST_COUNT], sActiveN;
static u8 sReady[(QUEST_COUNT + 7) / 8], sNonTalkMet[(QUEST_COUNT + 7) / 8];
static s16 sMemoQ[NPC_COUNT];
static u8 sMemoMode[NPC_COUNT], sMemoHave[(NPC_COUNT + 7) / 8];
// (perf) boards' answers too, per board and zone, for the same epoch: a board's BoardScan walks all the
// quests, and the portal labels (portal.c DrawLabel) asked each NPC's mark several times a frame (1.4 ms in Oakhaven)
static struct { s16 npc; u16 zone; s16 q; u8 mode; u32 day, life; } sBoardMemo[8];   // (+ the day's rota, life levels)
static u8 sBoardMemoN;
static u16 sGiverFirst[NPC_COUNT + 1], sGiverList[QUEST_COUNT];
static bool sGiverBuilt, sGiverSteward;             // ... with the steward's quests as hers

#define BIT_GET(a, i) (((a)[(i) >> 3] >> ((i) & 7)) & 1)
#define BIT_SET(a, i) ((a)[(i) >> 3] |= (u8)(1u << ((i) & 7)))

static void BuildGivers(void)
{
    memset(sGiverFirst, 0, sizeof sGiverFirst);
    for (int q = 0; q < QUEST_COUNT; q++) {             // counting sort by giver: keeps quest order per NPC
        u16 n = Quest_GiverNpc(q);
        if (n < NPC_COUNT)
            sGiverFirst[n + 1]++;
    }
    for (int n = 0; n < NPC_COUNT; n++)
        sGiverFirst[n + 1] += sGiverFirst[n];
    u16 at[NPC_COUNT];
    memcpy(at, sGiverFirst, sizeof at);
    for (int q = 0; q < QUEST_COUNT; q++) {
        u16 n = Quest_GiverNpc(q);
        if (n < NPC_COUNT)
            sGiverList[at[n]++] = (u16)q;
    }
    sGiverBuilt = true;
    sGiverSteward = StewardOn();
}

static void NewEpoch(void)
{
    sKey.quest = sStamp;
    sKey.inv = gInvStamp;
    sKey.level = gPlayer.level;
    sKey.classId = gPlayer.classId;
    sKey.valid = true;
    memset(sMemoHave, 0, sizeof sMemoHave);
    sBoardMemoN = 0;
    memset(sReady, 0, sizeof sReady);
    memset(sNonTalkMet, 0, sizeof sNonTalkMet);
    sActiveN = 0;
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)
            continue;
        sActive[sActiveN++] = (u16)q;
        bool ready = true, nonTalk = true;
        for (int g = 0; g < gQuests[q].goalCount; g++)
            if (Quest_Have(q, g) < Goal(q, g)->n) {     // (a talk goal's "have" is its count, as in TalkGoal)
                ready = false;
                if (Goal(q, g)->kind != QGOAL_TALK)
                    nonTalk = false;
            }
        if (ready)
            BIT_SET(sReady, q);
        if (nonTalk)
            BIT_SET(sNonTalkMet, q);
    }
}

static bool TalkOpen(int q, int npc)                    // an unfinished talk goal of q for this NPC
{
    for (int g = 0; g < gQuests[q].goalCount; g++) {
        const QuestGoal *goal = Goal(q, g);
        if (goal->kind == QGOAL_TALK && Quest_GoalTalkNpc(q, g) == npc && gQuest.kills[q][g] < goal->n)
            return true;
    }
    return false;
}

// A bulletin board: the same NPC stands in several towns, each pinning its own notices (QuestDef.boardZone,
// 0 = every board), so it answers for a zone: a hand-in first, a talk goal, then an offer, then a notice in progress.
// Not memoised (one board per town; a quest-count scan).
static int BoardScan(int npc, u16 zone, u8 *mode)
{
    int offer = -1, taken = -1;
    for (int q = 0; q < QUEST_COUNT; q++) {
        const QuestDef *d = &gQuests[q];
        u16 bz = Quest_BoardZone(q);                    // (a notice taken here is this board's only)
        if ((d->giver != npc && d->turnIn != npc && gQuest.state[q] != QS_ACTIVE) || (bz && bz != zone))
            continue;
        if (gQuest.state[q] == QS_ACTIVE) {
            if (TalkGoal(q, npc) >= 0) { *mode = QNPC_TALK; return q; }
            if (d->turnIn == npc && Quest_Ready(q)) { *mode = QNPC_TURNIN; return q; }
            if (taken < 0 && (d->giver == npc || d->turnIn == npc))
                taken = q;
        } else if (offer < 0 && d->giver == npc && !d->autoStart && Quest_Available(q)) {
            offer = q;
        }
    }
    if (offer >= 0) { *mode = QNPC_OFFER; return offer; }
    if (taken >= 0) { *mode = QNPC_PROGRESS; return taken; }
    *mode = QNPC_NONE;
    return -1;
}

static int BoardMemo(int npc, u16 zone, u8 *mode)
{
    if (!sKey.valid || sKey.quest != sStamp || sKey.inv != gInvStamp || sKey.level != gPlayer.level ||
        sKey.classId != gPlayer.classId)
        NewEpoch();
    u32 day = Today(), life = 0;                         // a board's postings also turn with the day and life levels
    for (int i = 0; i < LIFE_COUNT; i++)
        life = life * 31 + gLife.level[i];
    for (int i = 0; i < sBoardMemoN; i++)
        if (sBoardMemo[i].npc == npc && sBoardMemo[i].zone == zone && sBoardMemo[i].day == day && sBoardMemo[i].life == life) {
            *mode = sBoardMemo[i].mode;
            return sBoardMemo[i].q;
        }
    int q = BoardScan(npc, zone, mode);
    for (int i = 0; i < sBoardMemoN; i++)               // a stale entry for this board (a new day): replace it
        if (sBoardMemo[i].npc == npc && sBoardMemo[i].zone == zone)
            sBoardMemo[i] = sBoardMemo[--sBoardMemoN];
    if (sBoardMemoN < 8) {
        sBoardMemo[sBoardMemoN].npc = (s16)npc;
        sBoardMemo[sBoardMemoN].zone = zone;
        sBoardMemo[sBoardMemoN].q = (s16)q;
        sBoardMemo[sBoardMemoN].mode = *mode;
        sBoardMemo[sBoardMemoN].day = day;
        sBoardMemo[sBoardMemoN].life = life;
        sBoardMemoN++;
    }
    return q;
}

// (perf) the hub asks these several times a second (ui_sub.c HomeTick: HubSig), each a walk of every
// quest (1.9 ms in Oakhaven). Same answers while nothing they read has moved: quest states, goal counts, flags, the pin
// (sStamp), the bag (gInvStamp), level, class, the day (rotations) and the life levels (work orders).
typedef struct { u32 quest, inv, day, life; u16 level; u8 classId; bool ok; } HubKey;
static void HubKeyNow(HubKey *k)
{
    k->quest = sStamp;
    k->inv = gInvStamp;
    k->day = Today();
    k->life = 0;
    for (int i = 0; i < LIFE_COUNT; i++)
        k->life = k->life * 31 + gLife.level[i];
    k->level = gPlayer.level;
    k->classId = gPlayer.classId;
    k->ok = true;
}
static bool HubKeySame(const HubKey *a, const HubKey *b)
{
    return a->ok && b->ok && a->quest == b->quest && a->inv == b->inv && a->day == b->day && a->life == b->life &&
           a->level == b->level && a->classId == b->classId;
}

int Quest_ForNpcAt(int npc, u16 zone, u8 *mode)
{
    if (npc >= 0 && npc < NPC_COUNT && gNpcs[npc].opens == NPC_OPENS_BOARD)
        return BoardMemo(npc, zone, mode);
    return Quest_ForNpc(npc, mode);
}

bool Quest_WaitsForLevel(int q)
{
    const QuestDef *d = &gQuests[q];
    return gQuest.state[q] == QS_NONE && !d->choiceOnly && !d->early && gPlayer.level < d->lv && Posted(d) && RequiresDone(d) &&
           (d->classId == 0xFF || d->classId == gPlayer.classId) &&
           FlagsAll(d->flagIf, d->flagIfCount, true) && FlagsAll(d->flagNot, d->flagNotCount, false);
}

int Quest_ForNpc(int npc, u8 *mode)
{
    if (npc >= 0 && npc < NPC_COUNT && gNpcs[npc].opens == NPC_OPENS_BOARD)
        return BoardMemo(npc, gLevel.info ? gLevel.info->zone : 0, mode);   // a board: the one on this map
    if (npc < 0 || npc >= NPC_COUNT)
        return ForNpcScan(npc, mode);
    if (!sGiverBuilt || sGiverSteward != StewardOn())
        BuildGivers();
    if (!sKey.valid || sKey.quest != sStamp || sKey.inv != gInvStamp || sKey.level != gPlayer.level ||
        sKey.classId != gPlayer.classId)
        NewEpoch();
    if (BIT_GET(sMemoHave, npc)) {
        *mode = sMemoMode[npc];
        return sMemoQ[npc];
    }
    int q = -1, progress = -1;
    u8 m = QNPC_NONE;
    for (int k = 0; k < sActiveN; k++) {                // ForNpcScan's first loop, over the active quests only
        int a = sActive[k];
        if (BIT_GET(sNonTalkMet, a) && TalkOpen(a, npc)) { m = QNPC_TALK; q = a; break; }
        if (BIT_GET(sReady, a) && Quest_HandInNpc(a) == npc) { m = QNPC_TURNIN; q = a; break; }
        if (progress < 0 && (Quest_GiverNpc(a) == npc || Quest_HandInNpc(a) == npc))
            progress = a;
    }
    if (q < 0) {                                        // ... and its second, over its own offers
        int offer = -1, rank = -1;
        for (int k = sGiverFirst[npc]; rank < 3 && k < sGiverFirst[npc + 1]; k++) {
            int g = sGiverList[k];
            if (!gQuests[g].autoStart && Quest_Available(g) && Quest_StoryRank(g) > rank)
                offer = g, rank = Quest_StoryRank(g);
        }
        if (progress >= 0 && !OfferFirst(offer, progress)) {
            m = QNPC_PROGRESS;
            q = progress;
        } else if (offer >= 0) {
            m = QNPC_OFFER;
            q = offer;
        }
    }
#ifdef DEBUG_QUEST_MEMO
    u8 m2;                                              // test builds: the cache must agree with the plain scan
    int q2 = ForNpcScan(npc, &m2);
    sassert(q2 == q && m2 == m, "Quest_ForNpc cache disagrees");
#endif
    sMemoQ[npc] = (s16)q;
    sMemoMode[npc] = m;
    BIT_SET(sMemoHave, npc);
    *mode = m;
    return q;
}

// a dawn quest (STORY.md 4b: Where Dawn Lingers) counts only at dawn on the DS clock, or while Uri's Dawn-Glass
// holds the dawn
bool Quest_DawnGlassActive(void)
{
    u32 now = (u32)time(NULL);
    return now < sGlassUntil && sGlassUntil - now <= DAWN_GLASS_SECS;   // (the clock went back: it's over)
}
static bool DawnShut(int q) { return gQuests[q].dawn && !Cal_Dawn((u32)time(NULL)) && !Quest_DawnGlassActive(); }

static void Count(int q, int g, u16 add);

// A use goal's item that nothing sells or drops (price 0: the quest before handed it over): the bag is
// topped up to what the goal still needs when the quest starts and on arriving where it is used. Posters thrown away,
// or spent before the quest was abandoned and taken again, left it impossible (Posters on the King's Road).
static void Supply(int q, u32 level)        // level: only the goals used there (0xFFFFFFFF: all)
{
    for (int g = 0; g < gQuests[q].goalCount; g++) {
        const QuestGoal *goal = Goal(q, g);
        if (goal->kind != QGOAL_USE || (level != 0xFFFFFFFF && goal->where != level) || goal->target >= ITEM_COUNT ||
            gItems[goal->target].price || gQuest.kills[q][g] >= goal->n)
            continue;
        u32 need = goal->n - gQuest.kills[q][g], have = Inv_Count(goal->target) + Storage_Count(goal->target);
        if (have >= need)
            continue;
        u16 got = (u16)(need - have) - Inv_Add(goal->target, (u16)(need - have));
        if (!got)
            continue;                                // no room: again on the next arrival
        char b[48];
        snprintf(b, sizeof b, "%s x%u", gItems[goal->target].name, got);
        Ui_Toast(b, TC_GOLD);
        Save_RequestSoon();
    }
}

static int NpcLevel(int npc);
static bool IsBoard(int npc) { return npc >= 0 && npc < NPC_COUNT && gNpcs[npc].opens == NPC_OPENS_BOARD; }

static void StampTaken(int q)                       // its place in the taken order, and its board
{
    if (sSeqNext == 0xFFFF) {                       // (the numbers ran out: the ones under way, 1.. in their order)
        u16 n = 0, last = 0;                        // (each new number is at most the old one it replaces)
        for (;;) {
            int best = -1;
            for (int k = 0; k < QUEST_COUNT; k++)
                if (gQuest.state[k] == QS_ACTIVE && sSeq[k] > last && (best < 0 || sSeq[k] < sSeq[best]))
                    best = k;
            if (best < 0)
                break;
            last = sSeq[best];
            sSeq[best] = ++n;
        }
        sSeqNext = (u16)(n + 1);
    }
    sSeq[q] = sSeqNext++;
    sAtBoard[q] = 0;
    const QuestDef *d = &gQuests[q];
    if (!d->boardZone && (IsBoard(d->turnIn) || IsBoard(d->giver))) {   // a notice of every board, or one handed in at
        int l = NpcLevel(IsBoard(d->turnIn) ? d->turnIn : d->giver);     // a board: the board here (else the nearest)
        sAtBoard[q] = l >= 0 ? gLevels[l].zone : 0;                      // is the one it belongs to from now on
    }
}

static const QuestSecret *SecretOf(int q)
{
    for (int i = 0; i < QUEST_SECRET_COUNT; i++)
        if (gQuestSecrets[i].quest == q)
            return &gQuestSecrets[i];
    return NULL;
}

const QuestSecret *Quest_Secret(int q)
{
    const QuestSecret *s = SecretOf(q);
    return s && Bestiary_Secret(s->mob) ? s : NULL;
}

void Quest_BossMoved(void) { Changed(); }

const char *Quest_Refill(int npc)
{
    for (int i = 0; i < QUEST_SECRET_COUNT; i++) {
        const QuestSecret *s = &gQuestSecrets[i];
        if (s->quest >= QUEST_COUNT || gQuests[s->quest].giver != npc || !Quest_BossOpen(s->quest, s->mob) ||
            Inv_Count(s->item) || Storage_Count(s->item) || Inv_Add(s->item, 1))
            continue;
        char b[48];
        snprintf(b, sizeof b, "%s x1", gItems[s->item].name);
        Ui_Toast(b, TC_GOLD);
        Save_RequestSoon();
        return s->again;
    }
    return NULL;
}

static void Start(int q)
{
    Changed();
    gQuest.state[q] = QS_ACTIVE;
    StampTaken(q);
    memset(gQuest.kills[q], 0, sizeof gQuest.kills[q]);
    if (gQuests[q].acceptSetCount || gQuests[q].acceptClearCount) {   // taking it on moves people
        SetFlags(gQuests[q].acceptSets, gQuests[q].acceptSetCount);
        ClearFlags(gQuests[q].acceptClears, gQuests[q].acceptClearCount);
        Npc_FlagsChanged();
    }
    for (int g = 0; g < gQuests[q].goalCount; g++)    // a boss you're sent after: a Journal entry
        if (Goal(q, g)->kind == QGOAL_BOSS)
            Bestiary_MarkKnown(Goal(q, g)->target);
    char b[56];
    snprintf(b, sizeof b, "New quest: %s", gQuests[q].name);
    Ui_Toast(b, TC_GOLD);
    Sfx_Play(SND_QUEST_ACCEPT);
    Supply(q, 0xFFFFFFFF);
    u16 here = gLevel.info ? (u16)(gLevel.info - gLevels) : 0xFFFF;   // already standing where it sends you
    for (int g = 0; g < gQuests[q].goalCount; g++)
        if (Goal(q, g)->kind == QGOAL_VISIT && Goal(q, g)->where == here && !DawnShut(q)) {
            gQuest.kills[q][g] = 1;
            if (gQuests[q].arriveScene != 0xFF)
                Scene_Queue(gQuests[q].arriveScene);   // its arrival scene plays here and now
        }
    if (gQuests[q].acceptScene != 0xFF)                 // a story film on taking it (Oath of the Caravan)
        Scene_Queue(gQuests[q].acceptScene);
    Save_RequestSoon();
}

void Quest_Accept(int q)
{
    if (Quest_Available(q))
        Start(q);
}

bool Quest_TalkDone(int q, int npc)
{
    int g = TalkGoal(q, npc);
    if (g < 0)
        return false;
    gQuest.kills[q][g] = Goal(q, g)->n;
    Changed();
    Save_RequestSoon();
    return true;
}

// A choice's requirement (stat / town standing): met now? why not, if buf (no dice, a plain check)
bool Quest_ChoiceOpen(const QuestChoice *c, char *buf, int n)
{
    if (c->checkStat < STAT_COUNT && gPlayer.stats.v[c->checkStat] < c->need) {
        if (buf)
            snprintf(buf, n, "Needs %s %u (you have %ld)", gStatLabel[c->checkStat], c->need,
                     (long)gPlayer.stats.v[c->checkStat]);
        return false;
    }
    if (c->repTown != 0xFF && Rep_Tier(c->repTown) < c->repTier) {
        if (buf)
            snprintf(buf, n, "Needs %s in %s (you're %s)", Rep_TierName(c->repTier),   // (qa: it said
                     gRepTowns[c->repTown].name, Rep_TierName(Rep_Tier(c->repTown)));  // "here" at Willowmere Pond)
        return false;
    }
    bool inBag;
    if (c->takeItem == CHOICE_TAKE_WEAPON && TollWeapon(&inBag) < 0) {
        if (buf)
            snprintf(buf, n, "Needs a weapon");
        return false;
    }
    if (c->takeItem < ITEM_COUNT && Inv_CountKin(c->takeItem) < c->takeN) {
        if (buf)
            snprintf(buf, n, "Needs %s", gItems[c->takeItem].name);
        return false;
    }
    if (c->payMeso && gPlayer.meso < c->payMeso) {     // Ilse weaves the Wyrmbinder Net for a fee
        if (buf) {
            char m[16];
            Ui_FormatThousands(m, sizeof m, c->payMeso);
            snprintf(buf, n, "Needs %s meso", m);
        }
        return false;
    }
    return true;
}

// an option that answers itself: its story flag is set (the Black Dragon netted alive), so it is the
// outcome and nothing is asked. Options with a flag come after the plain ones (pack_assets.py).
int Quest_FlagChoice(int q)
{
    const QuestDef *d = &gQuests[q];
    for (int i = 0; i < d->choiceCount; i++) {
        u16 f = gQuestChoices[d->choiceFirst + i].ifFlag;
        if (f != 0xFFFF && Quest_Flag(f))
            return i;
    }
    return -1;
}

int Quest_ChoicesShown(int q)
{
    const QuestDef *d = &gQuests[q];
    int n = 0;
    while (n < d->choiceCount && gQuestChoices[d->choiceFirst + n].ifFlag == 0xFFFF)
        n++;
    return n;
}

static void TakeForChoice(const QuestChoice *c)    // the option's price: an item / your weapon, given away
{
    char b[56];
    bool inBag;
    int at = c->takeItem == CHOICE_TAKE_WEAPON ? TollWeapon(&inBag) : -1;
    if (at >= 0 && !inBag) {
        ItemEnh e;
        u16 it = Player_TakeOffEnh(SLOT_WEAPON, false, &e);    // off your hands, and gone (not to the bag)
        Player_RecalcStats();
        if (it < ITEM_COUNT) {
            snprintf(b, sizeof b, "You gave away %s", gItems[it].name);
            Ui_Toast(b, TC_RED);
        }
    } else if (at >= 0) {                               // nothing in your hands: the best in the bag
        u16 it = gInv.slot[ITYPE_EQUIP][at].item;
        Inv_RemoveAt(ITYPE_EQUIP, (u8)at, 1);
        snprintf(b, sizeof b, "You gave away %s", gItems[it].name);
        Ui_Toast(b, TC_RED);
    } else if (c->takeItem < ITEM_COUNT && Inv_TakeKin(c->takeItem, c->takeN)) {
        snprintf(b, sizeof b, "You gave away %s", gItems[c->takeItem].name);
        Ui_Toast(b, TC_RED);
    }
    if (c->payMeso && gPlayer.meso >= c->payMeso) {    // a fee (Ilse weaves the Wyrmbinder Net)
        char m[16];
        gPlayer.meso -= c->payMeso;
        Ui_FormatThousands(m, sizeof m, c->payMeso);
        snprintf(b, sizeof b, "Paid %s meso", m);
        Ui_Toast(b, TC_GOLD);
    }
    Rep_Lose(c->lossTown == 0xFF ? -1 : c->lossTown, c->lossPts);
    if (c->lossTown2 != 0xFF)                          // Spared: neither the King nor the Guild
        Rep_Lose(c->lossTown2, c->lossPts2);
}

bool Quest_TurnIn(int q, int choice, int pick)
{
    if (!Quest_Ready(q))
        return false;
    const QuestDef *d = &gQuests[q];
    if (d->choiceCount && (choice < 0 || choice >= d->choiceCount ||
                           !Quest_ChoiceOpen(&gQuestChoices[d->choiceFirst + choice], NULL, 0)))
        return false;
    if (d->choiceCount) {                           // a flagged option is the outcome, or isn't one
        int fc = Quest_FlagChoice(q);
        if (fc >= 0 ? choice != fc : choice >= Quest_ChoicesShown(q))
            return false;
    }
    if (d->pickCount && (pick < 0 || pick >= d->pickCount))
        return false;
    for (int g = 0; g < d->goalCount; g++) {
        const QuestGoal *goal = Goal(q, g);
        if (goal->kind == QGOAL_ITEM && goal->n > Credit(q, g))
            Inv_TakeKin(goal->target, goal->n - Credit(q, g));
    }
    gQuest.state[q] = QS_DONE;
    if (d->season)                                  // the festival / work order feats
        Feat_Add(FEAT_SEASONAL, 1);
    if (d->workSkill)
        Feat_Add(FEAT_WORK, 1);
    if (d->repeat || d->workSkill || IsBoard(d->giver))
        Daily_On(DAILY_NOTICE);
    Ach_QuestDone(q);                               // daily / weekly notices, the set feats
    Changed();
    Sfx_Play(SND_QUEST_DONE);
    gPlayer.meso += d->meso;
    gPlayer.grist += d->grist;
    LootFeed_Meso(d->meso);                     // the loot feed, top screen
    LootFeed_Grist(d->grist);
    for (int i = 0; i < d->rewCount; i++) {
        u16 it = gQuestRewards[d->rewFirst + i].item;
        if (GrantMount(it))
            continue;                               // a mount's deed: the mount itself, not the bag
        Mail_Overflow(it, Inv_Add(it, gQuestRewards[d->rewFirst + i].count), MSRC_QUEST);   // no room: mailed
    }
    if (d->pickCount) {                             // the chain's gear: the piece you picked
        u16 it = gQuestRewards[d->pickFirst + pick].item;
        Mail_Overflow(it, Inv_Add(it, 1), MSRC_QUEST);
    }
    u32 exp = Quest_Exp(q);
    Player_AddExp(exp);
    ExpFeed_Gain(exp);
    if (d->lifeSkill && d->lifeSkill - 1 < LIFE_COUNT) {   // a work order: the skill's own EXP
        u8 sk = d->lifeSkill - 1;
        u32 le = Quest_LifeExp(q);
        char b[56];
        if (Life_AddExp(sk, le))
            snprintf(b, sizeof b, "%s Lv %u", gLifeSkills[sk].name, gLife.level[sk]);
        else
            snprintf(b, sizeof b, "+%lu %s EXP", (unsigned long)le, gLifeSkills[sk].name);
        Ui_Toast(b, TC_GOLD);
    }
    // standing by the work: a recurring board notice less than a one-off, the arc and the delves more
    u32 rep = d->repeat ? REP_REPEAT : d->type == QTYPE_MAIN ? REP_MAIN : d->type == QTYPE_DELVE ? REP_DELVE : REP_QUEST;
    int town = Rep_Here();                       // turned in to its giver, in their town
    Rep_Add(town, rep);
    if (d->repeat)
        Vault_OnBoard();                         // the weekly chest's notices track
    SetFlags(d->sets, d->setCount);
    for (int g = 0; g < d->goalCount; g++) {           // whoever sent you hunting there tells you what
        const QuestGoal *goal = Goal(q, g);             // else lives there: its boss becomes a Journal entry
        if (goal->kind != QGOAL_KILL || goal->target >= MOB_SPECIES_COUNT || gMobHome[goal->target] == 0xFF)
            continue;
        const LevelInfo *li = &gLevels[gMobHome[goal->target]];
        for (int k = 0; k < BOSS_MAX; k++) {
            MobId s = li->bosses[k].species;
            if (s == MOB_NONE || Bestiary_Known(s) || Bestiary_Secret(s))
                continue;
            Bestiary_MarkKnown(s);
            char t[72];
            snprintf(t, sizeof t, "Word of %s in %s (Journal)", gMobNames[s], li->name);
            Ui_ToastFor(t, TC_GOLD, 60 * 4);
        }
    }
    u16 chosen = QUEST_NONE;                        // a choice's follow-up replaces the quest's own
    if (d->choiceCount) {
        const QuestChoice *c = &gQuestChoices[d->choiceFirst + choice];
        SetFlags(c->flagFirst, c->flagCount);
        TakeForChoice(c);                           // The Toll's price; a betrayal's lost standing
        chosen = c->next;
        Favor_Add(c->favorGod, c->favorN);          // a choice made on a god's behalf (Moander: the mist's "listen")
    }
    Favor_Add(d->favorGod, d->favorN);              // God's Favor (favor.h)
    if (d->lossTown != 0xFF)                        // standing the quest itself costs (reward rep_loss)
        Rep_Lose(d->lossTown, d->lossPts);
    ClearFlags(d->clears, d->clearCount);           // the Highest Morning gives your name back
    if (d->dawn && (sTrueDawn[q >> 3] >> (q & 7) & 1)) {   // done at the real dawn: Lathander more
        for (int g = 0; g < GOD_COUNT; g++)
            if (!strcmp(gGods[g].name, "Lathander"))
                Favor_Add((u8)g, 1);
        sTrueDawn[q >> 3] &= (u8)~(1 << (q & 7));
    }
    u8 scene = Quest_TurnInScene(q);
    if (scene != 0xFF)
        Scene_Queue(scene);                         // queued first: the zone's ending plays after it
    Quest_ZoneCheck(town);                          // the whole arc finished: the town's thanks (after the
                                                    // choice's flags, so its letter and ending see what you chose)
    Npc_FlagsChanged();                             // story NPCs shown / hidden by a flag (after the bubble)
    if (d->letterFrom)
        Mail_Story(q);                              // a letter follows (the next breadcrumb)
    // A choice's follow-up starts here: picking the option is taking it on (only a choice opens it: choiceOnly).
    // A plain `next` does not:
    // the packer gates each chain step on its predecessor, so turning this in makes the follow-up
    // available, and its giver offers it with its own text (ui_talk.c goes straight on to it when that is this NPC).
    if (chosen != QUEST_NONE && chosen < QUEST_COUNT && gQuest.state[chosen] == QS_NONE)
        Start(chosen);
    Ui_HeaderDirty();
    Save_RequestSoon();
    return true;
}

void Quest_Tick(void)
{
    for (int q = 0; q < QUEST_COUNT; q++)           // auto quests (story beats) start when they can
        if (gQuests[q].autoStart && Quest_Available(q))
            Start(q);
    // a dawn quest's place, reached before dawn: it counts once the dawn comes while you're still there
    u16 here = gLevel.info ? (u16)(gLevel.info - gLevels) : 0xFFFF;
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (!gQuests[q].dawn || gQuest.state[q] != QS_ACTIVE || DawnShut(q))
            continue;
        for (int g = 0; g < gQuests[q].goalCount; g++)
            if (Goal(q, g)->kind == QGOAL_VISIT && Goal(q, g)->where == here && gQuest.kills[q][g] < Goal(q, g)->n)
                Count(q, g, 1);
    }
}

// ------------------------------------------------------------------ goal hooks

static void Count(int q, int g, u16 add)
{
    const QuestGoal *goal = Goal(q, g);
    if (gQuest.kills[q][g] >= goal->n || DawnShut(q))
        return;
    gQuest.kills[q][g] = (u16)(gQuest.kills[q][g] + add > goal->n ? goal->n : gQuest.kills[q][g] + add);
    if (gQuests[q].dawn && Cal_Dawn((u32)time(NULL)) && Quest_Ready(q))
        sTrueDawn[q >> 3] |= (u8)(1 << (q & 7));   // finished at the real dawn
    Changed();
    char b[96];
    Quest_GoalText(q, g, b, sizeof b);
    if (gQuest.kills[q][g] >= goal->n)              // (the finished count only; it hid the header's chips)
        Ui_Toast(b, TC_GOLD);
    if (gQuest.kills[q][g] >= goal->n && goal->kind == QGOAL_BOSS && gQuests[q].bossScene != 0xFF)
        Scene_Queue(gQuests[q].bossScene);          // its boss down: a story film (Valderoth's tower)
    QuestFeed_Push((u16)(q * 4 + g), b, gQuest.kills[q][g] >= goal->n);   // and on the top screen, centred (questfeed.c)
    Save_RequestSoon();
}

void Quest_OnItemGained(u16 item)
{
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)
            continue;
        for (int g = 0; g < gQuests[q].goalCount; g++) {
            const QuestGoal *goal = Goal(q, g);
            int have = goal->kind == QGOAL_ITEM && goal->target == item ? Quest_Have(q, g) : -1;
            if (have < 1 || have > goal->n)
                continue;                           // not this item, or more than it needs already
            char b[96];
            Quest_GoalText(q, g, b, sizeof b);
            QuestFeed_Push((u16)(q * 4 + g), b, have >= goal->n);
        }
    }
}

static void Each(u8 kind, bool (*match)(const QuestGoal *, const void *), const void *arg)
{
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)
            continue;
        for (int g = 0; g < gQuests[q].goalCount; g++)
            if (Goal(q, g)->kind == kind && match(Goal(q, g), arg))
                Count(q, g, 1);
    }
}

static bool MatchTarget(const QuestGoal *g, const void *a) { return g->target == *(const u16 *)a; }
static bool MatchDungeon(const QuestGoal *g, const void *a)
{
    const u16 *df = a;
    return g->target == df[0] && df[1] >= g->where;
}

// its boss goal is met (or it's done): film.c Film_Unlocked, the Story tab's films
bool Quest_BossDone(int q)
{
    if (q < 0 || q >= QUEST_COUNT || gQuest.state[q] == QS_NONE)
        return false;
    if (gQuest.state[q] == QS_DONE)
        return true;
    for (int g = 0; g < gQuests[q].goalCount; g++)
        if (Goal(q, g)->kind == QGOAL_BOSS && Quest_Have(q, g) >= Goal(q, g)->n)
            return true;
    return false;
}

bool Quest_WantsBoss(int q, MobId species)
{
    return Recall_Wants(q, species) ||                  // a past battle, called back (recall.c)
           (!Recall_Holds(q) && Quest_BossOpen(q, species));
}

// night tests: a secret's goal line and where it sends the hero, whenever that changes
void Quest_TestLog(void)
{
    static char was[112];
    static u8 t;
    char b[80], now[112];
    if (++t % 32)
        return;
    for (int i = 0; i < QUEST_SECRET_COUNT; i++) {
        int q = gQuestSecrets[i].quest;
        if (q >= QUEST_COUNT || gQuest.state[q] != QS_ACTIVE)
            continue;
        Quest_GoalText(q, 0, b, sizeof b);
        int l = Quest_TargetLevel(q);
        snprintf(now, sizeof now, "%s, map %u%s", b, l >= 0 ? gLevels[l].zone : 0u, Quest_Secret(q) ? ", unknown" : "");
        if (strcmp(now, was)) {
            strcpy(was, now);
            Log("test: goal %s", now);
        }
    }
}

bool Quest_BossOpen(int q, MobId species)
{
    if (q < 0 || q >= QUEST_COUNT || gQuest.state[q] != QS_ACTIVE)
        return false;
    for (int g = 0; g < gQuests[q].goalCount; g++)
        if (Goal(q, g)->kind == QGOAL_BOSS && Goal(q, g)->target == species && Quest_Have(q, g) < Goal(q, g)->n)
            return true;
    return false;
}

bool Quest_KillsMet(int q)
{
    if (q < 0 || q >= QUEST_COUNT || gQuest.state[q] != QS_ACTIVE)
        return false;
    for (int g = 0; g < gQuests[q].goalCount; g++)
        if (Goal(q, g)->kind == QGOAL_KILL && Quest_Have(q, g) < Goal(q, g)->n)
            return false;
    return true;
}

bool Quest_AnyWantsBoss(MobId species)
{
    for (int q = 0; q < QUEST_COUNT; q++)
        if (gQuest.state[q] == QS_ACTIVE && Quest_WantsBoss(q, species))
            return true;
    return false;
}

// a hunt: the goal's item drops from its monster only, only while
// the quest wants it. The chance grows with the kills since the quest began (counted in the item goal's own counter,
// saved): once in huntKills on average, sure at two and a half times that.
static void Hunt(MobId species)
{
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)           // (perf, wave 4F) the state array first: it's small and
            continue;                               // in order, where each quest's definition is a big stride away
        const QuestDef *d = &gQuests[q];
        if (!d->huntKills || d->huntMob != species || DawnShut(q))
            continue;
        for (int g = 0; g < d->goalCount; g++) {
            const QuestGoal *goal = Goal(q, g);
            if (goal->kind != QGOAL_ITEM || goal->target != d->huntItem || Quest_Have(q, g) >= goal->n)
                continue;
            u32 k = gQuest.kills[q][g], e = d->huntKills;
            if (k < CREDITED - 1)
                gQuest.kills[q][g] = (u16)++k;
            if (k * 2 < e * 5 && Rng_Range(1000 * e) >= 400 + 835 * k / e)
                continue;
            if (!Inv_HasRoomFor(goal->target)) {    // (it waits: the next kill has it)
                Ui_Toast("Bag full", TC_RED);
                continue;
            }
            gQuest.kills[q][g] = 0;
            Fx_Spawn(FX_SPARKLE, FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y) - 24, false);
            WorldDrop_Item(goal->target);
            Save_RequestSoon();
        }
    }
}

bool Quest_HuntItem(u16 item)
{
    for (int q = 0; q < QUEST_COUNT; q++)
        if (gQuests[q].huntKills && gQuests[q].huntItem == item)
            return true;
    return false;
}

static bool Hunted(int q, u16 item) { return gQuests[q].huntKills && gQuests[q].huntItem == item; }

void Quest_OnKill(MobId species, bool boss)
{
    u16 s = species;
    Hunt(species);
    Each(QGOAL_KILL, MatchTarget, &s);
    if (boss)
        Each(QGOAL_BOSS, MatchTarget, &s);
}

void Quest_OnVisit(u32 level)
{
    for (int t = 0; sEndPending && t < REP_TOWN_COUNT; t++)   // a town's held ending, on walking in
        if ((sEndPending >> t) & 1 && gRepTowns[t].level == level) {
            sEndPending &= ~(1u << t);
            Scene_Queue(gRepTowns[t].endScene);
            Save_RequestSoon();
        }
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)
            continue;
        Supply(q, level);
        for (int g = 0; g < gQuests[q].goalCount; g++) {
            const QuestGoal *goal = Goal(q, g);
            if (goal->kind != QGOAL_VISIT || goal->where != level || gQuest.kills[q][g] >= goal->n)
                continue;
            if (DawnShut(q)) {                      // the place, but not the hour: it counts at dawn
                char b[64];
                snprintf(b, sizeof b, "%s: only at dawn", gQuests[q].name);
                Ui_Toast(b, TC_MUTED);
                continue;
            }
            Count(q, g, 1);
            if (gQuests[q].arriveScene != 0xFF)     // arriving plays the quest's scene (the shiny on the strand)
                Scene_Queue(gQuests[q].arriveScene);
        }
    }
    for (int i = 0; i < LATE_SCENE_COUNT; i++) {        // a scene still owed here (the same one queued twice plays once)
        const LateScene *s = &gLateScenes[i];
        bool ok = s->level == level;
        for (int k = 0; k < 3; k++)
            ok = ok && (s->need[k] == 0xFF || Quest_Flag(s->need[k]));
        for (int k = 0; k < 5; k++)
            ok = ok && (s->not[k] == 0xFF || !Quest_Flag(s->not[k]));
        if (ok)
            Scene_Queue(s->scene);
    }
}

static bool CaptureHere(const QuestGoal *goal)
{
    u16 here = gLevel.info ? (u16)(gLevel.info - gLevels) : 0xFFFF;
    u16 w = goal->where & ~QCAP_SHINY;
    return w == QCAP_ANYWHERE || w == here;
}

void Quest_OnCapture(MobId species, bool shiny)
{
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)
            continue;
        for (int g = 0; g < gQuests[q].goalCount; g++) {
            const QuestGoal *goal = Goal(q, g);
            if (goal->kind == QGOAL_CAPTURE && goal->target == species && CaptureHere(goal) &&
                (shiny || !(goal->where & QCAP_SHINY)))
                Count(q, g, 1);
        }
    }
}

MobId Quest_Follower(void)
{
    static u32 sAt = 0xFFFFFFFF;                    // recomputed when quest states change (Changed: sStamp)
    static MobId sWho = MOB_NONE;
    if (sAt != sStamp) {
        sAt = sStamp;
        sWho = MOB_NONE;
        for (int q = 0; q < QUEST_COUNT && sWho == MOB_NONE; q++)
            if (gQuest.state[q] == QS_ACTIVE && gQuests[q].follower != MOB_NONE)
                sWho = (MobId)gQuests[q].follower;
    }
    return sWho;
}

void Quest_OnSkill(u16 skill)
{
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)
            continue;
        for (int g = 0; g < gQuests[q].goalCount; g++) {
            const QuestGoal *goal = Goal(q, g);
            if (goal->kind == QGOAL_SKILL && goal->target == skill && gQuest.kills[q][g] < goal->n)
                Count(q, g, 1);
        }
    }
}

static bool PlaceShown(const NpcPlace *p) { return Npc_StoryPlace(p); }

// where this NPC stands now: here if they're here, else the place nearest on the world map, else the first place.
// (Pio stands at Cozy Farm and at the Wayfarer's Rest; a quest done in Rootwood Copse,
// next door to the Rest, said "Take it to Pio at Cozy Farm", the far side of the map.)
static int NpcLevel(int npc)
{
    if (npc < 0 || npc >= NPC_COUNT || gNpcs[npc].vision)
        return -1;
    int here = gLevel.info ? (int)(gLevel.info - gLevels) : -1, first = -1, best = -1;
    s32 bestD = 0x7FFFFFFF;
    const LevelInfo *h = here >= 0 ? &gLevels[here] : NULL;
    for (int l = 0; l < LEVEL_COUNT; l++)
        for (int k = 0; k < gLevels[l].npcCount; k++) {
            const NpcPlace *p = &gNpcPlaces[gLevels[l].npcFirst + k];
            if (p->npc != npc || !PlaceShown(p))
                continue;
            if (l == here)
                return l;
            if (first < 0)
                first = l;
            if (h && h->wx >= 0 && gLevels[l].wx >= 0) {
                s32 dx = gLevels[l].wx - h->wx, dy = gLevels[l].wy - h->wy, d = dx * dx + dy * dy;
                if (d < bestD) {
                    bestD = d;
                    best = l;
                }
            }
        }
    return best >= 0 ? best : first;
}

int Quest_NpcZone(int npc) { return NpcLevel(npc); }

u16 Quest_BoardZone(int q)
{
    if (q < 0 || q >= QUEST_COUNT)
        return 0;
    return gQuests[q].boardZone ? gQuests[q].boardZone : gQuest.state[q] == QS_ACTIVE ? sAtBoard[q] : 0;
}

static int BoardLevel(int npc, u16 zone)            // the map in that zone where this board stands, -1 none
{
    for (int l = 0; l < LEVEL_COUNT; l++) {
        if (gLevels[l].zone != zone)
            continue;
        for (int k = 0; k < gLevels[l].npcCount; k++) {
            const NpcPlace *p = &gNpcPlaces[gLevels[l].npcFirst + k];
            if (p->npc == npc && PlaceShown(p))
                return l;
        }
    }
    return -1;
}

// a board for a notice: its own board, not the nearest (the hand-in, the pin, the map, the tracker)
int Quest_NpcLevelFor(int q, int npc)
{
    u16 bz = IsBoard(npc) ? Quest_BoardZone(q) : 0;
    int l = bz ? BoardLevel(npc, bz) : -1;
    return l >= 0 ? l : NpcLevel(npc);
}

static int MobLevel(u16 species)        // here if it spawns on this map, else its home zone
{
    if (species >= MOB_SPECIES_COUNT)
        return -1;
    for (int i = 0; i < gMobCount; i++)
        if (gMobs[i].species == species && gLevel.info)
            return (int)(gLevel.info - gLevels);
    if (gMobHome[species] != 0xFF)
        return gMobHome[species];
    const LevelInfo *at;                // a boss with no home zone: its arena, or its dungeon's door
    if (!Boss_Find((MobId)species, &at, NULL))
        return -1;
    return at->dungeon < DUNGEON_COUNT && !(gLevel.info && gLevel.info->dungeon == at->dungeon)
         ? gDungeons[at->dungeon].entrance : (int)(at - gLevels);
}

// a boss goal: its arena, not the fields an ordinary one of its kind walks (Skelegon, the wyrm at the lair's mouth)
static int BossLevel(u16 species)
{
    const LevelInfo *at;
    if (species >= MOB_SPECIES_COUNT || !Boss_Find((MobId)species, &at, NULL))
        return MobLevel(species);
    return at->dungeon < DUNGEON_COUNT && !(gLevel.info && gLevel.info->dungeon == at->dungeon)
         ? gDungeons[at->dungeon].entrance : (int)(at - gLevels);
}

// goals with no one place get the
// best one: an item its droppers' ground (here if one walks here, else the one nearest the hero's level), a gathering
// job the nearest map with that kind of spot, a craft or a bought thing the nearest town, a class its trainer.
static int DropLevel(u16 item)
{
    static u16 sItem = ITEM_NONE, sLv;          // (the tables don't change; the hero's level does)
    static s16 sAt;
    for (int i = 0; i < gMobCount; i++)
        if (gMobs[i].species < MOB_SPECIES_COUNT && Drops_ListIndex(gMobs[i].species, item) >= 0 && gLevel.info)
            return (int)(gLevel.info - gLevels);
    if (item == sItem && gPlayer.level == sLv)
        return sAt;
    sItem = item;
    sLv = gPlayer.level;
    sAt = -1;
    s32 bd = 0x7FFF;
    for (int s = 0; s < MOB_SPECIES_COUNT; s++) {
        if (gMobHome[s] == 0xFF || Drops_ListIndex((MobId)s, item) < 0)
            continue;
        const LevelInfo *li = &gLevels[gMobHome[s]];
        s32 lv = li->mobLvMin ? (li->mobLvMin + li->mobLvMax) / 2 : gMobStats[s].level;
        s32 d = lv > gPlayer.level ? (lv - gPlayer.level) * 2 : gPlayer.level - lv;   // easier ground before harder
        if (d < bd) {
            bd = d;
            sAt = gMobHome[s];
        }
    }
    return sAt;
}

static int NearestNode(u8 node)         // the nearest map (through portals) where that kind of spot can be out
{
    static u16 queue[LEVEL_COUNT];
    static bool seen[LEVEL_COUNT];
    static s16 sFrom = -1, sAt;
    static u8 sNode = 0xFF;
    int here = gLevel.info ? (int)(gLevel.info - gLevels) : -1;
    if (here < 0)
        return -1;
    if (here == sFrom && node == sNode)
        return sAt;
    sFrom = (s16)here;
    sNode = node;
    sAt = -1;
    memset(seen, 0, sizeof seen);
    int head = 0, tail = 0;
    seen[here] = true;
    queue[tail++] = (u16)here;
    while (head < tail && sAt < 0) {
        int l = queue[head++];
        if ((gLevels[l].nodes >> node) & 1) {
            sAt = (s16)l;
            break;
        }
        for (int k = 0; k < gLevels[l].portalCount; k++) {
            const Portal *p = &gPortals[gLevels[l].portalFirst + k];
            if (p->dest < LEVEL_COUNT && !seen[p->dest] && Tower_Open(p)) {
                seen[p->dest] = true;
                queue[tail++] = p->dest;
            }
        }
    }
    return sAt;
}

static int NearestTown(void)            // here if this is one
{
    if (!gLevel.info || gLevel.info->town)
        return gLevel.info ? (int)(gLevel.info - gLevels) : -1;
    return Death_NearestTown((u32)(gLevel.info - gLevels), true);
}

static int TrainerLevel(void)           // the nearest by open road (the list's first was Leighwraldi's, the map's
{                                       // nearest to Oakhaven is Cresthill's, past The Toll's gate)
    static bool want[LEVEL_COUNT], seen[LEVEL_COUNT];
    static u16 queue[LEVEL_COUNT];
    static s16 sFrom = -1, sAt = -1;
    static u16 sLv;
    int here = gLevel.info ? (int)(gLevel.info - gLevels) : -1;
    if (here < 0)
        return -1;
    if (here == sFrom && gPlayer.level == sLv && sAt >= 0)
        return sAt;
    sFrom = (s16)here;
    sLv = gPlayer.level;
    sAt = -1;
    memset(want, 0, sizeof want);
    memset(seen, 0, sizeof seen);
    for (int n = 0; n < NPC_COUNT; n++) {
        int t = Trainer_ForNpc(n), l = t >= 0 && Trainer_Open(t) ? NpcLevel(n) : -1;
        if (l >= 0)
            want[l] = true;
    }
    int head = 0, tail = 0;
    seen[here] = true;
    queue[tail++] = (u16)here;
    while (head < tail) {
        int l = queue[head++];
        if (want[l]) {
            sAt = (s16)l;
            break;
        }
        for (int k = 0; k < gLevels[l].portalCount; k++) {
            const Portal *p = &gPortals[gLevels[l].portalFirst + k];
            if (p->dest < LEVEL_COUNT && !seen[p->dest] && Tower_Open(p)) {
                seen[p->dest] = true;
                queue[tail++] = p->dest;
            }
        }
    }
    return sAt;
}

static int LifeLevel(u16 skill)
{
    if (skill >= LIFE_COUNT)
        return -1;
    return gLifeSkills[skill].node != 0xFF ? NearestNode(gLifeSkills[skill].node)
         : gLifeSkills[skill].station != 0xFF ? NearestTown() : -1;
}

bool Quest_GoalMob(int q, MobId s)
{
    if (q < 0 || q >= QUEST_COUNT || s >= MOB_SPECIES_COUNT || Quest_Ready(q))
        return false;
    int g = Quest_NextGoal(q);
    if (g < 0)
        return false;
    const QuestGoal *goal = Goal(q, g);
    switch (goal->kind) {
    case QGOAL_KILL:
    case QGOAL_BOSS:
    case QGOAL_CAPTURE: return goal->target == s;
    case QGOAL_ITEM:    return Hunted(q, goal->target) ? gQuests[q].huntMob == s : Drops_ListIndex(s, goal->target) >= 0;
    default:            return false;
    }
}

bool Quest_GoalNpc(int q, int npc)
{
    if (q < 0 || q >= QUEST_COUNT)
        return false;
    if (Quest_Ready(q)) {                           // a board: only the notice's own
        u16 bz = IsBoard(npc) ? Quest_BoardZone(q) : 0;
        return Quest_HandInNpc(q) == npc && (!bz || (gLevel.info && gLevel.info->zone == bz));
    }
    int g = Quest_NextGoal(q);
    if (g < 0)
        return false;
    const QuestGoal *goal = Goal(q, g);
    if (goal->kind == QGOAL_CLASS) {
        int t = Trainer_ForNpc(npc);
        return t >= 0 && Trainer_Open(t);
    }
    return goal->kind == QGOAL_TALK && Quest_GoalTalkNpc(q, g) == npc;
}

int Quest_NextGoal(int q)
{
    const QuestDef *d = &gQuests[q];
    int first = -1;
    for (int g = 0; g < d->goalCount; g++)
        if (Quest_Have(q, g) < Goal(q, g)->n) {
            first = g;
            break;
        }
    if (first < 0)
        return -1;
    // goals are packed kill, boss, ..., dungeon, talk: The Chief Strategist read "Defeat Branded Mano 0/1" first,
    // with no word of the Rootworn Cellars where he is. A monster that lives in no zone: its dungeon goal first.
    const QuestGoal *f = Goal(q, first);
    if ((f->kind == QGOAL_KILL || f->kind == QGOAL_BOSS) && f->target < MOB_SPECIES_COUNT && gMobHome[f->target] == 0xFF)
        for (int g = first + 1; g < d->goalCount; g++)
            if (Goal(q, g)->kind == QGOAL_DUNGEON && Quest_Have(q, g) < Goal(q, g)->n)
                return g;
    return first;
}

int Quest_TargetLevel(int q)
{
    if (q < 0 || q >= QUEST_COUNT)
        return -1;
    if (Quest_Ready(q))
        return Quest_NpcLevelFor(q, Quest_HandInNpc(q));     // (a notice's own board, not the nearest)
    int g = Quest_NextGoal(q);
    if (g >= 0) {
        const QuestGoal *goal = Goal(q, g);
        switch (goal->kind) {
        case QGOAL_VISIT:
        case QGOAL_USE:     return goal->where < LEVEL_COUNT ? goal->where : -1;
        case QGOAL_TALK:    return Quest_NpcLevelFor(q, Quest_GoalTalkNpc(q, g));
        case QGOAL_KILL:    return MobLevel(goal->target);
        case QGOAL_BOSS:    return BossLevel(goal->target);
        case QGOAL_CAPTURE: {
            u16 w = goal->where & ~QCAP_SHINY;
            return w != QCAP_ANYWHERE && w < LEVEL_COUNT ? w : MobLevel(goal->target);
        }
        case QGOAL_DUNGEON: return goal->target < DUNGEON_COUNT ? gDungeons[goal->target].entrance : -1;
        case QGOAL_ITEM: {
            int l = Hunted(q, goal->target) ? MobLevel(gQuests[q].huntMob) : DropLevel(goal->target);
            return l >= 0 ? l : NearestTown();          // nothing drops it: bought, cooked or made
        }
        case QGOAL_LIFE:    return LifeLevel(goal->target);
        case QGOAL_SONG:    return goal->where != QCAP_ANYWHERE && goal->where < LEVEL_COUNT ? goal->where : NearestTown();
        case QGOAL_CLASS:   return TrainerLevel();
        default:            return -1;
        }
    }
    return -1;
}

// where the pin points: Quest_TargetLevel, but for a dungeon its first floor (the door is on the target's map), and
// inside it the floor below
int Quest_GuideLevel(int q)
{
    int to = Quest_TargetLevel(q), g = to >= 0 && !Quest_Ready(q) ? Quest_NextGoal(q) : -1, d = -1;
    if (g < 0)
        return to;
    const QuestGoal *goal = Goal(q, g);
    const LevelInfo *at;
    if (goal->kind == QGOAL_DUNGEON)
        d = goal->target;
    else if ((goal->kind == QGOAL_KILL || goal->kind == QGOAL_BOSS) && goal->target < MOB_SPECIES_COUNT &&
             gMobHome[goal->target] == 0xFF && Boss_Find((MobId)goal->target, &at, NULL) && at->dungeon < DUNGEON_COUNT)
        d = at->dungeon;
    if (d < 0 || d >= DUNGEON_COUNT || !gLevel.info)
        return to;
    int floor = gLevel.info->dungeon == d ? gLevel.info->dungeonFloor + 1 : 1;
    if (floor > 1 && goal->kind != QGOAL_DUNGEON)
        return to;                                      // (its boss's own floor)
    for (int l = 0; l < LEVEL_COUNT; l++)
        if (gLevels[l].dungeon == d && gLevels[l].dungeonFloor == floor)
            return l;
    return floor > 1 ? (int)(gLevel.info - gLevels) : to;
}

u8 Quest_GoalNode(int q)
{
    int g = q >= 0 && q < QUEST_COUNT && !Quest_Ready(q) ? Quest_NextGoal(q) : -1;
    return g >= 0 && Goal(q, g)->kind == QGOAL_LIFE && Goal(q, g)->target < LIFE_COUNT ? gLifeSkills[Goal(q, g)->target].node
                                                                                       : 0xFF;
}

// the hub tracker's quest (the world map pins its place too): ready to hand in first, then the most story-like quest in progress, the first of a rank (QA: the
// tracker showed a breadcrumb, "The Road South", by list order over the act quest)
int Quest_Pinned(void)
{
    if (sPinned >= 0 && (sPinned >= QUEST_COUNT || gQuest.state[sPinned] != QS_ACTIVE))
        sPinned = -1;                               // handed in (or gone): back to the tracker's own pick
    return sPinned;
}

void Quest_SetPinned(int q)
{
    sPinned = (s16)(q >= 0 && q < QUEST_COUNT && gQuest.state[q] == QS_ACTIVE ? q : -1);
    Changed();
    Save_RequestSoon();
}

bool Quest_CanAbandon(int q)
{
    const QuestDef *d = &gQuests[q];
    return q >= 0 && q < QUEST_COUNT && gQuest.state[q] == QS_ACTIVE && d->type != QTYPE_MAIN && !d->autoStart &&
           !d->choiceOnly && d->giver < NPC_COUNT;
}

void Quest_Abandon(int q)
{
    if (!Quest_CanAbandon(q))
        return;
    gQuest.state[q] = QS_NONE;
    memset(gQuest.kills[q], 0, sizeof gQuest.kills[q]);
    if (sPinned == q)
        sPinned = -1;
    char b[56];
    snprintf(b, sizeof b, "Abandoned: %s", gQuests[q].name);
    Ui_Toast(b, TC_MUTED);
    Changed();
    Save_RequestSoon();
}

u16 Quest_TypeIcon(int q)
{
    static const u16 k[QTYPE_COUNT] = { UI_ICON_QUEST_SIDE, UI_ICON_QUEST_MAIN, UI_ICON_QUEST_CLASS,
                                        UI_ICON_QUEST_NOTICE, UI_ICON_QUEST_DELVE };
    if (q < 0 || q >= QUEST_COUNT)
        return UI_ICON_QUEST_SIDE;
    u16 m = Quest_KindIcon(q);
    return m ? m : gQuests[q].type < QTYPE_COUNT ? k[gQuests[q].type] : UI_ICON_QUEST_SIDE;
}

// a festival notice: its festival's icon; a work order: the order form; a daily / weekly notice
u16 Quest_KindIcon(int q)
{
    if (q < 0 || q >= QUEST_COUNT)
        return 0;
    const QuestDef *d = &gQuests[q];
    if (d->season && d->season <= EVENT_COUNT) {
        static const struct { const char *key; u16 icon; } kFest[] = {
            { "frostfall", UI_ICON_QUEST_FROSTFALL }, { "night_of_veils", UI_ICON_QUEST_NIGHT_OF_VEILS },
            { "sowing_fair", UI_ICON_QUEST_SOWING_FAIR }, { "midsummer_fires", UI_ICON_QUEST_MIDSUMMER_FIRES },
            { "millbrook_harvest_fair", UI_ICON_QUEST_HARVEST_FAIR },
        };
        const char *key = gEvents[d->season - 1].key;
        for (u32 i = 0; key && i < sizeof kFest / sizeof kFest[0]; i++)
            if (!strcmp(key, kFest[i].key))
                return kFest[i].icon;
        return UI_ICON_QUEST_NOTICE;
    }
    if (d->workSkill)
        return UI_ICON_QUEST_WORK;
    if (d->repeat == 2)
        return UI_ICON_QUEST_WEEKLY;
    if (d->repeat == 1)
        return UI_ICON_QUEST_DAILY;
    return 0;
}

static int TrackedScan(void);
int Quest_Tracked(void)
{
    static HubKey sAt;
    static int sQ;
    HubKey now;
    HubKeyNow(&now);
    if (!HubKeySame(&sAt, &now)) {
        sQ = TrackedScan();
        sAt = now;
    }
    return sQ;
}

static int TrackedScan(void)
{
    if (Quest_Pinned() >= 0)
        return sPinned;
    int best = -1, rank = -1;
    for (int q = 0; q < QUEST_COUNT; q++)
        if (gQuest.state[q] == QS_ACTIVE) {
            if (Quest_Ready(q))
                return q;
            int r = rank < 3 ? Quest_StoryRank(q) : -1;
            if (r > rank)
                best = q, rank = r;
        }
    return best;
}

// the main story's next step before it's taken: every main quest
// offered now, or, while none is under way or offered, the lowest one waiting on a level (the Quests page lists them)
int Quest_MainOffers(u16 *out, int max)
{
    int n = 0, low = 0x7FFF;
    bool busy = false;
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuests[q].type != QTYPE_MAIN)
            continue;
        if (gQuest.state[q] == QS_ACTIVE)
            busy = true;
        else if (!gQuests[q].autoStart && Quest_Available(q)) {
            busy = true;
            if (n < max)
                out[n++] = (u16)q;
        }
    }
    if (busy)
        return n;
    for (int q = 0; q < QUEST_COUNT; q++)
        if (gQuests[q].type == QTYPE_MAIN && gQuests[q].lv < low && Quest_WaitsForLevel(q))
            low = gQuests[q].lv;
    for (int q = 0; q < QUEST_COUNT && n < max; q++)
        if (gQuests[q].type == QTYPE_MAIN && gQuests[q].lv == low && Quest_WaitsForLevel(q))
            out[n++] = (u16)q;
    return n;
}

// the main quest you are on: one under way (ready to hand in first, then the lowest), else the first offered / waiting
static int MainNowScan(void);
int Quest_MainNow(void)
{
    static HubKey sAt;
    static int sQ;
    HubKey now;
    HubKeyNow(&now);
    if (!HubKeySame(&sAt, &now)) {
        sQ = MainNowScan();
        sAt = now;
    }
    return sQ;
}

static int MainNowScan(void)
{
    int best = -1;
    for (int q = 0; q < QUEST_COUNT; q++)
        if (gQuests[q].type == QTYPE_MAIN && gQuest.state[q] == QS_ACTIVE) {
            if (Quest_Ready(q))
                return q;
            if (best < 0 || gQuests[q].lv < gQuests[best].lv)
                best = q;
        }
    u16 o;
    return best >= 0 ? best : Quest_MainOffers(&o, 1) ? o : -1;
}

// where the main quest you are on wants you (a map level), -1 nowhere known
int Quest_MainLevel(int q)
{
    if (q < 0 || q >= QUEST_COUNT)
        return -1;
    const QuestDef *d = &gQuests[q];
    int at = gQuest.state[q] == QS_ACTIVE ? Quest_TargetLevel(q) : d->giver < NPC_COUNT ? NpcLevel(Quest_GiverNpc(q)) : -1;
    int m = at >= 0 ? World_MapLevel(at) : -1;
    return m >= 0 ? m : at;
}

// nothing in progress: the quest an NPC offers now, for the tracker ("No quests yet" showed
// right after Getting Started while the Staffer had the next one). The most story-like offer, one given here first,
// then quest order; its giver must stand somewhere (*at = that level).
static int NextOfferScan(int *at);
int Quest_NextOffer(int *at)
{
    static HubKey sAt;
    static int sQ, sL, sHere = -2;
    int here = gLevel.info ? (int)(gLevel.info - gLevels) : -1;
    HubKey now;
    HubKeyNow(&now);
    if (!HubKeySame(&sAt, &now) || here != sHere) {
        sQ = NextOfferScan(&sL);
        sAt = now;
        sHere = here;
    }
    *at = sL;
    return sQ;
}

static int NextOfferScan(int *at)
{
    int best = -1, score = -1, here = gLevel.info ? (int)(gLevel.info - gLevels) : -1;
    *at = -1;
    for (int q = 0; q < QUEST_COUNT && score < 7; q++) {
        const QuestDef *d = &gQuests[q];
        if (d->autoStart || d->giver >= NPC_COUNT || d->boardZone || !Quest_Available(q))   // (a town's own notice: skipped)
            continue;
        int s = Quest_StoryRank(q) * 2;
        if (s + 1 <= score)
            continue;
        int l = NpcLevel(Quest_GiverNpc(q));
        if (l < 0)
            continue;
        s += l == here;
        if (s > score)
            best = q, score = s, *at = l;
    }
    return best;
}

// a quest in progress waits on a class (Standard Issue: "Choose a class at a trainer") and you're still a Beginner
bool Quest_ClassWanted(void)
{
    if (gPlayer.classId != CLASS_BEGINNER)
        return false;
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)
            continue;
        for (int g = 0; g < gQuests[q].goalCount; g++)
            if (Goal(q, g)->kind == QGOAL_CLASS)
                return true;
    }
    return false;
}

bool Quest_ShinyWanted(MobId species)
{
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)
            continue;
        for (int g = 0; g < gQuests[q].goalCount; g++) {
            const QuestGoal *goal = Goal(q, g);
            if (goal->kind == QGOAL_CAPTURE && goal->target == species && (goal->where & QCAP_SHINY) &&
                CaptureHere(goal) && gQuest.kills[q][g] < goal->n)
                return true;
        }
    }
    return false;
}
void Quest_OnLife(u8 skill)
{
    u16 s = skill;
    Each(QGOAL_LIFE, MatchTarget, &s);
    if (skill != LIFE_FARMING)                      // (farming counts by the plot: farm.c)
        Daily_On(DAILY_SKILL + skill);
}
// a song played: the song, where, the score
static bool MatchSong(const QuestGoal *g, const void *a)
{
    const u16 *v = a;
    int sg = g->target & 0xFF, mn = g->target >> 8;
    return (sg == 0xFF || sg == v[0]) && v[2] >= mn && (g->where == QCAP_ANYWHERE || g->where == v[1]);
}
void Quest_OnSong(int song, int level, int score)
{
    u16 v[3] = { (u16)song, (u16)level, (u16)score };
    Each(QGOAL_SONG, MatchSong, v);
}
void Quest_OnDungeon(int dungeon, int floor) { u16 df[2] = { (u16)dungeon, (u16)floor }; Each(QGOAL_DUNGEON, MatchDungeon, df); }

// a use goal for this item in this zone that still needs it
static bool UseGoal(u16 item, int *qq, int *gg)
{
    u16 here = gLevel.info ? (u16)(gLevel.info - gLevels) : 0xFFFF;
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)
            continue;
        for (int g = 0; g < gQuests[q].goalCount; g++) {
            const QuestGoal *goal = Goal(q, g);
            if (goal->kind == QGOAL_USE && goal->target == item && goal->where == here && gQuest.kills[q][g] < goal->n) {
                *qq = q;
                *gg = g;
                return true;
            }
        }
    }
    return false;
}

bool Quest_UseItemHere(u16 item) { int q, g; return UseGoal(item, &q, &g); }

bool Quest_OnUse(u16 item)
{
    int q, g;
    if (!UseGoal(item, &q, &g))
        return false;
    Count(q, g, 1);
    return true;
}

void Quest_GoalText(int q, int g, char *out, int n)
{
    const QuestGoal *goal = Goal(q, g);
    int have = Quest_Have(q, g);
    if (have > goal->n)
        have = goal->n;
    switch (goal->kind) {
    case QGOAL_KILL:    snprintf(out, n, "%s %d/%u", gMobNames[goal->target], have, goal->n); break;
    case QGOAL_BOSS: {
        const QuestSecret *s = SecretOf(q);               // called up with something: that first, and no name before it is met
        bool out_ = s && have < goal->n && Boss_Out((MobId)goal->target);
        if (s && have < goal->n && !out_)
            snprintf(out, n, "%s", s->how);
        else
            snprintf(out, n, "Defeat %s %d/%u", out_ && !gPlayer.mobKills[goal->target] ? s->what : gMobNames[goal->target], have, goal->n);
        break;
    }
    case QGOAL_ITEM:    snprintf(out, n, "%s %d/%u", gItems[goal->target].name, have, goal->n); break;
    case QGOAL_VISIT:   snprintf(out, n, "%s %s", have ? "Reached" : "Go to", gLevels[goal->where].name); break;
    case QGOAL_USE:     snprintf(out, n, "Use %s in %s %d/%u", gItems[goal->target].name, gLevels[goal->where].name, have, goal->n); break;
    case QGOAL_LIFE:    snprintf(out, n, "%s %d/%u", gLifeSkills[goal->target].name, have, goal->n); break;
    case QGOAL_MASTERY: snprintf(out, n, "%s level %d/%u", gLifeSkills[goal->target].name, have, goal->n); break;
    case QGOAL_DUNGEON: snprintf(out, n, "%s floor %u%s", gDungeons[goal->target].name, goal->where, have ? " (reached)" : ""); break;
    case QGOAL_CAPTURE: snprintf(out, n, "Net %s%s %d/%u", (goal->where & QCAP_SHINY) ? "a shiny " : "",
                                 gMobNames[goal->target], have, goal->n); break;
    case QGOAL_CLASS: {                                  // named by its hand-in's place: the trainers' yard
        int at = have ? -1 : NpcLevel(gQuests[q].turnIn);
        if (at >= 0)
            snprintf(out, n, "Choose a class in %s", gLevels[at].name);
        else
            snprintf(out, n, "%s", have ? "Trained in a class" : "Choose a class at a trainer");
        break;
    }
    case QGOAL_SKILL:   snprintf(out, n, "Use %s %d/%u", gSkills[goal->target].name, have, goal->n); break;
    case QGOAL_SONG: {                                   // "Play Harbor Shanty in Wayfarer's Rest (60+)"
        int sg = goal->target & 0xFF, mn = goal->target >> 8;
        const char *song = sg == 0xFF ? "a song" : Perform_SongName(sg);
        char at[40] = "";
        if (goal->where != QCAP_ANYWHERE && goal->where < LEVEL_COUNT)
            snprintf(at, sizeof at, " in %s", gLevels[goal->where].name);
        if (goal->n > 1)
            snprintf(out, n, "Play %s%s (%d+) %d/%u", song, at, mn, have, goal->n);
        else
            snprintf(out, n, "Play %s%s (%d+)", song, at, mn);
        break;
    }
    case QGOAL_TALK:
        if (gNpcs[goal->target].vision)            // never name a vision before it speaks
            snprintf(out, n, "%s", have ? "You heard the voice" : "???");
        else
            snprintf(out, n, "%s %s", have ? "Spoke with" : "Talk to", gNpcs[Quest_GoalTalkNpc(q, g)].name);
        break;
    default:            out[0] = 0; break;
    }
    if (gQuests[q].dawn && goal->kind != QGOAL_ITEM && goal->kind != QGOAL_TALK && out[0]) {   // (STORY.md 4b)
        int len = (int)strlen(out);
        snprintf(out + len, n - len, " at dawn");
    }
}

int Quest_ActiveCount(void)
{
    int n = 0;
    for (int q = 0; q < QUEST_COUNT; q++)
        n += gQuest.state[q] == QS_ACTIVE;
    return n;
}

// ------------------------------------------------------------------ daily stamp card

static u32 Today(void) { return (u32)time(NULL) / 86400u + (u32)(s32)gTest.dayAdd; }

// ------------------------------------------------------------------ seasonal notices + work orders

void Quest_Touch(void) { Changed(); }

u32 Quest_Exp(int q)
{
    const QuestDef *d = &gQuests[q];
    if (!d->expPm) {
        // (levelling is too fast) a side quest far below you pays less: full to 2 levels over it, then
        // 80 / 60 / 40 / 20 %, 10 % from 7 over. Main quests, quests under Lv 10 and a hero at the cap (Mastery): in full
        s32 over = (s32)gPlayer.level - (s32)d->lv - 2;
        if (over <= 0 || d->type == QTYPE_MAIN || d->lv < 10 || gPlayer.level >= PLAYER_LEVEL_CAP)
            return d->exp;
        return (u32)((u64)d->exp * (u32)(over > 4 ? 10 : 100 - 20 * over) / 100);
    }
    u32 e = (u32)((u64)Player_ExpToNext(gPlayer.level) * d->expPm / 1000u);
    return e ? e : 1;
}

u32 Quest_LifeExp(int q)
{
    const QuestDef *d = &gQuests[q];
    if (!d->lifeSkill || d->lifeSkill - 1 >= LIFE_COUNT)
        return 0;
    u8 lv = gLife.level[d->lifeSkill - 1];
    u32 e = (u32)((u64)Life_ExpToNext(lv ? lv : 1) * d->lifePm / 1000u);
    return e ? e : 1;
}

// a reward that is a Grist mount's deed (mounts.json, its "deed_<key>" icon): the hero owns and rides the mount
bool Quest_IsMountDeed(u16 item, bool *owned)
{
    for (int m = 0; item < ITEM_COUNT && m < MOUNT_COUNT; m++)
        if (gMounts[m].deed && gMounts[m].deed == gItemHash[item]) {
            if (owned)
                *owned = Mount_Owned(m);
            return true;
        }
    return false;
}

bool Quest_GrantMountDeed(u16 item)
{
    if (item >= ITEM_COUNT)
        return false;
    for (int m = 0; m < MOUNT_COUNT; m++)
        if (gMounts[m].deed && gMounts[m].deed == gItemHash[item]) {
            if (!Mount_Owned(m)) {
                Mount_Grant(m);
                char b[48];
                snprintf(b, sizeof b, "New mount: %s", gMounts[m].name);
                Ui_Toast(b, TC_EPIC);
            }
            return true;
        }
    return false;
}

// the day's task is
// gDailyCalendar's, the same for everyone; a hero who can't do it yet gets a hunt or any life games instead.
// tools/dailies_2026_12_26.py; content.py checks that no mechanic comes two days running, with or without replacements.
static u8 MonthOf(u32 day, int *mday)
{
    time_t t = (time_t)day * 86400;
    struct tm tm;
    gmtime_r(&t, &tm);
    if (mday)
        *mday = tm.tm_mday;
    return (u8)(tm.tm_mon + 1);
}

static bool CanReforgeOne(void)                     // a worn piece with a line to reforge, for a tenth of the purse
{
    for (int s = 0; s < SLOT_COUNT; s++)
        for (int k = 0; gPlayer.equip[s] < ITEM_COUNT && k < ENH_BONUS; k++)
            if (Enh_CanReforge(&gPlayer.equipEnh[s], k)
                && Enh_ReforgePrice(gPlayer.equip[s], gPlayer.equipEnh[s].rf) <= gPlayer.meso / 10)
                return true;
    return false;
}

static bool DailyCan(u8 kind)
{
    switch (kind) {
    case DAILY_DANCE: case DAILY_FEED: case DAILY_BRUSH: case DAILY_TRICK: case DAILY_PETBATTLE:
        return Companion_Count() > 0;
    case DAILY_GEAR:
        return CanReforgeOne();
    case DAILY_MARKET:
        return Market_FreeSlot() >= 0;
    case DAILY_CROFT:
        for (int a = 0; a < CROFT_STOCK_KINDS; a++)
            if (Croft_StockReady(a) > 0)
                return true;
        return false;
    default:
        return true;
    }
}

#define DAILY_LIFE_LV 15                            // (beta B11) under it: hunting tasks only

static u8 DailyTaskFor(u32 day)
{
    int md;
    u8 m = MonthOf(day, &md);
    if (gPlayer.level < DAILY_LIFE_LV)
        return day & 1 ? DAILY_T_DROP : DAILY_T_KILL;
    u8 t = gDailyCalendar[m - 1][md - 1];
    return DailyCan(gDailyTasks[t].kind) ? t : day & 1 ? DAILY_T_LIFE : DAILY_T_KILL;
}

// A card's looks are those of the month most of its 28 days fall in (known from its first day on)
static u8 CardMonth(u32 today, int stamps) { return MonthOf(today + 14 - (u32)stamps, NULL); }

static bool LookOwned(u16 it)
{
    if (Collect_Has(it) || Wardrobe_Has(it) || Inv_Count(it) || Storage_Has(it))
        return true;
    for (int s = 0; s < SLOT_COUNT; s++)
        if (gPlayer.cosmetic[s] == it)
            return true;
    return false;
}

u16 Daily_Look(int week)
{
    int at = (gDaily.card ? gDaily.card - 1 : 0) * 4 + week;
    for (int i = 0; i < DAILY_LOOKS; i++) {         // owned: the year's next one that isn't
        u16 it = gDailyLooks[(at + i) % DAILY_LOOKS];
        if (!LookOwned(it))
            return it;
    }
    return ITEM_NONE;
}

// the amount goes by the date alone, so it is the
// same for everyone and after any reload: gDailyAmounts beside the calendar, or the day's number for a replacement
u16 Daily_N(void)
{
    const DailyTask *t = &gDailyTasks[gDaily.task];
    if (!t->most)
        return t->n;
    int md;
    u8 m = MonthOf(gDaily.day, &md);
    if (gDailyCalendar[m - 1][md - 1] == gDaily.task)
        return gDailyAmounts[m - 1][md - 1];
    return (u16)(t->n + gDaily.day * 5u % (t->most - t->n + 1u));
}

void Daily_Text(char *out, int n)
{
    const DailyTask *t = &gDailyTasks[gDaily.task];
    u16 k = Daily_N();
    snprintf(out, n, k == 1 && t->one ? t->one : t->text, k);
}

void Daily_Check(void)
{
    u32 today = Today();
    if (today == gDaily.day || today < 1000)        // clock not set: no dailies
        return;
    if (today < gDaily.day) {                       // the clock went back: no second task for a day already
        if (gDaily.day - today > 31)                // had (a date that was far off put right: from here on)
            gDaily.day = today;
        return;
    }
    gDaily.day = today;
    gDaily.task = DailyTaskFor(today);
    if (gDailyTasks[gDaily.task].kind == DAILY_SKILL + LIFE_LOCKPICKING) {    // a coffer drops from 1 monster in 400: one
        u32 have = 0, want = Daily_N();                                        // comes with the task for each one missing
        for (int c = 1; c <= 3; c++) {
            u16 it = Coffer_OfTier(c);
            if (it != ITEM_NONE && Coffer_Level(it) <= gLife.level[LIFE_LOCKPICKING])
                have += Inv_Count(it) + Storage_Count(it);
        }
        if (have < want) {
            gDaily.gift = (u8)(want - have);
            Mail_Overflow(Coffer_OfTier(1), Inv_Add(Coffer_OfTier(1), gDaily.gift), MSRC_QUEST);
        }
    }
    gDaily.progress = 0;
    gDaily.done = false;
    if (gDaily.stamps >= 28)
        gDaily.stamps = 0;                          // a fresh card
    if (!gDaily.stamps || !gDaily.card)
        gDaily.card = CardMonth(today, gDaily.stamps);
    gDaily.popup = true;
    Save_RequestSoon();
}

#define STAMP_GRIST 10

static void Stamp(void)
{
    char b[48];
    gDaily.done = true;
    gDaily.stamps++;
    gPlayer.grist += STAMP_GRIST;                   // every stamp, on top of the card's milestone rewards
    snprintf(b, sizeof b, "Daily stamp! (%u/28) +%d Grist", gDaily.stamps, STAMP_GRIST);
    bool told = Onramp_Told(ONRAMP_DAILY);          // a new hero is paid without a word until Lv 5
    if (told)
        Ui_Toast(b, TC_GOLD);
    for (int i = 0; i < DAILY_REWARD_COUNT; i++) {
        const DailyReward *r = &gDailyRewards[i];
        if (r->stamps != gDaily.stamps)
            continue;
        gPlayer.meso += r->meso;
        gPlayer.grist += r->grist;
        for (int k = 0; k < r->itemCount; k++) {
            u16 it = gQuestRewards[r->itemFirst + k].item;
            Mail_Overflow(it, Inv_Add(it, gQuestRewards[r->itemFirst + k].count), MSRC_QUEST);
        }
        snprintf(b, sizeof b, "Stamp reward! (%u stamps)", r->stamps);
        if (told)
            Ui_Toast(b, TC_GOLD);
    }
    if (gDaily.stamps % 7 == 0) {
        u16 it = Daily_Look(gDaily.stamps / 7 - 1);
        if (it != ITEM_NONE) {
            Mail_Overflow(it, Inv_Add(it, 1), MSRC_QUEST);
            snprintf(b, sizeof b, "New look: %s", gItems[it].name);
        } else {
            gPlayer.grist += DAILY_LOOK_GRIST;
            snprintf(b, sizeof b, "Stamp reward! +%d Grist", DAILY_LOOK_GRIST);
        }
        if (told)
            Ui_Toast(b, TC_EPIC);
    }
    gDaily.popup = true;                            // show the card with the new stamp
    Ui_HeaderDirty();
    Save_RequestSoon();
}

static void DailyTick(u8 kind)
{
    if (gDaily.done || !gDaily.day || gDailyTasks[gDaily.task].kind != kind)
        return;
    if (++gDaily.progress >= Daily_N())
        Stamp();
}

// ------------------------------------------------------------------ the board's recurring notices

static u32 sRepeatDay, sRepeatWeek, sZoneDone;
u32 Quest_EndPending(void) { return sEndPending; }
void Quest_SetEndPending(u32 towns) { sEndPending = towns & ((1u << REP_TOWN_COUNT) - 1); }

void Quest_RepeatCapture(u32 *day, u32 *week, u32 *zoneDone)
{
    *day = sRepeatDay;
    *week = sRepeatWeek;
    *zoneDone = sZoneDone;
}

void Quest_RepeatApply(u32 day, u32 week, u32 zoneDone)
{
    sRepeatDay = day;
    sRepeatWeek = week;
    sZoneDone = zoneDone;
}

void Quest_RepeatCheck(void)
{
    u32 today = Today();
    if (today < 1000)                            // the clock not set: no dailies (as Daily_Check)
        return;
    u32 week = Cal_Week((u32)time(NULL));
    bool day = today != sRepeatDay, wk = week != sRepeatWeek;
    if (!day && !wk)
        return;
    if (today < sRepeatDay && sRepeatDay - today <= 31)
        day = false;                             // the clock went back a little: not a second round for a day had
    int n = 0;
    for (int q = 0; q < QUEST_COUNT; q++) {
        u8 r = gQuests[q].repeat;
        if (!r || gQuest.state[q] == QS_NONE)
            continue;                            // only what was taken up comes back (an untouched notice stays open)
        if ((r == 1 && day) || (r == 2 && wk)) {
            gQuest.state[q] = QS_NONE;
            memset(gQuest.kills[q], 0, sizeof gQuest.kills[q]);
            if (sPinned == q)
                sPinned = -1;
            n++;
        }
    }
    sRepeatDay = today;
    sRepeatWeek = week;
    Changed();                                   // a new day: the work orders' rotation moves on
    if (n) {
        Ui_Toast(n == 1 ? "A notice is back on the board" : "Notices are back on the board", TC_GOLD);
    }
    Save_RequestSoon();
}

bool Quest_ZoneDone(int town) { return town >= 0 && town < 32 && ((sZoneDone >> town) & 1); }

// q is one half of an either/or pair split by a story flag (one wants it set, the other unset: the
// Tempus blessings by fergus_betrayed) and the other half has been taken. A plain gate flag (toll_paid) has no twin.
static bool FlagIn(u16 first, u8 n, u16 f)
{
    for (int i = 0; i < n; i++)
        if (gQuestFlagRefs[first + i] == f)
            return true;
    return false;
}

static bool TwinTaken(int q)
{
    const QuestDef *d = &gQuests[q];
    if (!d->flagIfCount && !d->flagNotCount)
        return false;
    for (int r = 0; r < QUEST_COUNT; r++) {
        const QuestDef *e = &gQuests[r];
        if (r == q || gQuest.state[r] == QS_NONE)
            continue;
        for (int i = 0; i < d->flagIfCount; i++)
            if (FlagIn(e->flagNot, e->flagNotCount, gQuestFlagRefs[d->flagIf + i]))
                return true;
        for (int i = 0; i < d->flagNotCount; i++)
            if (FlagIn(e->flagIf, e->flagIfCount, gQuestFlagRefs[d->flagNot + i]))
                return true;
    }
    return false;
}

// Every quest of a town's arc finished: the zone's standing, paid once. A quest belongs to the town of the zone its
// giver stands in (a board notice to its board's zone); the recurring ones don't count, they come back.
void Quest_ZoneCheck(int town)
{
    if (town < 0 || town >= REP_TOWN_COUNT || (sZoneDone >> town) & 1)
        return;
    int all = 0;
    for (int q = 0; q < QUEST_COUNT; q++) {
        const QuestDef *d = &gQuests[q];
        if (d->repeat || d->season || d->type == QTYPE_CLASS || d->arcSkip)
            continue;                                // (a seasonal chain waits for its event: not part of the arc;
                                                     // arcSkip: an end-game errand given in an early town)
        if (d->classId != 0xFF && d->classId != gPlayer.classId && gQuest.state[q] != QS_DONE)
            continue;                                // another class's / origin's chain (org_mob_* at Pio's)
                                                     // can't be taken: it doesn't hold this hero's arc open
        if (d->choiceOnly && gQuest.state[q] == QS_NONE)
            continue;                                // the branch not chosen (act1_fergus, verge_riddle):
                                                     // its parent's choice holds the arc until it's made
        if (gQuest.state[q] == QS_NONE && TwinTaken(q))
            continue;                                // the other half of an either/or pair was taken
                                                     // (act3_tempus_fergus / _trial, split by fergus_betrayed)
        int at = Quest_NpcZone(Quest_GiverNpc(q));
        if (d->boardZone) {                          // a town's own notice: its board's map (boardZone is a
            at = -1;                                 // zone number, not a level index: it counted Peridot's notices
            for (int l = 0; l < LEVEL_COUNT && at < 0; l++)   // under Wayfarer's Rest and the rest under none)
                if (gLevels[l].zone == d->boardZone)
                    at = l;
        }
        if (at < 0 || at >= LEVEL_COUNT || gLevels[at].rep != town)
            continue;
        all++;
        if (gQuest.state[q] != QS_DONE)
            return;
    }
    if (all < 5)
        return;                                  // a handful of notices isn't an arc
    sZoneDone |= 1u << town;
    Rep_Add(town, REP_ZONE);
    char b[56];
    snprintf(b, sizeof b, "%s: the whole arc finished", gRepTowns[town].name);
    Ui_Toast(b, TC_EPIC);
    if (gRepTowns[town].payBody)                 // (ROADMAP "zone storyline payoffs") a letter from the town
        Mail_Send(MAIL_ZONE, (u16)town, NULL, NULL, 0, 0);
    if (gRepTowns[town].endScene != 0xFF) {      // and its ending plays, after the turn-in's own scene
        if (gLevel.info && (int)(gLevel.info - gLevels) == gRepTowns[town].level)
            Scene_Queue(gRepTowns[town].endScene);
        else                                     // away from the town (Hester's on Harvest Road, Pio's at
            sEndPending |= 1u << town;           // the farm): it plays when you next walk into the town, its people there
    }
    Changed();
}

void Daily_OnKill(void) { DailyTick(DAILY_KILL); }
void Daily_OnDrop(void) { DailyTick(DAILY_DROP); }
void Daily_OnLife(void) { DailyTick(DAILY_LIFE); }
void Daily_On(u8 kind) { DailyTick(kind); }

// ------------------------------------------------------------------ save

void Quest_Capture(QuestRowFn row, void *save, DailySave *d, u32 flags[QUEST_FLAG_SAVE])
{
    int pinned = Quest_Pinned();
    for (int q = 0; q < QUEST_SAVE_MAX; q++) {
        QuestSave *o = row(save, q);
        memset(o, 0, sizeof *o);
        if (q >= QUEST_COUNT)
            continue;
        o->hash = gQuestHash[q];
        o->state = gQuest.state[q];
        o->flags = (q == pinned ? 1 : 0) | ((sTrueDawn[q >> 3] >> (q & 7) & 1) << 1);
        memcpy(o->kills, gQuest.kills[q], sizeof o->kills);
    }
    *d = (DailySave){ gDaily.day, gDaily.stamps, gDaily.task, gDaily.done, gDaily.card, gDaily.progress, 0 };
    memset(flags, 0, sizeof(u32) * QUEST_FLAG_SAVE);
    for (int f = 0, k = 0; f < QUEST_FLAG_COUNT && k < QUEST_FLAG_SAVE; f++)
        if (Quest_Flag(f))
            flags[k++] = gQuestFlagHash[f];
}

// the ramp reached heroes in the middle of a quest: a goal that
// was met before it stays met, a goal under way keeps its count, and a hunt added to a quest whose every goal was met
// counts as found. Once, at the load of a save from before it (the bag is loaded already: item goals count it).
void Quest_FinishOld(void)
{
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)
            continue;
        bool met[3] = { false }, all = true;
        int n = gQuests[q].goalCount < 3 ? gQuests[q].goalCount : 3;
        for (int g = 0; g < n; g++) {
            const QuestGoal *goal = Goal(q, g);
            if (goal->was == QGOAL_NEW)
                continue;
            met[g] = Quest_Have(q, g) >= (goal->was ? goal->was : goal->n);
            all = all && met[g];
        }
        for (int g = 0; g < n; g++) {
            const QuestGoal *goal = Goal(q, g);
            if (!goal->was || (goal->was == QGOAL_NEW ? !all : !met[g]))
                continue;
            if (goal->kind == QGOAL_ITEM)
                gQuest.kills[q][g] = CREDITED | (goal->was == QGOAL_NEW ? goal->n : goal->n > goal->was ? goal->n - goal->was : 0);
            else if (gQuest.kills[q][g] < goal->n)
                gQuest.kills[q][g] = goal->n;
        }
    }
    Changed();
}

void Quest_Apply(QuestRowFn row, void *save, const DailySave *d, const u32 flags[QUEST_FLAG_SAVE])
{
    Quest_Reset();
    for (int i = 0; i < QUEST_SAVE_MAX; i++) {
        const QuestSave *in = row(save, i);
        sFromSave[i] = -1;                              // each row's quest, for Quest_ApplyOrder
        if (!in->hash)
            continue;
        int q = i < QUEST_COUNT && gQuestHash[i] == in->hash ? i : 0;   // (its own place, unless quests came in between)
        while (q < QUEST_COUNT && gQuestHash[q] != in->hash)
            q++;
        if (q >= QUEST_COUNT)
            continue;
        gQuest.state[q] = in->state;
        memcpy(gQuest.kills[q], in->kills, sizeof gQuest.kills[q]);
        sFromSave[i] = (s16)q;
        if (in->flags & 1)
            sPinned = (s16)q;
        if (in->flags & 2)
            sTrueDawn[q >> 3] |= (u8)(1 << (q & 7));
    }
    gDaily.day = d->day;
    gDaily.stamps = d->stamps > 28 ? 28 : d->stamps;
    gDaily.task = d->task < DAILY_TASK_COUNT ? d->task : 0;
    gDaily.done = d->done;
    gDaily.card = d->month <= 12 ? d->month : 0;
    if (!gDaily.card && gDaily.day)                     // (a card begun before the looks: by its first day)
        gDaily.card = CardMonth(gDaily.day, gDaily.stamps);
    gDaily.gift = 0;
    gDaily.progress = d->progress;
    for (int k = 0; k < QUEST_FLAG_SAVE; k++)
        for (int f = 0; f < QUEST_FLAG_COUNT && flags[k]; f++)
            if (gQuestFlagHash[f] == flags[k])
                Quest_SetFlag(f);
    // a game closed during Brann's class scene kept his quest but not the flag the scene sets: no trainer taught
    for (int q = 0; q < QUEST_COUNT; q++)
        if (gQuests[q].arriveScene == SCENE_BRANN_CLASSES && (gQuest.state[q] == QS_DONE || Quest_Ready(q)))
            Quest_SetFlag(QFLAG_CLASSES_EXPLAINED);
    for (int i = 0; i < LATE_FLAG_COUNT; i++) {         // flags newer than the quests an older save has done
        const LateFlag *f = &gLateFlags[i];
        if (gQuest.state[f->quest] == QS_DONE &&
            (f->unless == 0xFF || !Quest_Flag(f->unless) || (f->orQuest != 0xFFFF && gQuest.state[f->orQuest] == QS_DONE)))
            Quest_SetFlag(f->flag);
    }
    // the council killed under the old rule: that flag came just now, so the hero's ending, if it was handed out already,
    // goes back and the plague's takes its place (its quests are automatic)
    if (Quest_Flag(QFLAG_SPELLPLAGUE_PATH) && Quest_Flag(QFLAG_COUNCIL_FELL) && gQuest.state[QUEST_HERO_ENDING] == QS_ACTIVE)
        gQuest.state[QUEST_HERO_ENDING] = QS_NONE;
    Changed();
}

// (save v92) the taken order and the board each notice was taken at, row for row with Quest_Capture's
void Quest_CaptureOrder(QuestOrderSave out[QUEST_SAVE_MAX])
{
    memset(out, 0, sizeof(QuestOrderSave) * QUEST_SAVE_MAX);
    for (int q = 0; q < QUEST_COUNT; q++)
        if (gQuest.state[q] == QS_ACTIVE)
            out[q] = (QuestOrderSave){ sSeq[q], sAtBoard[q] };
}

// Older saves (zeros): the quests under way take their places in quest order, under any taken since; a notice of every
// board taken before then belongs to the nearest board (as it did)
void Quest_ApplyOrder(const QuestOrderSave in[QUEST_SAVE_MAX])
{
    for (int i = 0; i < QUEST_SAVE_MAX; i++) {
        int q = sFromSave[i];
        if (q >= 0 && gQuest.state[q] == QS_ACTIVE) {
            sSeq[q] = in[i].seq;
            sAtBoard[q] = in[i].board;
        }
    }
    u16 unknown = 0, top = 0;
    for (int q = 0; q < QUEST_COUNT; q++)
        if (gQuest.state[q] == QS_ACTIVE)
            unknown += !sSeq[q];
    for (int q = 0, n = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] != QS_ACTIVE)
            continue;
        u32 s = sSeq[q] ? (u32)sSeq[q] + unknown : (u32)++n;
        sSeq[q] = (u16)(s < 0xFFFE ? s : 0xFFFE);
        if (sSeq[q] > top)
            top = sSeq[q];
    }
    sSeqNext = (u16)(top + 1);
    Changed();
}

u16 Quest_Seq(int q) { return q >= 0 && q < QUEST_COUNT && gQuest.state[q] == QS_ACTIVE ? sSeq[q] : 0; }

// Uri's Dawn-Glass: only where a dawn quest under way wants you (its place, or where its cub is)
bool Quest_DawnGlassUse(void)
{
    u16 here = gLevel.info ? (u16)(gLevel.info - gLevels) : 0xFFFF;
    bool place = false;
    for (int q = 0; q < QUEST_COUNT && !place; q++) {
        if (!gQuests[q].dawn || gQuest.state[q] != QS_ACTIVE)
            continue;
        for (int g = 0; g < gQuests[q].goalCount; g++) {
            const QuestGoal *goal = Goal(q, g);
            if ((goal->kind == QGOAL_VISIT && goal->where == here) ||
                (goal->kind == QGOAL_CAPTURE && (goal->where & ~QCAP_SHINY) == here))
                place = true;
        }
    }
    if (!place) {
        Ui_Toast("The glass stays dark here", TC_MUTED);
        return false;
    }
    sGlassUntil = (u32)time(NULL) + DAWN_GLASS_SECS;
    Ui_Toast("Dawn comes, for a while", TC_GOLD);
    Changed();
    return true;
}

// ------------------------------------------------------------------ chains (the Quests page's "Part 2 of 4")
// sPrev[q]: the step before q (a quest whose next / choice starts it, else its one requirement); sNext[q]: the step
// after (its first next, else its first choice's next, else the first quest that has q as its only requirement).
static u16 sPrev[QUEST_COUNT], sNext[QUEST_COUNT];
static bool sChainBuilt;

static void BuildChains(void)
{
    for (int q = 0; q < QUEST_COUNT; q++)
        sPrev[q] = sNext[q] = QUEST_NONE;
    for (int p = 0; p < QUEST_COUNT; p++) {
        const QuestDef *d = &gQuests[p];
        for (int k = 0; k < d->nextCount; k++) {
            u16 n = gQuestLinks[d->nextFirst + k];
            if (n < QUEST_COUNT && sPrev[n] == QUEST_NONE && n != p)
                sPrev[n] = (u16)p;
            if (n < QUEST_COUNT && sNext[p] == QUEST_NONE && n != p)
                sNext[p] = n;
        }
        for (int k = 0; k < d->choiceCount; k++) {
            u16 n = gQuestChoices[d->choiceFirst + k].next;
            if (n < QUEST_COUNT && sPrev[n] == QUEST_NONE && n != p)
                sPrev[n] = (u16)p;
            if (n < QUEST_COUNT && sNext[p] == QUEST_NONE && n != p)
                sNext[p] = n;
        }
    }
    for (int q = 0; q < QUEST_COUNT; q++) {
        const QuestDef *d = &gQuests[q];
        if (d->reqCount != 1)
            continue;
        u16 r = gQuestLinks[d->reqFirst];
        if (r >= QUEST_COUNT || r == q)
            continue;
        if (sPrev[q] == QUEST_NONE)
            sPrev[q] = r;
        if (sNext[r] == QUEST_NONE)
            sNext[r] = (u16)q;
    }
    sChainBuilt = true;
}

bool Quest_ChainPos(int q, int *part, int *total)
{
    if (q < 0 || q >= QUEST_COUNT)
        return false;
    if (!sChainBuilt)
        BuildChains();
    int back = 0, on = 0;
    for (u16 p = sPrev[q]; p != QUEST_NONE && back < 64; p = sPrev[p])
        back++;
    for (u16 n = sNext[q]; n != QUEST_NONE && on < 64; n = sNext[n]) {
        if (gQuests[n].classId != 0xFF && gQuests[n].classId != gPlayer.classId)
            break;                                  // (another class's branch)
        on++;
    }
    if (back + on == 0 || back >= 64 || on >= 64)
        return false;
    *part = back + 1;
    *total = back + 1 + on;
    return true;
}
