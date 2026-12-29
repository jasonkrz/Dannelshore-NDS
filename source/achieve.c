#include "lootfeed.h"
#include "achieve.h"
#include "petbattle.h"
#include "dungeon.h"
#include "festival.h"
#include "eventgame.h"
#include <stdio.h>
#include <string.h>

#include "inventory.h"
#include "life.h"
#include "mail.h"
#include "onramp.h"
#include "market.h"
#include "player.h"
#include "quest.h"
#include "save.h"
#include "titles.h"
#include "text.h"
#include "ui_common.h"
#include "world.h"
#include "gen/assets.h"
#include "gen/tables.h"

u32 gFeatCount[FEAT_COUNTERS];
_Static_assert(ACH_COUNT <= ACH_SAVE_SLOTS && ACH_COUNT < 128, "feats: the save's slots, and sTitle / Ach_Order are 8-bit");
static u8 sDone[ACH_COUNT], sClaimed[ACH_COUNT];
static u8 sSlayDmg[SLAY_GROUPS], sSlayMeso[SLAY_GROUPS];   // slayer feats done: % by group
static u16 sSeq[ACH_COUNT], sSeqNext;    // unlock order (newest feats on top)
static bool sOrderDirty = true;
static s8 sTitle = -1;
static s16 sUnclaimed = -1;         // done, reward not taken: cached for the Journal's "!" (-1 = count again)
static bool sPrimed;                // first check after a load is silent (no toast flood)

void Ach_Reset(void)
{
    memset(gFeatCount, 0, sizeof gFeatCount);
    memset(sDone, 0, sizeof sDone);
    memset(sClaimed, 0, sizeof sClaimed);
    sUnclaimed = -1;
    memset(sSeq, 0, sizeof sSeq);
    memset(sSlayDmg, 0, sizeof sSlayDmg);
    memset(sSlayMeso, 0, sizeof sSlayMeso);
    sSeqNext = 0;
    sOrderDirty = true;
    sTitle = -1;
    sPrimed = false;
}

// (perf) Ach_Tick asks every feat not yet done, once a second: the sums several feats share (all kills, the
// species, the slay groups, quests done, zones seen) were walked again for each (4.3 ms in Oakhaven). During a tick
// they're worked out once, on first use; nothing they count changes inside the tick.
static bool sTickMemo;
static u8 sMemoHave;
static u32 sMemoKills, sMemoSpecies, sMemoShiny, sMemoQuests, sMemoZones, sMemoSlay[SLAY_GROUPS];
enum { MEMO_KILLS = 1, MEMO_SPECIES = 2, MEMO_SHINY = 4, MEMO_QUESTS = 8, MEMO_ZONES = 16, MEMO_SLAY = 32 };

static u32 SumKills(void)   { u32 v = 0; for (int m = 0; m < MOB_SPECIES_COUNT; m++) v += gPlayer.mobKills[m]; return v; }
static u32 SumSpecies(void) { u32 v = 0; for (int m = 0; m < MOB_SPECIES_COUNT; m++) v += gPlayer.mobKills[m] != 0; return v; }
static u32 SumShiny(void)   { u32 v = 0; for (int m = 0; m < MOB_SPECIES_COUNT; m++) v += gPlayer.shinyKills[m]; return v; }
static u32 SumQuests(void)  { u32 v = 0; for (int q = 0; q < QUEST_COUNT; q++) v += gQuest.state[q] == QS_DONE; return v; }
static u32 SumZones(void)   { u32 v = 0; for (u32 l = 0; l < LEVEL_COUNT; l++) v += World_Visited(l); return v; }
static u32 SumSlay(u8 g)
{
    u32 v = 0;
    for (int m = 0; m < MOB_SPECIES_COUNT; m++)
        if (gMobSlay[m][0] == g || gMobSlay[m][1] == g)
            v += gPlayer.mobKills[m];
    return v;
}
#define MEMO(bit, var, expr) (sTickMemo ? ((sMemoHave & (bit)) ? (var) : (sMemoHave |= (bit), (var) = (expr))) : (expr))

