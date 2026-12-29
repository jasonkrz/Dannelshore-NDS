// Options (was in ui_sub.c): three tabs, each its own place
// (tools/options_art.py). Save: the hero's logbook, sealed once it is written; the hero switcher, updates. Sound: a bell for
// each tenth of the effects, an organ pipe for each tenth of the music, voices. Play: three plaques (text speed, screen shake,
// page turns) and a shelf with what is drunk by itself, a shadow while it is off.
#include <stdio.h>
#include <string.h>

#include "debuff.h"
#include "hardcore.h"
#include "sfx.h"
#include "voice.h"
#include "feel.h"
#include "ui_sub.h"
#include "patch.h"
#include "version.h"
#include "update.h"
#include "updater.h"
#include "bossfight.h"
#include "autohunt.h"
#include "game.h"
#include "level.h"
#include "npc.h"
#include "farm.h"
#include "node.h"
#include "quick.h"
#include "inventory.h"
#include "loadout.h"
#include "storage.h"
#include "death.h"
#include "dps.h"
#include "player.h"
#include "save.h"
#include "scene.h"
#include "subgfx.h"
#include "text.h"
#include "festive.h"
#include "npc.h"
#include "ui_common.h"
#include "music.h"
#include "ui_slots.h"
#include "guide.h"
#include "errand.h"
#include "minigame.h"
#include "ui_trans.h"
#include "asset.h"
#include "log.h"
#include "testmode.h"
#include "quest.h"
#include "skill.h"
#include "talent.h"
#include "achieve.h"
#include "portal.h"
#include "gen/assets.h"
#include "onramp.h"
#include "asset.h"
#include "shop.h"
#include "ui_parts.h"

enum { T_SAVE, T_SOUND, T_PLAY };
enum { H_TAB, H_BACK, H_SAVE, H_HEROES, H_UPD, H_BELLS, H_PIPES, H_VOICE, H_PLAQUE, H_FLASK, H_REPORT };
#define BAR_Y    174
#define BELL_X   56                     // the first bell's middle, 16 apart
#define BELL_Y   71
#define PIPE_X   51                     // the first pipe's left edge, 15 apart
#define PIPE_Y   150                    // the pipes' foot
#define PLAQ_Y   62
#define RING     24                     // frames a rung one swings
static u8 sTab;                         // the tab last open (not saved)
static const char *sBd;
static s8 sDrag;                        // the row the stylus went down on: 0 bells, 1 pipes, -1 none
static u8 sRing, sRingRow, sRingK;      // the bell or pipe that rings
static u16 sTick;
static char sUpdShown[160], sAgo[32];
static int sUpdPct;

// Camp (character select): a Hardcore hero only from a town (no stepping out of a fight)
// the hero switcher: NULL = it can go now, else
// why not (shown when tapped). As in an MMO: not in a fight, not inside a dungeon or a boss's arena.
static const char *CampNo(void)
{
    if (Save_LastStatus() == SAVE_NO_STORAGE)
        return "No SD card";
    if (Death_Active())
        return NULL;                                // (dead: the gravestone's own button)
    if (Scene_Active() || Quick_Active())
        return "Busy";
    if (Player_InCombat())
        return "In combat";
    const LevelInfo *in = gLevel.info;
    if (in && (in->dungeon != 0xFF || in->kind == ZKIND_BOSS))
        return in->dungeon != 0xFF ? "In a dungeon" : "In a boss arena";
    if (Hardcore_On() && !(in && in->town))
        return "Hardcore: towns only";
    return NULL;
}

static bool CampShown(void) { return Save_LastStatus() != SAVE_NO_STORAGE && !Death_Active(); }
static bool CampOk(void) { return CampShown() && !CampNo(); }

static void Ago(char *b, int n)
{
    unsigned long s = (unsigned long)Save_SecondsSinceWrite();
    if (Save_LastStatus() != SAVE_OK)
        b[0] = 0;
    else if (s < 60)
        snprintf(b, n, "%lu second%s ago", s, s == 1 ? "" : "s");
    else
        snprintf(b, n, "%lu minute%s ago", s / 60, s < 120 ? "" : "s");
}

