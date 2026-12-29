#include "tower.h"
#include <nds.h>
#include <string.h>
#include "autohunt.h"
#include "gen/assets.h"
#include "fixed.h"
#include "gfx.h"
#include "hud.h"
#include "level.h"
#include "log.h"
#include "mob.h"
#include "player.h"
#include "quest.h"
#include "scene.h"
#include "testmode.h"

#define ZONE_FOOT   211
#define ZONE_FLOOR1 215                              // ... 216, 217
#define ZONE_FLOOR3 217
#define ZONE_TOP    218
#define ZONE_GRAVES 518                              // Magnus's last arena
#define FLOORS      3
#define DOOR_X      396                              // the tower's door on 211 (tools/tower_art_2026_12_24.py)

static const u8 kFlag[FLOORS] = { QFLAG_TOWER_1, QFLAG_TOWER_2, QFLAG_TOWER_3 };
static const u8 kScene[FLOORS] = { SCENE_TOWER_1, SCENE_TOWER_2, SCENE_TOWER_3 };
static u8 sWait;

static int Zone(void) { return gLevel.info ? gLevel.info->zone : 0; }

static int Floor(void)
{
    int f = Zone() - ZONE_FLOOR1;
    return f >= 0 && f < FLOORS ? f : -1;
}

static bool BossDown(void)
{
    const QuestDef *q = &gQuests[QIDX_ACT2_VALDEROTH];
    for (int g = 0; g < q->goalCount; g++)
        if (gQuestGoals[q->goalFirst + g].kind == QGOAL_BOSS)
            return gQuest.kills[QIDX_ACT2_VALDEROTH][g] >= gQuestGoals[q->goalFirst + g].n;
    return false;
}

static bool Chase(void) { return gQuest.state[QIDX_ACT2_VALDEROTH] == QS_ACTIVE && !BossDown(); }

// What he breaks bears the hero till he breaks it: floor 1's ladder, floor 2's bridge (tiles; the art is npcs.json's props).
static const struct { u8 x, y, w, h, coll; } kWay[FLOORS] = { { 50, 12, 1, 7, COLL_ROPE }, { 26, 9, 4, 1, COLL_ONEWAY }, { 0 } };
static bool sWay;
static void Way(int f, bool up)
{
    u8 *c = (u8 *)gLevel.coll;                       // the level buffer is ours (as gadget.c's doors)
    for (int y = kWay[f].y; y < kWay[f].y + kWay[f].h; y++)
        for (int x = kWay[f].x; x < kWay[f].x + kWay[f].w; x++)
            c[y * gLevel.w + x] = up ? kWay[f].coll : COLL_NONE;
    sWay = up;
}

// The top: its parapets stop everyone at whatever height; they are a hop high, and beyond them was a drop
// outside the tower with no way back up. px, the parapets' inner faces and the roof's floor.
#define ROOF_L 48
#define ROOF_R 432
#define ROOF_Y 200
static void Parapets(int l, int r)                   // everything left of l and right of r (px) is wall, all the way up
{
    u8 *c = (u8 *)gLevel.coll;
    for (int y = 0; y < gLevel.h; y++)
        for (int x = 0; x < gLevel.w; x++)
            if (x < l / 8 || x >= r / 8)
                c[y * gLevel.w + x] = COLL_SOLID;
}

// ... and whoever is past them or under the roof all the same (moved there, not walked) is put back on it
static void KeepOnRoof(Body *b)
{
    s32 x = FX_INT(b->x), l = ROOF_L + b->halfW, r = ROOF_R - b->halfW;
    if (x < l - 2 || x > r + 2) {
        b->x = FX_FROM(x < l ? l : r);
        b->vx = 0;
    }
    if (FX_INT(b->y) > ROOF_Y) {
        b->y = FX_FROM(ROOF_Y);
        b->vy = 0;
    }
}

