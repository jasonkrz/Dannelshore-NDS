// Character select + create.
// Runs once at boot, after the start town is loaded and before any save is applied. The top screen is a stage: the
// selected hero in their own zone (the slot's class, gear and look), the mount they ride and the Hunter's pet beside
// them, a nameplate along the bottom (name, level, class / subclass, zone, story step, play time); in a field the hero
// swings their weapon now and then. Switching slots fades the stage out and in on the new hero. The bottom screen
// lists the three save slots as cards (class / subclass icon, level, zone, last played) with Play / New / Delete.
// Create picks a name and the look, with the hero updating live on top. Every hero starts as a Beginner;
// classes are taught by the trainers
// at the Academy (and Leira) once the story sends you there. Uses the game's own text layer and player sprite;
// Ui_GoHome() takes over after.
// (picked: an inn common room, 12 free slots, Hardcore heroes as a
// fallen memorial) the camp: every hero stands together in the Wayfarer's Inn, the one picked in full colour, the
// others as sepia likenesses (their stand frame, made once at the start), the fallen as tombstones by the left wall.
// The bottom screen is a 2 x 6 grid of cards. Create has a Mode row: Normal or Hardcore (hardcore.h).
// (the stage's companions, swings, nameplate and fade, and the slot cards.)
#include "charsel.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "autohunt.h"
#include "gadget.h"
#include "gfx.h"
#include "node.h"
#include "level.h"
#include "log.h"
#include "player.h"
#include "save.h"
#include "skill.h"
#include "subgfx.h"
#include "text.h"
#include "title.h"
#include "ui_common.h"
#include "ui_create.h"
#include "ui_sub.h"
#include "gen/assets.h"
#include "gen/tables.h"
#include "lid.h"
#include "testmode.h"
#include "hardcore.h"
#include "fx.h"
#include "pet_emotes.h"

// ------------------------------------------------------------------ bottom screen layout
#define GRID_COLS 2                     // 12 slots: two columns of six
#define CARD_X0 6
#define CARD_DX 123
#define CARD_W  121
#define CARD_H  21
#define CARD_Y0 17
#define CARD_DY 22
#define CARD_ICON 16                    // the class / subclass icon (a sprite, SubGfx tree icon slots 0..11)
static int CardX(int k) { return CARD_X0 + (k % GRID_COLS) * CARD_DX; }
static int CardY(int k) { return CARD_Y0 + (k / GRID_COLS) * CARD_DY; }
#define BTN_Y   152
#define BTN_H   18
#define BTN_W   78
static const int kBtnX[3] = { 6, 89, 172 };
enum { BTN_PLAY, BTN_NEW, BTN_DELETE };

enum { MODE_SELECT, MODE_DELETE, MODE_CREATE };
static SavePeek sPeek[SAVE_SLOTS];
static int sSel, sMode;
static s32 sPx, sPy;
static u8 sClass;
static CreateHero sNew;                         // the hero being made: look, outfit, mode, name (ui_create.c changes them)
static bool sDone, sFresh;

// a name typed at creation that
// opens an origin: the hero starts as that class at ORIGIN_LEVEL in its start town, and its own opening plays
// (tools/origins_2026_12_08.py: the cutscene and quests, flagged origin_mob / origin_homesteader). The names are the
// story's own:
// Hollis Fenn, Pio's missing farmhand; Wynn Barrow, Tam's sibling home from soldiering. The hero keeps the
// form typed, in the story's capitals; the story knows the surname either way.
#define ORIGIN_LEVEL 10
static const struct { const char *full, *first; u8 cls; const char *line; } kOrigins[] = {
    { "Hollis Fenn", "Hollis", CLASS_MOB,         "Pio's farmhand: Mob, Lv 10" },
    { "Wynn Barrow", "Wynn",   CLASS_HOMESTEADER, "Tam's kin: Homesteader, Lv 10" },
};
#define ORIGIN_COUNT (int)(sizeof kOrigins / sizeof kOrigins[0])
static int sOrigin = -1;                        // kOrigins index, -1 none

static bool SameName(const char *a, const char *b)  // case-blind, whole string
{
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        char y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (x != y)
            return false;
    }
    return !*a && !*b;
}

// kOrigins index for a typed name (*form: the story's spelling of the form matched), -1 none
static int OriginOf(const char *name, const char **form)
{
    while (*name == ' ')
        name++;
    for (int i = 0; i < ORIGIN_COUNT; i++)
        for (int f = 0; f < 2; f++) {
            const char *s = f ? kOrigins[i].first : kOrigins[i].full;
            if (SameName(name, s)) {
                *form = s;
                return i;
            }
        }
    return -1;
}

int CharSel_Origin(void) { return sFresh && sOrigin >= 0 ? kOrigins[sOrigin].cls : -1; }

