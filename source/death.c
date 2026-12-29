#include "legacy.h"
#include "sfx.h"
#include "death.h"
#include "ailment.h"
#include "titles.h"
#include <stdio.h>
#include <string.h>

#include "autohunt.h"
#include "fx.h"
#include "game.h"
#include "gfx.h"
#include "level.h"
#include "player.h"
#include "save.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "world.h"
#include "rep.h"
#include "achieve.h"
#include "dungeon.h"
#include "log.h"
#include "gen/assets.h"
#include "gen/tables.h"
#include "hardcore.h"
#include "game.h"

#define EXP_LOSS_PCT 10

static bool sDead, sLanded, sCardShown;
static bool sFallen;                     // a Hardcore hero's fall: a memorial, back to the camp
static s32 sGraveY, sGraveVy;       // 24.8, feet of the tombstone
static s32 sFeetY;
static u16 sTimer;
static u32 sLost;
static u8 sPct;
static int sTown;
static bool sEndless;                    // the fall was in the endless dungeon (its lives line)
static int sRevive = -1;                 // a fall in a dungeon: the level it revives on (-1: a town)
// the endless dungeon with
// no lives left this week: the run ends and the hero wakes outside it, at its door on the entrance map (Hu's counter)
static int sOutside = -1;                // the entrance level (-1: not that)
static int sOutsideDoor = -1;            // ... and floor 1, whose portal there the hero stands on

// nearest town / city by road (BFS over the world-map links); visitedOnly: only ones you've been to
int Death_NearestTown(u32 from, bool visitedOnly)
{
    static u16 dist[LEVEL_COUNT];               // (u16, past 255 levels)
    static u16 queue[LEVEL_COUNT];
    memset(dist, 0xFF, sizeof dist);
    int head = 0, tail = 0;
    queue[tail++] = (u16)from;
    dist[from] = 0;
    while (head < tail) {
        u16 l = queue[head++];
        if (gLevels[l].type != ZONE_FIELD && (!visitedOnly || World_Visited(l)) && !Rep_HostileLevel(l))
            return l;                           // never a town whose guards are out for you
        for (int i = 0; i < LEVEL_LINK_COUNT; i++) {
            int n = gLevelLinks[i][0] == l ? gLevelLinks[i][1] : gLevelLinks[i][1] == l ? gLevelLinks[i][0] : -1;
            if (n >= 0 && dist[n] == 0xFFFF) {
                dist[n] = dist[l] + 1;
                queue[tail++] = (u16)n;
            }
        }
    }
    u32 home = gClasses[gPlayer.classId].startLevel;
    if (!Rep_HostileLevel((int)home))
        return (int)home;
    for (int l = 0; l < LEVEL_COUNT; l++)       // (a Barbarian exiled from the camp they started in)
        if (gLevels[l].town && gLevels[l].wx >= 0 && !Rep_HostileLevel(l))
            return l;
    return (int)home;
}

void Death_Start(void)
{
    if (sDead)
        return;
    sDead = true;
    Ailment_Clear();                             // a fall clears the hero's ailments
    Sfx_Play(SND_DEATH);
    sLanded = sCardShown = false;
    sTimer = 0;
    gPlayer.hp = 0;
    sFallen = Hardcore_On();
    if (sFallen) {                               // one life: the memorial is written now
        Hardcore_Fall();
        Legacy_Tick();                           // (Remembered: the vault before the camp)
        sPct = 0;
        sLost = 0;
        sRevive = sOutside = sOutsideDoor = -1;
        sEndless = false;
        sTown = Death_NearestTown((u32)(gLevel.info - gLevels), true);
        if (gAutoHunt.enabled)
            AutoHunt_Toggle();
        sFeetY = FX_INT(gPlayer.body.y);
        sGraveY = FX_FROM(sFeetY - 150);
        sGraveVy = 0;
        gPlayer.body.vx = 0;
        Save_Write();
        return;
    }
    // EXP penalty
    sPct = gPlayer.classId == CLASS_BEGINNER ? 0 : EXP_LOSS_PCT;
    sLost = Player_ExpToNext(gPlayer.level) * sPct / 100;
    if (sLost > gPlayer.exp)
        sLost = gPlayer.exp;
    gPlayer.exp -= sLost;
    sTown = Death_NearestTown((u32)(gLevel.info - gLevels), true);
    sEndless = Dungeon_InEndless();
    sRevive = Dungeon_OnDeath();                 // in a dungeon: back to its start, not to town (endless:
                                                 // one of the week's lives, spent now)
    sOutside = sOutsideDoor = -1;
    if (sRevive < 0 && sEndless) {
        const DungeonDef *dd = &gDungeons[gLevel.info->dungeon];
        sOutside = dd->entrance;
        sOutsideDoor = dd->firstLevel;
    }
    if (gAutoHunt.enabled)
        AutoHunt_Toggle();                       // nothing to hunt from a grave
    sFeetY = FX_INT(gPlayer.body.y);
    sGraveY = FX_FROM(sFeetY - 150);
    sGraveVy = 0;
    gPlayer.body.vx = 0;
    Save_RequestSoon();
}