void Tower_OnMapChange(void)
{
    int z = Zone();
    if (z == ZONE_TOP)
        Parapets(ROOF_L, ROOF_R);
    if (z == ZONE_GRAVES)                            // its end walls are 32 px: the hero hops up there and Magnus leaps after
        Parapets(32, 448);
    if (z != ZONE_FOOT && Floor() < 0 && z != ZONE_TOP)
        return;
    bool chase = Chase();
    if (chase != Quest_Flag(QFLAG_TOWER_CHASE)) {
        if (chase)
            Quest_SetFlag(QFLAG_TOWER_CHASE);
        else
            Quest_ClearFlag(QFLAG_TOWER_CHASE);
    }
    if (gQuest.state[QIDX_FRO_TOWER] == QS_DONE && !Quest_Flag(QFLAG_TOWER_LAMP))
        Quest_SetFlag(QFLAG_TOWER_LAMP);             // Marit's lamp is lit: in the lookouts' window, and seen from the road
    if (!chase && gQuest.state[QIDX_ACT2_VALDEROTH] != QS_NONE && !Quest_Flag(QFLAG_TOWER_TOP))
        Quest_SetFlag(QFLAG_TOWER_TOP);
    if (!chase && gQuest.state[QIDX_ACT2_VALDEROTH] != QS_NONE && !Quest_Flag(QFLAG_TOWER_WOKEN))
        Quest_SetFlag(QFLAG_TOWER_WOKEN);            // (floor 3's hoist shows with it)
    if (!chase && gQuest.state[QIDX_ACT2_VALDEROTH] != QS_NONE)   // (a save from before the tower had an inside: he's beaten)
        for (int i = 0; i < FLOORS; i++)
            if (!Quest_Flag(kFlag[i]))
                Quest_SetFlag(kFlag[i]);
    sWait = 0;
    sWay = false;
    if (Floor() >= 0 && kWay[Floor()].w && Tower_Held())
        Way(Floor(), true);
}

bool Tower_Held(void)
{
    int f = Floor();
    return f >= 0 && Chase() && !Quest_Flag(kFlag[f]);
}

// (mob.c) the top, his quest on and he not beaten: the man of the scenes becomes the boss, at once and on the same spot
bool Tower_Top(void) { return Zone() == ZONE_TOP && Chase(); }
// (npc.c) the change in the last scene: from the frame where the wings fall open he grows to the boss's own size
#define GROW 16
#define SWELL_TO 333                                  // 1.3: the boss on his own sheet
#define SWELL_FRAME 5                                // valderoth_poses.py change5
static u8 sGrow;
s32 Tower_Swell(const char *file, u8 frame)
{
    if (!Scene_Active() || Zone() != ZONE_TOP || !strstr(file, "valderoth_change"))
        return 256;
    sGrow = frame < SWELL_FRAME ? 0 : sGrow < GROW ? sGrow + 1 : GROW;
    return 256 + (SWELL_TO - 256) * sGrow / GROW;
}
// Floor 3: the frozen watchmen. Their pictures in the ice are people of the map, the monsters are kept back; as a block comes apart
// (tools/tower_ice.py: frame 4 has him standing there as the monster is drawn) the monster takes his place.
#define ICE_FREE 4
static u8 sFreed;                                    // a bit each
static bool sIced;                                   // this map's watchmen are kept back

static void Free(const NpcPlace *p)
{
    const char *f = strstr(gNpcs[p->npc].file, "tower_ice");
    int bit = f ? 1 << (f[9] - '1') : 0;
    if (!bit || (sFreed & bit))
        return;
    sFreed |= bit;
    if (!Mobs_Release(MOB_ICE_SKELETON, p->x, p->y))
        Log("tower: nobody in the ice at %d,%d", p->x, p->y);
}

void Tower_Ice(const NpcPlace *p, u8 frame)
{
    if (sIced && frame >= ICE_FREE)
        Free(p);
}

bool Tower_Thawed(int species) { return sIced && sFreed && species == MOB_ICE_SKELETON; }

