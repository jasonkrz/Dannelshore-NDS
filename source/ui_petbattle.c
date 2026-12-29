// The pet battle page (petbattle.h; docs/PET_BATTLES.md). Three steps on the bottom screen:
//   Pick:   the foe's team, your team of up to three (tap a pet below to add it, tap a team slot to take it out),
//           Fight.
//   Fight:  the fight plays itself (Pb_Sim's events) in a grassy clearing: the two pets out drawn big (subgfx.c
//           SubGfx_Duel), names and HP bars over them, the bench as portraits in the strip below with the last thing
//           that happened. Speed x1 / x2 / x4 and Skip.
//   Result: Victory / Defeat and what it paid (Pb_Pay): pet XP, levels, Tamer's Medals. Again / Done.
#include <stdio.h>
#include <string.h>
#include "petbattle.h"
#include "companion.h"
#include "minigame.h"
#include "npc.h"
#include "life.h"
#include "dmgnum.h"
#include "subgfx.h"
#include "sfx.h"
#include "text.h"
#include "ui_common.h"
#include "log.h"
#include "gen/assets.h"
#include "gen/tables.h"

enum { PH_PICK, PH_FIGHT, PH_RESULT };
static u8 sPhase;
static u8 sOwned[COMPANION_COUNT];
static u8 sOwnedN, sPage;
static s8 sInfo = -1;                   // the pet last tapped (its line)
static char sMsg[48];
static u8 RarInk(int id) { return Text_RarityColor(gCompanions[id].rarity); }
static u8 sMsgC;

// (on the mock-up: "I like all 4 a lot!") the pick is the tamers' ring at the fair: your team faces the
// foe's, the two leads big, and your pets sit in the round pockets of the shelf (tools/page_places_2026_12_27.py "petring")
#define GRID_COLS 7
#define GRID_ROWS 1
#define GRID_PER (GRID_COLS * GRID_ROWS)
#define GRID_X0 17                      // the first pocket's middle
#define GRID_Y0 155
#define GRID_PITCH 28
#define LEAD_H 48                       // a lead's height at most
#define BTN_Y 173
#define PAGE_X 206
#define PAGE_Y 147
#define PAGE_W 46
// tree icon slots: 0-2 the foe's team, 3-5 yours, 6.. the grid (the fight: 0-2 your bench, 3-5 the foe's)
#define ICON_FOE 0
#define ICON_TEAM 3
#define ICON_GRID 6
static const s16 kTeamX[2][PB_TEAM] = { { 98, 58, 25 }, { 158, 198, 231 } };       // [yours, the foe's][lead first]
static const u8 kTeamY[PB_TEAM] = { 126, 120, 116 };
static s8 sLead[2] = { -1, -1 };        // the pets drawn big
static s8 sFoeAt = -1;                  // the foe's pet looked at
static u16 sPickT;