bool Death_Active(void) { return sDead; }

void Death_Update(void)
{
    if (!sDead)
        return;
    gPlayer.hp = 0;                              // no regen from the grave
    gPlayer.body.vx = 0;
    sTimer++;
    sFeetY = FX_INT(gPlayer.body.y);
    if (!sLanded || sGraveVy) {
        sGraveVy += FX_ONE * 35 / 100;            // gravity
        sGraveY += sGraveVy;
        if (sGraveY >= FX_FROM(sFeetY)) {
            sGraveY = FX_FROM(sFeetY);
            if (!sLanded) {
                sLanded = true;
                sGraveVy = -sGraveVy * 25 / 100;  // one small bounce
                sTimer = 0;
            } else {
                sGraveVy = 0;
            }
        }
    }
    if (sLanded && !sGraveVy && !sCardShown && sTimer > 40) {
        sCardShown = true;
        Ui_SwitchPage(&gPageDeath);
    }
    // (bughunt) the card is the only way back to life: if something took the bottom screen from it and then
    // went home (the header's gathering-spot chip opened the Life page; a scene queued by an auto quest when a summon's
    // kill levelled you up), you lay there forever with no card. Put it back.
    if (sCardShown && !Ui_CurrentPage())
        Ui_SwitchPage(&gPageDeath);
}

void Death_Draw(void)
{
    if (!sDead)
        return;
    s32 x = FX_INT(gPlayer.body.x), y = FX_INT(sGraveY) - 16;
    if (!sLanded) {                               // spinning on the way down (MapleStory Tomb.img "fall")
        const FxInfo *f = &gFxInfo[FX_TOMB_FALL];
        Fx_DrawAt(OAM_PLAYER, FX_TOMB_FALL, (sTimer / f->ticks) % f->frames, x, y, false);
    } else {                                      // dust puff on landing, then the stone rests
        const FxInfo *f = &gFxInfo[FX_TOMB_LAND];
        u32 fr = sTimer / f->ticks;
        Fx_DrawAt(OAM_PLAYER, FX_TOMB_LAND, fr < f->frames ? fr : (u32)f->frames - 1, x, y, false);
    }
}

void Death_Revive(void)
{
    if (!sDead)
        return;
    sDead = false;
    if (sFallen) {                               // a Hardcore hero: no waking; the camp
        sFallen = false;
        Log("death: hardcore fall, back to the camp");
        Game_ToCamp();
        return;
    }
    gMapCause = "death";
    bool here = sRevive >= 0;
    bool endless = here && gLevels[sRevive].dungeon < DUNGEON_COUNT && gDungeons[gLevels[sRevive].dungeon].endless;
    bool outside = !here && sOutside >= 0;
    Log("death: revive at %u (%s)", (unsigned)(here ? sRevive : outside ? sOutside : sTown),
        outside ? "outside the endless dungeon" : !here ? "town" : sEndless ? "floor start" : "dungeon start");
    if (outside)
        Game_ChangeMapFrom((u32)sOutside, (u32)sOutsideDoor);
    else
        Game_ChangeMap((u32)(here ? sRevive : sTown));
    gPlayer.hp = Player_MaxHp() / 2;
    if (gPlayer.hp < 1)
        gPlayer.hp = 1;
    gPlayer.invuln = 120;
    Save_RequestSoon();
    Ui_GoHome();
    if (here)                                    // (after the floor's own toast)
        Ui_Toast(endless ? "Revived at the floor's start" : "Revived at the dungeon entrance", TC_GOLD);
    else if (outside) {
        char b[48];
        snprintf(b, sizeof b, "Revived outside %s", gDungeons[gLevels[sOutsideDoor].dungeon].name);
        Ui_Toast(b, TC_GOLD);
    }
    sRevive = sOutside = sOutsideDoor = -1;
}