static void DrawSave(void)
{
    static const char *const kSt[] = { "No SD card", "Not saved yet", "Saved", "Save damaged", "Not written" };
    char b[64];
    SaveStatus ss = Save_LastStatus();
    UpdState st = Update_State();
    Text_SetFlat(true);
    Text_DrawCentered(62, 147, gPlayer.name[0] ? gPlayer.name : "Hero", PC_INK);
    Text_FillRect(16, 146, 92, 1, PC_FOLD);
    snprintf(b, sizeof b, "Lv %u %s", gPlayer.level, gClasses[gPlayer.classId].name);
    Part_SmallC(62, 160, b, PC_INK);
    if (ss == SAVE_OK)
        Part_BrassSeal(184, 82, 14);
    else if (ss != SAVE_NONE)
        Part_Seal(184, 82, 14, true);
    Text_DrawCentered(184, 100, kSt[ss], ss == SAVE_OK ? TC_GREEN : ss == SAVE_NONE ? TC_MUTED : PC_WAX);
    Ago(sAgo, sizeof sAgo);
    Part_SmallC(184, 114, sAgo, TC_MUTED);
    Text_FillRect(126, 125, 116, 1, PC_FOLD);
    if (Patch_Status() == PATCH_ON)
        snprintf(b, sizeof b, "Version %s (ROM %s)", Patch_ContentVersion(), GAME_VERSION);
    else
        snprintf(b, sizeof b, "Version %s", GAME_VERSION);
    Text_SetSmall(true);
    Text_DrawEllipsis(126, 130, 116, b, PC_INK);
    const char *line = st != UPD_IDLE ? Update_Line() : Update_FreeLine();     // "SD card: 3.1 GB free"
    Text_DrawWrapped(126, 139, 116, line, st == UPD_FAILED ? PC_WAX : st == UPD_AVAILABLE || st == UPD_ROM_AVAILABLE ? TC_GREEN : TC_MUTED);
    Text_SetSmall(false);
    Text_SetFlat(false);
    snprintf(sUpdShown, sizeof sUpdShown, "%s", st == UPD_IDLE ? "" : Update_Line());
    sUpdPct = Update_Percent();
    if (st == UPD_DOWNLOADING)
        Part_Bar(126, 161, 116, 5, sUpdPct, 100);
    Hot_Button(4, BAR_Y, 62, "Save now", true, TC_GREEN, H_SAVE, 0);
    if (CampShown())
        Hot_Button(69, BAR_Y, 50, "Heroes", CampOk(), 0, H_HEROES, 0);
    if (Update_HasServer() && !Update_Busy() && st != UPD_READY && st != UPD_ROM_READY)
        Hot_Button(122, BAR_Y, 62, st == UPD_AVAILABLE || st == UPD_ROM_AVAILABLE ? "Download" : "Updates", true, 0, H_UPD, 0);
}

// Report a bug (ui_report.c): a beetle on paper in a brass frame,
// top right; what answers to a tap is wider and taller than the plate
#define BUG_W 13
#define BUG_H 12
#define BUG_X 226
static void BugButton(void)
{
    static const char kBug[BUG_H][BUG_W + 1] = {
        "...k.....k...",
        "....k...k....",
        "k...kkkkk...k",
        ".k.kkwkwkk.k.",
        "..kkkkkkkkk..",
        "..krhrkrrrk..",
        "kkkhrrkrrrkkk",
        "..krrrkrrrk..",
        ".kkrkrkrkrkk.",
        "k.krrrkrrrk.k",
        "k..krrkrrk..k",
        "....kkkkk....",
    };
    int x = BUG_X + (26 - BUG_W + 1) / 2, y = 42;
    Part_Button(BUG_X, 41, 26, "", true, 0);
    Text_FillRect(BUG_X + 3, 42, 20, 13, PC_PAPER);     // (on the bare brass its legs are lost)
    for (int r = 0; r < BUG_H; r++)
        for (int c = 0; c < BUG_W; c++)
            if (kBug[r][c] != '.')
                Text_FillRect(x + c, y + r, 1, 1, kBug[r][c] == 'k' ? PC_DARK : kBug[r][c] == 'r' ? PC_WAX : kBug[r][c] == 'h' ? TC_RED : TC_WHITE);
    Hot_Add(BUG_X - 4, 40, 34, 20, H_REPORT, 0);
}