static void Pill(int x, int y, int w, const char *s, bool on, u8 ink)
{
    Text_Pill(x, y, w, 15, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
    Text_DrawCentered(x + w / 2, y + 2, s, ink);
}

static const char *FoeName(void)
{
    if (gPb.tamer >= 0)
        return gNpcs[gPbTamers[gPb.tamer].npc].name;
    if (gPb.wild >= 0)
        return gNpcs[gPbWild[gPb.wild].npc].name;
    return "?";
}

static void HideIcons(void)
{
    for (int i = 0; i < TREE_ICON_SLOTS; i++)
        SubGfx_TreeIcon((u8)i, 0, 0, 0, TREE_TONE_NORMAL, 0, false);
}

// ------------------------------------------------------------------ pick
static bool InTeam(int id)
{
    for (int i = 0; i < gPb.teamN; i++)
        if (gPb.team[i] == id)
            return true;
    return false;
}

#define TILE 28
static void PetTile(u8 slot, int id, int x, int y, u8 edge, bool dim)       // (the result's)
{
    Text_Pill(x, y, TILE, TILE, TC_CHIP_OFF, edge);
    SubGfx_TreeIconPx(slot, (u16)(UI_ICON_PET_FIRST + id), x - 2, y - 2, dim ? TREE_TONE_DIM : TREE_TONE_NORMAL, 0, 32,
                      true);
}

static void Leads(void)                 // the two big ones, breathing
{
    for (int s = 0; s < 2; s++) {
        int h = 64 - SubGfx_DuelTop(s);
        SubGfx_Duel(s, ANIM_STAND, sPickT / 14, kTeamX[s][0], kTeamY[0], h > LEAD_H ? LEAD_H * 256 / h : 256, s == 0,
                    sLead[s] >= 0);
    }
}

static void DrawInfo(void)              // under the shelf: the pet looked at
{
    Text_FillRect(0, 170, 96, 22, TC_CLEAR);
    char b[64];
    if (sMsg[0]) {
        Text_DrawFit(5, 175, 90, sMsg, sMsgC);
        return;
    }
    bool foe = sFoeAt >= 0;
    int id = foe ? gPb.foe[sFoeAt].pet : sInfo;
    if (id < 0 || id >= COMPANION_COUNT)
        return;
    int lv = foe ? gPb.foe[sFoeAt].lv : Companion_Level(id);
    PbStats st;
    Pb_PetStats(id, lv, !foe, &st);
    snprintf(b, sizeof b, "%s Lv %d  %s", gCompanions[id].name, lv, gPbFamilyNames[gPbPetFamily[id]]);
    Text_DrawFit(5, 170, 90, b, foe ? TC_RED : RarInk(id));
    Text_SetSmall(true);
    snprintf(b, sizeof b, "HP %d  Pow %d  Spd %d  %s / %s / %s", st.maxHp, st.power, st.speed, gPbMoves[gPbPetMoves[id][0]].name,
             gPbMoves[gPbPetMoves[id][1]].name, gPbMoves[gPbPetMoves[id][2]].name);
    Text_DrawFit(5, 182, 90, b, TC_WHITE);
    Text_SetSmall(false);
}

static void DrawPick(void)
{
    char b[48];
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    Text_DrawCentered(57, 46, "Your team", TC_WHITE);
    if (Text_Width(FoeName()) > 98)
        Text_DrawFit(150, 46, 98, FoeName(), TC_WHITE);
    else
        Text_DrawCentered(199, 46, FoeName(), TC_WHITE);
    Text_DrawCentered(128, 46, "VS", TC_GOLD);
    if (gPb.tamer >= 0) {
        if (Pb_TamerPaidToday(gPb.tamer))
            snprintf(b, sizeof b, "Paid today");
        else
            snprintf(b, sizeof b, "Pays %d medals", gPbTamers[gPb.tamer].medals);
    } else
        snprintf(b, sizeof b, "Medals today: %d", Pb_WildMedalsLeft());
    int w = Text_Width(b) + 10;
    Text_Pill(252 - w, 61, w, 14, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(252 - w / 2, 63, b, TC_GOLD);
    // the teams in the ring: the leads big, the rest behind them
    Text_SetSmall(true);
    for (int s = 0; s < 2; s++) {
        int n = s ? gPb.foeN : gPb.teamN, lead = n ? (s ? gPb.foe[0].pet : gPb.team[0]) : -1;
        if (lead != sLead[s]) {
            SubGfx_Duel(s, ANIM_STAND, 0, 0, 0, 256, false, false);
            sLead[s] = lead >= 0 && SubGfx_DuelOpen(s, lead) > 0 ? (s8)lead : -1;
        }
        for (int i = 0; i < PB_TEAM; i++) {
            int x = kTeamX[s][i], y = kTeamY[i], slot = (s ? ICON_FOE : ICON_TEAM) + i;
            if (i < n) {
                int id = s ? gPb.foe[i].pet : gPb.team[i];
                SubGfx_TreeIconFlip(s == 0);
                SubGfx_TreeIconPx((u8)slot, (u16)(UI_ICON_PET_FIRST + id), x - 16, y - 31, TREE_TONE_NORMAL, 1, 32, i > 0 || sLead[s] < 0);
                SubGfx_TreeIconFlip(false);
                snprintf(b, sizeof b, "Lv %d", s ? gPb.foe[i].lv : Companion_Level(id));
                Text_DrawCentered(x, y + 2, b, TC_WHITE);
            } else {
                SubGfx_TreeIcon((u8)slot, 0, 0, 0, TREE_TONE_NORMAL, 0, false);
                if (!s)
                    Text_DrawCentered(x, y - 10, "+", TC_WHITE);
            }
        }
    }
    Text_SetSmall(false);
    Leads();
    Pill(98, BTN_Y, 44, "Auto", false, sOwnedN ? TC_WHITE : TC_MUTED);        // the best three
    Pill(146, BTN_Y, 46, "Fight", gPb.teamN > 0, gPb.teamN > 0 ? TC_WHITE : TC_MUTED);
    DrawInfo();
    // your pets on the shelf
    int pages = sOwnedN ? (sOwnedN + GRID_PER - 1) / GRID_PER : 1;
    if (sPage >= pages) sPage = 0;
    for (int k = 0; k < GRID_PER; k++) {
        int n = sPage * GRID_PER + k, x = GRID_X0 + k * GRID_PITCH;
        if (n >= sOwnedN) {
            SubGfx_TreeIcon((u8)(ICON_GRID + k), 0, 0, 0, TREE_TONE_NORMAL, 0, false);
            continue;
        }
        int id = sOwned[n];
        SubGfx_TreeIconPx((u8)(ICON_GRID + k), (u16)(UI_ICON_PET_FIRST + id), x - 12, GRID_Y0 - 12,
                          InTeam(id) ? TREE_TONE_DIM : TREE_TONE_NORMAL, 0, 24, true);
        if (InTeam(id) || (id == sInfo && sFoeAt < 0))
            for (int r = 13; r < 15; r++)
                Text_Ring(x, GRID_Y0, r, id == sInfo && sFoeAt < 0 ? TC_GOLD : TC_GREEN);
    }
    if (pages > 1) {
        snprintf(b, sizeof b, "%d/%d >", sPage + 1, pages);
        Pill(PAGE_X, PAGE_Y, PAGE_W, b, false, TC_GOLD);
    }
    Ui_BackPill();
}

static void PickPlace(void)             // the ring behind the pick, its leads to load again
{
    if (!Ui_BackdropDark("petring") && !Ui_BackdropDark("petroom"))
        Ui_Backdrop("parch");
    sLead[0] = sLead[1] = sFoeAt = -1;
}

static void PickLeave(void)
{
    SubGfx_Duel(0, ANIM_STAND, 0, 0, 0, 256, false, false);
    SubGfx_Duel(1, ANIM_STAND, 0, 0, 0, 256, false, false);
    sLead[0] = sLead[1] = -1;
}

// (auto\" button for the pet team so it can auto pick the best team") each owned pet's
// worth against this foe: its stats at its level, its hits and the foe's on it weighed by the family wheel (petbattle.c
// Wheel: x1.5 strong, x0.67 weak); the best three, the best first (it goes out first)
static s32 AutoScore(int id)
{
    PbStats st;
    Pb_PetStats(id, Companion_Level(id), true, &st);
    int fam = gPbPetFamily[id], hit = 0, took = 0, n = gPb.foeN ? gPb.foeN : 1;
    for (int i = 0; i < gPb.foeN; i++) {
        int ff = gPbPetFamily[gPb.foe[i].pet];
        hit += (fam + 1) % PBF_COUNT == ff ? 150 : (ff + 1) % PBF_COUNT == fam ? 67 : 100;
        took += (ff + 1) % PBF_COUNT == fam ? 150 : (fam + 1) % PBF_COUNT == ff ? 67 : 100;
    }
    if (!gPb.foeN)
        hit = took = 100;
    return (s32)st.power * 4 * hit / n + (s32)st.maxHp * 100 * 100 / (took / n ? took / n : 100) + (s32)st.speed * 150;
}

static void AutoTeam(void)
{
    gPb.teamN = 0;
    for (int k = 0; k < PB_TEAM; k++) {
        int best = -1;
        s32 bs = 0;
        for (int n = 0; n < sOwnedN; n++) {
            int id = sOwned[n];
            if (InTeam(id))
                continue;
            s32 v = AutoScore(id);
            if (best < 0 || v > bs) {
                best = id;
                bs = v;
            }
        }
        if (best < 0)
            break;
        gPb.team[gPb.teamN++] = (u8)best;
    }
}

static void TapPick(const UiTouch *t)
{
    sMsg[0] = 0;
    sFoeAt = -1;
    int pages = sOwnedN ? (sOwnedN + GRID_PER - 1) / GRID_PER : 1;
    if (Ui_In(t->x, t->y, 97, BTN_Y - 2, 46, 21)) {         // Auto: the best three for this foe
        AutoTeam();
        sInfo = gPb.teamN ? (s8)gPb.team[0] : sInfo;
        DrawPick();
        return;
    }
    if (Ui_In(t->x, t->y, 145, BTN_Y - 2, 48, 21)) {          // Fight
        if (!gPb.teamN) {
            snprintf(sMsg, sizeof sMsg, "No pets on the team");
            sMsgC = TC_RED;
            DrawInfo();
            return;
        }
        extern void PbUi_StartFight(void);
        PbUi_StartFight();
        return;
    }
    if (Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (pages > 1 && Ui_In(t->x, t->y, PAGE_X - 4, 140, 256 - PAGE_X + 4, 29)) {
        sPage = (u8)((sPage + 1) % pages);
        DrawPick();
        return;
    }
    for (int i = 0; i < gPb.teamN; i++)                // a team slot: out of the team
        if (Ui_In(t->x, t->y, kTeamX[0][i] - 17, 78, 34 + 8 * !i, 56)) {
            sInfo = (s8)gPb.team[i];
            for (int j = i; j + 1 < gPb.teamN; j++)
                gPb.team[j] = gPb.team[j + 1];
            gPb.teamN--;
            Sfx_Play(SND_CURSOR);
            DrawPick();
            return;
        }
    for (int i = 0; i < gPb.foeN; i++)                 // the foe's pets: their line
        if (Ui_In(t->x, t->y, kTeamX[1][i] - 17, 78, 34, 56)) {
            sFoeAt = (s8)i;
            Sfx_Play(SND_CURSOR);
            DrawPick();
            return;
        }
    for (int k = 0; k < GRID_PER; k++) {
        int n = sPage * GRID_PER + k;
        int x = GRID_X0 + k * GRID_PITCH;
        if (n >= sOwnedN || !Ui_In(t->x, t->y, x - 14, GRID_Y0 - 15, GRID_PITCH, 30))
            continue;
        int id = sOwned[n];
        sInfo = (s8)id;
        if (InTeam(id)) {
            for (int i = 0; i < gPb.teamN; i++)
                if (gPb.team[i] == id) {
                    for (int j = i; j + 1 < gPb.teamN; j++)
                        gPb.team[j] = gPb.team[j + 1];
                    gPb.teamN--;
                    break;
                }
        } else if (gPb.teamN < PB_TEAM)
            gPb.team[gPb.teamN++] = (u8)id;
        Sfx_Play(SND_CURSOR);
        DrawPick();
        return;
    }
}

// ------------------------------------------------------------------ fight
#define FOOT_Y 148
static const int kCx[2] = { 70, 186 };
typedef struct {
    s8 slot;                // team slot out (-1 none)
    s16 hp;                 // shown
    u8 anim;
    s16 slide;              // stepping in: from -60 to 0
    u8 lunge;               // frames left of the lunge
    u8 flash;               // frames of the hit flash
    u8 dieT;                // frames left of the fall
    bool gone;              // fainted (hidden)
} Side;
static Side sSide[2];
static s16 sHp[2][PB_TEAM];             // every pet's HP as shown (the bench)
static u16 sEv;                         // next event
static int sWait;                       // x4 units until the next event
static u8 sSpeed = 1, sT;
static bool sNumOn[2];
static u16 sNumT[2];

static const PbStats *Stat(int s) { return sSide[s].slot >= 0 ? &gPb.st[s][sSide[s].slot] : NULL; }

// each side: a dark name tag (outlined name, the level in gold), and under it the
// segmented red HP bar (SubGfx_SegBar).
#define TAG_Y 56
#define TUBE_Y 68
static void DrawSideTop(int s)
{
    int x = s ? 136 : 6, w = 114;
    Text_FillRect(x, TAG_Y, w, 24, TC_CLEAR);
    const PbStats *st = Stat(s);
    if (!st || sSide[s].gone) {
        SubGfx_SegBar((u8)s, 0, 0, 0, 0, false);
        return;
    }
    char b[40];
    Text_SetSmall(true);
    snprintf(b, sizeof b, "%s", gCompanions[st->pet].name);
    char lv[12];
    snprintf(lv, sizeof lv, "Lv %d", st->lv);
    int nw = Text_Width(b), lw = Text_Width(lv), tw = nw + lw + 12;
    if (tw > w)
        tw = w;
    int tx = s ? x + w - tw : x;                        // (the foe's tag hugs the right edge)
    Text_Pill(tx, TAG_Y, tw, 11, TC_CHIP_OFF, s ? TC_RED : TC_GOLD);     // (navy: these rows are dark, StartFight)
    Text_DrawOutlinedRight(tx + 4 + nw, TAG_Y + 2, b, Text_RarityColor(gCompanions[st->pet].rarity), TC_SHADOW);
    Text_DrawOutlinedRight(tx + tw - 4, TAG_Y + 2, lv, TC_GOLD, TC_SHADOW);
    Text_SetSmall(false);
    // the
    // pips (subgfx.c SubGfx_SegBar), under the tag on the side's own edge
    SubGfx_SegBar((u8)s, s ? x + w - SubGfx_SegBarW() : x, TUBE_Y, sSide[s].hp, st->maxHp, true);
}

static void DrawBench(void)
{
    Text_FillRect(0, 164, 256, 28, TC_CLEAR);
    for (int s = 0; s < 2; s++)
        for (int i = 0; i < PB_TEAM; i++) {
            u8 slot = (u8)(s * 3 + i);
            int n = s ? gPb.foeN : gPb.teamN;
            int x = s ? 168 + i * 30 : 6 + i * 30;
            if (i >= n) {
                SubGfx_TreeIcon(slot, 0, 0, 0, TREE_TONE_NORMAL, 0, false);
                continue;
            }
            int pet = gPb.st[s][i].pet;
            bool out = sSide[s].slot == i && !sSide[s].gone;
            Text_Pill(x, 165, 26, 26, out ? TC_CHIP_ON : TC_CHIP_OFF, out ? TC_GOLD : TC_CHIP_EDGE);
            SubGfx_TreeIconPx(slot, (u16)(UI_ICON_PET_FIRST + pet), x + 1, 166, sHp[s][i] > 0 ? TREE_TONE_NORMAL :
                              TREE_TONE_DIM, 0, 24, true);
        }
}

static void DrawTitle(void)
{
    char b[48];
    Text_FillRect(0, 40, 256, 16, TC_CLEAR);
    snprintf(b, sizeof b, "vs %s", FoeName());
    Text_DrawFit(6, 42, 150, b, TC_GOLD);
    snprintf(b, sizeof b, "x%d", sSpeed);
    Pill(170, 41, 30, b, sSpeed > 1, TC_WHITE);
    Pill(206, 41, 44, "Skip", false, TC_WHITE);
}

static void Log1(const char *s, u8 c)
{
    Text_FillRect(0, 152, 256, 12, TC_CLEAR);
    Text_DrawFit(6, 152, 244, s, c);
}

// the world's damage digits
// (subgfx.c SubGfx_DmgNum): over the pet hit, rising as they fade
#define NUM_Y 98                        // (over the pet's head, rising to ~85: clear of the HP plates above)
static u8 sNumLen[2];
static void Number(int s, s32 v, u8 style)
{
    char d[12];
    sNumLen[s] = (u8)snprintf(d, sizeof d, "%ld", (long)v);
    SubGfx_DmgNum((u8)s, kCx[s], NUM_Y, v, style, true);
    sNumOn[s] = true;
    sNumT[s] = 40;
}

static void Show(int s)
{
    const PbStats *st = Stat(s);
    bool show = st && !sSide[s].gone;
    int f = sSide[s].anim == ANIM_STAND || sSide[s].anim == ANIM_MOVE ? sT / 16 : 0;
    int k = 16 - sSide[s].lunge, dx = sSide[s].slide + (sSide[s].lunge ? (k < 8 ? k * 3 : (16 - k) * 3) : 0);
    int cx = kCx[s] + (s ? -dx : dx);
    SubGfx_Duel(s, sSide[s].anim, f, cx, FOOT_Y, 288, s == 0, show && !(sSide[s].flash & 2));
}

static int Wait(int frames) { return frames * 4; }

static void Settle(void);
static void Result(void);

// one event: what it shows, and how long before the next
static int Play(const PbEvent *e)
{
    char b[56];
    int s = e->side;
    switch (e->kind) {
    case PBE_IN: {
        sSide[s].slot = (s8)e->a;
        sSide[s].hp = e->hp;
        sSide[s].gone = false;
        sSide[s].anim = ANIM_STAND;
        sSide[s].slide = -60;
        sSide[s].dieT = 0;
        SubGfx_DuelTint(s, 0, 0);
        SubGfx_DuelOpen(s, gPb.st[s][e->a].pet);
        DrawSideTop(s);
        DrawBench();
        if (sEv > 2) {
            snprintf(b, sizeof b, "%s steps in", gCompanions[gPb.st[s][e->a].pet].name);
            Log1(b, s ? TC_RED : TC_GOLD);
        }
        return Wait(24);
    }
    case PBE_MOVE: {
        const PbStats *st = Stat(s);
        snprintf(b, sizeof b, "%s used %s", st ? gCompanions[st->pet].name : "?", gPbMoves[e->a].name);
        Log1(b, s ? TC_RED : TC_WHITE);
        sSide[s].anim = ANIM_MOVE;
        sSide[s].lunge = 16;
        Sfx_Play(SND_SWING_PUNCH);
        return Wait(22);
    }
    case PBE_DMG:
    case PBE_DOT: {
        sSide[s].hp = e->hp;
        sSide[s].flash = 12;
        sSide[s].anim = ANIM_HIT;
        if (sSide[s].slot >= 0) sHp[s][sSide[s].slot] = e->hp;
        Number(s, e->v, e->flags & PBEF_CRIT ? DMG_CRIT : s == 0 ? DMG_TAKEN : DMG_NORMAL);   // (side 0: yours)
        DrawSideTop(s);
        if (e->flags & (PBEF_STRONG | PBEF_WEAK | PBEF_CRIT)) {
            snprintf(b, sizeof b, "%s%s%s", e->flags & PBEF_CRIT ? "Critical. " : "",
                     e->flags & PBEF_STRONG ? "It's strong" : e->flags & PBEF_WEAK ? "It's weak" : "",
                     "");
            Log1(b, e->flags & PBEF_STRONG ? TC_GREEN : e->flags & PBEF_WEAK ? TC_MUTED : TC_GOLD);
        } else if (e->kind == PBE_DOT)
            Log1("Damage over time", TC_MUTED);
        Sfx_Play(SND_HIT);
        return Wait(e->kind == PBE_DOT ? 18 : 20);
    }
    case PBE_HEAL:
        sSide[s].hp = e->hp;
        if (sSide[s].slot >= 0) sHp[s][sSide[s].slot] = e->hp;
        Number(s, e->v, DMG_HEAL);
        DrawSideTop(s);
        Sfx_Play(SND_CAST);
        return Wait(18);
    case PBE_STATUS: {
        static const char *const kSt[4] = { "Stunned", "Shielded", "Hurt over time", "Rallied" };
        const PbStats *st = Stat(s);
        snprintf(b, sizeof b, "%s: %s", st ? gCompanions[st->pet].name : "?", kSt[e->a & 3]);
        Log1(b, TC_BLUE);
        return Wait(18);
    }
    case PBE_STUNNED: {
        const PbStats *st = Stat(s);
        snprintf(b, sizeof b, "%s is stunned", st ? gCompanions[st->pet].name : "?");
        Log1(b, TC_MUTED);
        return Wait(20);
    }
    case PBE_UNDYING: {
        const PbStats *st = Stat(s);
        snprintf(b, sizeof b, "%s holds on", st ? gCompanions[st->pet].name : "?");
        Log1(b, TC_BLUE);
        return Wait(20);
    }
    case PBE_FAINT: {
        const PbStats *st = Stat(s);
        snprintf(b, sizeof b, "%s fainted", st ? gCompanions[st->pet].name : "?");
        Log1(b, s ? TC_GREEN : TC_RED);
        sSide[s].anim = ANIM_DIE;
        sSide[s].dieT = 30;
        sSide[s].lunge = 0;
        if (sSide[s].slot >= 0) sHp[s][sSide[s].slot] = 0;
        DrawBench();
        SubGfx_DuelTint(s, 0, -10);
        Sfx_Play(SND_MOB_DIE);
        return Wait(34);
    }
    case PBE_END:
        Result();
        return 0;
    }
    return Wait(8);
}

void PbUi_StartFight(void)
{
    Pb_Sim();
    sPhase = PH_FIGHT;
    PickLeave();
    HideIcons();
    Ui_BackdropClear();
    Text_Clear();
    Ui_PagePanel();
    Mg_SceneShow(MGSCENE_CLEARING);
    Mg_NavyStrips(19);
    Text_SetRowsDark(TAG_Y / 8, TAG_Y / 8 + 2, true);   // the name tags' rows: the navy ink, not the parchment's
    memset(sSide, 0, sizeof sSide);
    sSide[0].slot = sSide[1].slot = -1;
    for (int s = 0; s < 2; s++)
        for (int i = 0; i < PB_TEAM; i++)
            sHp[s][i] = gPb.st[s][i].maxHp;
    sEv = 0;
    sWait = 0;
    sT = 0;
    sNumOn[0] = sNumOn[1] = false;
    SubGfx_SegBar(0, 0, 0, 0, 0, false);
    SubGfx_SegBar(1, 0, 0, 0, 0, false);
    SubGfx_DmgNum(0, 0, 0, 0, 0, false);
    SubGfx_DmgNum(1, 0, 0, 0, 0, false);
    DrawTitle();
    Log1("", TC_WHITE);
}

// Skip: every event's outcome at once, then the result
static void Settle(void)
{
    for (; sEv < gPb.evN; sEv++) {
        const PbEvent *e = &gPb.ev[sEv];
        int s = e->side;
        switch (e->kind) {
        case PBE_IN: sSide[s].slot = (s8)e->a; sSide[s].hp = e->hp; sSide[s].gone = false; break;
        case PBE_DMG: case PBE_DOT: case PBE_HEAL:
            sSide[s].hp = e->hp;
            if (sSide[s].slot >= 0) sHp[s][sSide[s].slot] = e->hp;
            break;
        case PBE_FAINT: if (sSide[s].slot >= 0) sHp[s][sSide[s].slot] = 0; sSide[s].gone = true; break;
        case PBE_END: Result(); return;
        }
    }
    Result();
}

static void TickFight(const UiTouch *t)
{
    if (t->down && Ui_In(t->x, t->y, 166, 39, 36, 18)) {
        sSpeed = sSpeed >= 4 ? 1 : (u8)(sSpeed * 2);
        DrawTitle();
        return;
    }
    if (t->down && Ui_In(t->x, t->y, 202, 39, 52, 18)) {
        Settle();
        return;
    }
    sT++;
    for (int step = 0; step < sSpeed; step++)
        for (int s = 0; s < 2; s++) {
            Side *d = &sSide[s];
            if (d->flash) d->flash--;
            if (d->slide < 0) { d->slide += 6; if (d->slide > 0) d->slide = 0; }
            if (d->lunge && !--d->lunge && d->anim == ANIM_MOVE) d->anim = ANIM_STAND;
            if (d->anim == ANIM_HIT && !d->flash) d->anim = ANIM_STAND;
            if (d->dieT && !--d->dieT) d->gone = true;
        }
    for (int s = 0; s < 2; s++) {
        Show(s);
        if (sNumOn[s] && sNumT[s] > 0 && --sNumT[s] == 0) {
            SubGfx_DmgNum((u8)s, 0, 0, 0, 0, false);
            sNumOn[s] = false;
        } else if (sNumOn[s])
            SubGfx_DmgNumMove((u8)s, kCx[s], NUM_Y - (40 - sNumT[s]) / 3, sNumLen[s]);
    }
    sWait -= 4 * sSpeed;
    while (sWait <= 0 && sPhase == PH_FIGHT) {
        if (sEv >= gPb.evN) {
            Result();
            return;
        }
        sWait += Play(&gPb.ev[sEv++]);
    }
}

// ------------------------------------------------------------------ result
static PbPay sPay;

static void DrawResult(void)
{
    char b[56];
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    bool won = gPb.winner == 0;
    Text_Pill(4, 42, 248, 128, TC_CHIP_OFF, won ? TC_GOLD : TC_CHIP_EDGE);
    Text_DrawCentered(128, 45, won ? "Victory" : "Defeat", won ? TC_GOLD : TC_RED);
    snprintf(b, sizeof b, "vs %s", FoeName());
    Text_DrawCentered(128, 57, b, TC_MUTED);
    for (int i = 0; i < gPb.teamN; i++) {
        int id = gPb.team[i], y = 71 + i * 28;      // three rows end at 155, over the medals line
        PetTile((u8)(ICON_TEAM + i), id, 40, y, TC_GOLD, false);
        snprintf(b, sizeof b, "%s Lv %d", gCompanions[id].name, Companion_Level(id));
        Text_DrawFit(74, y + 2, 120, b, Text_RarityColor(gCompanions[id].rarity));
        if (sPay.levelled[i])
            Text_Draw(196, y + 2, "Level up", TC_GREEN);
        Text_SetSmall(true);
        // what the cap is: Animal Training's (petcare.c Companion_LevelCap), not the pet's
        if (Companion_Level(id) >= COMP_LEVEL_MAX)
            snprintf(b, sizeof b, "Max level");
        else if (Companion_Level(id) >= Companion_LevelCap())
            snprintf(b, sizeof b, "Pet XP +%d  (Lv %d cap: Animal Training %d)", sPay.xp, Companion_LevelCap(),
                     gLife.level[LIFE_TRAINING]);
        else
            snprintf(b, sizeof b, "Pet XP +%d", sPay.xp);
        Text_Draw(74, y + 15, b, TC_WHITE);
        Text_SetSmall(false);
    }
    if (sPay.medals) {
        snprintf(b, sizeof b, "Tamer's Medals +%d%s", sPay.medals, sPay.first ? "  First win" : "");
        Text_DrawCentered(128, 156, b, TC_GOLD);
    } else if (won && sPay.paidToday)
        Text_DrawCentered(128, 156, "Medals: paid today", TC_MUTED);
    else if (won && gPb.wild >= 0)
        Text_DrawCentered(128, 156, "Medals: none left today", TC_MUTED);
    Pill(UI_BACKP_X - 64, UI_BACKP_Y, 56, "Again", false, TC_WHITE);
    Ui_BackPill();
}

static void FightHudOff(void)
{
    SubGfx_SegBar(0, 0, 0, 0, 0, false);            // the HP bars go with the fight
    SubGfx_SegBar(1, 0, 0, 0, 0, false);
    Text_SetRowsDark(TAG_Y / 8, TAG_Y / 8 + 2, false);
    SubGfx_DmgNum(0, 0, 0, 0, 0, false);
    SubGfx_DmgNum(1, 0, 0, 0, 0, false);
}

static void Result(void)
{
    if (sPhase == PH_RESULT)
        return;
    sPhase = PH_RESULT;
    FightHudOff();
    Pb_Pay(&sPay);
    Sfx_Play(gPb.winner == 0 ? SND_QUEST_DONE : SND_MENU_CLOSE);
    SubGfx_Duel(0, 0, 0, 0, 0, 256, false, false);
    SubGfx_Duel(1, 0, 0, 0, 0, 256, false, false);
    SubGfx_DuelTint(0, 0, 0);
    SubGfx_DuelTint(1, 0, 0);
    SubGfx_DuelClose();
    HideIcons();
    Mg_SceneHide();
    Ui_PagePanel();
    if (!Ui_BackdropDark("petroom"))
        Ui_Backdrop("parch");
    DrawResult();
}

static void TapResult(const UiTouch *t)
{
    if (Ui_In(t->x, t->y, UI_BACKP_X - 66, UI_BACKP_Y - 2, 60, 20)) {
        Sfx_Play(SND_CONFIRM);
        HideIcons();
        sPhase = PH_PICK;
        PickPlace();
        DrawPick();
        return;
    }
    if (Ui_BackHit(t))
        Ui_Back();
}

// ------------------------------------------------------------------ the page

static void Open(void)
{
    Ui_PagePanel();
    PickPlace();
    SubGfx_Acquire();
    sOwnedN = 0;
    for (int i = 0; i < COMPANION_COUNT; i++)
        if (Companion_Owned(i))
            sOwned[sOwnedN++] = (u8)i;
    sPage = 0;
    sInfo = gPb.teamN ? (s8)gPb.team[0] : sOwnedN ? (s8)sOwned[0] : -1;
    sMsg[0] = 0;
    if (!sOwnedN) {
        snprintf(sMsg, sizeof sMsg, "No pets");
        sMsgC = TC_RED;
    }
    sPhase = PH_PICK;                           // (the fight speed stays as last set)
    DrawPick();
    Log("petbattle: page open vs %s, %d pets owned", FoeName(), sOwnedN);
}

static void Close(void)
{
    if (sPhase == PH_FIGHT) {                   // left mid-fight: it was decided when it began
        Pb_Pay(&sPay);
        FightHudOff();                          // its bars, numbers and dark rows too
    }
    SubGfx_DuelTint(0, 0, 0);
    SubGfx_DuelTint(1, 0, 0);
    SubGfx_DuelClose();
    HideIcons();
    SubGfx_TreeIconsFree();
    Mg_SceneHide();
    SubGfx_Release();
    Npc_EndTalk();                              // (a tamer's talk; a wild pet opened none)
}

static bool Back(void)
{
    if (sPhase == PH_FIGHT) {
        Settle();
        return true;
    }
    return false;
}

static void Update(const UiTouch *t)
{
    if (sPhase == PH_FIGHT) {
        TickFight(t);                           // (B: Back below, ui_sub.c calls it; here too, one press also left the result)
        return;
    }
    if (sPhase == PH_PICK) {
        sPickT++;
        Leads();
    }
    if (!t->down)
        return;
    if (sPhase == PH_PICK)
        TapPick(t);
    else
        TapResult(t);
}

const UiPageDef gPagePetBattle = { Open, Update, Close, Back, false };