// ------------------------------------------------------------------ "You died": a gravestone
// (then "use better quality assets - maplestory.io assets"). The scene is a
// backdrop of MapleStory art (tools/ui_backdrops.py bd_grave: HalloweenBack's night, Zipang's graves, ghostPark's
// spirit flames, a signboard). On it the text layer cuts the epitaph into the headstone (dark grooves; Text_Draw's
// +1,+1 shadow in a lit stone colour is the groove's lower lip), lets "Return to town" sway like a ghost between the
// two spirit flames, and writes the town on the signboard in the small font's capitals: not carved, not the grave's.
// Positions match GRAVE_STONE / GRAVE_SIGN in ui_backdrops.py.
#define STONE_CX  90                         // the headstone: screen x 10..170, y 46..154
#define GHOST_X   36
#define GHOST_Y   160
#define GHOST_W   108
#define GHOST_H   16
#define SIGN_CX   213                        // the signboard's plank (its middle)
#define SIGN_Y    133                        // (was 125, "too high on the sign")
static u8 sWave;                             // the ghost line's sway, frame counter

static const char *GhostText(void)           // a fall in a dungeon goes back to its start
{
    if (sFallen)
        return GLY_A " Return to camp";
    if (sRevive < 0)
        return sOutside >= 0 ? GLY_A " Dungeon portal" : GLY_A " Return to town";
    if (gLevels[sRevive].dungeon < DUNGEON_COUNT && gDungeons[gLevels[sRevive].dungeon].endless)
        return GLY_A " Floor start";
    return GLY_A " Entrance";
}

