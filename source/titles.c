// Titles (titles.h).
#include "legacy.h"
#include "titles.h"
#include <stdio.h>
#include <string.h>

#include "achieve.h"
#include "dungeon.h"
#include "onramp.h"
#include "player.h"
#include "quest.h"
#include "rep.h"
#include "save.h"
#include "talent.h"
#include "text.h"
#include "ui_common.h"
#include "wardrobe.h"
#include "gen/assets.h"
#include "gen/tables.h"

_Static_assert(TITLE_COUNT <= TITLE_SAVE_BITS, "more titles than the save's mask");

static u32 sEarned[TITLE_SAVE_BITS / 32];      // by TitleDef.bit
static s8 sShowT = -1;                          // the title shown: a gTitles index ...
static s8 sShowA = -1;                          // ... or a claimed achievement title (gAchs index)
static s8 sShowL = -1;                          // or a Legacy title, the account's (legacy.h)

// a Legacy feat's title, any hero may show it once the account has it (-1 = no title)
static bool LegRow(int l) { return Legacy_Done(l) && gLegacy[l].title; }
static u32 LegHash(int l)                       // (saved as the shown title: FNV-1a of "legacy:" + its name)
{
    u32 h = 2166136261u;
    for (const char *p = "legacy:"; *p; p++) h = (h ^ (u8)*p) * 16777619u;
    for (const char *p = gLegacy[l].name; *p; p++) h = (h ^ (u8)*p) * 16777619u;
    return h;
}
static bool sPrimed;                            // the first check after a load is silent

static bool BitOn(int t) { return (sEarned[gTitles[t].bit >> 5] >> (gTitles[t].bit & 31)) & 1; }
bool Titles_Earned(int t) { return t >= 0 && t < TITLE_COUNT && BitOn(t); }

int Titles_EarnedCount(void)
{
    int n = 0;
    for (int t = 0; t < TITLE_COUNT; t++)
        n += BitOn(t);
    return n;
}

static bool HardUnderPar(void)
{
    for (int d = 0; d < DUNGEON_COUNT; d++)
        if (Dungeon_HardBest(d) && Dungeon_HardBest(d) <= Dungeon_Par(d))
            return true;
    return false;
}

static bool Met(const TitleDef *d)
{
    switch (d->kind) {
    case TK_EXALTED:   return Rep_Tier(d->arg) >= REP_EXALTED;
    case TK_ARC:       return Quest_ZoneDone(d->arg);
    case TK_WORLDBOSS: return gFeatCount[FEAT_WORLDBOSS] >= d->arg;
    case TK_HARD:      return gFeatCount[FEAT_HARD] >= d->arg;
    case TK_HARD_PAR:  return HardUnderPar();
    case TK_DUNGEONS:  return gFeatCount[FEAT_DUNGEONS] >= d->arg;
    case TK_WARDROBE:  return Wardrobe_Pct() >= d->arg;
    case TK_TALENTS:   return gPlayer.level >= PLAYER_LEVEL_CAP && Talent_Points() && !Talent_Left();
    case TK_HOSTILE:   return Rep_Bad(d->arg) >= REP_BAD_HOSTILE;      // kept once earned
    case TK_HATED:     return Rep_Bad(d->arg) >= REP_BAD_HATED;
    case TK_QUEST:     return gQuest.state[d->arg] == QS_DONE;         // an ending
    case TK_TWOFACED:  return Rep_Tier(d->arg & 0xFF) >= REP_EXALTED && Rep_Bad(d->arg >> 8) >= REP_BAD_HOSTILE;
    }
    return false;
}

void Titles_Tick(void)
{
    for (int t = 0; t < TITLE_COUNT; t++) {
        if (BitOn(t) || !Met(&gTitles[t]))
            continue;
        sEarned[gTitles[t].bit >> 5] |= 1u << (gTitles[t].bit & 31);
        if (sPrimed && Onramp_Told(ONRAMP_FEATS)) {      // (with the feats, from Lv 4)
            char b[48];
            snprintf(b, sizeof b, "Title earned: %s", gTitles[t].text);
            Ui_ToastFor(b, TC_GOLD, 240);
        }
        Save_RequestSoon();
    }
    sPrimed = true;
}

const char *Titles_ShownText(void)
{
    if (sShowT >= 0)
        return gTitles[sShowT].text;
    if (sShowA >= 0)
        return gAchs[sShowA].title;
    if (sShowL >= 0 && LegRow(sShowL))           // (the vault loads after the hero: checked here)
        return gLegacy[sShowL].title;
    return NULL;
}