// the bottom screen: night, a campfire's glow
// rising from below (ordered dither through three ember steps), a thin ember rule under the title
static void CampBg(void)
{
    static const u8 kB[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    static u8 xs[256], ys[256], cs[256];
    Text_FillRect(0, 0, 256, 192, TEXT_CAMP_NIGHT);
    for (int y = 96; y < 192; y++) {
        int n = 0;
        for (int x = 0; x < 256; x++) {
            int dx = (x - 128) * 3 / 4, dy = 210 - y;      // an ellipse of light, wide and low
            int d2 = dx * dx + dy * dy * 2;
            int v = 48 - d2 / 384;                          // 0..48: three steps of 16
            if (v <= 0)
                continue;
            int step = (v + kB[y & 3][x & 3]) / 16;         // dithered between steps
            if (step <= 0)
                continue;
            xs[n] = (u8)x, ys[n] = (u8)y, cs[n] = (u8)(TEXT_CAMP_GLOW1 - 1 + (step > 3 ? 3 : step));
            n++;
        }
        if (n)
            Text_Plots(xs, ys, cs, n);
    }
}

static bool In(int px, int py, int x, int y, int w, int h) { return px >= x && px < x + w && py >= y && py < y + h; }
static bool Creating(void) { return sMode == MODE_CREATE; }

// ------------------------------------------------------------------ what stands behind the hero
// a saved
// hero stands in their own zone (the real map, loaded for the preview: terrain only, no NPCs or monsters), an empty slot
// and character creation show the intro's charter boat (a Blender render of the deck without the hero,
// tools/intro/charsel_ship.py -> backdrops/charsel_ship.bin), the live hero standing at SHIP_FEET on it.
#define SHIP_FILE   "backdrops/charsel_ship.bin"
#define SHIP_FEET_X 132
#define SHIP_FEET_Y 122
#define SCENE_SHIP  (-1)
#define STAGE_FEET_Y 116                // a zone: the hero's feet this far down the screen (over the nameplate)
static u32 sFirst, sLoaded;         // the start zone; the zone in memory
static int sScene = -2;             // SCENE_SHIP or the level shown (-2: nothing yet)
static int sCampLv = -1;            // the camp: the Wayfarer's Inn's common room (-1: not found)

static void LoadZone(u32 lv)
{
    if (sLoaded == lv)
        return;
    if (lv == sFirst)
        Level_Load(lv);
    else if (!Level_LoadView(lv)) {                 // a stage: no monster sheets (the outfit needs the room)
        Log("select: no room for %s's map, the start zone's stage instead", gLevels[lv].name);
        Level_Load(sFirst);                         // (no block for it now; the game loads it once select is gone)
        lv = sFirst;
    }
    sLoaded = lv;
}

static bool FloorTop(s32 x, s32 near, s32 *feet);
static void CampFloors(void);
static void CampLayout(void);
#define STAGE_HERO_X 152                // a zone: the hero this far across the screen (companions behind them)

// Where the hero stands on a zone's stage: the map's entry point, unless that's by its edge (most are: a portal),
// then the nearest spot toward the middle with floor at about the same height and room above it, so the camera
// needn't clamp and the companions have ground behind.
static void StagePoint(s32 *px, s32 *py)
{
    s32 lo = STAGE_HERO_X, hi = gLevel.pixelW - (SCREEN_WIDTH - STAGE_HERO_X);
    if (hi < lo)
        return;
    s32 tx = clamp_s32(*px, lo, hi);
    for (int k = 0; k <= 24 && tx != *px; k++) {
        s32 x = tx + (tx > *px ? -k * 8 : k * 8), feet;
        if ((tx > *px ? x <= *px : x >= *px))
            break;
        if (FloorTop(x, *py, &feet) && !Level_IsFloor(Level_CollAt(x, feet - 24)) &&
            !Level_IsFloor(Level_CollAt(x, feet - 40))) {
            *px = x;
            *py = feet;
            return;
        }
    }
}

static void ShowScene(int want)
{
    if (want == sScene)
        return;
    if (want == SCENE_SHIP) {
        LoadZone(sFirst);                           // (the hero stands on the start zone's ground, hidden)
        Level_ShowScene(SHIP_FILE);
        Player_Init(sPx, sPy);
    } else {
        LoadZone((u32)want);
        Level_EndScene();
        if (sCampLv >= 0 && want == sCampLv) {      // its floors, as the room has them
            CampFloors();
            CampLayout();
        }
        s32 x = gLevel.hdr->playerX, y = gLevel.hdr->playerY;
        StagePoint(&x, &y);
        Player_Init(x, y);
    }
    sScene = want;
}

// back to the start zone as main.c left it (it loads the slot's own zone itself, after Save_Load)
static void EndScenes(void)
{
    if (sLoaded != sFirst) {
        Level_Load(sFirst);
        sLoaded = sFirst;
        Gadget_OnMapChange();
        AutoHunt_OnMapChange();
        Node_OnMapChange();
    }
    Level_EndScene();
    sScene = -2;
}

static int WantScene(void)
{
    const SavePeek *p = &sPeek[sSel];
    if (Creating())
        return SCENE_SHIP;
    if (sCampLv >= 0)                               // the camp
        return sCampLv;
    return p->used && p->map < LEVEL_COUNT ? (int)p->map : SCENE_SHIP;
}

static bool InCamp(void) { return sScene >= 0 && sScene == sCampLv; }
static bool Fallen(int k) { return sPeek[k].used && sPeek[k].hc.fallen; }

// ------------------------------------------------------------------ the camp
// the Wayfarer's Inn's common room (320 x 192, the floor at 168, the art's upper storey along the top): each
// living hero takes the next activity spot in slot order (a new hero picked: the next free one), in its pose: by the
// hearth, at the table, at the counter, asleep on the couch upstairs, on the stairs... The fallen lie under the stairs.
// The camera glides to the picked hero; the nameplate sits at the top, or at the foot when they're upstairs.
// the Inn is two storeys on one map now (352 x 280): the spots name their
// storey, not a y; CampFloors reads each storey's floor off the room's collision once it's loaded, and the camera
// glides up and down to the picked hero as well as across
enum { CAMP_DOWN, CAMP_UP };
static s16 sFloorY[2] = { 232, 112 };   // the ground floor's and the upstairs' feet (CampFloors)
typedef struct { s16 x; u8 up, pose; s8 face; } CampSpot;   // face: 1 right, -1 left
static const CampSpot kSpots[SAVE_SLOTS] = {
    { 246, CAMP_DOWN, PANIM_SIT,    1 },    // warming at the hearth
    { 178, CAMP_DOWN, PANIM_SIT,    1 },    // at the table
    { 132, CAMP_DOWN, PANIM_STAND, -1 },    // at the dresser
    { 318, CAMP_UP,   PANIM_PRONE, -1 },    // asleep on the couch upstairs
    { 222, CAMP_DOWN, PANIM_SIT,   -1 },    // across the table
    { 332, CAMP_DOWN, PANIM_STAND, -1 },    // by the milk churns
    { 140, CAMP_UP,   PANIM_STAND,  1 },    // on the landing upstairs
    { 100, CAMP_DOWN, PANIM_ALERT,  1 },    // in from the road
    { 296, CAMP_DOWN, PANIM_STAND, -1 },    // by the fire's other side
    { 200, CAMP_DOWN, PANIM_STAND,  1 },    // at the table's end
    {  96, CAMP_UP,   PANIM_PRONE,  1 },    // asleep upstairs, by the desk
    { 262, CAMP_UP,   PANIM_STAND, -1 },    // upstairs by the plant
};
static s16 sSpotX[SAVE_SLOTS], sSpotY[SAVE_SLOTS];
static u8 sSpotPose[SAVE_SLOTS];
static s8 sSpotFace[SAVE_SLOTS];
static s32 sCamX = -1;                  // the camp camera's x (24.8), -1 = jump to the first target
static s32 sCamY = -1;                  // its y (24.8), -1 = jump there too
static u16 *sSnap[SAVE_SLOTS];          // each living hero's sepia likeness (64x64 4bpp sprite), NULL none
static u8 sSnapPal = 0xFF;
#define CAMP_OAM(k) (OAM_MOB_FIRST + (k))   // 79..90: no monsters on the camp's stage

// a spot's pose for the hero previewed now: a seat only when everything worn has sit art (else Player_PoseAnim gives
// the battle crouch: they stand at ease instead)
static u8 CampPose(u8 pose)
{
    return pose == PANIM_SIT && Player_PoseAnim(PANIM_SIT) != PANIM_SIT ? PANIM_STAND : pose;
}

// the camp room's two floors: the ground under x 200 (the bottom-most floor), the upstairs (the top-most); kept as they
// were if the room isn't the one loaded
static void CampFloors(void)
{
    if (sCampLv < 0 || sLoaded != (u32)sCampLv)
        return;
    const s32 x = 200;
    for (s32 y = gLevel.pixelH - 1; y > 0; y--)
        if (Level_IsFloor(Level_CollAt(x, y)) && !Level_IsFloor(Level_CollAt(x, y - 1))) {
            sFloorY[CAMP_DOWN] = (s16)y;
            break;
        }
    for (s32 y = 1; y < sFloorY[CAMP_DOWN]; y++)
        if (Level_IsFloor(Level_CollAt(x, y)) && !Level_IsFloor(Level_CollAt(x, y - 1))) {
            sFloorY[CAMP_UP] = (s16)y;
            break;
        }
}

static s32 CampCamY(int k)              // the camera's y with hero k in view: feet ~150 px down the screen
{
    return gLevel.pixelH > SCREEN_HEIGHT ? clamp_s32(sSpotY[k] - 150, 0, gLevel.pixelH - SCREEN_HEIGHT) : 0;
}

static void CampLayout(void)
{
    int f = 0, n = 0;
    for (int k = 0; k < SAVE_SLOTS; k++) {
        if (Fallen(k)) {                            // under the stairs, side by side
            sSpotX[k] = (s16)(14 + 18 * (f++ % 4));
            sSpotY[k] = sFloorY[CAMP_DOWN];
            sSpotPose[k] = PANIM_STAND;
            sSpotFace[k] = 1;
        } else if (sPeek[k].used || k == sSel) {
            const CampSpot *c = &kSpots[n++ % SAVE_SLOTS];
            sSpotX[k] = c->x;
            sSpotY[k] = sFloorY[c->up];
            sSpotPose[k] = c->pose;
            sSpotFace[k] = c->face;
        }
    }
}

// the hero now previewed (Player_PreviewOutfit), its stand frame as a sepia likeness in sSnap[k]
static void CampSnap(int k, u8 pose)
{
    static u16 pal[256];
    static u8 px[PLAYER_CELL * PLAYER_CELL / 2] ALIGN(4);
    if (!sSnap[k] && !(sSnap[k] = oamAllocateGfx(&oamMain, SpriteSize_64x64, SpriteColorFormat_16Color)))
        return;                                     // no sprite room: that hero goes unseen
    Player_PaletteInto(pal);
    const u8 *f = Player_MergedFrame(gPlayerGfx.seq[gPlayerGfx.anims[Player_PoseAnim(pose)].first]);
    for (int i = 0; i < PLAYER_CELL * PLAYER_CELL; i++) {   // (8bpp and 4bpp tiles share their order: 64 px a tile)
        u8 c = f[i], v = 0;
        if (c & 15) {
            u16 rgb = pal[c];
            int l = ((rgb & 31) * 3 + ((rgb >> 5) & 31) * 6 + ((rgb >> 10) & 31)) / 10;   // 0..31
            v = (u8)(1 + l * 14 / 31);
        }
        u8 *d = &px[i >> 1];
        *d = (i & 1) ? (u8)((*d & 0x0F) | (v << 4)) : (u8)((*d & 0xF0) | v);
    }
    DC_FlushRange(px, sizeof px);
    dmaCopy(px, sSnap[k], sizeof px);
}

static void ZzInit(void);

static void CampInit(void)
{
    sCampLv = -1;
    for (int l = 0; l < LEVEL_COUNT; l++)
        if (!strcmp(gLevels[l].name, "Wayfarer's Inn")) {
            sCampLv = l;
            break;
        }
    if (sCampLv < 0)
        return;
    ZzInit();
    sSnapPal = Pal_Alloc();
    if (sSnapPal != 0xFF) {                         // sepia, dark umber to candle-lit cream
        u16 pal[16] = { 0 };
        for (int i = 1; i < 16; i++) {
            int t = (i - 1) * 256 / 14;
            pal[i] = RGB15(4 + 24 * t / 256, 3 + 19 * t / 256, 2 + 12 * t / 256);
        }
        Pal_Write(sSnapPal, pal);
    }
    CampLayout();
    for (int k = 0; k < SAVE_SLOTS && sSnapPal != 0xFF; k++)
        if (sPeek[k].used && !Fallen(k)) {
            const SavePeek *p = &sPeek[k];
            Player_PreviewOutfit(p->equip, p->cosmetic, &p->look, p->classId);
            CampSnap(k, CampPose(sSpotPose[k]));
        }
}

// the sleepers: Animal Training's Zz emote (pet_emotes.h, 16x16), drifting up
// from their heads now and then, on its own 16-colour sprite
static bool sSwap;                      // (the stage's fade, below)
static int sHold;

#define ZZ_OAM_FIRST (OAM_MOB_FIRST + SAVE_SLOTS)  // 91..96
#define ZZ_MAX 6
#define ZZ_AFFINE 18                    // (the monsters' 0..17: none on the camp's stage)
static u16 *sZzGfx;
static u8 sZzPal = 0xFF;
static u16 sZzT;

static void ZzInit(void)
{
    if (sZzGfx || (sZzPal = Pal_Alloc()) == 0xFF)
        return;
    if (!(sZzGfx = oamAllocateGfx(&oamMain, SpriteSize_16x16, SpriteColorFormat_16Color))) {
        Pal_Free(sZzPal);
        sZzPal = 0xFF;
        return;
    }
    Pal_Write(sZzPal, kEmoPal);
    static u8 px[128] ALIGN(4);                     // 4 tiles of 8x8, 4bpp, 1D order
    const u8 *src = kEmoPx[EMO_ZZZ];
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            u8 *d = &px[((y >> 3) * 2 + (x >> 3)) * 32 + (y & 7) * 4 + ((x & 7) >> 1)];
            u8 v = src[y * 16 + x] & 15;
            *d = (x & 1) ? (u8)((*d & 0x0F) | (v << 4)) : (u8)((*d & 0xF0) | v);
        }
    DC_FlushRange(px, sizeof px);
    dmaCopy(px, sZzGfx, sizeof px);
}

