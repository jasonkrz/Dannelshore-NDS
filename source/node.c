#include "node.h"
#include "croft.h"
#include "farm.h"

#include "fixed.h"
#include "fx.h"
#include "gfx.h"
#include "level.h"
#include "life.h"
#include "ui_common.h"
#include "text.h"
#include "log.h"
#include "mob.h"
#include "player.h"
#include "skill.h"
#include "asset.h"
#include "gen/assets.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>

// Node art (tools/make_nodes.py; 32x32 cells): 4bpp frames in RAM, streamed per sprite; its own
// palette from the pool while the map has nodes. Frame = type * 2 + (sparkle frame).
static u8 *sArt;                        // decompressed fx/nodes.bin
static u16 sArtFrames, sArtPals;
static const u8 *sFrames;               // frame data (after the palettes)
static u8 sPal[8];                      // pooled palette per node type on this map, 0xFF = none

static const NodeSpot *Spot(int i) { return &gNodeSpots[gLevel.info->nodeFirst + i]; }

// Today's spots: each LifeNode type's daily weight (maps.json area + hints, tools/pack_assets.py
// node_weights) is the expected number of its candidates out on a day, x100; the day and the zone seed the roll,
// so a zone shows the same spots all day and different ones tomorrow. 255 = all of them, always (farm plots).
static u32 sOut;                        // bit i: map-local candidate i is out today
static u32 sDay;
static u8 sTypes;                       // LifeNode bits out today

static u32 Hash(u32 x)
{
    x ^= x >> 16; x *= 0x7FEB352Du;
    x ^= x >> 15; x *= 0x846CA68Bu;
    return x ^ (x >> 16);
}

static u32 Today(void)
{
    u32 d = (u32)time(NULL) / 86400u;
    return d < 1000 ? 0 : d;            // clock not set: one fixed day
}

static void Roll(void)
{
    sOut = 0;
    sTypes = 0;
    sDay = Today();
    if (!gLevel.info)
        return;
    int n = gLevel.info->nodeCount;
    u32 h = Hash(sDay * 0x9E3779B9u ^ ((u32)gLevel.info->zone * 0x85EBCA6Bu + 0x1234u));
    for (int t = 0; t < 6; t++) {
        u8 w = gLevel.info->nodeDaily[t];
        if (!w)
            continue;
        u8 idx[32];
        int k = 0;
        for (int i = 0; i < n && i < 32; i++)
            if (Spot(i)->type == t)
                idx[k++] = (u8)i;
        if (w == 255) {
            for (int j = 0; j < k; j++)
                sOut |= 1u << idx[j];
            continue;
        }
        h = Hash(h + 0x51u * (u32)(t + 1));
        int want = w / 100 + ((int)(h % 100u) < w % 100);
        for (; want > 0 && k > 0; want--) {
            h = Hash(h + 1);
            int j = (int)(h % (u32)k);
            sOut |= 1u << idx[j];
            idx[j] = idx[--k];
        }
    }
    if (Croft_IsHome()) {                       // the Croft: only the beds and harvest kinds built
        int nth[8] = { 0 };
        for (int i = 0; i < n && i < 32; i++) {
            u8 t = Spot(i)->type;
            if (!Croft_SpotOpen(t, nth[t & 7]++))
                sOut &= ~(1u << i);
        }
    }
    for (int i = 0; i < n && i < 32; i++)
        if ((sOut >> i) & 1)
            sTypes |= (u8)(1 << Spot(i)->type);
}

// an ore vein, timber or herb spot gives 7-12 gathers, then it's spent: gone
// from the map until NODE_REGROW_S later, when it's back with a fresh 7-12. Ponds, farm plots and trails stay as
// they were (fishing has its own pace; plots hold crops; trails have trap cooldowns). Kept for this session, per
// zone and spot, so leaving and coming back doesn't refill a vein.
#define NODE_USES_MIN  7
#define NODE_USES_SPAN 6            // 7..12
#define NODE_REGROW_S  (20 * 60)
#define NODE_SPENT_MAX 32
static struct { u16 zone; u8 spot, left; u32 back; } sSpent[NODE_SPENT_MAX];
static u8 sSpentN;