// ---- the bells and the pipes
static void Bell(int k, bool on, int sway)
{
    int s = 7 + k, x = BELL_X + k * 16;
    Text_FillRect(x, BELL_Y - 4, 1, 4, PC_DARK);
    for (int q = 0; q < s + 3; q++) {                   // narrow at the crown, flaring at the lip
        int w = 1 + (q ? 1 + q * s * 5 / (16 * (s + 2)) : 0) + (q >= s + 1 ? 2 : 0), dx = sway * q / 6;
        Text_FillRect(x - w + dx, BELL_Y + q, 2 * w + 1, 1, on ? PC_BRASS : PC_WOOD);
        Text_FillRect(x - w + dx, BELL_Y + q, 2, 1, on ? TC_GOLD : PC_BRASS);
        Text_FillRect(x + w + dx, BELL_Y + q, 1, 1, on ? PC_WOOD : PC_DARK);
    }
    Text_FillRect(x - 1 - sway * s / 6, BELL_Y + s + 3, 3, 3, on ? TC_GOLD : PC_DARK);
}

static void Pipe(int k, bool on, bool rung)
{
    int h = 18 + k * 3, x = PIPE_X + k * 15, y = PIPE_Y - h;
    Text_FillRect(x, y, 10, h, on ? PC_BRASS : PC_WOOD);
    Text_FillRect(x + 1, y, 3, h, rung ? TC_WHITE : on ? TC_GOLD : PC_BRASS);
    Text_FillRect(x + 8, y, 2, h, on ? PC_WOOD : PC_DARK);
    Text_FillRect(x, y, 10, 1, on ? TC_WHITE : PC_BRASS);
    Text_FillRect(x + 2, PIPE_Y - 12, 6, 3, PC_DARK);
    Text_FillRect(x + 2, PIPE_Y - 9, 6, 1, on ? TC_WHITE : PC_BRASS);
}

static void Row(int row)                                // one row and its number, drawn anew
{
    u8 lv = row ? gMusicLevel : gSfxLevel;
    int sway = sRing && sRingRow == row ? ((sRing / 4) & 1 ? 1 : -1) * (sRing > RING / 2 ? 2 : 1) : 0;
    if (row)
        Text_FillRect(PIPE_X - 2, 104, 152, PIPE_Y - 104, TC_CLEAR);
    else
        Text_FillRect(45, BELL_Y - 4, 166, 29, TC_CLEAR);
    for (int k = 0; k < SOUND_LEVELS - 1; k++)
        if (row)
            Pipe(k, k < lv, sway && sRingK == k);
        else
            Bell(k, k < lv, sRingK == k ? sway : 0);
    int y = row ? 118 : 71;
    Text_FillRect(8, y, 37, 22, TC_CLEAR);
    Part_SmallC(27, y, row ? "Music" : "Effects", TC_WHITE);
    Text_DrawCentered(27, y + 8, Sound_LevelName(lv), lv ? TC_GOLD : TC_WHITE);
}

static void DrawSound(void)
{
    static const char *const kVoice[3] = { "Full", "Blip", "Off" };
    Row(0);
    Row(1);
    Hot_Add(9, BELL_Y - 6, 212, 31, H_BELLS, 0);
    Hot_Add(9, 106, 192, 45, H_PIPES, 0);
    Part_SmallC(27, 161, "Voices", TC_WHITE);
    for (int k = 0; k < 3; k++) {
        bool on = k == (gVoiceMode < 3 ? gVoiceMode : 0);
        int x = 51 + k * 47;
        Part_Plate(x, 157, 44, 14, on ? PC_PAPER : PC_WOOD, on ? TC_GOLD : PC_BRASS);
        Text_SetFlat(on);
        Text_DrawCentered(x + 22, 158, kVoice[k], on ? PC_INK : PC_FOLD);
        Text_SetFlat(false);
        Hot_Add(x, 157, 44, 14, H_VOICE, k);
    }
}