static void ZzFree(void)
{
    for (int i = 0; i < ZZ_MAX; i++)
        Gfx_Hide(ZZ_OAM_FIRST + i);
    if (sZzGfx)
        oamFreeGfx(&oamMain, sZzGfx);
    sZzGfx = NULL;
    if (sZzPal != 0xFF)
        Pal_Free(sZzPal);
    sZzPal = 0xFF;
}

static void ZzDraw(void)
{
    int n = 0;
    sZzT++;
    for (int k = 0; k < SAVE_SLOTS && n < ZZ_MAX && sZzGfx && InCamp() && !Creating() && !sSwap && !sHold; k++) {
        if (!sPeek[k].used && k != sSel)
            continue;
        if (Fallen(k) || sSpotPose[k] != PANIM_PRONE)
            continue;
        int t = (sZzT + k * 37) % 120;              // up and away over 80 frames, then a rest
        if (t >= 80)
            continue;
        s32 hx = sSpotX[k] + sSpotFace[k] * (24 + t / 5), hy = sSpotY[k] - 6 - t / 10, sx, sy;   // out in front of the face (upstairs: little room above)
        bool vis = Gfx_ToScreen(hx - 16, hy - 16, 32, 32, &sx, &sy) && t % 40 < 36;
        oamRotateScale(&oamMain, ZZ_AFFINE, 0, 1 << 7, 1 << 7);    // 2x (the emote is drawn for the bottom screen)
        oamSet(&oamMain, ZZ_OAM_FIRST + n, sx, sy, SPRITE_PRIO_WORLD, sZzPal, SpriteSize_16x16, SpriteColorFormat_16Color,
               sZzGfx, ZZ_AFFINE, true, !vis, false, false, false);
        n++;
    }
    for (; n < ZZ_MAX; n++)
        Gfx_Hide(ZZ_OAM_FIRST + n);
}

static void CampFree(void)
{
    ZzFree();
    for (int k = 0; k < SAVE_SLOTS; k++) {
        Gfx_Hide(CAMP_OAM(k));
        if (sSnap[k])
            oamFreeGfx(&oamMain, sSnap[k]);
        sSnap[k] = NULL;
    }
    if (sSnapPal != 0xFF)
        Pal_Free(sSnapPal);
    sSnapPal = 0xFF;
}


static void CampDraw(void)
{
    for (int k = 0; k < SAVE_SLOTS; k++) {
        int oam = CAMP_OAM(k);
        const SavePeek *p = &sPeek[k];
        if (!InCamp() || Creating() || !p->used || (k == sSel && !Fallen(k)) || sSwap || sHold) {
            Gfx_Hide(oam);
            continue;
        }
        if (Fallen(k)) {                            // the memorial: a tombstone where they'd stand
            const FxInfo *fi = &gFxInfo[FX_TOMB_LAND];
            Fx_DrawAt(oam, FX_TOMB_LAND, (u8)(fi->frames - 1), sSpotX[k], sSpotY[k] - 16, false);
            continue;
        }
        if (!sSnap[k]) {
            Gfx_Hide(oam);
            continue;
        }
        bool flip = sSpotFace[k] > 0;               // (source art faces left)
        s32 ox = flip ? PLAYER_CELL - gPlayerGfx.originX : gPlayerGfx.originX;
        s32 sx, sy;
        bool vis = Gfx_ToScreen(sSpotX[k] - ox, sSpotY[k] - gPlayerGfx.originY, PLAYER_CELL, PLAYER_CELL, &sx, &sy);
        oamSet(&oamMain, oam, sx, sy, SPRITE_PRIO_WORLD, sSnapPal, SpriteSize_64x64, SpriteColorFormat_16Color, sSnap[k],
               -1, false, !vis, flip, false, false);
    }
}

// ------------------------------------------------------------------ the companions
// The mount the hero rides and the Hunter's pet stand beside them on the stage: the creature's own standing loop, on
// the hero's floor (behind them, else in front where there's no floor). Their species load for the stage only: one
// this map already has stays, one loaded here goes again.
enum { BUDDY_MOUNT, BUDDY_PET, BUDDIES };
typedef struct {
    MobId sp;
    bool added, placed, shown;
    s32 x, y;
    u8 anim, step, tick;
} Buddy;
static Buddy sBuddy[BUDDIES];
static const int kBuddyOam[BUDDIES] = { OAM_MOUNT, OAM_PET };
static s32 BuddyW(int i)                            // the creature's drawn width, about (its sprite box, less a margin)
{
    const MobGfx *g = sBuddy[i].sp != MOB_NONE ? Gfx_Mob(sBuddy[i].sp) : NULL;
    return g ? g->hdr.w * 3 / 4 : 0;
}

static void BuddiesDrop(void)
{
    for (int i = 0; i < BUDDIES; i++) {
        Buddy *b = &sBuddy[i];
        Gfx_Hide(kBuddyOam[i]);
        if (b->sp != MOB_NONE && b->added)
            Gfx_DropMob(b->sp);
        memset(b, 0, sizeof *b);
        b->sp = MOB_NONE;
    }
}