static u16 sSingZone;
static u8 sSingSpot;
static u32 sSingUntil, sRegrowDay;

// (fork CD) the Deepsinger Pick's ring: the nearest other vein out on this map (feet, px) while the ring lasts
bool Node_SingSpot(s32 *x, s32 *y)
{
    if (!sSingUntil || !gLevel.info || gLevel.info->zone != sSingZone)
        return false;
    u32 now = (u32)time(NULL);
    if (now >= sSingUntil || sSingUntil - now > 60) {
        sSingUntil = 0;
        return false;
    }
    const NodeSpot *f = Spot(sSingSpot);
    int best = -1;
    s32 bd = 0;
    for (int i = 0; i < gLevel.info->nodeCount && i < 32; i++) {
        const NodeSpot *s = Spot(i);
        if (i == sSingSpot || s->type != NODE_MINE || !Node_Out(i))
            continue;
        s32 d = abs_s32(s->x - f->x) + abs_s32(s->y - f->y);
        if (best < 0 || d < bd)
            best = i, bd = d;
    }
    if (best < 0)
        return false;
    *x = Spot(best)->x;
    *y = Spot(best)->y;
    return true;
}

static bool Depletes(u8 type) { return type == NODE_MINE || type == NODE_LOG || type == NODE_HERB; }

static int SpentFind(u16 zone, int spot)
{
    for (int k = 0; k < sSpentN; k++)
        if (sSpent[k].zone == zone && sSpent[k].spot == spot)
            return k;
    return -1;
}

static bool Spent(int i)                        // map-local spot i used up, not grown back yet
{
    if (!gLevel.info || !sSpentN)
        return false;
    int k = SpentFind(gLevel.info->zone, i);
    if (k < 0 || sSpent[k].left)
        return false;
    u32 now = (u32)time(NULL);                  // (the clock went back: never longer than one regrowth)
    if (now >= sSpent[k].back || sSpent[k].back - now > NODE_REGROW_S) {    // grown back: a fresh count next time it's worked
        sSpent[k] = sSpent[--sSpentN];
        return false;
    }
    return true;
}

bool Node_Out(int i) { return i >= 0 && i < 32 && ((sOut >> i) & 1) && !Spent(i); }

u8 Node_Types(void)
{
    if (!sSpentN || !gLevel.info)
        return sTypes;
    u8 t = 0;                                   // what's still out (a spent vein may have been the only one)
    for (int i = 0; i < gLevel.info->nodeCount && i < 32; i++)
        if (Node_Out(i))
            t |= (u8)(1 << Spot(i)->type);
    return t;
}

bool Node_Gathered(u8 type)
{
    int g = Node_NearOfType(type);
    if (g < 0 || !gLevel.info || !Depletes(type))
        return false;
    int i = g - (int)gLevel.info->nodeFirst, k = SpentFind(gLevel.info->zone, i);
    if (k < 0) {
        if (sSpentN >= NODE_SPENT_MAX) {        // full: the one that comes back soonest makes room
            int o = 0;
            for (int j = 1; j < sSpentN; j++)
                if (sSpent[j].left > sSpent[o].left || (!sSpent[j].left && sSpent[j].back < sSpent[o].back))
                    o = j;
            sSpent[o] = sSpent[--sSpentN];
        }
        k = sSpentN++;
        sSpent[k].zone = gLevel.info->zone;
        sSpent[k].spot = (u8)i;
        sSpent[k].left = (u8)(NODE_USES_MIN + Rng_Range(NODE_USES_SPAN));
    }
    if (sSpent[k].left)
        sSpent[k].left--;
    if (type == NODE_MINE && Life_ToolKnob(LIFE_MINING, LTK_SING)) {
        sSingZone = gLevel.info->zone;          // (fork CD) Deepsinger Pick: the rock rings; the next vein shows for 60 s
        sSingSpot = (u8)i;
        sSingUntil = (u32)time(NULL) + 60;
    }
    if (!sSpent[k].left && type == NODE_LOG && Life_ToolKnob(LIFE_LOGGING, LTK_REGROW)) {
        u32 day = (u32)time(NULL) / 86400;      // (fork CD) Greenheart Axe: once a day the tree grows back on the spot
        if (day != sRegrowDay) {
            sRegrowDay = day;
            sSpent[k].left = (u8)(NODE_USES_MIN + Rng_Range(NODE_USES_SPAN));
            Ui_Toast("The stump puts out new wood", TC_GOLD);
        }
    }
    if (sSpent[k].left)
        return false;
    sSpent[k].back = (u32)time(NULL) + NODE_REGROW_S;
    return true;
}