static void SetLevel(int row, int lv)
{
    u8 was = row ? gMusicLevel : gSfxLevel;
    int fx, fy;
    lv = lv < 0 ? 0 : lv > SOUND_LEVELS - 1 ? SOUND_LEVELS - 1 : lv;
    if (lv != was) {
        Sound_SetLevels(row ? gSfxLevel : (u8)lv, row ? (u8)lv : gMusicLevel);
        Save_RequestSoon();
    }
    sRing = lv ? RING : 0;
    sRingRow = (u8)row;
    sRingK = (u8)(lv ? lv - 1 : 0);
    if (!row)
        Sfx_Play(SND_CONFIRM);                          // heard at the new level (the music is heard by itself)
    Row(row);
    Focus_Where(&fx, &fy);
    if (fx >= 0)
        Focus_Draw();
}

static int LevelAt(int row, int x)                      // 0: on the word and left of the first
{
    int x0 = row ? PIPE_X - 3 : BELL_X - 8, step = row ? 15 : 16;
    return x < x0 ? 0 : (x - x0) / step + 1;
}

// ---- how it plays
static const char *PlaqueValue(int k)
{
    static const char *const kSpeed[] = { "Normal", "Slow", "Fast", "Instant" };
    static const char *const kShake[] = { "Full", "Low", "Off" };
    static const char *const kTurn[] = { "Off", "Fade", "Wipe", "Themed" };
    return k == 0 ? kSpeed[gTextSpeed & 3] : k == 1 ? kShake[gShakeMode < 3 ? gShakeMode : 0] : kTurn[gUiTrStyle < 4 ? gUiTrStyle : 0];
}

static u8 Step(const u8 *order, int n, u8 at, int d)    // the next in the order, round its ends
{
    int i = 0;
    while (i < n - 1 && order[i] != at)
        i++;
    return order[(i + d + n) % n];
}

static void PlaqueTurn(int k, int d)
{
    static const u8 kSpeed[4] = { TEXT_SPEED_NORMAL, TEXT_SPEED_FAST, TEXT_SPEED_INSTANT, TEXT_SPEED_SLOW };
    static const u8 kShake[3] = { 0, 1, 2 };
    static const u8 kTurn[4] = { UI_TR_THEMED, UI_TR_FADE, UI_TR_WIPE, UI_TR_OFF };
    if (k == 0)
        gTextSpeed = Step(kSpeed, 4, gTextSpeed, d);
    else if (k == 1)
        gShakeMode = Step(kShake, 3, gShakeMode, d);
    else
        gUiTrStyle = Step(kTurn, 4, gUiTrStyle, d);
}

static const u8 kBit[3] = { AUTOUSE_NO_HP, AUTOUSE_NO_MP, AUTOUSE_NO_CURE };