static void BuddiesLoad(void)
{
    const SavePeek *p = &sPeek[sSel];
    if (Creating() || !p->used || sScene == SCENE_SHIP || p->hc.fallen)
        return;
    MobId want[BUDDIES] = { InCamp() ? MOB_NONE : p->mount, p->pet };   // (the camp: no mounts indoors)
    for (int i = 0; i < BUDDIES; i++) {
        MobId sp = want[i];
        if (sp == MOB_NONE || sp >= MOB_SPECIES_COUNT)
            continue;
        bool had = Gfx_Mob(sp) != NULL;
        if (!had && !Gfx_AddMob(sp))
            continue;                               // no slot / palette left: the stage goes without it
        const MobGfx *g = Gfx_Mob(sp);
        sBuddy[i].sp = sp;
        sBuddy[i].added = !had;
        sBuddy[i].anim = g && g->hdr.anims[ANIM_STAND].count ? ANIM_STAND : ANIM_MOVE;
    }
}

static bool FloorTop(s32 x, s32 near, s32 *feet)  // the top of the floor under x within a step of `near`
{
    if (x < 8 || x >= gLevel.pixelW - 8)
        return false;
    for (s32 y = near - 16; y <= near + 24; y++)
        if (Level_IsFloor(Level_CollAt(x, y)) && !Level_IsFloor(Level_CollAt(x, y - 1))) {
            *feet = y;
            return true;
        }
    return false;
}

static void BuddiesPlace(void)
{
    s32 hx = FX_INT(gPlayer.body.x), hy = FX_INT(gPlayer.body.y);
    for (int i = 0; i < BUDDIES; i++) {
        Buddy *b = &sBuddy[i];
        if (b->sp == MOB_NONE || b->placed)
            continue;
        b->placed = true;
        s32 off = -(10 + BuddyW(i) / 2);           // just behind the hero, the mount behind the pet
        if (i == BUDDY_MOUNT && sBuddy[BUDDY_PET].sp != MOB_NONE)
            off -= BuddyW(BUDDY_PET) / 2 + BuddyW(i) / 2 - 6;
        if (FloorTop(hx + off, hy, &b->y))
            b->x = hx + off, b->shown = true;
        else if (FloorTop(hx - off, hy, &b->y))     // no floor behind: in front, turned to the hero
            b->x = hx - off, b->shown = true;
    }
}

static void BuddiesDraw(void)
{
    for (int i = 0; i < BUDDIES; i++) {
        Buddy *b = &sBuddy[i];
        const MobGfx *g = b->sp != MOB_NONE ? Gfx_Mob(b->sp) : NULL;
        if (!g || !b->shown || !g->hdr.anims[b->anim].count) {
            Gfx_Hide(kBuddyOam[i]);
            continue;
        }
        const AnimRange *r = &g->hdr.anims[b->anim];
        if (b->step >= r->count)
            b->step = 0;
        if (++b->tick >= g->delay[r->first + b->step]) {
            b->tick = 0;
            b->step = (u8)((b->step + 1) % r->count);
        }
        u8 frame = g->seq[r->first + b->step];
        bool flip = b->x <= FX_INT(gPlayer.body.x);     // source art faces left: the one behind faces the way the
        s32 ox = flip ? g->hdr.w - g->hdr.originX : g->hdr.originX;   // hero does, one in front turns to them
        s32 sx, sy;
        bool vis = Gfx_ToScreen(b->x - ox, b->y - g->hdr.originY, g->hdr.w, g->hdr.h, &sx, &sy);
        oamSet(&oamMain, kBuddyOam[i], sx, sy, SPRITE_PRIO_WORLD, Gfx_MobPal(b->sp), g->size, SpriteColorFormat_16Color,
               Gfx_MobFrameIf(kBuddyOam[i], b->sp, frame, vis), -1, false, !vis, flip, false, false);
    }
}

// ------------------------------------------------------------------ the nameplate
// 256x64 along the bottom of the top screen: a smoked band (semi-transparent sprites over the map: the world's
// BLDALPHA, its top rows dithered in) and the text over it (outlined, like the area title): the name big, then
// "Lv 62 Druid - Feral", the zone and its region, the story step and play time. Four 64x64 16-colour sprites each
// (16 KB of sprite VRAM, one pooled palette), built in one 8 KB RAM buffer; all freed when the select ends.
#define PL_W 256
#define PL_H 64
#define PL_Y (SCREEN_HEIGHT - PL_H)
static int sPlY = PL_Y;                 // the camp: along the top (the inn's floor is low on the screen)
static s8 sPlTop = -1;                  // the band drawn for: 1 top, 0 bottom, -1 not yet
#define PL_OAM_TEXT OAM_SPARE_FIRST     // 11..14 (free)
#define PL_OAM_BAND OAM_MARK_EXTRA      // 112..115 (the area title's and a town's extra quest marks: none here)
#define PL_BYTES (4 * 64 * 64 / 2)
#define PL_FADE_ROWS 14                 // the band's top rows dither in
enum { PC_BAND = 1, PC_OUT, PC_NAME_TOP, PC_NAME_BOT, PC_WHITE, PC_BLUE, PC_ZONE, PC_MUTED, PC_STORY, PC_RED };
static u8 *sPlBuf;
static u16 *sPlGfx[8];                  // 0..3 text, 4..7 band
static u8 sPlPal = 0xFF;
static const u8 kBayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

static u8 *PlAt(int x, int y)
{
    int s = x >> 6, lx = x & 63;
    return sPlBuf + s * 2048 + ((y >> 3) * 8 + (lx >> 3)) * 32 + (y & 7) * 4 + ((lx & 7) >> 1);
}

static u8 PlGet(int x, int y)
{
    if ((unsigned)x >= PL_W || (unsigned)y >= PL_H)
        return 0xFF;
    return (x & 1) ? *PlAt(x, y) >> 4 : *PlAt(x, y) & 15;
}

static void PlPx(int x, int y, u8 c)
{
    if ((unsigned)x >= PL_W || (unsigned)y >= PL_H)
        return;
    u8 *b = PlAt(x, y);
    *b = (x & 1) ? (u8)((*b & 0x0F) | (c << 4)) : (u8)((*b & 0xF0) | c);
}

static int StrW(const char *s, int sc)
{
    int w = 0;
    for (; *s; s++)
        w += gFontAdvance[Text_GlyphIndex((u8)*s)];
    return w * sc;
}

// too wide for w px: cut at a whole glyph and end in "..." (s has room for 3 more chars)
static void Fit(char *s, int w, int sc)
{
    if (StrW(s, sc) <= w)
        return;
    for (int n = (int)strlen(s); n > 0; n--) {
        strcpy(s + n - 1, "...");
        if (StrW(s, sc) <= w)
            return;
    }
}

// s at (x, y), each glyph pixel sc x sc, outlined; the glyphs' upper half `top`, the lower `bot`. Returns x after it.
static int PlStr(int x, int y, const char *s, int sc, u8 top, u8 bot)
{
    for (int pass = 0; pass < 2; pass++) {
        int cx = x;
        for (const char *p = s; *p; p++) {
            int g = Text_GlyphIndex((u8)*p);
            const u8 *rows = &gFontRows[g * FONT_CELL_H];
            for (int r = 0; r < FONT_CELL_H; r++)
                for (int b = 0; b < 8; b++)
                    if ((rows[r] << b) & 0x80)
                        for (int dy = 0; dy < sc; dy++)
                            for (int dx = 0; dx < sc; dx++) {
                                int px = cx + b * sc + dx, py = y + r * sc + dy;
                                if (pass == 0) {
                                    for (int oy = -1; oy <= 1; oy++)
                                        for (int ox = -1; ox <= 1; ox++)
                                            if (!PlGet(px + ox, py + oy))
                                                PlPx(px + ox, py + oy, PC_OUT);
                                } else {
                                    PlPx(px, py, r * 2 < FONT_CELL_H ? top : bot);
                                }
                            }
            cx += gFontAdvance[g] * sc;
        }
    }
    return x + StrW(s, sc);
}