void Tower_Spawned(void)
{
    sFreed = 0;
    sIced = Zone() == ZONE_FLOOR3 && Tower_Held() && !Quest_Flag(QFLAG_TOWER_WOKEN);
    if (sIced)
        Mobs_Hold(MOB_ICE_SKELETON);
}

static void IceTick(void)
{
    if (!sIced || !Quest_Flag(QFLAG_TOWER_WOKEN))
        return;
    sIced = false;                                   // (the scene was skipped: whoever is still in there)
    for (u32 i = 0; i < gLevel.info->npcCount; i++)
        Free(&gNpcPlaces[gLevel.info->npcFirst + i]);
}

bool Tower_Talked(void) { return Quest_Flag(QFLAG_TOWER_TOP); }
bool Tower_Staging(void) { return Scene_Active() && (Zone() == ZONE_FOOT || Zone() == ZONE_TOP || Floor() >= 0) && Chase(); }

bool Tower_Open(const Portal *p)
{
    if (p->flag == 0xFF || Quest_Flag(p->flag))
        return true;
    if (p->hoist || Chase())
        return false;
    for (int i = 0; i < FLOORS; i++)
        if (p->flag == kFlag[i])
            return true;
    return false;
}

void Tower_Tick(void)
{
    int z = Zone(), f = Floor();
    if (sWay && f >= 0 && !Tower_Held()) {           // kicked down, or cut
        Way(f, false);
        AutoHunt_OnMapChange();
        Hud_OnMapChange();
    }
    IceTick();
    if (z == ZONE_TOP) {
        if (gTest.on && (~keysHeld() & (KEY_L | KEY_R | KEY_DOWN)) == 0) {   // (a test run: thrown off it)
            gPlayer.body.x = FX_FROM(FX_INT(gPlayer.body.x) < 240 ? 16 : 464);
            gPlayer.body.y = FX_FROM(ROOF_Y + 48);
        }
        KeepOnRoof(&gPlayer.body);
        for (u32 i = 0; i < gMobCount; i++)
            if (gMobs[i].state < MS_DIE)
                KeepOnRoof(&gMobs[i].body);
    }
    if ((z != ZONE_FOOT && z != ZONE_TOP && f < 0) || !Chase())
        return;
    int scene = -1;
    if (z == ZONE_TOP && Scene_Active())             // read while he still talks: the boss stands there the moment he has changed
        Mobs_LoadArt(MOB_VALDEROTH_BOSS);
    if (Scene_Active() || !gPlayer.body.grounded || gPlayer.hp <= 0)
        ;
    else if (z == ZONE_FOOT) {
        if (!Quest_Flag(QFLAG_TOWER_DOOR) && abs_s32(FX_INT(gPlayer.body.x) - DOOR_X) < 84)
            scene = SCENE_TOWER_DOOR;
    } else if (z == ZONE_TOP) {
        if (!Quest_Flag(QFLAG_TOWER_TOP))
            scene = SCENE_TOWER_TOP;
    } else if (z == ZONE_FLOOR3 && !Quest_Flag(QFLAG_TOWER_WOKEN)) {
        scene = SCENE_TOWER_WAKE;
    } else if (!Quest_Flag(kFlag[f]) && (Mobs_FloorLeft() == 0 || (gTest.on && (~keysHeld() & (KEY_L | KEY_R)) == 0)))   // (a test run: L + R)
        scene = kScene[f];
    if (scene < 0) {
        sWait = 0;
        return;
    }
    if (++sWait < (f >= 0 && scene == kScene[f] ? 50 : 16))                // (a floor: the last one falls first)
        return;
    sWait = 0;
    Log("tower: scene %d in zone %d", scene, z);
    Scene_Queue(scene);
}

// ---------------------------------------------------------------- snow driven by the wind over the top
// Nothing but Valderoth lives up there, so monster sprites 2-7 are free (the later ones are a spell's, the gods' icons', a big
// boss's). Each sprite is a 16x16 patch of three flakes: 18 in the air for two small cells of art.
#define FLAKES 6
#define OAM_FLAKE (OAM_MOB_FIRST + 1)
#define PAL_FLAKE 12                                 // SPRITE_PAL_UI's colours 12, 13
static u16 *sFlakeGfx[2];
static struct { s32 x, y; } sFlake[FLAKES];          // 24.8 px on the screen
static u16 sGust;