void Node_FreePals(void)
{
    for (int t = 0; t < 8 && sArt; t++)         // (no art yet: none taken)
        if (sPal[t] != 0xFF) {
            Pal_Free(sPal[t]);
            sPal[t] = 0xFF;
        }
}

static void Pals(void)
{
    Node_FreePals();                            // each node type has its own palette (richer ramps)
    int n = gLevel.info ? gLevel.info->nodeCount : 0;
    for (int i = 0; i < n; i++) {
        u8 t = Spot(i)->type;
        if (t == NODE_FISH || !Node_Out(i))
            continue;                           // fishing spots are ponds in the floor (BG tiles), no sprite
        if (t < 8 && t < sArtPals && sPal[t] == 0xFF && (sPal[t] = Pal_Alloc()) != 0xFF)
            Pal_Write(sPal[t], (const u16 *)(sArt + 8 + t * 32));
        else if (t < 8 && sPal[t] == 0xFF)
            Log("node: no sprite palette for type %u (zone %u)", t, gLevel.info->zone);
    }
}

void Node_OnMapChange(void)
{
    if (!sArt) {
        sArt = Asset_Load(NODE_FILE, NULL);
        if (!sArt || memcmp(sArt, "NOD1", 4))
            Asset_Fail("node art missing", NODE_FILE);
        sArtFrames = *(const u16 *)(sArt + 4);
        sArtPals = *(const u16 *)(sArt + 6);
        sFrames = sArt + 8 + sArtPals * 32;
        DC_FlushRange(sArt, 8 + sArtPals * 32 + sArtFrames * 512);
        memset(sPal, 0xFF, sizeof sPal);
    }
    Roll();
    Pals();
}

_Static_assert(OAM_NODE_FIRST + 1 < OAM_BUFF_FIRST && OAM_NODE_FIRST > OAM_DMG_LAST, "node OAM ids collide");
_Static_assert(OAM_NODE_MORE > OAM_FX_LAST && OAM_NODE_MORE + 1 < OAM_HUD_KEY_5, "node OAM ids collide");
static const u8 kNodeOam[NODE_SLOTS] = { OAM_NODE_FIRST, OAM_NODE_FIRST + 1, OAM_NODE_MORE, OAM_NODE_MORE + 1 };
static bool sBusy[NODE_SLOTS];             // a spot was drawn there in the last frame
bool Node_OamBusy(int oam) { return oam >= OAM_NODE_MORE && oam < OAM_NODE_MORE + 2 && sBusy[oam - OAM_NODE_MORE + 2]; }

static u16 sTick;

// Ponds (fishing spots): water tiles set into the floor, walked across. Walking on one kicks up
// splashes at your feet; now and then a fish breaks the surface of a pond on screen.
static void Splashes(void)
{
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    static bool sWasIn;
    int n = gLevel.info ? gLevel.info->nodeCount : 0;
    bool in = false;
    for (int i = 0; i < n; i++) {
        const NodeSpot *s = Spot(i);
        if (s->type != NODE_FISH || !Node_Out(i))
            continue;                           // (a pond with nothing biting today: still water)
        bool on = gPlayer.body.grounded && abs_s32(px - s->x) <= 16 && abs_s32(py - s->y) <= 2;
        if (on) {
            in = true;
            bool moving = gPlayer.body.vx != 0;
            if (!sWasIn || (moving && (sTick % 9) == 0))             // stepping in, then every few steps
                Fx_Spawn(FX_SPLASH, px - (gPlayer.body.vx > 0 ? 3 : -3), s->y - 7, gPlayer.body.vx < 0);
        }
        if (abs_s32(s->x - px) < 160 && Rng_Range(240) == 0)         // a fish jumps
            Fx_Spawn(FX_SPLASH, s->x - 12 + (s32)Rng_Range(25), s->y - 7, Rng_Range(2));
    }
    sWasIn = in;
}