static u32 SlayMemo(u8 g)
{
    if (!sTickMemo || g >= SLAY_GROUPS)
        return SumSlay(g);
    if (!(sMemoHave & MEMO_SLAY)) {
        memset(sMemoSlay, 0, sizeof sMemoSlay);
        for (int m = 0; m < MOB_SPECIES_COUNT; m++) {
            u8 g0 = gMobSlay[m][0], g1 = gMobSlay[m][1];
            if (g0 < SLAY_GROUPS)
                sMemoSlay[g0] += gPlayer.mobKills[m];
            if (g1 != g0 && g1 < SLAY_GROUPS)
                sMemoSlay[g1] += gPlayer.mobKills[m];
        }
        sMemoHave |= MEMO_SLAY;
    }
    return sMemoSlay[g];
}

u32 Ach_Progress(int a)
{
    u32 v = 0;
    switch (gAchs[a].track) {
    case ACHT_LEVEL:   return gPlayer.level;
    case ACHT_KILLS:   return MEMO(MEMO_KILLS, sMemoKills, SumKills());
    case ACHT_SPECIES: return MEMO(MEMO_SPECIES, sMemoSpecies, SumSpecies());
    case ACHT_SHINY:   return MEMO(MEMO_SHINY, sMemoShiny, SumShiny());
    case ACHT_OFFLINE: return gPlayer.offlineKills;
    case ACHT_LIFE_LEVEL: for (int s = 0; s < LIFE_COUNT; s++) if (gLife.level[s] > v) v = gLife.level[s]; return v;
    case ACHT_LIFE_TOTAL: for (int s = 0; s < LIFE_COUNT; s++) v += gLife.level[s]; return v;
    case ACHT_CRAFTED:    return gFeatCount[FEAT_CRAFTED];
    case ACHT_MASTERWORK: return gFeatCount[FEAT_MASTERWORK];
    case ACHT_SCROLL_OK:  return gFeatCount[FEAT_SCROLL_OK];
    case ACHT_SCROLL_FAIL: return gFeatCount[FEAT_SCROLL_FAIL];
    case ACHT_MARKET:  return gMarket.earned;
    case ACHT_QUESTS:  return MEMO(MEMO_QUESTS, sMemoQuests, SumQuests());
    case ACHT_ZONES:   return MEMO(MEMO_ZONES, sMemoZones, SumZones());
    case ACHT_GATHERED: return gFeatCount[FEAT_GATHERED];
    case ACHT_TRAPPED: for (int t = 0; t < TRAP_COUNT; t++) v += gLife.trapCatches[t]; return v;
    case ACHT_MESO:    return gPlayer.meso;
    case ACHT_DEPTH:   for (int d = 0; d < DUNGEON_COUNT; d++) if (Dungeon_Best(d) > v) v = Dungeon_Best(d); return v;
    case ACHT_DUNGEONS: return gFeatCount[FEAT_DUNGEONS];
    case ACHT_SLAY:    return SlayMemo(gAchs[a].slay);
    case ACHT_SEASONAL:   return gFeatCount[FEAT_SEASONAL];
    case ACHT_WORK_ORDERS: return gFeatCount[FEAT_WORK];
    case ACHT_WORLDBOSS:  return gFeatCount[FEAT_WORLDBOSS];
    case ACHT_HARD:       return gFeatCount[FEAT_HARD];
    case ACHT_EGGED:      return gFeatCount[FEAT_EGGED];
    // the festival feats (festival.h gFestLife)
    case ACHT_FEST_TASKS: return gAchs[a].fest && gAchs[a].fest <= FEST_LIFE ? gFestLife.tasks[gAchs[a].fest - 1] : 0;
    case ACHT_FEST_BOSS:  return gAchs[a].fest && gAchs[a].fest <= FEST_LIFE ? gFestLife.boss[gAchs[a].fest - 1] : 0;
    case ACHT_FEST_SIG:   return gAchs[a].fest && gAchs[a].fest <= FEST_LIFE ? gFestLife.sig[gAchs[a].fest - 1] : 0;
    case ACHT_FEST_META:
        for (int b = 0; b < ACH_COUNT; b++)
            v += b != a && sDone[b] && gAchs[b].group == gAchs[a].group && gAchs[b].track != ACHT_FEST_META;
        return v;
    case ACHT_FEST_GIFTS: return (u32)__builtin_popcount(gFestLife.giftsEver);
    case ACHT_PC_PIE:     return gEventGame.pcWins & 1;
    case ACHT_PC_CAKE:    return (gEventGame.pcWins >> 1) & 1;
    case ACHT_FIRES_HEART: return (u32)Festival_FiresLit(4, NULL);
    case ACHT_FIRES_BAD:  return (u32)Festival_FiresLit(3, NULL);
    case ACHT_FEST_YEAR:
        for (int b = 0; b < ACH_COUNT; b++)
            v += sDone[b] && gAchs[b].track == ACHT_FEST_META;
        return v;
    case ACHT_DAILY:      return gFeatCount[FEAT_DAILY];
    case ACHT_WEEKLY:     return gFeatCount[FEAT_WEEKLY];
    case ACHT_BOARD_SET:  return (u32)__builtin_popcount(gFeatCount[FEAT_SET_BOARDS]);
    case ACHT_WEEKLY_SET: return (u32)__builtin_popcount(gFeatCount[FEAT_SET_WEEKLIES]);
    case ACHT_PET_WINS:   return Pb_Wins();
    case ACHT_PET_TAMERS: return (u32)Pb_TamersBeaten();
    case ACHT_PET_MAX:    return (u32)Pb_MaxLevelPets();
    }
    return 0;
}