static void PlUpload(int first)
{
    DC_FlushRange(sPlBuf, PL_BYTES);
    for (int s = 0; s < 4; s++)
        if (sPlGfx[first + s])
            dmaCopy(sPlBuf + s * 2048, sPlGfx[first + s], 2048);
}

static void PlateInit(void)
{
    sPlPal = Pal_Alloc();
    sPlBuf = malloc(PL_BYTES);
    bool ok = sPlPal != 0xFF && sPlBuf;
    for (int i = 0; i < 8 && ok; i++)
        ok = (sPlGfx[i] = oamAllocateGfx(&oamMain, SpriteSize_64x64, SpriteColorFormat_16Color)) != NULL;
    if (!ok) {                                      // short of memory: the stage goes without its plate
        for (int i = 0; i < 8; i++)
            if (sPlGfx[i])
                oamFreeGfx(&oamMain, sPlGfx[i]);
        memset(sPlGfx, 0, sizeof sPlGfx);
        free(sPlBuf);
        sPlBuf = NULL;
        if (sPlPal != 0xFF)
            Pal_Free(sPlPal);
        sPlPal = 0xFF;
        return;
    }
    const u16 pal[16] = { 0, RGB15(0, 0, 1), RGB15(2, 2, 5), RGB15(31, 31, 28), RGB15(31, 23, 9), RGB15(31, 31, 30),
                          RGB15(19, 24, 31), RGB15(30, 26, 15), RGB15(23, 23, 25), RGB15(27, 29, 21),
                          RGB15(31, 11, 9) };
    Pal_Write(sPlPal, pal);
    sPlTop = -1;
}

// the smoked band, its fading edge toward the picture (top: along the top of the screen, fading at its foot)
static void PlateBand(bool top)
{
    if (!sPlBuf || sPlTop == top)
        return;
    sPlTop = top;
    sPlY = top ? 0 : PL_Y;
    memset(sPlBuf, 0, PL_BYTES);
    for (int y = 0; y < PL_H; y++) {
        int e = top ? PL_H - 1 - y : y;             // rows from the fading edge
        for (int x = 0; x < PL_W; x++)
            if (e >= PL_FADE_ROWS || kBayer[y & 3][x & 3] < e * 16 / PL_FADE_ROWS)
                PlPx(x, y, PC_BAND);
    }
    PlUpload(4);
}

static void PlateFree(void)
{
    for (int s = 0; s < 4; s++) {
        Gfx_Hide(PL_OAM_TEXT + s);
        Gfx_Hide(PL_OAM_BAND + s);
        oamMain.oamMemory[PL_OAM_BAND + s].blendMode = OBJMODE_NORMAL;   // (the area title's sprites after)
    }
    for (int i = 0; i < 8; i++)
        if (sPlGfx[i])
            oamFreeGfx(&oamMain, sPlGfx[i]);
    memset(sPlGfx, 0, sizeof sPlGfx);
    free(sPlBuf);
    sPlBuf = NULL;
    if (sPlPal != 0xFF)
        Pal_Free(sPlPal);
    sPlPal = 0xFF;
}

static void PlateDraw(void)
{
    if (!sPlBuf)
        return;
    for (int s = 0; s < 4; s++) {
        oamSet(&oamMain, PL_OAM_TEXT + s, s * 64, sPlY, 0, sPlPal, SpriteSize_64x64, SpriteColorFormat_16Color,
               sPlGfx[s], -1, false, false, false, false, false);
        oamSet(&oamMain, PL_OAM_BAND + s, s * 64, sPlY, SPRITE_PRIO_WORLD, sPlPal, SpriteSize_64x64,
               SpriteColorFormat_16Color, sPlGfx[4 + s], -1, false, false, false, false, false);
        oamMain.oamMemory[PL_OAM_BAND + s].blendMode = OBJMODE_BLENDED;
    }
}

static void PlayTime(u32 secs, char *b, int n)
{
    u32 h = secs / 3600, m = secs / 60 % 60;
    if (h)
        snprintf(b, n, "Played %luh %02lum", (unsigned long)h, (unsigned long)m);
    else
        snprintf(b, n, "Played %lum", (unsigned long)m);
}

// a centred line of up to two parts in two colours (b may be empty)
static void PlLine(int y, char *a, u8 ca, char *b, u8 cb)
{
    Fit(a, PL_W - 8, 1);
    Fit(b, PL_W - 8 - StrW(a, 1), 1);
    int x = (PL_W - StrW(a, 1) - StrW(b, 1)) / 2;
    x = PlStr(x, y, a, 1, ca, ca);
    PlStr(x, y, b, 1, cb, cb);
}

static void PlateText(void)
{
    if (!sPlBuf)
        return;
    memset(sPlBuf, 0, PL_BYTES);
    const SavePeek *p = &sPeek[sSel];
    char name[24], a[64], b[64];
    if (Creating() || !p->used) {                   // a new hero, on the boat
        snprintf(name, sizeof name, "%s", Creating() && sNew.name[0] ? sNew.name : "New hero");
        if (Creating() && sOrigin >= 0)             // an origin: its class and level
            snprintf(a, sizeof a, "Lv %d %s", ORIGIN_LEVEL, gClasses[kOrigins[sOrigin].cls].name);
        else
            snprintf(a, sizeof a, "Lv 1 %s", gClasses[CLASS_BEGINNER].name);
        b[0] = 0;
    } else {
        snprintf(name, sizeof name, "%s", p->name[0] ? p->name : "Hero");
        snprintf(a, sizeof a, "Lv %u %s", p->level, gClasses[p->classId < CLASS_COUNT ? p->classId : CLASS_BEGINNER].name);
        snprintf(b, sizeof b, "%s", p->spec < SPEC_COUNT ? gSpecs[p->spec].name : "");
        if (b[0]) {
            memmove(b + 3, b, strlen(b) + 1);
            memcpy(b, " - ", 3);
        }
    }
    int sc = StrW(name, 2) <= PL_W - 16 ? 2 : 1;
    PlStr((PL_W - StrW(name, sc)) / 2, sc == 2 ? 5 : 14, name, sc, PC_NAME_TOP, PC_NAME_BOT);
    PlLine(29, a, PC_WHITE, b, PC_BLUE);
    if (Creating() || !p->used) {
        if (Creating() && sOrigin >= 0)
            snprintf(a, sizeof a, "%s", gLevels[gClasses[kOrigins[sOrigin].cls].startLevel].name);
        else
            snprintf(a, sizeof a, "Aboard the charter boat");
        b[0] = 0;
        PlLine(40, a, PC_ZONE, b, PC_ZONE);
    } else if (p->hc.fallen) {                      // a Hardcore hero's memorial
        int lv = -1, sp = -1;
        for (int i = 0; i < LEVEL_COUNT && p->hc.map; i++)
            if (gLevelHash[i] == p->hc.map) { lv = i; break; }
        for (int i = 0; i < MOB_SPECIES_COUNT && p->hc.killer; i++)
            if (gMobHash[i] == p->hc.killer) { sp = i; break; }
        snprintf(a, sizeof a, "Fell in ");
        snprintf(b, sizeof b, "%s", lv >= 0 ? gLevels[lv].name : "the wilds");
        PlLine(40, a, PC_MUTED, b, PC_ZONE);
        if (sp >= 0)
            snprintf(a, sizeof a, "Slain by %s", gMobNames[sp]);
        else
            snprintf(a, sizeof a, "Fallen");
        const char *t = Hardcore_Title(p->hc.level);   // their Hardcore title, if it fits
        b[0] = 0;
        if (t) {
            snprintf(b, sizeof b, " - %s", t);
            if (StrW(a, 1) + StrW(b, 1) > PL_W - 8)
                b[0] = 0;
        }
        PlLine(51, a, PC_RED, b, PC_ZONE);
    } else {
        const LevelInfo *l = &gLevels[p->map < LEVEL_COUNT ? p->map : LEVEL_START];
        snprintf(a, sizeof a, "%s", l->name);
        snprintf(b, sizeof b, "%s%s", l->region && *l->region ? ", " : "", l->region ? l->region : "");
        PlLine(40, a, PC_ZONE, b, PC_MUTED);
        if (p->storyStep < STORY_COUNT)
            snprintf(a, sizeof a, "Story: %s", gStory[p->storyStep].title);
        else
            snprintf(a, sizeof a, "Main story complete");
        PlayTime(p->playSeconds, b + 3, sizeof b - 3);   // (beta B20: the play time ran off the screen) only
        memcpy(b, " - ", 3);                              // whole, else the story alone (the card has it too)
        if (StrW(a, 1) + StrW(b, 1) > PL_W - 8)
            b[0] = 0;
        if (p->hc.on) {                             // Hardcore: said first, in red
            snprintf(b, sizeof b, "%s", a);
            snprintf(a, sizeof a, "Hardcore - ");
            PlLine(51, a, PC_RED, b, PC_STORY);
        } else
            PlLine(51, a, PC_STORY, b, PC_MUTED);
    }
    PlUpload(0);
}