static void FlakeArt(void)
{
    // three flakes a patch: x, y, length of the streak the wind makes of it
    static const u8 kAt[2][3][3] = { { { 1, 2, 3 }, { 9, 7, 2 }, { 4, 13, 1 } }, { { 3, 1, 1 }, { 10, 5, 3 }, { 1, 10, 2 } } };
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + PAL_FLAKE] = RGB15(31, 31, 31);
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + PAL_FLAKE + 1] = RGB15(22, 26, 31);
    for (int k = 0; k < 2; k++) {
        if (!(sFlakeGfx[k] = oamAllocateGfx(&oamMain, SpriteSize_16x16, SpriteColorFormat_16Color)))
            return;
        u8 px[128] = { 0 };                          // 4 tiles of 32 bytes
        for (int f = 0; f < 3; f++)
            for (int i = 0; i < kAt[k][f][2]; i++) {
                int x = kAt[k][f][0] + i, y = kAt[k][f][1] + (i + 1) / 2;
                u8 *b = &px[((y >> 3) * 2 + (x >> 3)) * 32 + (y & 7) * 4 + ((x & 7) >> 1)];
                *b |= (u8)((i ? PAL_FLAKE + 1 : PAL_FLAKE) << ((x & 1) * 4));
            }
        for (int w = 0; w < 64; w++)
            sFlakeGfx[k][w] = (u16)(px[w * 2] | (px[w * 2 + 1] << 8));
    }
    for (int i = 0; i < FLAKES; i++) {
        sFlake[i].x = (i * 97 % 272) << 8;
        sFlake[i].y = (i * 61 % 208) << 8;
    }
}

void Tower_Draw(void)
{
    bool on = Zone() == ZONE_TOP;
    if (!on) {
        for (int k = 0; k < 2; k++)
            if (sFlakeGfx[k]) {
                oamFreeGfx(&oamMain, sFlakeGfx[k]);
                sFlakeGfx[k] = NULL;
            }
        return;                                      // (Mobs_Draw has set or hidden its sprites already)
    }
    if (!sFlakeGfx[1])
        FlakeArt();
    if (!sFlakeGfx[0] || !sFlakeGfx[1])
        return;
    static s32 camX, camY;
    s32 dcx = gCamera.x - camX, dcy = gCamera.y - camY;
    camX = gCamera.x;
    camY = gCamera.y;
    if (abs_s32(dcx) > 64 || abs_s32(dcy) > 64)
        dcx = dcy = 0;                               // a cut, not a pan
    sGust++;
    s32 gust = 420 + (sinLerp((s16)(sGust * 90)) >> 4);                   // 1.6 px a frame, 0.6 to 2.6 with the gusts
    for (int i = 0; i < FLAKES; i++) {
        s32 near = 192 + (i % 3) * 64;               // three depths: the near ones faster
        sFlake[i].x += (gust * near >> 8) - ((dcx * near));
        sFlake[i].y += (150 * near >> 8) + (sinLerp((s16)(sGust * 300 + i * 5000)) >> 6) - ((dcy * near));
        sFlake[i].x = ((sFlake[i].x % (272 << 8)) + (272 << 8)) % (272 << 8);
        sFlake[i].y = ((sFlake[i].y % (208 << 8)) + (208 << 8)) % (208 << 8);
        oamSet(&oamMain, OAM_FLAKE + i, (int)(sFlake[i].x >> 8) - 16, (int)(sFlake[i].y >> 8) - 16, SPRITE_PRIO_WORLD, SPRITE_PAL_UI,
               SpriteSize_16x16, SpriteColorFormat_16Color, sFlakeGfx[i & 1], -1, false, false, false, false, false);
    }
}