static void Ghost(void)                       // "Return to town (A)", letter by letter on a sway
{
    static const s8 kSway[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
    Text_FillRect(GHOST_X - 2, GHOST_Y - 3, GHOST_W + 4, GHOST_H + 4, TC_CLEAR);
    const char *s = GhostText();
    bool small = Text_Width(s) > GHOST_W;       // (a longer line: the small font)
    if (small)
        Text_SetSmall(true);
    int x = GHOST_X + (GHOST_W - Text_Width(s)) / 2;
    char c[2] = { 0, 0 };
    for (int i = 0; s[i]; i++) {
        c[0] = s[i];
        Text_Draw(x, GHOST_Y + kSway[(sWave / 6 + i) & 7], c, TC_BLUE);
        x += Text_Width(c);
    }
    if (small)
        Text_SetSmall(false);
}

static void SignText(const char *where)          // the signboard: capitals, two lines if long
{
    char up[32];
    snprintf(up, sizeof up, "%s", where);
    for (char *p = up; *p; p++)
        if (*p >= 'a' && *p <= 'z')
            *p = (char)(*p - 32);
    char *sp = Text_Width(up) > 66 ? strrchr(up, ' ') : NULL;
    if (sp) {
        *sp = 0;
        Text_DrawCentered(SIGN_CX, SIGN_Y - 5, up, TC_GOLD);
        Text_DrawCentered(SIGN_CX, SIGN_Y + 6, sp + 1, TC_GOLD);
    } else {
        Text_DrawCentered(SIGN_CX, SIGN_Y, up, TC_GOLD);
    }
}

// a Hardcore hero's fall: name, level and class; what felled them and where; "Fallen"; the sign: the camp
static void OpenFallen(void)
{
    char b[64];
    Text_SetSmall(true);
    Text_DrawCentered(STONE_CX, 50, "Here lies", TC_WHITE);
    Text_SetSmall(false);
    Text_DrawCentered(STONE_CX, 60, gPlayer.name, TC_GOLD);
    Text_SetSmall(true);
    snprintf(b, sizeof b, "Lv %u %s", (unsigned)gPlayer.level, gClasses[gPlayer.classId].name);
    Text_DrawCentered(STONE_CX, 74, b, TC_WHITE);
    Text_SetSmall(false);
    Text_DrawCentered(STONE_CX, 89, "Fallen", TC_RED);
    Text_SetSmall(true);
    if (gLastHitBy < MOB_SPECIES_COUNT) {
        snprintf(b, sizeof b, "Slain by %s", gMobNames[gLastHitBy]);
        Text_DrawCentered(STONE_CX, 106, b, TC_WHITE);
    }
    if (gLevel.info)
        Text_DrawCentered(STONE_CX, 116, gLevel.info->name, TC_WHITE);
    const char *t = Hardcore_Title(gPlayer.level);  // the Hardcore title they earned
    if (t)
        snprintf(b, sizeof b, "Hardcore - %s", t);
    else
        snprintf(b, sizeof b, "Hardcore");
    Text_DrawCentered(STONE_CX, 132, b, TC_GOLD);
    Text_SetSmall(false);
    SignText("Camp");
    Ghost();
}

static void Open(void)
{
    char b[64], n[24];
    Ui_PagePanel();
    Ui_Backdrop("grave");
    Text_SetGraveLook();
    sWave = 0;
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    // the epitaph:
    // what
    // the town whose ground this is thinks of you (else the town you'll wake in), then the title you wear
    static const char *const kEpitaph[REP_TIER_COUNT] = { "Nobody", "Wanderer", "Good Neighbour", "Local Hero",
                                                          "Pillar of the Community" };
    if (sFallen) {                                  // Hardcore: the memorial's stone
        OpenFallen();
        return;
    }
    int town = Rep_Here();
    if (town < 0 && gLevels[sTown].rep != 0xFF)
        town = gLevels[sTown].rep;
    u8 tier = town >= 0 ? Rep_Tier(town) : REP_STRANGER;
    Text_SetSmall(true);
    snprintf(b, sizeof b, "Here lies a %s", kEpitaph[tier]);
    if (Text_Width(b) <= 136) {
        Text_DrawCentered(STONE_CX, 54, b, TC_WHITE);
    } else {
        Text_DrawCentered(STONE_CX, 50, "Here lies a", TC_WHITE);
        Text_DrawCentered(STONE_CX, 58, kEpitaph[tier], TC_WHITE);
    }
    const char *ti = Titles_ShownText();            // the title on the name tag (titles.h)
    if (ti) {
        snprintf(b, sizeof b, "~ %s ~", ti);
        Text_DrawCentered(STONE_CX, 68, b, TC_WHITE);
    }
    Text_SetSmall(false);
    Text_DrawCentered(STONE_CX, 89, "You died...", TC_RED);
    if (sPct && sLost) {
        Ui_FormatThousands(n, sizeof n, sLost);
        snprintf(b, sizeof b, "Lost %s EXP", n);
        Text_DrawCentered(STONE_CX, 106, b, TC_WHITE);
        u32 pct = (u32)((u64)sLost * 100 / (Player_ExpToNext(gPlayer.level) ? Player_ExpToNext(gPlayer.level) : 1));
        if (pct < sPct)                             // (beta B22) the loss was capped at the EXP held
            snprintf(b, sizeof b, "All EXP this level (%lu%%)", (unsigned long)(pct ? pct : 1));
        else
            snprintf(b, sizeof b, "%u%% of this level", sPct);
        Text_SetSmall(true);
        Text_DrawCentered(STONE_CX, 122, b, TC_WHITE);
    } else {
        Text_SetSmall(true);
        Text_DrawCentered(STONE_CX, 110, sPct ? "No EXP to lose this time." : "Beginners don't lose EXP.", TC_WHITE);
    }
    snprintf(b, sizeof b, "EXP %lu / %lu", (unsigned long)gPlayer.exp, (unsigned long)Player_ExpToNext(gPlayer.level));
    Text_DrawCentered(STONE_CX, 132, b, TC_WHITE);
    if (sEndless) {                                 // the endless dungeon's weekly lives
        if (sRevive >= 0)
            snprintf(b, sizeof b, "Lives: %d / %d", Dungeon_LivesLeft(), ENDLESS_LIVES_PER_WEEK);
        else
            snprintf(b, sizeof b, "No lives left this week");
        Text_DrawCentered(STONE_CX, 143, b, sRevive >= 0 ? TC_GOLD : TC_RED);
    }
    // the town on the signboard: white capitals with a dark edge, like MapleStory's own signboards; two lines if long
    Text_SetSmall(false);
    char up[32];
    const char *where = gLevels[sTown].name;      // a dungeon fall: the dungeon's name on the sign
    if (sRevive >= 0 && gLevels[sRevive].dungeon < DUNGEON_COUNT)
        where = gDungeons[gLevels[sRevive].dungeon].name;
    else if (sOutside >= 0)                       // the endless dungeon's entrance map
        where = gLevels[sOutside].name;
    snprintf(up, sizeof up, "%s", where);
    for (char *p = up; *p; p++)
        if (*p >= 'a' && *p <= 'z')
            *p = (char)(*p - 32);
    char *sp = Text_Width(up) > 66 ? strrchr(up, ' ') : NULL;
    if (sp) {
        *sp = 0;
        Text_DrawCentered(SIGN_CX, SIGN_Y - 5, up, TC_GOLD);
        Text_DrawCentered(SIGN_CX, SIGN_Y + 6, sp + 1, TC_GOLD);
    } else {
        Text_DrawCentered(SIGN_CX, SIGN_Y, up, TC_GOLD);
    }
    Text_SetSmall(false);
    Ghost();
}

static void Update(const UiTouch *t)
{
    if ((t->down && Ui_In(t->x, t->y, GHOST_X - 8, GHOST_Y - 6, GHOST_W + 16, GHOST_H + 12)) || (gUiKeysDown & KEY_A)) {
        Death_Revive();
        return;
    }
    if ((++sWave % 6) == 0)                   // the ghost sways
        Ghost();
}

static void Close(void)
{
    Text_SetBubble(false);                    // back to the usual ink
}

const UiPageDef gPageDeath = { Open, Update, Close, NULL, true };