// ------------------------------------------------------------------ the stage: scene, hero, companions, plate
// Switching slots: the top screen dims to black (STAGE_OUT frames), the new zone / hero / companions load in the
// dark (two more frames: the new outfit's sprite lands first), then it comes back up (STAGE_IN frames).
#define STAGE_OUT 5
#define STAGE_IN  10
#define SWING_FIRST 80                  // a field: the hero swings their weapon this long after the stage comes up,
#define TURN_EVERY 420                  // creating: a look over the shoulder, this long
#define TURN_FOR   110
#define SWING_EVERY 330                 // then every so often
static int sBright;                     // the top screen's master brightness (-16 black .. 0)
// sSwap: fading out toward a new stage; sHold: frames still dark after the swap (both declared with the camp, above)
static bool sShown;                     // the screens have faded in
static int sActT;                       // frames since the stage came up

static void ShowSlotHero(void)
{
    const SavePeek *p = &sPeek[sSel];
    ShowScene(WantScene());
    if (InCamp()) {                                 // the camp: the picked hero at their spot, facing in
        CampLayout();
        Player_Init(sSpotX[sSel], sSpotY[sSel]);
        gPlayer.facing = sSpotFace[sSel];
        if (Fallen(sSel))
            return;                                 // (their tombstone stands there; the live sprite is hidden)
    }
    if (p->used) {
        Player_PreviewOutfit(p->equip, p->cosmetic, &p->look, p->classId);
    } else {                                        // empty slot: a new hero in the starter clothes
        static u16 kit[SLOT_COUNT], none[SLOT_COUNT];
        for (int i = 0; i < SLOT_COUNT; i++) kit[i] = none[i] = ITEM_NONE;
        for (u16 id = 0; id < ITEM_COUNT; id++)
            if (gItems[id].starter == 1 && gItems[id].slot < SLOT_COUNT)
                kit[gItems[id].slot] = id;
        for (int i = 0; i < STARTER_OUTFIT_MAX; i++) {  // + the default medieval outfit
            u16 id = gStarterOutfits[0].items[i];
            if (id != ITEM_NONE && gItems[id].slot < SLOT_COUNT)
                kit[gItems[id].slot] = id;
        }
        Player_PreviewOutfit(kit, none, &gLookRef, CLASS_BEGINNER);
    }
}

static void ApplyCreate(bool classChanged)
{
    if (classChanged) {                             // a fresh hero of that class (its kit weapon shows)
        Player_Init(sPx, sPy);
        Player_SetClass(sClass);
        Player_WearOutfit(sNew.outfit);
    }
    Player_SetLook(&sNew.look);
}

static void StageApply(void)
{
    BuddiesDrop();
    if (Creating()) {
        ShowScene(SCENE_SHIP);
        ApplyCreate(true);
    } else {
        ShowSlotHero();
    }
    BuddiesLoad();
    PlateBand(InCamp() && sSpotY[sSel] - CampCamY(sSel) > 100);   // (low on the screen: the plate goes to the top)
    PlateText();
    sActT = 0;
}

// the stage for the current slot / mode: faded when asked or when the scene changes, else at once
static void Restage(bool fade)
{
    if (!sShown || (!sSwap && WantScene() == sScene && (!fade || InCamp()))) {
        StageApply();
        return;
    }
    sSwap = true;
}

static void StageTick(void)
{
    if (sSwap) {
        sBright -= 16 / STAGE_OUT + 1;
        if (sBright <= -16) {
            sBright = -16;
            setBrightness(1, -16);
            StageApply();
            sSwap = false;
            sHold = 2;
        }
    } else if (sHold) {
        sHold--;
    } else if (sBright < 0) {
        sBright += 16 / STAGE_IN + 1;
        if (sBright > 0)
            sBright = 0;
    } else {
        sActT++;
    }
    setBrightness(1, sBright);
}

// ------------------------------------------------------------------ select

static void Button(int i, const char *label, int state)  // 0 off, 1 on, 2 the main one
{
    int x = kBtnX[i];
    Text_Pill(x, BTN_Y, BTN_W, BTN_H, state == 2 ? TC_CHIP_ON : TC_CHIP_OFF, state == 2 ? TC_GOLD : TC_CHIP_EDGE);
    Text_DrawCentered(x + BTN_W / 2, BTN_Y + 3, label, state == 2 ? TC_GREEN : state ? TC_WHITE : TC_MUTED);
}

static int FirstEmpty(void)
{
    for (int k = 0; k < SAVE_SLOTS; k++)
        if (!sPeek[k].used)
            return k;
    return -1;
}

static void LastPlayed(u32 at, char *b, int n)
{
    b[0] = 0;
    if (!at)
        return;                                     // (saves before the time was kept)
    u32 now = (u32)time(NULL);
    int d = now > at ? (int)(now / 86400 - at / 86400) : 0;
    if (d <= 0) snprintf(b, n, "Today");
    else if (d == 1) snprintf(b, n, "Yesterday");
    else snprintf(b, n, "%d days ago", d);
}

static u16 CardIcon(const SavePeek *p)
{
    if (p->spec < SPEC_COUNT)
        return gSpecs[p->spec].icon;
    const ClassData *c = &gClasses[p->classId < CLASS_COUNT ? p->classId : CLASS_BEGINNER];
    return c->skillCount ? gSkills[c->skills[0]].icon : 0xFFFF;
}