// a board notice handed in counts toward the notice feats; one in a set (gAchSets) marks its bit
void Ach_QuestDone(int q)
{
    const QuestDef *d = &gQuests[q];
    if (d->repeat == 1)
        Feat_Add(FEAT_DAILY, 1);
    else if (d->repeat == 2)
        Feat_Add(FEAT_WEEKLY, 1);
    for (int i = 0; i < ACH_SET_QUESTS; i++)
        if (gAchSets[i].quest == q)
            gFeatCount[gAchSets[i].counter] |= 1u << gAchSets[i].bit;
}

static void SlayRebuild(void)
{
    memset(sSlayDmg, 0, sizeof sSlayDmg);
    memset(sSlayMeso, 0, sizeof sSlayMeso);
    for (int a = 0; a < ACH_COUNT; a++)
        if (sDone[a] && gAchs[a].slay && gAchs[a].slay < SLAY_GROUPS) {
            sSlayDmg[gAchs[a].slay] += gAchs[a].slayDmg;
            sSlayMeso[gAchs[a].slay] += gAchs[a].slayMeso;
        }
}

s32 Ach_SlayDmgPct(u16 species)
{
    return species < MOB_SPECIES_COUNT ? sSlayDmg[gMobSlay[species][0]] + sSlayDmg[gMobSlay[species][1]] : 0;
}

s32 Ach_SlayMesoPct(u16 species)
{
    return species < MOB_SPECIES_COUNT ? sSlayMeso[gMobSlay[species][0]] + sSlayMeso[gMobSlay[species][1]] : 0;
}

bool Ach_Done(int a) { return sDone[a]; }
bool Ach_Claimed(int a) { return sClaimed[a]; }

int Ach_DoneCount(void)
{
    int n = 0;
    for (int a = 0; a < ACH_COUNT; a++)
        n += sDone[a];
    return n;
}

int Ach_Unclaimed(void)
{
    if (sUnclaimed < 0) {               // (after a load / reset) the saved feats, once
        int n = 0;
        for (int a = 0; a < ACH_COUNT; a++)
            n += sDone[a] && !sClaimed[a];
        sUnclaimed = (s16)n;
    }
    return sUnclaimed;
}

bool Ach_Claim(int a)
{
    if (a < 0 || a >= ACH_COUNT || !sDone[a] || sClaimed[a])
        return false;
    sClaimed[a] = 1;
    sUnclaimed = -1;
    gPlayer.grist += gAchs[a].grist;
    gPlayer.meso += gAchs[a].meso;
    LootFeed_Grist(gAchs[a].grist);              // the loot feed, top screen
    LootFeed_Meso(gAchs[a].meso);
    bool owned = false;
    if (gAchs[a].item != ITEM_NONE && Quest_IsMountDeed(gAchs[a].item, &owned)) {
        if (!owned)                                   // a mount (A Year in Dannelshore: the Herald's Carriage)
            Quest_GrantMountDeed(gAchs[a].item);
    } else if (gAchs[a].item != ITEM_NONE) {         // the big feats give a Bag Expansion coupon
        u16 left = Inv_Add(gAchs[a].item, 1);
        if (left)
            Mail_Overflow(gAchs[a].item, left, MSRC_QUEST);   // no room: it waits at the mailbox
        else
            LootFeed_Item(gAchs[a].item, 1);
    }
    Ui_HeaderDirty();
    Save_RequestSoon();
    return true;
}