static bool NodeOnScreen(void)
{
    for (int i = 0; gLevel.info && i < gLevel.info->nodeCount; i++) {
        s32 sx, sy;
        if (Node_Out(i) && Gfx_ToScreen(Spot(i)->x - 16, Spot(i)->y - 30, 32, 32, &sx, &sy))
            return true;
    }
    return false;
}

// Farm plots: the plot's sprite was one fixed mound whatever
// grew in it. Now each of a bed's plots shows what stands in it, on the mound: planted, half grown, nearly there, ripe
// (nodes.bin frames FARM_FRAME0..+3, tools/make_nodes.py). The cell is composed in RAM when a plot changes; two buffers
// a sprite, since the streamer uploads a frame when its address changes (gfx.c Gfx_Stream).
#define FARM_FRAME0 14
#define FARM_STAGES 4
static const s8 kPlantX[FARM_BED] = { -9, 0, 9 };
static u8 sFarmCell[NODE_SLOTS][2][512] ALIGN(32);
static struct { u32 key; u8 buf; } sFarm[NODE_SLOTS];      // what each sprite's current buffer shows (0 = nothing)

static u8 PlotStage(int spot, int plot)                    // 0 = empty, 1..3 growing, 4 = ripe
{
    int crop;
    u32 left;
    u8 pct, st = Farm_State(spot, plot, &crop, &left, &pct);
    return st == PLOT_EMPTY ? 0 : st == PLOT_RIPE ? FARM_STAGES : (u8)(1 + (pct >= 35) + (pct >= 70));
}

static inline u8 Px(const u8 *t, int x, int y)             // a pixel of a 32x32 4bpp (tiled) cell
{
    u8 b = t[((y >> 3) * 4 + (x >> 3)) * 32 + (y & 7) * 4 + ((x & 7) >> 1)];
    return (x & 1) ? b >> 4 : b & 15;
}

static inline void PutPx(u8 *t, int x, int y, u8 c)
{
    u8 *b = &t[((y >> 3) * 4 + (x >> 3)) * 32 + (y & 7) * 4 + ((x & 7) >> 1)];
    *b = (x & 1) ? (u8)((*b & 0x0F) | (c << 4)) : (u8)((*b & 0xF0) | c);
}

// The farm spot's cell for sprite slot k; glint = the sparkle frame's turn (only an empty or a ripe bed twinkles).
static const u8 *FarmCell(int k, int spot, u8 glint)
{
    u8 st[FARM_BED];
    bool ripe = false, any = false;
    for (int p = 0; p < FARM_BED; p++) {
        st[p] = PlotStage(spot, p);
        ripe |= st[p] == FARM_STAGES;
        any |= st[p] != 0;
    }
    const u8 *base = sFrames + (NODE_FARM * 2 + (glint && (ripe || !any))) * 512;
    if (!any || sArtFrames < FARM_FRAME0 + FARM_STAGES)
        return base;
    u32 key = 1u | (glint && ripe ? 2u : 0);
    for (int p = 0; p < FARM_BED; p++)
        key |= (u32)st[p] << (2 + 3 * p);
    if (sFarm[k].key != key) {
        u8 *t = sFarmCell[k][sFarm[k].buf ^= 1];
        memcpy(t, base, 512);
        for (int p = 0; p < FARM_BED; p++) {
            if (!st[p])
                continue;
            const u8 *art = sFrames + (FARM_FRAME0 + st[p] - 1) * 512;
            for (int y = 0; y < 32; y++)
                for (int x = 0; x < 32; x++) {
                    u8 c = Px(art, x, y);
                    int dx = x + kPlantX[p];
                    if (c && dx >= 0 && dx < 32)
                        PutPx(t, dx, y, c);
                }
        }
        DC_FlushRange(t, 512);
        sFarm[k].key = key;
    }
    return sFarmCell[k][sFarm[k].buf];
}