static void DrawSelect(void)
{
    char b[48];
    CampBg();
    Text_DrawCentered(128, 4, "Choose your hero", TC_GOLD);
    int used = 0;
    for (int k = 0; k < SAVE_SLOTS; k++)
        used += sPeek[k].used;
    snprintf(b, sizeof b, "%d / %d", used, SAVE_SLOTS);
    Text_SetSmall(true);
    Text_DrawRight(250, 6, b, TC_MUTED);
    Text_SetSmall(false);
    for (int k = 0; k < SAVE_SLOTS; k++) {          // a 2 x 6 grid of cards
        const SavePeek *p = &sPeek[k];
        int x = CardX(k), y = CardY(k), tx = x + 6 + CARD_ICON;
        bool on = k == sSel;
        Text_Pill(x, y, CARD_W, CARD_H, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
        if (!p->used) {
            SubGfx_TreeIconPx((u8)k, 0, 0, 0, TREE_TONE_NORMAL, 0, CARD_ICON, false);
            Text_DrawCentered(x + CARD_W / 2, y + 5, "Empty", TC_MUTED);
            continue;
        }
        bool fallen = p->hc.fallen;
        u16 icon = CardIcon(p);
        SubGfx_TreeIconPx((u8)k, icon, x + 3, y + (CARD_H - CARD_ICON) / 2, fallen || !on ? TREE_TONE_DIM : TREE_TONE_NORMAL
                          , 0, CARD_ICON, icon != 0xFFFF);
        snprintf(b, sizeof b, "%u", p->level);
        int lvw = Text_Width(b);
        Text_DrawRight(x + CARD_W - 4, y + 1, b, fallen ? TC_MUTED : TC_WHITE);
        Text_DrawEllipsis(tx, y + 1, x + CARD_W - 8 - lvw - tx, p->name[0] ? p->name : "Hero", fallen ? TC_MUTED : TC_GOLD);
        Text_SetSmall(true);
        const char *tag = fallen ? "Fallen" : p->hc.on ? "HC" : NULL;
        int tw = tag ? Text_Width(tag) + 4 : 0;
        if (tag)
            Text_DrawRight(x + CARD_W - 4, y + 12, tag, TC_RED);
        const char *cls = p->spec < SPEC_COUNT ? gSpecs[p->spec].name
                        : gClasses[p->classId < CLASS_COUNT ? p->classId : CLASS_BEGINNER].name;
        Text_DrawEllipsis(tx, y + 12, x + CARD_W - 4 - tw - tx, cls, fallen ? TC_MUTED : p->spec < SPEC_COUNT ? TC_BLUE
                          : TC_WHITE);
        Text_SetSmall(false);
    }
    const SavePeek *p = &sPeek[sSel];
    bool playable = p->used && !p->hc.fallen;
    if (sMode == MODE_DELETE) {
        snprintf(b, sizeof b, "Delete %s?", p->name[0] ? p->name : "this hero");
        Text_DrawCentered(128, BTN_Y + BTN_H + 6, b, TC_RED);
        Button(BTN_PLAY, "Keep", 2);
        Button(BTN_DELETE, "Delete", 1);
    } else {
        Button(BTN_PLAY, "Play", playable ? 2 : 0);
        Button(BTN_NEW, "New", !p->used ? 2 : FirstEmpty() >= 0 ? 1 : 0);
        Button(BTN_DELETE, "Delete", p->used ? 1 : 0);
        LastPlayed(p->savedAt, b, sizeof b);
        if (p->used && p->hc.fallen)
            Text_DrawCentered(128, BTN_Y + BTN_H + 6, "Fallen", TC_RED);
        else if (p->used && b[0])
            Text_DrawCentered(128, BTN_Y + BTN_H + 6, b, TC_MUTED);
    }
    SubGfx_Portrait(0, 0, false, false);            // the hero is on the top screen
}

static void HideCardIcons(void)
{
    for (int k = 0; k < SAVE_SLOTS; k++)
        SubGfx_TreeIconPx((u8)k, 0, 0, 0, TREE_TONE_NORMAL, 0, CARD_ICON, false);
}

// ------------------------------------------------------------------ create

// the pages themselves are ui_create.c
static void Named(void)                         // the name page left with Done
{
    const char *form = NULL;
    int o = OriginOf(sNew.name, &form);
    if (o != sOrigin) {                         // an origin's name typed (that class), or typed away (a Beginner)
        sOrigin = o;
        sClass = o >= 0 ? kOrigins[o].cls : CLASS_BEGINNER;
        ApplyCreate(true);
    }
    if (o >= 0)                                 // (the story's spelling, whatever the case typed)
        snprintf(sNew.name, sizeof sNew.name, "%s", form);
    Create_SetLine(o >= 0 ? kOrigins[o].line : NULL);
}

static void StartCreate(void)
{
    sMode = MODE_CREATE;
    sClass = CLASS_BEGINNER;
    sOrigin = -1;
    sNew = (CreateHero){ .look = gLookRef };
    Create_Open(&sNew);
    Restage(false);                                 // (an empty slot is on the boat already: no fade)
}

static void NewHero(void)                           // in the selected slot if it's empty, else the first empty one
{
    if (sPeek[sSel].used) {
        int k = FirstEmpty();
        if (k < 0)
            return;
        sSel = k;
    }
    StartCreate();
}

static void Begin(void)
{
    ApplyCreate(true);
    if (sOrigin >= 0) {                             // an origin: its class at ORIGIN_LEVEL (stats, AP and SP for it)
        gPlayer.level = ORIGIN_LEVEL;
        gPlayer.exp = 0;
        Player_SetClass(sClass);
        // (a Lv 10 hero with 10 SP unspent and only a basic attack, and no trainer scene
        // before it) the SP go round the class's skills a level at a time, as make_test_save spends them; the actives
        // land on the hot bar (Skill_LevelUp -> Skill_AutoBind).
        for (bool any = true; any && Skill_SpFree();) {
            any = false;
            for (u8 i = 0; i < Skill_Count() && Skill_SpFree(); i++)
                any |= Skill_LevelUp(i);
        }
    }
    snprintf(gPlayer.name, sizeof gPlayer.name, "%s", sNew.name);
    gHardcore = (HardcoreSave){ .on = sNew.hardcore };  // hardcore.h
    Save_SetSlot(sSel);
    Save_BeginNew();
    sFresh = true;
    sDone = true;
    gPlayerShowScale = 256;
}

static void Play(void)
{
    sFresh = false;                                 // CharSel_Run loads the slot once the screens are black
    sDone = true;
    gPlayerShowScale = 256;
}

// ------------------------------------------------------------------ input

static bool TapBtn(bool tap, int tx, int ty, int i) { return tap && In(tx, ty, kBtnX[i], BTN_Y, BTN_W, BTN_H); }

static void Input(u16 down, bool tap, int tx, int ty)
{
    if (sMode == MODE_SELECT || sMode == MODE_DELETE) {
        int was = sSel;
        if (down & KEY_UP) sSel = (sSel + SAVE_SLOTS - GRID_COLS) % SAVE_SLOTS;
        if (down & KEY_DOWN) sSel = (sSel + GRID_COLS) % SAVE_SLOTS;
        if (down & (KEY_LEFT | KEY_RIGHT)) sSel ^= 1;
        for (int k = 0; k < SAVE_SLOTS && tap; k++)
            if (In(tx, ty, CardX(k), CardY(k), CARD_W, CARD_H)) sSel = k;
        if (sSel != was) {
            sMode = MODE_SELECT;
            Restage(true);
            return;
        }
        bool used = sPeek[sSel].used, fallen = Fallen(sSel);
        if (sMode == MODE_DELETE) {                 // only a tap on Delete deletes; A / B / Keep keep the hero
            bool del = TapBtn(tap, tx, ty, BTN_DELETE);
            bool keep = (down & KEY_B) || (down & KEY_A) || TapBtn(tap, tx, ty, BTN_PLAY);
            if (del) {
                Save_DeleteSlot(sSel);
                Save_Peek(sSel, &sPeek[sSel]);
                Gfx_Hide(CAMP_OAM(sSel));
                sMode = MODE_SELECT;
                Restage(true);
            }
            if (del || keep) sMode = MODE_SELECT;
            return;
        }
        if (used && !fallen && ((down & (KEY_A | KEY_START)) || TapBtn(tap, tx, ty, BTN_PLAY))) Play();
        else if (used && ((down & KEY_X) || TapBtn(tap, tx, ty, BTN_DELETE))) sMode = MODE_DELETE;
        else if (!used && ((down & (KEY_A | KEY_START)) || TapBtn(tap, tx, ty, BTN_NEW))) StartCreate();
        else if ((down & KEY_Y) || TapBtn(tap, tx, ty, BTN_NEW)) NewHero();
        return;
    }
    u32 did = Create_Input(down, tap, tx, ty);
    if (did & CR_OUTFIT)
        Player_WearOutfit(sNew.outfit);
    if (did & CR_LOOK)
        ApplyCreate(false);
    if (did & CR_DONE)
        Named();
    if ((did & (CR_NAME | CR_DONE)) && !sSwap)
        PlateText();                                // the name typed so far (an origin's class)
    if (did & CR_BACK) {
        Create_Close(false);
        sMode = MODE_SELECT;
        Restage(false);
    } else if (did & CR_BEGIN)
        Begin();
}

// ------------------------------------------------------------------ run

static void StageCamera(void)
{
    // (beta B08: "the preview is tiny ... changes to hair or outfit are hard to judge") creating a hero:
    // the hero stands at 2x on the deck (feet on their spot), back to 1x for the select screen and the game
    gPlayerShowScale = Creating() ? 512 : 256;
    if (sScene == SCENE_SHIP) {                     // the deck: the hero's feet held on their spot of the picture
        gCamera.x = FX_INT(gPlayer.body.x) - SHIP_FEET_X;
        gCamera.y = FX_INT(gPlayer.body.y) - SHIP_FEET_Y;
        return;
    }
    if (InCamp()) {                                 // the camp: toward the picked hero
        s32 want = gLevel.pixelW > SCREEN_WIDTH ? clamp_s32(sSpotX[sSel] - SCREEN_WIDTH / 2, 0, gLevel.pixelW - SCREEN_WIDTH)
                                                : 0;
        if (sCamX < 0)
            sCamX = want << 8;
        sCamX += ((want << 8) - sCamX) / 8;         // glides there
        gCamera.x = sCamX >> 8;
        s32 wy = CampCamY(sSel);                    // and up or down to their storey
        if (sCamY < 0)
            sCamY = wy << 8;
        sCamY += ((wy << 8) - sCamY) / 8;
        gCamera.y = sCamY >> 8;
        return;
    }
    // a zone: the hero a little right of centre when a companion stands behind them, feet over the nameplate
    bool buddy = sBuddy[BUDDY_MOUNT].sp != MOB_NONE || sBuddy[BUDDY_PET].sp != MOB_NONE;
    s32 x = FX_INT(gPlayer.body.x) - (buddy ? STAGE_HERO_X : SCREEN_WIDTH / 2);
    s32 y = FX_INT(gPlayer.body.y) - STAGE_FEET_Y;
    gCamera.x = gLevel.pixelW > SCREEN_WIDTH ? clamp_s32(x, 0, gLevel.pixelW - SCREEN_WIDTH) : 0;
    gCamera.y = gLevel.pixelH > SCREEN_HEIGHT ? clamp_s32(y, 0, gLevel.pixelH - SCREEN_HEIGHT) : 0;
}

bool CharSel_Run(void)
{
    sPx = FX_INT(gPlayer.body.x);
    sPy = FX_INT(gPlayer.body.y);
    sFirst = sLoaded = (u32)(gLevel.info - gLevels);
    sScene = (int)sFirst;
    for (int k = 0; k < SAVE_SLOTS; k++)
        Save_Peek(k, &sPeek[k]);
    sSel = -1;
    sPlTop = -1;
    sCamX = -1;
    sCamY = -1;
    for (int k = 0; k < SAVE_SLOTS; k++)            // the hero saved last; no clock: the first one
        if (sPeek[k].used && !sPeek[k].hc.fallen && (sSel < 0 || sPeek[k].savedAt > sPeek[sSel].savedAt))
            sSel = k;
    if (sSel < 0)
        sSel = 0;
    if (gTest.boot && sPeek[sSel].used) {           // test mode boot=1: that slot, no select screen
        Title_StopSong();                           // (where Title_FadeOut would: before the slot's outfit loads)
        Player_Init(sPx, sPy);
        Save_SetSlot(sSel);
        Save_Load();
        Log("charsel: slot %d loaded (test mode boot=1)", sSel + 1);
        gTest.boot = false;                         // only at boot: Camp still opens the select
        Text_FillRect(0, 0, 256, 192, TC_CLEAR);
        Text_SetRowsDark(0, 5, true);
        bgShow(gBg[BG_HUD]);
        return false;
    }
    sMode = MODE_SELECT;
    sDone = false;
    sShown = sSwap = false;
    sBright = 0;
    sHold = 0;
    for (int i = 0; i < BUDDIES; i++) sBuddy[i].sp = MOB_NONE;
    bgHide(gBg[BG_HUD]);                            // no HUD yet: just the hero in the town
    Ui_IconsReset();                                // the home page's menu icons (icon layer) off
    SubGfx_TreeIconsFree();                         // and the hub's card icons (sprites; Ui_GoHome redraws them)
    Ui_Box(0, 0, 32, 24, gUi9_panel);               // the whole bottom screen is the select panel
    Text_SetRowsDark(0, 24, false);
    Text_SetCampLook();                             // charcoal + firelight, not parchment
    SubGfx_Acquire();
    PlateInit();
    CampInit();                                     // the camp: the inn, every hero's likeness
    Log("charsel: camp at level %d, heap free %lu KB", sCampLv, (unsigned long)Log_HeapFreeKb());
    Restage(false);
    DrawSelect();
    bool faded = false;
    while (!sDone) {
        swiWaitForVBlank();
        oamUpdate(&oamMain);
        Gfx_StreamVblank();
        Player_UploadFrame();
        Create_Vblank();
        Ui_Vblank();
        bgUpdate();
        scanKeys();
        Lid_Check(false);
        u16 down = keysDown();
        SubGfx_TapCursor(keysHeld());
        bool tap = down & KEY_TOUCH;
        touchPosition t = { 0 };
        if (tap) touchRead(&t);
        int mode = sMode, sel = sSel;
        Input(down, tap, t.px, t.py);
        if (!sDone && !Creating() && (mode != sMode || sel != sSel || (down & KEY_A)))
            DrawSelect();
        if (!sDone && !sSwap && Creating() != (mode == MODE_CREATE))
            PlateText();                            // the new hero's (create), the slot's again (back)
        Create_Tick();
        // what the hero is up to: in a field, a swing of the weapon now and then (towns and the boat: standing)
        PlayerInput in = { .cast = 0xFF };
        const SavePeek *p = &sPeek[sSel];
        if (!sSwap && !sHold && !Creating() && p->used && sScene >= 0 && sScene < LEVEL_COUNT &&
            !gLevels[sScene].town && gPlayer.body.grounded && gPlayer.state != PS_ATTACK &&
            (sActT == SWING_FIRST || (sActT > SWING_FIRST && (sActT - SWING_FIRST) % SWING_EVERY == 0)))
            in.cast = HOTKEY_BASIC;
        if (InCamp() && !Creating()) {              // held in their spot's pose (upstairs: no floor)
            Player_HoldPose(CampPose(sSpotPose[sSel]));
            gPlayer.body.grounded = true;
        } else
            Player_Update(&in);
        if (Creating() && !sSwap && !sHold)         // the new hero looks round now and then: every side of the hair and the clothes
            gPlayer.facing = sActT % TURN_EVERY < TURN_EVERY - TURN_FOR ? -1 : 1;
        if (gPlayer.body.grounded)
            BuddiesPlace();
        StageCamera();
        Camera_Apply();
        if (sScene == SCENE_SHIP) {                 // (its picture never scrolls)
            REG_BG3HOFS = 0;
            REG_BG3VOFS = 0;
        }
        Player_Draw();
        if (InCamp() && !Creating() && Fallen(sSel))
            Gfx_Hide(OAM_PLAYER);                   // (the picked hero is a tombstone)
        CampDraw();
        ZzDraw();
        BuddiesDraw();
        PlateDraw();
        if (!faded) {                               // the title left both screens black
            swiWaitForVBlank();                     // (the stage's first frame goes up before it fades in)
            oamUpdate(&oamMain);
            Gfx_StreamVblank();
            Player_UploadFrame();
            Title_FadeIn();
            faded = true;
            sShown = true;
        } else {
            StageTick();
        }
    }
    Title_FadeOut();
    gPlayerShowScale = 256;                         // Begin's reset ran before the loop's last StageCamera,
                                                    // which saw MODE_CREATE and put the 2x preview back: new heroes
                                                    // played the whole session at 2x
    sShown = sSwap = false;
    sBright = 0;
    BuddiesDrop();
    PlateFree();
    CampFree();
    Create_Close(true);
    HideCardIcons();
    EndScenes();                                    // (in the dark) the start zone + its own look, as main.c left it
    if (!sFresh) {                                  // Play: load the slot in the dark (main fades back in)
        Player_Init(sPx, sPy);                      // undo the preview: Save_Load re-wears everything
        Save_SetSlot(sSel);
        Save_Load();
    }
    SubGfx_Portrait(0, 0, false, false);
    SubGfx_TreeIconsFree();
    SubGfx_Release();
    Text_SetBubble(false);                          // (the usual ink again)
    Text_FillRect(0, 0, 256, 192, TC_CLEAR);
    Text_SetRowsDark(0, 5, true);                   // the header ribbon rows again (Ui_Init's layout)
    bgShow(gBg[BG_HUD]);
    return sFresh;
}