static void DrawPlay(void)
{
    static const char *const kName[3] = { "Text speed", "Screen shake", "Page turns" };
    static const char *const kFlask[3] = { "HP potions, food", "MP potions", "Cures" };
    static const u16 kItem[3] = { ITEM_ORANGE_POTION, ITEM_BLUE_POTION, ITEM_ALL_CURE_POTION };
    char b[32];
    for (int k = 0; k < 3; k++) {
        int y = PLAQ_Y + k * 18;
        Part_Paper(40, y, 176, 16);
        Text_FillRect(44, y + 2, 168, 12, PC_PAPER);
        Text_SetFlat(true);
        Text_Draw(47, y + 2, kName[k], PC_INK);
        Text_DrawRight(209, y + 2, PlaqueValue(k), PC_BRASS);
        Text_SetFlat(false);
        Hot_Add(40, y, 176, 16, H_PLAQUE, k * 4 + 2);
        for (int s = 0; s < 2; s++) {
            int x = s ? 220 : 22;
            Part_Plate(x, y + 1, 14, 14, PC_WOOD, PC_BRASS);
            Text_DrawCentered(x + 7, y + 2, s ? ">" : "<", TC_WHITE);
            Hot_Add(x, y + 1, 14, 14, H_PLAQUE, k * 4 + s * 2);
        }
    }
    for (int k = 0; k < 3; k++) {
        bool on = !(gAutoUse & kBit[k]);
        int x = 48 + k * 80;
        SubGfx_SetCellFit((u8)k, kItem[k], x - 21, 151, 32);
        if (!on)
            SubGfx_CellShadow((u8)k, RGB15(11, 7, 5));
        Part_SmallC(x, 124, kFlask[k], TC_WHITE);
        if (k == 1)
            snprintf(b, sizeof b, "auto-hunt, keeps %d", DROP_AUTO_MP_RESERVE);
        else
            snprintf(b, sizeof b, "%s", k ? "on ailments" : "at low HP");
        Part_SmallC(x, 131, b, PC_FOLD);
        Part_Plate(x + 2, 146, 32, 14, on ? PC_BRASS : PC_WOOD, on ? TC_GOLD : PC_BRASS);
        Text_DrawCentered(x + 18, 147, on ? "On" : "Off", on ? TC_WHITE : PC_FOLD);
        Hot_Add(x - 38, 122, 76, 44, H_FLASK, k);
    }
}

static void Draw(void)
{
    static const char *const kBd[3] = { "quest_journal", "organ", "bottles" }, *const kT[3] = { "Save", "Sound", "Play" };
    static const u8 kX[3] = { 3, 45, 91 }, kW[3] = { 40, 44, 40 };
    Hot_Begin();
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    if (sBd != kBd[sTab]) {                             // another tab: its pictures go first
        for (int c = 0; c < 3; c++)
            SubGfx_HideCell((u8)c);
        SubGfx_Portrait(0, 0, false, false);
        Part_Swap();
        Ui_Backdrop(kBd[sTab]);
        sBd = kBd[sTab];
        if (sTab == T_SAVE)
            SubGfx_Portrait(30, 53, true, true);
    }
    for (int k = 0; k < 3; k++)
        Hot_Tab(kX[k], kW[k], kT[k], k == sTab, H_TAB, k);
    if (sTab == T_SAVE && Save_LastStatus() != SAVE_NO_STORAGE)
        BugButton();
    if (sTab == T_SAVE)
        DrawSave();
    else if (sTab == T_SOUND)
        DrawSound();
    else
        DrawPlay();
    Hot_Button(UI_BACKP_X, BAR_Y, UI_BACKP_W, "Back", true, TC_RED, H_BACK, 0);
    Focus_Draw();
}

static void Open(void)
{
    SubGfx_Acquire();
    SubGfx_UseBig();
    Ui_PagePanel();
    Part_Swap();
    sBd = NULL;
    sDrag = -1;
    sRing = 0;
    sTick = 0;
    Text_SetPostLook();
    Focus_Reset();
    Draw();
}

static void Close(void)
{
    SubGfx_Portrait(0, 0, false, false);
    Text_SetShop(false);
    SubGfx_Release();
}