int Ach_Title(void) { return sTitle; }

bool Ach_SetTitle(int a)
{
    if (a >= 0 && (a >= ACH_COUNT || !sClaimed[a] || !gAchs[a].title))
        return false;
    if (sTitle >= 0 && a < 0)
        Titles_OnAchWorn(sTitle, false);        // taken off: off the name tag too
    sTitle = (s8)a;
    if (a >= 0)
        Titles_OnAchWorn(a, true);              // worn: shown on the name tag (titles.h)
    Player_RecalcStats();
    Save_RequestSoon();
    return true;
}

void Ach_AddMods(StatBlock *s)
{
    if (sTitle < 0)
        return;
    const AchDef *d = &gAchs[sTitle];
    for (int i = 0; i < d->modCount; i++)
        s->v[d->mods[i].stat] += d->mods[i].value;
}

void Ach_Tick(void)
{
    sTickMemo = true;
    sMemoHave = 0;
    for (int a = 0; a < ACH_COUNT; a++) {
        if (sDone[a] || Ach_Progress(a) < gAchs[a].n)
            continue;
        sDone[a] = 1;
        sUnclaimed = -1;
        sSeq[a] = ++sSeqNext;
        sOrderDirty = true;
        if (gAchs[a].slay)
            SlayRebuild();
        if (sPrimed) {
            char b[48];
            snprintf(b, sizeof b, "Feat: %s! (Journal)", gAchs[a].name);
            if (Onramp_Told(ONRAMP_FEATS))          // a new hero: summed up at Lv 4
                Ui_Toast(b, TC_GOLD);
            Save_RequestSoon();
        }
    }
    sTickMemo = false;
    sPrimed = true;
}

int Ach_Order(int row)
{
    static u8 order[ACH_COUNT];
    if (sOrderDirty) {
        int n = 0;
        for (int a = 0; a < ACH_COUNT; a++)          // done: newest unlock first (old saves: seq 0, list order)
            if (sDone[a]) {
                int i = n++;
                while (i > 0 && sSeq[order[i - 1]] < sSeq[a]) {
                    order[i] = order[i - 1];
                    i--;
                }
                order[i] = (u8)a;
            }
        for (int a = 0; a < ACH_COUNT; a++)          // then the rest, in list order
            if (!sDone[a])
                order[n++] = (u8)a;
        sOrderDirty = false;
    }
    return row >= 0 && row < ACH_COUNT ? order[row] : 0;
}

void Ach_Capture(u32 count[FEAT_COUNTERS], AchSave s[ACH_SAVE_SLOTS], u32 *title)
{
    memcpy(count, gFeatCount, sizeof gFeatCount);
    memset(s, 0, sizeof(AchSave) * ACH_SAVE_SLOTS);
    for (int a = 0, k = 0; a < ACH_COUNT && k < ACH_SAVE_SLOTS; a++)
        if (sDone[a])
            s[k++] = (AchSave){ gAchs[a].hash, sClaimed[a], 0, sSeq[a] };
    *title = sTitle >= 0 ? gAchs[sTitle].hash : 0;
}

void Ach_Apply(const u32 count[FEAT_COUNTERS], const AchSave s[ACH_SAVE_SLOTS], u32 title)
{
    Ach_Reset();
    memcpy(gFeatCount, count, sizeof gFeatCount);
    for (int k = 0; k < ACH_SAVE_SLOTS; k++)
        for (int a = 0; s[k].hash && a < ACH_COUNT; a++)
            if (gAchs[a].hash == s[k].hash) {
                sDone[a] = 1;
                sClaimed[a] = s[k].claimed;
                sSeq[a] = s[k].seq;
                if (s[k].seq > sSeqNext)
                    sSeqNext = s[k].seq;
                break;
            }
    for (int a = 0; title && a < ACH_COUNT; a++)
        if (gAchs[a].hash == title && sClaimed[a] && gAchs[a].title)
            sTitle = (s8)a;
    SlayRebuild();
}