int Titles_Cut(const char *s)
{
    if (!s)
        return 0;
    for (int t = 0; t < TITLE_COUNT; t++)          // ours: the generator's break (after "of" / "the")
        if (gTitles[t].text == s)
            return gTitles[t].cut;
    int n = (int)strlen(s), w = 0, cut = 0;           // a feat's: the last space whose first line fits
    for (int i = 0; i < n; i++)
        w += gFontSmallAdvance[Text_GlyphIndex((u8)s[i])];
    if (w <= TITLE_TAG_W)
        return 0;
    w = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] == ' ' && w <= TITLE_TAG_W)
            cut = i;
        w += gFontSmallAdvance[Text_GlyphIndex((u8)s[i])];
    }
    return cut;
}

// ------------------------------------------------------------------ the list

static bool AchRow(int a) { return Ach_Claimed(a) && gAchs[a].title; }

// row -> (title index, achievement index); row 0 = None
static void RowOf3(int row, int *t, int *a, int *l)
{
    *t = *a = *l = -1;
    if (row <= 0)
        return;
    row--;
    for (int i = 0; i < TITLE_COUNT; i++)
        if (BitOn(i) && row-- == 0) {
            *t = i;
            return;
        }
    for (int i = 0; i < ACH_COUNT; i++)
        if (AchRow(i) && row-- == 0) {
            *a = i;
            return;
        }
    for (int i = 0; i < LEGACY_COUNT; i++)          // the account's Legacy titles
        if (LegRow(i) && row-- == 0) {
            *l = i;
            return;
        }
}

static int sRowL;                               // RowOf's Legacy index (the two-index callers below)
static void RowOf(int row, int *t, int *a) { RowOf3(row, t, a, &sRowL); }

int Titles_Rows(void)
{
    int n = 1 + Titles_EarnedCount();
    for (int i = 0; i < ACH_COUNT; i++)
        n += AchRow(i);
    for (int i = 0; i < LEGACY_COUNT; i++)
        n += LegRow(i);
    return n;
}

const char *Titles_RowText(int row)
{
    int t, a;
    RowOf(row, &t, &a);
    return t >= 0 ? gTitles[t].text : a >= 0 ? gAchs[a].title : sRowL >= 0 ? gLegacy[sRowL].title : "None";
}

const char *Titles_RowDesc(int row)
{
    int t, a;
    RowOf(row, &t, &a);
    return t >= 0 ? gTitles[t].desc : a >= 0 ? gAchs[a].desc : sRowL >= 0 ? gLegacy[sRowL].desc
         : "No title under the name.";
}

bool Titles_RowShown(int row)
{
    int t, a;
    RowOf(row, &t, &a);
    return t >= 0 ? sShowT == t : a >= 0 ? sShowA == a : sRowL >= 0 ? sShowL == sRowL
         : sShowT < 0 && sShowA < 0 && sShowL < 0;
}

void Titles_Show(int row)
{
    int t, a;
    RowOf(row, &t, &a);
    sShowT = (s8)t;
    sShowA = (s8)a;
    sShowL = (s8)sRowL;
    Save_RequestSoon();
}

void Titles_OnAchWorn(int a, bool on)
{
    if (on) {
        sShowT = sShowL = -1;
        sShowA = (s8)a;
    } else if (sShowA == a) {
        sShowA = -1;
    }
}

// ------------------------------------------------------------------ save v63

void Titles_Capture(u32 earned[TITLE_SAVE_BITS / 32], u32 *shown)
{
    memcpy(earned, sEarned, sizeof sEarned);
    *shown = sShowT >= 0 ? gTitles[sShowT].hash : sShowA >= 0 ? gAchs[sShowA].hash : sShowL >= 0 ? LegHash(sShowL) : 0;
}

void Titles_Apply(const u32 earned[TITLE_SAVE_BITS / 32], u32 shown)
{
    memcpy(sEarned, earned, sizeof sEarned);
    sShowT = sShowA = sShowL = -1;
    sPrimed = false;
    for (int l = 0; shown && l < LEGACY_COUNT; l++)  // (not checked as earned: the vault isn't read yet)
        if (gLegacy[l].title && LegHash(l) == shown)
            sShowL = (s8)l;
    for (int t = 0; shown && t < TITLE_COUNT; t++)
        if (gTitles[t].hash == shown && BitOn(t))
            sShowT = (s8)t;
    for (int a = 0; shown && sShowT < 0 && a < ACH_COUNT; a++)
        if (gAchs[a].hash == shown && AchRow(a))
            sShowA = (s8)a;
}