static void Press(const UiHot *h)
{
    UpdState st = Update_State();
    const char *no;
    switch (h->kind) {
    case H_TAB:
        if (h->arg == sTab)
            return;
        sTab = (u8)h->arg;
        sRing = 0;
        Sfx_Play(SND_CURSOR);
        break;
    case H_BACK:
        Ui_Back();
        return;
    case H_SAVE:
        Save_Write();
        break;
    case H_HEROES:
        no = CampNo();
        if (no) {
            Sfx_Play(SND_MENU_CLOSE);
            Ui_Toast(no, TC_RED);
            return;
        }
        Sfx_Play(SND_MENU_OPEN);
        Game_ToCamp();
        return;
    case H_REPORT:
        Sfx_Play(SND_MENU_OPEN);
        Ui_PushPage(&gPageReport);
        return;
    case H_UPD:                                         // Check for updates (update.h)
        Sfx_Play(SND_MENU_OPEN);
        if (st == UPD_AVAILABLE || st == UPD_ROM_AVAILABLE) {
            Save_Write();                               // saved first
            // not over a loaded world: the next start updates before anything else takes memory
            if (Updater_AtNextStart())
                Update_Deferred("Saved. Updates when the game restarts.");
            else
                Ui_Toast("Couldn't write to the SD card", TC_RED);
        } else
            Update_Check();
        break;
    case H_VOICE:
        gVoiceMode = (u8)h->arg;
        Save_RequestSoon();
        break;
    case H_PLAQUE:
        PlaqueTurn(h->arg / 4, h->arg % 4 ? 1 : -1);
        Save_RequestSoon();
        break;
    case H_FLASK:
        gAutoUse ^= kBit[h->arg];
        Save_RequestSoon();
        break;
    default:
        return;
    }
    Draw();
}

static void SoundTouch(const UiTouch *t)
{
    if (t->down) {
        const UiHot *h = Hot_At(t->x, t->y);
        sDrag = h && (h->kind == H_BELLS || h->kind == H_PIPES) ? h->kind == H_PIPES : -1;
        if (sDrag >= 0) {
            int lv = LevelAt(sDrag, t->x);
            SetLevel(sDrag, lv == 1 && (sDrag ? gMusicLevel : gSfxLevel) == 1 ? 0 : lv);       // the first one again: off
        }
    } else if (t->held && sDrag >= 0) {
        int lv = LevelAt(sDrag, t->x), at = sDrag ? gMusicLevel : gSfxLevel;
        if (lv > SOUND_LEVELS - 1)
            lv = SOUND_LEVELS - 1;
        if (lv != at && !(at == 0 && lv == 1))
            SetLevel(sDrag, lv);
    }
    if (t->up)
        sDrag = -1;
}

static void Update(const UiTouch *t)
{
    UiTouch press = *t;
    int fx, fy, f = FOCUS_NONE;
    sTick++;
    if (sTab == T_SOUND && sRing && !(--sRing & 3)) {
        Row(sRingRow);
        Focus_Where(&fx, &fy);
        if (fx >= 0)
            Focus_Draw();
    }
    if (gUiNav) {
        Focus_Where(&fx, &fy);
        const UiHot *at = fx >= 0 ? Hot_At(fx, fy) : NULL;
        if (at && (at->kind == H_BELLS || at->kind == H_PIPES)) {
            int row = at->kind == H_PIPES;
            if (gUiNav & (KEY_LEFT | KEY_RIGHT))        // a tenth at a time
                SetLevel(row, (row ? gMusicLevel : gSfxLevel) + (gUiNav & KEY_RIGHT ? 1 : -1));
            if (gUiNav & (KEY_LEFT | KEY_RIGHT | KEY_A))
                return;
        }
        f = Focus_Nav(gUiNav, &press);
    }
    if (f == FOCUS_MOVED) {
        Draw();
        return;
    }
    if (f == FOCUS_PRESS)
        t = &press;
    if (sTab == T_SOUND) {
        SoundTouch(t);
        if (sDrag >= 0)
            return;
    }
    if (sTab == T_SAVE && !t->down) {                   // the seal's age, a check or a download under way
        char b[32];
        SubGfx_PortraitIdle(30, 53, sTick);
        if (sTick % 30 == 0) {
            Ago(b, sizeof b);
            if (strcmp(b, sAgo) || strcmp(sUpdShown, Update_State() == UPD_IDLE ? "" : Update_Line()) || Update_Percent() != sUpdPct)
                Draw();
        }
    }
    if (!t->down)
        return;
    const UiHot *h = Hot_At(t->x, t->y);
    if (h)
        Press(h);
}

const UiPageDef gPageSettings = { Open, Update, Close, NULL, false, true };     // Options (its Guide tip)