void Node_Draw(void)
{
    sTick++;
    if ((sTick & 511) == 0 && Today() != sDay && !NodeOnScreen()) {  // midnight passed on this map: tomorrow's spots
        Roll();                                             // (things vanish at 12am: not while
        Pals();                                             // today's are on screen)
    }
    Splashes();
    // Every node on screen gets a sprite (nodes kept disappearing when only the 2 nearest
    // the player were drawn). Up to NODE_SLOTS; if more are on screen, the ones nearest the player win.
    int best[NODE_SLOTS];
    s32 bd[NODE_SLOTS];
    for (int k = 0; k < NODE_SLOTS; k++) { best[k] = -1; bd[k] = 0x7FFFFFFF; }
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    int n = gLevel.info ? gLevel.info->nodeCount : 0;
    for (int i = 0; i < n; i++) {
        const NodeSpot *s = Spot(i);
        if (s->type == NODE_FISH || s->type >= 8 || sPal[s->type] == 0xFF || !Node_Out(i))
            continue;
        s32 sx, sy;
        if (!Gfx_ToScreen(s->x - 16, s->y - 30, 32, 32, &sx, &sy))
            continue;
        s32 d = abs_s32(s->x - px) + abs_s32(s->y - py) * 2;
        for (int k = 0; k < NODE_SLOTS; k++)
            if (d < bd[k]) {
                for (int j = NODE_SLOTS - 1; j > k; j--) { bd[j] = bd[j - 1]; best[j] = best[j - 1]; }
                bd[k] = d; best[k] = i;
                break;
            }
    }
    for (int k = 0; k < NODE_SLOTS; k++) {
        int oam = kNodeOam[k];
        sBusy[k] = best[k] >= 0;
        if (best[k] < 0) {
            if (!Skill_OamLent(oam))                    // a Tinkerer's machine has it
                Gfx_Hide(oam);
            continue;
        }
        const NodeSpot *s = Spot(best[k]);
        u8 glint = ((sTick + best[k] * 37) / 40) % 3 == 0;      // spots twinkle / sway out of step
        u16 f = (u16)(s->type * 2 + glint);
        if (s->type == NODE_MINE && (best[k] & 1) && sArtFrames >= 14)
            f = (u16)(12 + glint);              // mining's second look (frames 12, 13), alternate spots
        if (f >= sArtFrames)
            f = 0;
        s32 sx, sy;
        bool vis = Gfx_ToScreen(s->x - 16, s->y - 30, 32, 32, &sx, &sy);    // art's bottom row on the floor
        // (composed only when drawn: a hidden sprite uploads nothing, and two flips unseen would reuse its address)
        const u8 *art = s->type == NODE_FARM && vis ? FarmCell(k, best[k], glint) : sFrames + f * 512;
        // behind the hero + mobs, still over the hills.
        // a town's buildings are terrain-layer art (prio 2): its farm plot goes in front
        oamSet(&oamMain, oam, sx, sy, gLevel.info->town ? SPRITE_PRIO_WORLD : SPRITE_PRIO_WORLD + 1,
               sPal[s->type], SpriteSize_32x32,
               SpriteColorFormat_16Color, Gfx_StreamIf(oam, art, SpriteSize_32x32, vis),
               -1, false, !vis, false, false, false);
    }
}

int Node_NearOfType(u8 type)
{
    if (!gLevel.info || !gPlayer.body.grounded)
        return -1;
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    for (int i = 0; i < gLevel.info->nodeCount; i++) {
        const NodeSpot *s = Spot(i);
        // a pond (POND_W 4 tiles, walkable): fish standing on it or from either bank
        s32 rx = s->type == NODE_FISH ? 16 + 22 : 27, ry = 15;
        if (Node_Out(i) && (type == 0xFF || s->type == type) && abs_s32(s->x - px) <= rx && abs_s32(s->y - py) <= ry)
            return gLevel.info->nodeFirst + i;
    }
    return -1;
}

int Node_Near(void) { return Node_NearOfType(0xFF); }

bool Node_Chased(void)
{
    for (u32 i = 0; i < gMobCount; i++)
        if (Mobs_Alive(i) && gMobs[i].aggro)
            return true;
    return false;
}

int Node_Skill(u8 type)
{
    for (int s = 0; s < LIFE_COUNT; s++)
        if (gLifeSkills[s].node == type)
            return s;
    return -1;
}

void Node_Refresh(void) { Roll(); Pals(); }   // the Croft built a bed / harvest kind
