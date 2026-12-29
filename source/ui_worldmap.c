// World map page (replaces the old Maps list).
//
// Sub BG3 is an 8bpp bitmap (256x256 at bank C +64 KB, the minigame area:
// a page owns it only while open) drawn between the UI panels (BG1) and the
// text canvas (BG0). The continent for the current zoom is loaded from
// NitroFS into RAM, roads + fog of war are baked into that copy once, and
// panning only copies rows into VRAM. Dots, labels and buttons are drawn on
// the text canvas above it.
//
//   drag            pan
//   + / -           zoom (4 levels; the top one pixel-doubles zoom 2)
//   tap a dot       select: shows its name / region. Only major cities are labelled.
//                   No travel from here: walk through portals, or use
//                   Hearth / scrolls. A DEBUG_TRAVEL build keeps a Go button for testing.
//   the viewport uses the dark text palette (white, near-black, bright gold): markers and names
//                   are outlined in black so they read over any terrain (the parchment ink sank into the map).
//   gold "!" the main story goal, shown even under the fog; tap it for the quest
//                   (the quest only shows when its marker is tapped). Off screen: an edge arrow points to it.
//   Lead / Stop beside a card: arrows over the portals lead there, map after map (npc.c Npc_LeadTo).
//   You             back to where you are.   D-pad (menu mode): pan.
//   Near on by default: a gold "!" pin on each zone within
//                   NEAR_HOPS portals where someone offers a quest (or a talk goal waits), "?" where one is ready to hand
//                   in (a room's NPCs count for the zone its door is in); the tracked quest's pin and world bosses as ever.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "combat.h"
#include "drops.h"
#include "game.h"
#include "level.h"
#include "log.h"
#include "text.h"
#include "save.h"
#include "mapnotes.h"
#include "npc.h"
#include "plague.h"
#include "player.h"
#include "quest.h"
#include "rep.h"
#include "ui_common.h"
#include "mob.h"
#include "ui_trans.h"
#include "world.h"
#include "worldboss.h"
#include "gen/assets.h"

#define VIEW_Y   40                     // viewport: full width, below the header
#define VIEW_H   152
#define BMP_BASE 4                      // x16 KB: bank C 64..128 KB
#define FOG_BAND 5                      // px of dithered fog edge (at zoom 2)

#define BTN_ZOUT_X 200
#define BTN_ZIN_X  228
#define BTN_Z_Y    44
#define BTN_Z_W    24
#define BTN_Z_H    16
#define BTN_BACK_X UI_BACKP_X
#define BTN_BACK_Y UI_BACKP_Y
#define BTN_BACK_W UI_BACKP_W
#define CARD_W     188                  // the card, clear of Lead / Back
#define BTN_GO_W   36
#define BTN_LEAD_Y 152                  // Lead: over Back, beside the card
#define CARD_Y     138                  // the place / quest card (above Back's row)
#define CARD_H     50
#define BTN_YOU_X  4                    // "You": centre on where you are
#define BTN_YOU_W  32
#define BTN_KEY_X  39                   // Key: what each marker means (a drop-down under it)
#define BTN_KEY_W  34
#define KEY_Y      62
#define KEY_W      92
#define SEL_QUEST  (-2)                 // sSel: the quest card is open
#define SEL_TRACK  (-3)                 // sSel: the tracked quest's card (its white pin)
#define BTN_INK_X  168                  // map notes: Ink toggle left of the zoom buttons
#define BTN_INK_W  28
#define TOOL_Y     170                  // ink tools row (pen, stamps, eraser) where the card goes
#define TOOL_W     25
#define BTN_NEAR_X 77                   // Near: the quest pins of the zones around you
#define BTN_NEAR_W 40
#define NEAR_HOPS  6                    // portals from where you stand (a house's door is one)

// the
// rock's item while the map is open for it: every visited zone's card gets a Teleport button (Player_TeleportDone)
static u16 sTeleItem = ITEM_NONE;
static int sBg = -1;
static u8 *sFile;                       // loaded zoom image (header + pixels), baked in place
static u8 *sImg;
static int sImgW, sImgH, sBaked = -1;   // baked image size / the zoom it was asked for
static int sImgZoom;                    // ... and the one it is (smaller when the memory is short: Bake)
static int sZoom = 1;
static int sVx, sVy;                    // view top-left in zoomed pixels (may be < 0 when centered)
static int sSel = -1;
static bool sDrag;
static int sDownX, sDownY, sDownVx, sDownVy;
static u8 sTick;
static int sGoX = -1;                   // Go button x on the selection card (-1 = none)
static int sArrowX = -100, sArrowY;     // the off-screen quest arrow (tap: go there), -100 = none
static int sTrackQ = -1, sTrackLv = -1, sTrackX = -100, sTrackY, sTrackAX = -100, sTrackAY;   // (A: its edge tag) the hub tracker's quest, its place, its pin
// Map notes: Ink mode turns drags into ink strokes and taps into the chosen stamp.
static bool sInk;
static bool sKey;                       // the Key drop-down is open
static bool sNearOn = true;             // Near: on
static u8 sNear[LEVEL_COUNT];           // per zone with a dot: 0 none, 1 "!" (an offer / a talk), 2 "?" (a hand-in)
static u8 sTool;                        // 0 pen, 1..STAMP_COUNT-1 a stamp, STAMP_COUNT eraser
static bool sStroke;                    // drawing a stroke right now
static int sLastSx, sLastSy;
static const char *const kToolLbl[STAMP_COUNT + 1] = { "Pen", "!", "\x84", "X", "o", "~", "Del" };
static const u8 kStampCol[STAMP_COUNT] = { 0, TC_RED, TC_GOLD, TC_SHADOW, TC_MUTED, TC_BLUE };

static const u8 kBayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

// where you are on the map: a room / interior has no dot of its own (wx < 0), so it is the zone its door leads out to
// (the Staffing Agency -> Peridot; the map used to open on the corner of the world and "You" did nothing)
static int Cur(void)
{
    int cur = (int)(gLevel.info - gLevels), m = World_MapLevel(cur);
    if (m >= 0)
        return m;
    if (gLevels[cur].wx < 0) {          // (beta B43) a ground with no dot (the Proving Hall): a road's end
        const LevelInfo *l = &gLevels[cur];
        for (u32 k = 0; k < l->portalCount; k++) {
            int d = gPortals[l->portalFirst + k].dest;
            if (gLevels[d].wx >= 0)
                return d;
        }
    }
    return cur;
}
static int Scale(void) { return kWorldZoom[sZoom]; }                // x/256
static int VirtW(void) { return WORLD_W * Scale() / 256; }
static int VirtH(void) { return WORLD_H * Scale() / 256; }

// (no lag when dragging the map) a drag redrew at ~96 ms a frame, half of it here: every zone
// asked World_StoryGoal (a scan of the main quests) and World_Frontier (the road links) on every redraw, twice.
// Which zones show can't change under a drag, so it's worked out once (ShownBuild: on Bake and once a second).
enum { SH_SHOWN = 1, SH_FRONTIER = 2, SH_BOSS = 4 };
static u8 sShown[LEVEL_COUNT];

static StoryStep sGoalC;                // ShownBuild's copies of the story goal and the tracked quest (Overlay)
static bool sGoalOk, sStoryLockC, sTrackReadyC;
static int sTrackQC, sTrackLvC;

static void ShownBuild(void)
{
    const StoryStep *g = World_StoryGoal();
    sGoalOk = g != NULL;
    if (g)
        sGoalC = *g;
    sStoryLockC = World_StoryLocked();
    sTrackQC = Quest_Tracked();
    sTrackLvC = sTrackQC >= 0 ? World_MapLevel(Quest_TargetLevel(sTrackQC)) : -1;
    sTrackReadyC = sTrackQC >= 0 && Quest_Ready(sTrackQC);
    int goal = g ? g->goal : -1;
    for (int i = 0; i < LEVEL_COUNT; i++) {
        bool vis = World_Visited(i), fr = !vis && World_Frontier(i);
        sShown[i] = (u8)((fr ? SH_FRONTIER : 0) | (gLevels[i].wx >= 0 && WorldBoss_LiveAt(i) >= 0 ? SH_BOSS : 0) |
                         (gLevels[i].wx >= 0 && (vis || fr || goal == i) ? SH_SHOWN : 0));
    }
}

static bool Shown(int i) { return sShown[i] & SH_SHOWN; }      // dot visible on the map?

// the far zoom packed every field, "?" and dungeon door into a carpet of squares: there only the cities and
// towns stand, the zone you're in, the picked one and the quests' (the pins and the bosses' skulls draw on their own)
static bool Marked(int i)
{
    return Shown(i) && (sZoom > 0 || (gLevels[i].town && World_Visited(i)) || i == Cur() || i == sSel ||
                        i == sTrackLvC || (sGoalOk && !sStoryLockC && i == sGoalC.goal) || (sShown[i] & SH_FRONTIER));
}

// ------------------------------------------------------------------ bake

static void Line(int x0, int y0, int x1, int y1, int scale)
{
    int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, n = 0;
    int dash = scale >= 256 ? 3 : 2;
    while (1) {
        if (x0 >= 0 && y0 >= 0 && x0 < sImgW && y0 < sImgH) {
            u8 c = (n / dash) & 1 ? 0 : WIDX_ROAD;
            if (c) {
                sImg[y0 * sImgW + x0] = c;
                if (y0 + 1 < sImgH) sImg[(y0 + 1) * sImgW + x0] = WIDX_ROAD_DK;
            }
        }
        n++;
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

// Load zoom `bz` (0..WORLD_BAKED_ZOOMS-1) and bake roads + fog into the RAM copy.
// A DS has 4 MB: in a big town the largest image (192 KB, and as much again for the fog's coverage, which
// is a row at a time now) didn't fit, and opening the Map stopped the game (Cresthill Market: 384 KB free, 192 KB left
// once the image was in). With less than it takes and BAKE_SPARE for the game going on above, a smaller image is drawn
// larger (Blit). A DSi has 12 MB free: always the sharp one.
#define BAKE_SPARE (48 * 1024)

static bool BakeFits(int bz)
{
    u32 raw = (u32)(WORLD_W * kWorldZoom[bz] / 256) * (WORLD_H * kWorldZoom[bz] / 256);
    return Log_HeapFreeKb() >= (raw + raw / 4 + BAKE_SPARE) / 1024;     // + the packed file while it unpacks
}

// a fully explored map took 336 ms here: every
// pixel of every circle, a divide each. Now a circle's lit middle is one memset per row (the hardware square root
// gives its half-width), only its soft rim is worked pixel by pixel with the circle's reciprocal instead of a divide,
// and the loop is ARM code.
typedef struct { s32 cx, cy, r, r2, in2; u32 inv; } FogCircle;

// and it no longer runs in one go: Bake leaves the circles here and the page's Update fogs a few rows a
// frame (FOG_BUDGET), Blit drawing the rows not done yet as plain fog, so the game above never stalls on it
static FogCircle *sFogC;
static int sFogN, sFogW, sFogRow;           // the circles, the fogged width, the next row to fog (sImgH: done)
static u32 sFogTicks, sFogFrames, sBakeTicks;
static u32 sDragFrames, sDragTicks, sDragMax, sDragBlit;     // a drag's redraws (Blit + Overlay), logged as it ends
static void RotBuild(int sc);            // the plague's rot circles for this bake (below)
static void Rot(int y0, int y1);
#define FOG_BUDGET (4 * 33514)              // bus ticks of fog work a frame (4 ms)

ARM_CODE __attribute__((optimize("O2"))) static void Fog(int y0, int y1)
{
    const FogCircle *c = sFogC;
    int n = sFogN, w = sFogW;
    u8 cov[WORLD_W];
    for (int y = y0; y < y1; y++) {
        memset(cov, 0, sizeof cov);
        for (int i = 0; i < n; i++) {
            int dy = y - c[i].cy, r = c[i].r;
            if (dy < -r || dy > r)
                continue;
            int cx = c[i].cx, r2 = c[i].r2, in2 = c[i].in2, dy2 = dy * dy;
            int ho = (int)sqrt32((u32)(r2 - dy2));                     // |x - cx| <= ho: inside (or on its edge)
            int hi = dy2 <= in2 ? (int)sqrt32((u32)(in2 - dy2)) : -1;   // |x - cx| <= hi: fully lit
            if (hi >= 0) {
                int a = cx - hi < 0 ? 0 : cx - hi, b = cx + hi >= w ? w - 1 : cx + hi;
                if (a <= b)
                    memset(cov + a, 16, (size_t)(b - a + 1));
            }
            u32 inv = c[i].inv;
            for (int side = 0; side < 2; side++) {                     // the rim left of the lit span, then right
                int a = side ? cx + hi + 1 : cx - ho, b = side ? cx + ho : cx - hi - 1;
                if (a < 0)
                    a = 0;
                if (b >= w)
                    b = w - 1;
                for (int x = a; x <= b; x++) {
                    if (cov[x] >= 16)
                        continue;
                    int d2 = (x - cx) * (x - cx) + dy2;
                    if (d2 >= r2)
                        continue;
                    int v = (int)(((u64)(u32)(r2 - d2) * inv) >> 16);
                    if (v > cov[x])
                        cov[x] = (u8)v;
                }
            }
        }
        u8 *row = sImg + y * sImgW;
        const u8 *bay = kBayer[y & 3];
        for (int x = 0; x < w; x++) {
            int v = cov[x];
            if (v >= 16 || v > bay[x & 3])
                continue;
            if (v)
                row[x] = WIDX_FOG_EDGE;
            else    // unexplored: dark navy with a faint cloud texture
                row[x] = (((x >> 2) ^ (y >> 1) ^ (x * 7 + y * 3) >> 4) & 7) == 0 ? WIDX_FOG_LIT : WIDX_FOG;
        }
    }
}

static void Bake(int bz)
{
    free(sFile);
    sFile = NULL;
    sBaked = bz;
    ShownBuild();
    cpuStartTiming(2);                  // timed
    char path[24];
    // (a crash in Peridot: "out of memory (world fog) world/z0.bin (9 KB free)") the fog's circles (6.8 KB)
    // are taken first: the picture after them takes the largest zoom that fits, and left them nothing. Through
    // Asset_Alloc: short of room, the song makes way
    free(sFogC);
    sFogC = Asset_Alloc(LEVEL_COUNT * sizeof *sFogC);
    if (!sFogC)
        Asset_Fail("out of memory (world fog)", "world");
    for (;; bz--) {
        snprintf(path, sizeof path, WORLD_FILE_FMT, bz);
        if (bz == 0 || BakeFits(bz)) {
            sFile = Asset_Load(path, NULL);
            if (sFile || bz == 0)
                break;
        }
    }
    if (!sFile || memcmp(sFile, "WMAP", 4) != 0)
        Asset_Fail("world map missing", path);
    sImgW = ((u16 *)sFile)[2];
    sImgH = ((u16 *)sFile)[3];
    sImg = sFile + 8;
    sImgZoom = bz;
    u32 tLoad = cpuGetTiming();
    int sc = kWorldZoom[bz];

    // roads: links with a visited end (so they lead into the fog toward "?" zones)
    for (int i = 0; i < LEVEL_LINK_COUNT; i++) {
        int a = gLevelLinks[i][0], b = gLevelLinks[i][1];
        if (!World_Visited(a) && !World_Visited(b))
            continue;
        const LevelInfo *A = &gLevels[a], *B = &gLevels[b];
        Line(A->wx * sc / 256, A->wy * sc / 256, B->wx * sc / 256, B->wy * sc / 256, sc);
    }

    u32 tRoads = cpuGetTiming();
    // fog: coverage 0..16 per pixel from circles around visited zones, a row at a time (Fog, below)
    FogCircle *c = sFogC;
    int n = 0;
    for (int i = 0; i < LEVEL_COUNT; i++) {
        const LevelInfo *l = &gLevels[i];
        if (!World_Visited(i) || l->wx < 0)
            continue;
        int r = l->reveal * sc / 256, band = FOG_BAND * sc / 256 + 1, in = r - band;
        c[n++] = (FogCircle){ l->wx * sc / 256, l->wy * sc / 256, r, r * r, in * in, (16u << 16) / (u32)(r * r - in * in) };
    }
    sFogN = n;
    sFogW = sImgW < WORLD_W ? sImgW : WORLD_W;
    RotBuild(sc);
    sFogRow = 0;
    sFogTicks = sFogFrames = 0;
    sBakeTicks = cpuEndTiming();            // load + roads: the one stall left (logged with the fog, FogStep)
    (void)tLoad;
    (void)tRoads;
}

// ------------------------------------------------------------------ the plague
// From "The Road Was the Weapon" the zones the Peace Caravan passed through rot on the map, and the rot spreads with
// the later beats (content/world.json "plague", tools/plague_map_2026_12_09.py). The hero ending renews it (green),
// the Spellplague ending greys it and widens it. Drawn into the baked image with the fog, a few rows a frame
// (FogStep): each terrain colour maps to the nearest palette colour of a tinted copy (sRotMap, built once per look).
enum { ROT_NONE = PLAGUE_NONE, ROT_ROT = PLAGUE_ROT, ROT_RENEW = PLAGUE_RENEW, ROT_GREY = PLAGUE_GREY };
typedef struct { s32 cx, cy, r, r2, in2; u32 inv; } RotCircle;
static RotCircle sRotC[PLAGUE_ZONES ? PLAGUE_ZONES : 1];
static int sRotN;
static u8 sRotLook = ROT_NONE, sRotMapLook = ROT_NONE;
static u8 sRotMap[256];

static bool RotTerrain(int i)           // terrain or an area colour: roads, towns and the fog keep their ink
{
    return (i >= WIDX_SEA_DEEP + 4 && i <= WIDX_STONE_LO) || (i > WIDX_CASTLE && i < WORLD_PAL_BASE + WORLD_PAL_COUNT);
}

static void RotMapBuild(int look)
{
    for (int i = 0; i < 256; i++)
        sRotMap[i] = (u8)i;
    for (int i = WORLD_PAL_BASE; i < WORLD_PAL_BASE + WORLD_PAL_COUNT; i++) {
        if (!RotTerrain(i))
            continue;
        u16 c = gWorldPal[i - WORLD_PAL_BASE];
        int r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31, lum = (r * 3 + g * 6 + b) / 10, tr, tg, tb;
        if (look == ROT_RENEW) {        // new growth: toward a fresh green, as bright as it was
            tr = r * 2 / 3;
            tg = (g + 28) / 2;
            tb = b * 2 / 3;
        } else if (look == ROT_GREY) {  // the Spellplague: ash
            tr = tg = tb = lum * 7 / 8;
        } else {                        // rot: drained and darker, toward a bruised olive-violet
            tr = (lum * 3 + 14 * 2) / 5 * 4 / 5;
            tg = (lum * 3 + 12 * 2) / 5 * 4 / 5;
            tb = (lum * 3 + 15 * 2) / 5 * 4 / 5;
        }
        int best = i, bd = 1 << 30;
        for (int j = WORLD_PAL_BASE; j < WORLD_PAL_BASE + WORLD_PAL_COUNT; j++) {
            if (!RotTerrain(j) || j == i)
                continue;
            u16 d = gWorldPal[j - WORLD_PAL_BASE];
            int dr = (d & 31) - tr, dg = (d >> 5 & 31) - tg, db = (d >> 10 & 31) - tb;
            int dd = dr * dr * 3 + dg * dg * 4 + db * db * 2;
            if (dd < bd) {
                bd = dd;
                best = j;
            }
        }
        sRotMap[i] = (u8)best;
    }
    sRotMapLook = (u8)look;
}

static void RotBuild(int sc)
{
    sRotN = 0;
    int stage = Plague_Stage();
    sRotLook = (u8)Plague_Look();
    if (sRotLook == ROT_NONE)
        return;
    if (sRotMapLook != sRotLook)
        RotMapBuild(sRotLook);
    for (int i = 0; i < PLAGUE_ZONES; i++) {
        const LevelInfo *l = &gLevels[gPlagueZone[i]];
        if (gPlagueStage[i] > stage || l->wx < 0)
            continue;
        int r = l->reveal * sc / 256 * (sRotLook == ROT_GREY ? 3 : 2) / 2, band = r / 3 + 1, in = r - band;
        if (r < 3)
            continue;
        sRotC[sRotN++] = (RotCircle){ l->wx * sc / 256, l->wy * sc / 256, r, r * r, in * in,
                                      (16u << 16) / (u32)(r * r - in * in) };
    }
}

// rows y0..y1 of the baked image: terrain inside a rot circle takes its rot colour (dithered at the rim; a speckle
// a shade further inside, so it reads as blight rather than a flat tint)
ARM_CODE __attribute__((optimize("O2"))) static void Rot(int y0, int y1)
{
    if (!sRotN)
        return;
    int w = sFogW;
    u8 cov[WORLD_W];
    for (int y = y0; y < y1; y++) {
        memset(cov, 0, sizeof cov);
        bool any = false;
        for (int i = 0; i < sRotN; i++) {
            const RotCircle *c = &sRotC[i];
            int dy = y - c->cy;
            if (dy < -c->r || dy > c->r)
                continue;
            int dy2 = dy * dy, ho = (int)sqrt32((u32)(c->r2 - dy2));
            int hi = dy2 <= c->in2 ? (int)sqrt32((u32)(c->in2 - dy2)) : -1;    // the solid middle: one memset
            if (hi >= 0) {
                int a = c->cx - hi < 0 ? 0 : c->cx - hi, b = c->cx + hi >= w ? w - 1 : c->cx + hi;
                if (a <= b)
                    memset(cov + a, 16, (size_t)(b - a + 1));
            }
            for (int side = 0; side < 2; side++) {                              // the rim either side of it
                int a = side ? c->cx + hi + 1 : c->cx - ho, b = side ? c->cx + ho : c->cx - hi - 1;
                if (a < 0)
                    a = 0;
                if (b >= w)
                    b = w - 1;
                for (int x = a; x <= b; x++) {
                    int d2 = (x - c->cx) * (x - c->cx) + dy2;
                    if (d2 >= c->r2)
                        continue;
                    int v = d2 <= c->in2 ? 16 : (int)(((u64)(u32)(c->r2 - d2) * c->inv) >> 16);
                    if (v > cov[x])
                        cov[x] = (u8)v;
                }
            }
            any = true;
        }
        if (!any)
            continue;
        u8 *row = sImg + y * sImgW;
        const u8 *bay = kBayer[y & 3];
        for (int x = 0; x < w; x++) {
            int v = cov[x];
            if (!v || v <= bay[x & 3])
                continue;
            u8 m = sRotMap[row[x]];
            if (sRotLook == ROT_ROT && v >= 16 && ((x * 5 + y * 3) & 7) == 0)
                m = sRotMap[m];
            row[x] = m;
        }
    }
}

// a few rows of fog, inside this frame's budget; true when there was work
static bool FogStep(void)
{
    if (!sFile || !sFogC || sFogRow >= sImgH)
        return false;
    cpuStartTiming(2);
    do {
        int y1 = sFogRow + 4 > sImgH ? sImgH : sFogRow + 4;
        Fog(sFogRow, y1);
        Rot(sFogRow, y1);
        sFogRow = y1;
    } while (sFogRow < sImgH && cpuGetTiming() < FOG_BUDGET);
    sFogTicks += cpuEndTiming();
    sFogFrames++;
    if (sFogRow >= sImgH) {
        free(sFogC);
        sFogC = NULL;
        Log("worldmap z%d %dx%d: load %lu ms, fog %lu ms over %lu frames, heap free %lu KB", sImgZoom, sImgW, sImgH,
            (unsigned long)(sBakeTicks / 33514), (unsigned long)(sFogTicks / 33514), (unsigned long)sFogFrames,
            (unsigned long)Log_HeapFreeKb());
    }
    return true;
}

// ------------------------------------------------------------------ view

static void Clamp(void)
{
    int w = VirtW(), h = VirtH();
    sVx = w <= 256 ? -(256 - w) / 2 : (sVx < 0 ? 0 : sVx > w - 256 ? w - 256 : sVx);
    sVy = h <= VIEW_H ? -(VIEW_H - h) / 2 : (sVy < 0 ? 0 : sVy > h - VIEW_H ? h - VIEW_H : sVy);
}

static void CenterOn(int wx, int wy)
{
    sVx = wx * Scale() / 256 - 128;
    sVy = wy * Scale() / 256 - VIEW_H / 2;
    Clamp();
}

// a row drawn larger (a smaller image at a closer zoom): the drag's slow path, so ARM code in ITCM
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) static void ScaleRow(u8 *line, const u8 *src, const s16 *col)
{
    for (int x = 0; x < 256; x++) {
        int c = col[x];
        line[x] = c < 0 ? WIDX_FOG : src[c];
    }
}

static void Blit(void)
{
    static u32 line32[64];
    u8 *line = (u8 *)line32;
    const int step = kWorldZoom[sImgZoom] * 65536 / Scale();    // the top zoom (and a smaller image): drawn larger
    s16 col[256];                                               // each screen column's image column, -1 off it
    for (int x = 0; x < 256; x++) {
        int vx = (sVx + x) * step >> 16;
        col[x] = (s16)(sVx + x < 0 || vx >= sImgW ? -1 : vx);
    }
    u32 *dst = (u32 *)bgGetGfxPtr(sBg) + VIEW_Y * 64;
    for (int row = 0; row < VIEW_H; row++) {
        int vy = (sVy + row) * step >> 16;
        if (sVy + row < 0 || vy >= sImgH || vy >= sFogRow) {     // (or not fogged yet: FogStep)
            memset(line, WIDX_FOG, 256);
        } else if (step == 1 << 16 && sVx >= 0 && sVx + 256 <= sImgW) {   // 1:1 and inside: a copy
            memcpy(line, sImg + vy * sImgW + sVx, 256);
        } else {
            ScaleRow(line, sImg + vy * sImgW, col);
        }
        for (int k = 0; k < 64; k++)
            dst[k] = line32[k];
        dst += 64;
    }
}

static void ToScreen(int i, int *sx, int *sy)
{
    *sx = gLevels[i].wx * Scale() / 256 - sVx;
    *sy = VIEW_Y + gLevels[i].wy * Scale() / 256 - sVy;
}

static bool OnView(int sx, int sy) { return sx >= -8 && sx < 264 && sy >= VIEW_Y && sy < VIEW_Y + VIEW_H; }

// world-map px <-> screen px at the current zoom / view
static void WToS(int wx, int wy, int *sx, int *sy)
{
    *sx = wx * Scale() / 256 - sVx;
    *sy = VIEW_Y + wy * Scale() / 256 - sVy;
}
static void SToW(int sx, int sy, int *wx, int *wy)
{
    *wx = (sVx + sx) * 256 / Scale();
    *wy = (sVy + sy - VIEW_Y) * 256 / Scale();
}
static bool InView(int sx, int sy) { return sx >= 0 && sx < 256 && sy >= VIEW_Y && sy < VIEW_Y + VIEW_H; }

static void InkSeg(int x0, int y0, int x1, int y1)
{
    if (InView(x0, y0) && InView(x1, y1)) {
        Text_Line(x0, y0, x1, y1, TC_RED);
        Text_Line(x0, y0 + 1, x1, y1 + 1, TC_RED);              // 2 px thick
    }
}

static void DrawNotes(void)
{
    for (int s = 0, f = 0; s < NOTE_STROKES && gNotes.len[s]; f += gNotes.len[s], s++) {
        int px = 0, py = 0;
        for (int k = 0; k < gNotes.len[s]; k++) {
            int sx, sy;
            WToS(Notes_X(gNotes.pts[f + k]), Notes_Y(gNotes.pts[f + k]), &sx, &sy);
            if (k)
                InkSeg(px, py, sx, sy);
            px = sx; py = sy;
        }
    }
    for (int i = 0; i < NOTE_STAMPS; i++) {
        u8 k = gNotes.stamp[i];
        if (!k)
            continue;
        int sx, sy;
        WToS(Notes_X(gNotes.stampAt[i]), Notes_Y(gNotes.stampAt[i]), &sx, &sy);
        if (!InView(sx - 5, sy - 6) || !InView(sx + 5, sy + 6))
            continue;
        Text_Pill(sx - 5, sy - 7, 11, 13, k == STAMP_SKULL ? TC_CHIP_OFF : TC_SHADOW, TC_MUTED);
        Text_DrawCentered(sx, sy - 6, kToolLbl[k], kStampCol[k]);
    }
}

static void Dot(int x, int y, int r, u8 fill)
{
    Text_FillRect(x - r - 1, y - r - 1, 2 * r + 3, 2 * r + 3, TC_SHADOW);
    Text_FillRect(x - r, y - r, 2 * r + 1, 2 * r + 1, fill);
}

// A name over the map: fill colour with a 1 px black outline all round (a drop shadow alone sank into the terrain).
static void Label(int cx, int y, const char *s, u8 fill)
{
    // the small font, and the dots / gates under a name cleared to the map (they showed between its letters,
    // "Kingdom of Peri.dot"): no plate
    Text_SetSmall(true);
    int w = Text_Width(s) + 1, x = cx + (w + 1) / 2 - w;
    Text_FillRect(x - 1, y + 1, w + 2, TEXT_SMALL_LINE_H, TC_CLEAR);
    Text_DrawOutlinedRight(cx + (w + 1) / 2, y + 2, s, fill, TC_SHADOW);
    Text_SetSmall(false);
}

// A dungeon door: a small purple gate pin up and right of its zone's dot
static void Gate(int gx, int gy)
{
    Text_Pill(gx + 4, gy - 12, 9, 11, TC_EPIC, TC_SHADOW);
    Text_FillRect(gx + 7, gy - 8, 3, 6, TC_SHADOW);              // the gate's dark opening
    Text_FillRect(gx + 8, gy - 9, 1, 1, TC_SHADOW);
}

// a world boss up in that zone: a red horned skull over its dot (worldboss.c), outlined in black
static void Skull(int cx, int cy)
{
    static const char *const kSkull[11] = {
        "k.........k", "rk.......kr", "krk.kkk.krk", ".krkrrrkrk.", ".krrrrrrrk.", "krrrrrrrrrk",
        "krkkrrrkkrk", "krkkrkrkkrk", "krrrrkrrrrk", ".krkrkrkrk.", "..kkkkkkk..",
    };
    for (int y = 0; y < 11; y++)
        for (int x = 0; x < 11; x++) {
            char c = kSkull[y][x];
            if (c != '.')
                Text_FillRect(cx - 5 + x, cy - 5 + y, 1, 1, c == 'r' ? TC_RED : TC_SHADOW);
        }
}

// A quest pin standing on its zone's dot: an outlined gold tag with a black glyph and a tail down to the dot.
static void Pin(int sx, int sy, const char *glyph, bool on)
{
    u8 fill = on ? TC_WHITE : TC_GOLD;
    Text_Pill(sx - 5, sy - 21, 11, 14, fill, TC_SHADOW);
    Text_FillRect(sx - 2, sy - 7, 5, 1, TC_SHADOW);             // the tail
    Text_FillRect(sx - 1, sy - 6, 3, 1, TC_SHADOW);
    Text_FillRect(sx, sy - 5, 1, 1, TC_SHADOW);
    Text_FillRect(sx - 1, sy - 8, 3, 2, fill);
    Text_FillRect(sx, sy - 6, 1, 1, fill);
    Text_DrawPlainCentered(sx + 1, sy - 20, glyph, TC_SHADOW);
}

// the tracked quest's pin: bigger, blue, a white rim and glyph, and it hops
static void TrackPin(int sx, int sy, const char *glyph, bool on, int hop)
{
    sy -= hop;
    Text_FillRect(sx - 8, sy - 23, 17, 17, TC_SHADOW);
    Text_FillRect(sx - 7, sy - 24, 15, 19, TC_SHADOW);
    Text_Pill(sx - 7, sy - 23, 15, 17, on ? TC_WHITE : TC_BLUE, TC_WHITE);
    Text_FillRect(sx - 3, sy - 7, 7, 1, TC_SHADOW);             // the tail
    Text_FillRect(sx - 2, sy - 6, 5, 2, TC_SHADOW);
    Text_FillRect(sx - 1, sy - 7, 3, 2, TC_WHITE);
    Text_FillRect(sx, sy - 5, 1, 1, TC_WHITE);
    for (int b = 0; b < 2; b++)                                 // (bold)
        Text_DrawPlainCentered(sx + b, sy - 20, glyph, TC_SHADOW);     // (the map ink is light: dark on the plate)
}

// off the view: an arrow tag on the edge toward (sx, sy); its place in *px, *py
static void EdgeTag(int sx, int sy, const char *glyph, u8 fill, u8 ink, u8 edge, int *px, int *py)
{
    int cx = 128, cy = VIEW_Y + VIEW_H / 2, dx = sx - cx, dy = sy - cy;
    int ax = cx, ay = cy;
    for (int k = 0; k < 64; k++) {              // walk toward it until the edge band
        int nx = cx + dx * k / 64, ny = cy + dy * k / 64;
        if (nx < 10 || nx > 246 || ny < VIEW_Y + BTN_Z_H + 14 || ny > CARD_Y - 6)
            break;
        ax = nx; ay = ny;
    }
    if (*px > -100 && abs(*px - ax) < 17 && abs(*py - ay) < 16)     // the other tag is there: beside it
        ax += ax < 128 ? 18 : -18;
    *px = ax; *py = ay;
    Text_Pill(ax - 7, ay - 7, 15, 14, fill, edge);
    Text_DrawPlainCentered(ax + 1, ay - 6, glyph, ink);
    // (the tag read as a stray "!") a solid arrowhead on the side it points to (was a 3 px nub)
    if (abs(dx) > abs(dy) * 2) {
        for (int i = 0; i < 4; i++)
            Text_FillRect(dx > 0 ? ax + 8 + i : ax - 8 - i, ay - 4 + i, 1, 7 - 2 * i, fill);
    } else if (abs(dy) > abs(dx) * 2) {
        for (int i = 0; i < 4; i++)
            Text_FillRect(ax - 3 + i, dy > 0 ? ay + 7 + i : ay - 8 - i, 7 - 2 * i, 1, fill);
    } else {                                    // a diagonal: a corner wedge
        int sx2 = dx > 0 ? 1 : -1, sy2 = dy > 0 ? 1 : -1;
        int ox = dx > 0 ? ax + 6 : ax - 7, oy = dy > 0 ? ay + 5 : ay - 7;
        for (int i = 0; i < 4; i++)
            Text_FillRect(dx > 0 ? ox : ox - (3 - i), oy + sy2 * i, 4 - i, 1, fill);
        (void)sx2;
    }
}

static void Button(int x, int y, int w, const char *label, bool on)
{
    Text_Pill(x, y, w, BTN_Z_H, on ? TC_CHIP_OFF : TC_SHADOW, TC_MUTED);
    Text_DrawCentered(x + w / 2, y + 2, label, on ? TC_WHITE : TC_MUTED);
}

// The Key: each marker beside its name, drawn with the map's own code.
static void DrawKey(void)
{
    static const char *const kName[] = { "Quest", "Hand in", "Tracked", "Dungeon", "City", "Town", "Field", "Unexplored",
                                         "You", "World Boss" };
    const int n = sizeof kName / sizeof kName[0], x0 = 4, rows = 5, rh = 23;
    Text_Pill(x0, KEY_Y, 2 * KEY_W - 8, 6 + rows * rh, TC_SHADOW, TC_MUTED);
    for (int i = 0; i < n; i++) {
        int x = x0 + (i / rows) * (KEY_W - 8), ry = KEY_Y + 3 + i % rows * rh;
        int cx = x + 13, cy = ry + rh / 2;                               // the marker's centre
        switch (i) {
        case 0: case 1: Pin(cx, ry + 22, i ? "?" : "!", false); break;
        case 2: TrackPin(cx, ry + 24, "!", false, 0); break;
        case 3: Gate(cx - 8, cy + 6); break;
        case 4: Dot(cx, cy, 3, TC_GOLD); break;
        case 5: Dot(cx, cy, 2, TC_GOLD); break;
        case 6: Dot(cx, cy, 1, TC_WHITE); break;
        case 7: Dot(cx - 3, cy + 2, 1, TC_MUTED); Label(cx + 3, cy - 7, "?", TC_MUTED); break;
        case 9: Skull(cx, cy); break;
        default:
            Text_FillRect(cx - 6, cy - 6, 13, 13, TC_SHADOW);
            Text_FillRect(cx - 5, cy - 5, 11, 11, TC_RED);
            Text_FillRect(cx - 4, cy - 4, 9, 9, TC_SHADOW);
            Dot(cx, cy, 1, TC_WHITE);
            break;
        }
        Text_Draw(x + 26, cy - 6, kName[i], TC_WHITE);
    }
}

// A quest pin (it stands up from its zone's dot) over a name half px either side of cx at ly?
static bool PinOver(const int pin[2], int cx, int half, int ly)
{
    for (int k = 0; k < 2; k++) {
        int px, py;
        if (pin[k] < 0)
            continue;
        ToScreen(pin[k], &px, &py);
        if (px + 7 > cx - half && px - 7 < cx + half && py - 28 < ly + TEXT_LINE_H && py > ly)
            return true;
    }
    return false;
}

static int LeadTarget(void);

// Near: a breadth-first walk over the portals from where you stand, NEAR_HOPS deep; each map's NPCs asked what they
// have for you (Quest_ForNpcAt, memoised), the answer put on the zone with a dot that map belongs to
static void NearScan(void)
{
    static u8 hops[LEVEL_COUNT];
    static u16 queue[LEVEL_COUNT];
    memset(sNear, 0, sizeof sNear);
    if (!gLevel.info)
        return;
    memset(hops, 0xFF, sizeof hops);
    int head = 0, tail = 0, here = (int)(gLevel.info - gLevels);
    hops[here] = 0;
    queue[tail++] = (u16)here;
    while (head < tail) {
        int l = queue[head++];
        const LevelInfo *L = &gLevels[l];
        u8 m = 0;
        for (u32 j = 0; j < L->npcCount && m < 2; j++) {
            const NpcPlace *p = &gNpcPlaces[L->npcFirst + j];
            u8 mode;
            if (!Npc_PlaceShown(p) || Quest_ForNpcAt(p->npc, L->zone, &mode) < 0)
                continue;
            if (mode == QNPC_TURNIN)
                m = 2;
            else if (mode == QNPC_OFFER || mode == QNPC_TALK)
                m = 1;
        }
        int at = World_MapLevel(l);
        if (at < 0 && L->wx >= 0)
            at = l;
        if (at >= 0 && at < LEVEL_COUNT && m > sNear[at])
            sNear[at] = m;
        if (hops[l] >= NEAR_HOPS)
            continue;
        for (u32 k = 0; k < L->portalCount; k++) {
            int d = gPortals[L->portalFirst + k].dest;
            if (d >= 0 && d < LEVEL_COUNT && hops[d] == 0xFF) {
                hops[d] = (u8)(hops[l] + 1);
                queue[tail++] = (u16)d;
            }
        }
    }
}

// what can be gathered in the zone, in place of its number: a pickaxe, an axe, a leaf, a fish, a paw, a
// sprout, right-aligned at x1; returns where they begin
static int NodeIcons(int x1, int y, u8 nodes)
{
    static const char *const kPic[6][10] = {
        [NODE_MINE] = { "..wwww....", ".ww..www..", "......www.", ".....yyww.", "....yy.ww.", "...yy...w.", "..yy....w.", ".yy.......", "yy........", ".........." },
        [NODE_LOG] = { "....www...", "...wwwwy..", "..wwwwyy..", "..wwwyyw..", "..ww.yy...", "....yy....", "...yy.....", "..yy......", ".yy.......", ".........." },
        [NODE_HERB] = { "......ggg.", "....ggggg.", "...gggwgg.", "..gggwggg.", "..ggwgggg.", "..gwgggg..", "..wgggg...", ".w........", "w.........", ".........." },
        [NODE_FISH] = { "..........", "....mm....", "w..wwwww..", "ww.wwwwww.", ".wwwwwwmww", ".wwwwwwwww", "ww.wwwwww.", "w..wwwww..", "....mm....", ".........." },
        [NODE_TRAP] = { "..........", "..ww..ww..", "..ww..ww..", "ww......ww", "ww.wwww.ww", "..wwwwww..", "..wwwwww..", "...wwww...", "..........", ".........." },
        [NODE_FARM] = { "gg.....gg.", "ggg...ggg.", ".ggg.ggg..", "..gg.gg...", "....g.....", "....g.....", "....g.....", "..yyyyy...", ".yyyyyyy..", ".........." },
    };
    int x = x1;
    for (int k = 5; k >= 0; k--) {
        if (!((nodes >> k) & 1))
            continue;
        x -= 12;
        for (int j = 0; j < 10; j++)
            for (int i = 0; i < 10; i++) {
                char c = kPic[k][j][i];
                if (c != '.')
                    Text_FillRect(x + i, y + j, 1, 1, c == 'w' ? TC_WHITE : c == 'g' ? TC_GREEN : c == 'y' ? TC_GOLD : TC_MUTED);
            }
    }
    return x;
}

static void Overlay(void)
{
    Text_FillRect(0, VIEW_Y, 256, VIEW_H, TC_CLEAR);
    int cur = Cur();
    const StoryStep *goal = sGoalOk ? &sGoalC : NULL;

    for (int i = 0; i < LEVEL_COUNT; i++) {
        if (!Marked(i))
            continue;
        int sx, sy;
        ToScreen(i, &sx, &sy);
        if (!OnView(sx, sy) || sy - 4 < VIEW_Y)
            continue;
        const LevelInfo *l = &gLevels[i];
        if (!World_Visited(i)) {
            if (sShown[i] & SH_FRONTIER)
                Dot(sx, sy, 1, TC_MUTED);           // "?" zone: reachable but unexplored
        } else {
            Dot(sx, sy, l->type == ZONE_CITY ? 3 - !sZoom : l->town ? 2 - !sZoom : sZoom != 1, l->town ? TC_GOLD : TC_WHITE);
        }
        if (!World_Visited(i) && i != sSel && sZoom)
            Label(sx, (sy - 15 < BTN_Z_Y + BTN_Z_H + 1 ? sy + 4 : sy - 15) + 2, "?", TC_MUTED);
    }
    DrawNotes();
    for (int d = 0; d < DUNGEON_COUNT; d++) {       // dungeon doors: a small dark gate pin by the zone
        int e = gDungeons[d].entrance, gx, gy;
        if (!World_Visited(e) || (!sZoom && e != cur && e != sSel && e != sTrackLvC))
            continue;
        ToScreen(e, &gx, &gy);
        if (!InView(gx + 4, gy - 12) || !InView(gx + 12, gy))
            continue;
        Gate(gx, gy);
    }
    for (int i = 0; i < LEVEL_COUNT; i++) {         // world bosses up now: a red skull on the zone
        if (!(sShown[i] & SH_BOSS))
            continue;
        int bx, by;
        ToScreen(i, &bx, &by);
        if (InView(bx - 5, by - 5) && InView(bx + 5, by + 5))
            Skull(bx, by);
    }
    // names over the dots and gates, clear of the buttons, the screen's edges and the quest pins
    int pin[2] = { goal && !sStoryLockC ? goal->goal : -1, sTrackLvC };
    for (int i = 0; i < LEVEL_COUNT && sNearOn && !sInk; i++) {   // Near: the quest pins around you
        if (!sNear[i] || i == pin[0] || i == pin[1] || !World_Visited(i))
            continue;
        int nx, ny;
        ToScreen(i, &nx, &ny);
        if (OnView(nx, ny - 14) && ny - 21 >= VIEW_Y + BTN_Z_H + 6)
            Pin(nx, ny, sNear[i] == 2 ? "?" : "!", false);
    }
    // you are here: red frame (blinks)
    int sx, sy;
    ToScreen(cur, &sx, &sy);
    if (gLevels[cur].wx >= 0 && InView(sx, sy - 6) && InView(sx, sy + 6) && (sTick & 32)) {
        Text_FillRect(sx - 6, sy - 6, 13, 3, TC_SHADOW); Text_FillRect(sx - 6, sy + 4, 13, 3, TC_SHADOW);
        Text_FillRect(sx - 6, sy - 6, 3, 13, TC_SHADOW); Text_FillRect(sx + 4, sy - 6, 3, 13, TC_SHADOW);
        Text_FillRect(sx - 5, sy - 5, 11, 1, TC_RED); Text_FillRect(sx - 5, sy + 5, 11, 1, TC_RED);
        Text_FillRect(sx - 5, sy - 5, 1, 11, TC_RED); Text_FillRect(sx + 5, sy - 5, 1, 11, TC_RED);
    }
    // (newplayer lane) the quest the hub tracks: a pin ("?" ready to hand in) on the zone it wants you in
    // next. The story pin follows world.json's three big steps (locked until Lv 15 at first), so for a new player the
    // map had no pin at all for "The Road West" to Oakhaven. its own blue pin, on top, and an edge tag.
    sTrackQ = sTrackQC;
    sTrackLv = sTrackLvC;
    // story goal: gold "!" pin (even in the fog); off screen, an arrow on the edge points to it
    sArrowX = sTrackX = sTrackAX = -100;
    if (goal && !sStoryLockC && goal->goal != sTrackLv) {       // (the tracked pin stands there: that one)
        ToScreen(goal->goal, &sx, &sy);
        if (OnView(sx, sy - 14) && sy - 21 >= VIEW_Y)       // (the overlay clears from VIEW_Y: nothing above it)
            Pin(sx, sy, "!", sSel == SEL_QUEST);
        else
            EdgeTag(sx, sy, "!", TC_GOLD, TC_SHADOW, TC_SHADOW, &sArrowX, &sArrowY);
    }
    if (sTrackLv >= 0) {
        const char *glyph = sTrackReadyC ? "?" : "!";
        ToScreen(sTrackLv, &sx, &sy);
        if (OnView(sx, sy - 14) && sy - 27 >= VIEW_Y) {
            TrackPin(sx, sy, glyph, sSel == SEL_TRACK, (sTick & 32) ? 2 : 0);
            sTrackX = sx; sTrackY = sy;
        } else {
            sTrackAX = sArrowX;
            sTrackAY = sArrowY;
            EdgeTag(sx, sy, glyph, TC_BLUE, TC_SHADOW, TC_WHITE, &sTrackAX, &sTrackAY);
        }
    } else if (sSel == SEL_TRACK) {
        sSel = -1;
    }

    // the names last: over the dots, gates and every pin (a pin drawn after a name cut it,
    // "Kingdom of Peri.dot")
    for (int i = 0; i < LEVEL_COUNT; i++) {
        bool vis = World_Visited(i);
        if (!Shown(i) || !(i == sSel || (vis && gLevels[i].type == ZONE_CITY)))
            continue;
        int lx, ly;
        ToScreen(i, &lx, &ly);
        if (!OnView(lx, ly) || ly - 4 < VIEW_Y)
            continue;
        const char *name = vis ? gLevels[i].name : "?";
        int half = Text_Width(name) / 2 + 2, cx = lx < half ? half : lx > 255 - half ? 255 - half : lx;
        int top = BTN_Z_Y + BTN_Z_H + 1, under = ly + 4, at = ly - 15 < top ? under : ly - 15;
        if (PinOver(pin, cx, half, at) && !PinOver(pin, cx, half, under) && under >= top)
            at = under;
        if (at < top)
            at = top;
        Label(cx, at, name, i == sSel ? TC_GOLD : TC_WHITE);
    }
    // top: You (centre on you) left; Ink + zoom right. The quest shows only when its pin is tapped.
    char buf[64];
    Button(BTN_YOU_X, BTN_Z_Y, BTN_YOU_W, GLY_YOU "You", true);
    // on = the chips' look (dark fill, gold rim and ink): dark ink on solid
    // gold drew with its shadow as a black blob
    Text_Pill(BTN_KEY_X, BTN_Z_Y, BTN_KEY_W, BTN_Z_H, sKey ? TC_CHIP_ON : TC_CHIP_OFF, sKey ? TC_GOLD : TC_MUTED);
    Text_DrawCentered(BTN_KEY_X + BTN_KEY_W / 2, BTN_Z_Y + 2, GLY_KEY "Key", sKey ? TC_GOLD : TC_WHITE);
    if (sKey)
        DrawKey();
    Text_Pill(BTN_NEAR_X, BTN_Z_Y, BTN_NEAR_W, BTN_Z_H, sNearOn ? TC_CHIP_ON : TC_CHIP_OFF, sNearOn ? TC_GOLD : TC_MUTED);
    Text_DrawCentered(BTN_NEAR_X + BTN_NEAR_W / 2, BTN_Z_Y + 2, GLY_NEAR "Near", sNearOn ? TC_GOLD : TC_WHITE);
    Text_Pill(BTN_INK_X, BTN_Z_Y, BTN_INK_W, BTN_Z_H, sInk ? TC_CHIP_ON : TC_CHIP_OFF, sInk ? TC_GOLD : TC_MUTED);
    Text_DrawCentered(BTN_INK_X + BTN_INK_W / 2, BTN_Z_Y + 2, GLY_INK "Ink", sInk ? TC_GOLD : TC_WHITE);
    Button(BTN_ZOUT_X, BTN_Z_Y, BTN_Z_W, GLY_ZOUT, sZoom > 0);
    Button(BTN_ZIN_X, BTN_Z_Y, BTN_Z_W, GLY_ZIN, sZoom < WORLD_ZOOM_COUNT - 1);

    // bottom: ink tools (Ink mode) or the selection card, + Back
    sGoX = -1;
    if (sInk) {
        for (int i = 0; i <= STAMP_COUNT; i++) {
            if (i > 0 && i < STAMP_COUNT && i == STAMP_NONE)
                continue;
            int x = 4 + i * (TOOL_W + 2);
            bool on = sTool == i;
            Text_Pill(x, TOOL_Y, TOOL_W, BTN_Z_H, on ? TC_CHIP_ON : TC_SHADOW, on ? TC_GOLD : TC_MUTED);
            Text_DrawCentered(x + TOOL_W / 2, TOOL_Y + 2, kToolLbl[i],
                              on ? TC_GOLD : (i && i < STAMP_COUNT && i != STAMP_SKULL ? kStampCol[i] : TC_WHITE));
        }
    } else if (sSel == SEL_QUEST && goal) {               // the quest card
        bool locked = World_StoryLocked();
        Text_Pill(4, CARD_Y, CARD_W, CARD_H, TC_SHADOW, TC_GOLD);
        Text_Draw(9, CARD_Y + 3, "Main quest", TC_MUTED);
        Text_DrawFit(9, CARD_Y + 3 + TEXT_LINE_H, 188, goal->title, TC_GOLD);
        if (locked)
            snprintf(buf, sizeof buf, "Opens at Lv %u", goal->minLevel);
        else
            snprintf(buf, sizeof buf, "Go to: %s", World_Visited(goal->goal) ? gLevels[goal->goal].name : "??? (unexplored)");
        Text_DrawFit(9, CARD_Y + 3 + 2 * TEXT_LINE_H, 188, buf, locked ? TC_RED : TC_WHITE);
    } else if (sSel == SEL_TRACK && sTrackQ >= 0) {          // the tracked quest's card
        Text_Pill(4, CARD_Y, CARD_W, CARD_H, TC_SHADOW, TC_GOLD);
        Ui_TrackPin(9, CARD_Y + 4, Quest_Ready(sTrackQ), TC_WHITE, TC_SHADOW);
        Text_Draw(22, CARD_Y + 3, Quest_Ready(sTrackQ) ? "Ready to hand in" : "Tracked quest", TC_MUTED);
        Text_DrawFit(9, CARD_Y + 3 + TEXT_LINE_H, 188, gQuests[sTrackQ].name, TC_GOLD);
        int to = Quest_TargetLevel(sTrackQ);
        snprintf(buf, sizeof buf, "Go to: %s", to >= 0 && World_Visited(sTrackLv) ? gLevels[to].name : "??? (unexplored)");
        Text_DrawFit(9, CARD_Y + 3 + 2 * TEXT_LINE_H, 188, buf, TC_WHITE);
    } else if (sSel >= 0) {
        const LevelInfo *l = &gLevels[sSel];
        bool vis = World_Visited(sSel), here = sSel == cur;
        #ifdef DEBUG_TRAVEL
        bool go = !here && (vis || World_Frontier(sSel));
#else
        bool go = sTeleItem != ITEM_NONE && !here && vis && !Rep_HostileLevel(sSel);   // the rock
#endif
        const char *name = vis ? l->name : "???";
        static const char *const kType[] = { "City", "Town", "Field" };
        if (vis)
            snprintf(buf, sizeof buf, "%s \x81 %s", kType[l->type], l->region);
        else
            snprintf(buf, sizeof buf, "%s", goal && goal->goal == sSel ? "Story goal" : "Unexplored");
        int w = CARD_W;
        Text_Pill(4, CARD_Y, w, CARD_H, TC_SHADOW, TC_MUTED);
        bool tr = sSel == sTrackLv;                     // the tracked quest wants you here: its pin by the name
        if (tr)
            Ui_TrackPin(9, CARD_Y + 4, Quest_Ready(sTrackQ), TC_WHITE, TC_SHADOW);
        Text_DrawFit(tr ? 22 : 9, CARD_Y + 3, w - (tr ? 25 : 12), name, vis && l->town ? TC_GOLD : TC_WHITE);
        if (here)
            Text_DrawRight(4 + w - 6, CARD_Y + 3, "you", TC_GREEN);
        int nodesX = vis ? NodeIcons(4 + w - 5, CARD_Y + 5 + TEXT_LINE_H, l->nodes) : 4 + w - 3;
        Text_DrawFit(9, CARD_Y + 3 + TEXT_LINE_H, nodesX - 12, buf, TC_MUTED);
        // what lives there (monsters whose home this is; unmet ones stay ???) and their levels
        char mobs[64] = "";
        int len = 0, n = 0;
        if (vis && !l->safe && !l->town)
            for (int m = 0; m < MOB_SPECIES_COUNT && n < 3; m++)
                if (gMobHome[m] == sSel) {
                    len += snprintf(mobs + len, sizeof mobs - len, "%s%s", n ? ", " : "",
                                    Bestiary_Seen((MobId)m) ? gMobNames[m] : "???");
                    n++;
                }
        // (beta B43) the ground you stand on: what is out there now (a species' home is only the first
        // ground it spawns on, so a later one listed nothing: "Lv 9-10: ???" after 40 kills)
        if (vis && !n && !l->safe && !l->town && sSel == Cur())
            for (u32 i = 0; i < gMobCount && n < 3; i++) {
                if (!Mobs_Alive(i))
                    continue;
                MobId sp = gMobs[i].species;
                bool dup = false;
                for (u32 k = 0; k < i; k++)
                    dup |= Mobs_Alive(k) && gMobs[k].species == sp;
                if (dup)
                    continue;
                len += snprintf(mobs + len, sizeof mobs - len, "%s%s", n ? ", " : "",
                                Bestiary_Seen(sp) ? gMobNames[sp] : "???");
                n++;
            }
        int wb = WorldBoss_LiveAt(sSel);
        s32 hit = vis && l->mobLvMax && !l->town ? Combat_HitZone(sSel) : 100;    // ACC short of what lives there
        if (wb >= 0)                                // a world boss is up there
            snprintf(buf, sizeof buf, "World Boss: %s", WorldBoss_Name(wb));
        else if (vis && l->mobLvMax && !l->town)
            snprintf(buf, sizeof buf, "Lv %u-%u%s%s", l->mobLvMin, l->mobLvMax, n && hit >= 100 ? ": " : "", hit < 100 ? "" : mobs);
        else
            snprintf(buf, sizeof buf, "%s", vis ? (l->town ? "Shops, trainers, rest" : mobs) : "Not explored yet");
        if (wb < 0 && hit < 100) {                      // the levels, the chance, then who lives there
            int hx = Text_Draw(9, CARD_Y + 3 + 2 * TEXT_LINE_H, buf, TC_WHITE) + 6;
            snprintf(buf, sizeof buf, "Hit %ld%%", (long)hit);
            hx = Text_Draw(hx, CARD_Y + 3 + 2 * TEXT_LINE_H, buf, hit < 60 ? TC_RED : TC_MUTED) + 6;
            if (n)
                Text_DrawFit(hx, CARD_Y + 3 + 2 * TEXT_LINE_H, 4 + w - 8 - hx, mobs, TC_WHITE);
        } else
            Text_DrawFit(9, CARD_Y + 3 + 2 * TEXT_LINE_H, w - 12, buf, wb >= 0 ? TC_RED : TC_WHITE);
        if (go) {
            sGoX = 4 + w - BTN_GO_W - 4;
            Button(sGoX, CARD_Y + 30, BTN_GO_W, "Go", true);
        }
    }
    int lead = LeadTarget();
    if (lead >= 0) {
        bool on = Npc_Lead() == lead;
        Text_Pill(BTN_BACK_X, BTN_LEAD_Y, BTN_BACK_W, BTN_Z_H, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_MUTED);
        Text_DrawCentered(BTN_BACK_X + BTN_BACK_W / 2, BTN_LEAD_Y + 2, on ? "Stop" : "Lead", on ? TC_GOLD : TC_WHITE);
    }
    Ui_BackPill();
}

static int LeadTarget(void)             // where the open card's Lead would go, -1 none (no card, or you're there)
{
    const StoryStep *goal = World_StoryGoal();
    int to = sInk ? -1 : sSel == SEL_TRACK ? (sTrackQ >= 0 ? Quest_TargetLevel(sTrackQ) : -1)
           : sSel == SEL_QUEST ? (goal && !World_StoryLocked() ? (int)goal->goal : -1) : sSel;
    return to >= 0 && to < LEVEL_COUNT && to != (int)(gLevel.info - gLevels) ? to : -1;
}

static void Redraw(void)
{
    int bz = sZoom < WORLD_BAKED_ZOOMS ? sZoom : WORLD_BAKED_ZOOMS - 1;
    if (bz != sBaked)
        Bake(bz);
    Clamp();
    Blit();
    Overlay();
}

static void SetZoom(int z)
{
    if (z < 0 || z >= WORLD_ZOOM_COUNT || z == sZoom)
        return;
    // keep the view centre fixed; (beta B43) a picked dot, or yours when it is on screen, stays in the
    // middle instead ("+" used to push your zone off the edge)
    int cx = (sVx + 128) * 256 / Scale(), cy = (sVy + VIEW_H / 2) * 256 / Scale();
    int you = Cur();
    if (sSel >= 0 && sSel < LEVEL_COUNT && gLevels[sSel].wx >= 0) {
        cx = gLevels[sSel].wx;
        cy = gLevels[sSel].wy;
    } else if (gLevels[you].wx >= 0) {
        int sx = gLevels[you].wx * Scale() / 256 - sVx, sy = gLevels[you].wy * Scale() / 256 - sVy;
        if (sx >= 0 && sx < 256 && sy >= 0 && sy < VIEW_H) {
            cx = gLevels[you].wx;
            cy = gLevels[you].wy;
        }
    }
    sZoom = z;
    CenterOn(cx, cy);
    Redraw();
}

// ------------------------------------------------------------------ page

static int sOpenAt = -1;                    // UiWorldMap_OpenAt: the zone to show picked, -1 none
static int sCameFor = -1;                   // the zone it was opened on: its card isn't a step Back / B goes through


void UiWorldMap_OpenTeleport(u16 item)
{
    sOpenAt = -1;
    Ui_PushPage(&gPageWorld);
    sTeleItem = item;                       // (after the push: Open leaves it alone, Close clears it)
}

void UiWorldMap_OpenAt(int level)
{
    sOpenAt = level >= 0 && level < LEVEL_COUNT ? World_MapLevel(level) : -1;
    Ui_PushPage(&gPageWorld);
}

static void Open(void)
{
    if (sBg < 0) {
        sBg = bgInitSub(3, BgType_Bmp8, BgSize_B8_256x256, BMP_BASE, 0);
        bgSetPriority(sBg, 1);              // above the UI panels (BG1 prio 2), below text (BG0)
    }
    dmaCopy(gWorldPal, BG_PALETTE_SUB + WORLD_PAL_BASE, sizeof gWorldPal);
    Text_SetRowsDark(VIEW_Y / 8, 24, true);     // light-on-dark ink over the map
    memset(bgGetGfxPtr(sBg), 0, 256 * VIEW_Y);   // header rows transparent (index 0)
    bgShow(sBg);
    UiTrans_PageBg3((u16)(BG_BMP8_256x256 | BG_MAP_BASE(BMP_BASE) | BG_PRIORITY(1)));   // a page turn covering us: our BG3
    sBaked = -1;
    sSel = -1;
    sDrag = false;
    const LevelInfo *l = &gLevels[Cur()];
    // open at the closest zoom that still shows everywhere you've been (around you), so the explored part
    // fills the screen instead of a speck in the dark
    int x0 = l->wx, x1 = l->wx, y0 = l->wy, y1 = l->wy;
    for (int i = 0; i < LEVEL_COUNT; i++)
        if (World_Visited(i) && gLevels[i].wx >= 0) {
            if (gLevels[i].wx < x0) x0 = gLevels[i].wx;
            if (gLevels[i].wx > x1) x1 = gLevels[i].wx;
            if (gLevels[i].wy < y0) y0 = gLevels[i].wy;
            if (gLevels[i].wy > y1) y1 = gLevels[i].wy;
        }
    // (beta B43) centred on you: the zoom fits the explored part around your dot (it used to centre the
    // explored box, so from a far field your zone sat at the edge)
    if (l->wx >= 0) {
        int dx = l->wx - x0 > x1 - l->wx ? l->wx - x0 : x1 - l->wx;
        int dy = l->wy - y0 > y1 - l->wy ? l->wy - y0 : y1 - l->wy;
        x0 = l->wx - dx;
        x1 = l->wx + dx;
        y0 = l->wy - dy;
        y1 = l->wy + dy;
    }
    sZoom = 0;
    for (int z = WORLD_ZOOM_COUNT - 1; z > 0; z--)
        if ((x1 - x0 + 60) * kWorldZoom[z] / 256 <= 240 && (y1 - y0 + 60) * kWorldZoom[z] / 256 <= VIEW_H - 60) {
            sZoom = z;
            break;
        }
    if (l->wx >= 0)
        CenterOn(l->wx, l->wy);
    if (sOpenAt >= 0 && gLevels[sOpenAt].wx >= 0) {     // opened on a zone (a quest's NPC): that zone, picked
        sSel = sOpenAt;
        CenterOn(gLevels[sOpenAt].wx, gLevels[sOpenAt].wy);
    }
    sCameFor = sOpenAt;
    sOpenAt = -1;
    NearScan();
    Redraw();
}

static void Close(void)
{
    sTeleItem = ITEM_NONE;
    if (sBg >= 0)
        bgHide(sBg);
    free(sFile);
    sFile = NULL;
    sImg = NULL;
    sBaked = -1;
    free(sFogC);
    sFogC = NULL;
    Text_FillRect(0, VIEW_Y, 256, VIEW_H, TC_CLEAR);
    Text_SetRowsDark(VIEW_Y / 8, 24, false);
}

static int HitDot(int tx, int ty)
{
    int best = -1, bestD = 12 * 12;
    for (int i = 0; i < LEVEL_COUNT; i++) {
        if (!Marked(i) && (gLevels[i].wx < 0 || WorldBoss_LiveAt(i) < 0))   // (a world boss's skull: even in the fog)
            continue;
        int sx, sy;
        ToScreen(i, &sx, &sy);
        int d = (sx - tx) * (sx - tx) + (sy - ty) * (sy - ty);
        if (d < bestD) {
            bestD = d;
            best = i;
        }
    }
    return best;
}

static void Tap(int x, int y)
{
    if (sKey || Ui_In(x, y, BTN_KEY_X, BTN_Z_Y - 2, BTN_KEY_W, BTN_Z_H + 4)) {   // Key: opens; any tap closes it
        sKey = !sKey && !sInk;
        if (sKey)
            sSel = -1;
        Overlay();
        return;
    }
    if (Ui_In(x, y, BTN_BACK_X, BTN_BACK_Y - 2, BTN_BACK_W, BTN_Z_H + 4)) {
        Ui_Back();
        return;
    }
    if (!sInk && Ui_In(x, y, BTN_NEAR_X, BTN_Z_Y - 2, BTN_NEAR_W, BTN_Z_H + 4)) {   // Near: on / off
        sNearOn = !sNearOn;
        if (sNearOn)
            NearScan();
        Overlay();
        return;
    }
    int lead = LeadTarget();
    if (lead >= 0 && Ui_In(x, y, BTN_BACK_X, BTN_LEAD_Y - 2, BTN_BACK_W, BTN_Z_H + 4)) {
        if (!Npc_LeadTo(Npc_Lead() == lead ? -1 : lead))
            Ui_Toast("No road there", TC_RED);
        Overlay();
        return;
    }
    if (Ui_In(x, y, BTN_INK_X, BTN_Z_Y - 2, BTN_INK_W, BTN_Z_H + 4)) {
        sInk = !sInk;
        sSel = -1;
        Overlay();
        return;
    }
    if (sInk) {
        for (int i = 0; i <= STAMP_COUNT; i++)
            if (Ui_In(x, y, 4 + i * (TOOL_W + 2), TOOL_Y - 2, TOOL_W, BTN_Z_H + 4)) {
                sTool = (u8)i;
                Overlay();
                return;
            }
        if (y >= VIEW_Y && y < TOOL_Y - 2 && !Ui_In(x, y, BTN_INK_X, BTN_Z_Y - 2, 256 - BTN_INK_X, BTN_Z_H + 4)) {
            int wx, wy;
            SToW(x, y, &wx, &wy);
            bool ok = true;
            if (sTool == STAMP_COUNT)
                ok = Notes_EraseNear(wx, wy, 12 * 256 / Scale());
            else if (sTool > 0)
                ok = Notes_AddStamp(sTool, wx, wy);
            if (!ok && sTool != STAMP_COUNT)
                Ui_Toast("The map is full of notes: erase some", TC_RED);
            if (ok)
                Save_RequestSoon();
            Overlay();
        }
        return;
    }
    if (Ui_In(x, y, BTN_YOU_X, BTN_Z_Y - 2, BTN_YOU_W, BTN_Z_H + 4)) {
        if (gLevels[Cur()].wx >= 0)
            CenterOn(gLevels[Cur()].wx, gLevels[Cur()].wy);
        sSel = Cur();
        Redraw();
        return;
    }
    if (sTrackX > -100 && Ui_In(x, y, sTrackX - 9, sTrackY - 27, 19, 25)) {   // the tracked quest's pin
        sSel = sSel == SEL_TRACK ? -1 : SEL_TRACK;
        Overlay();
        return;
    }
    if (sTrackAX > -100 && Ui_In(x, y, sTrackAX - 10, sTrackAY - 10, 21, 20)) {   // ... its edge tag
        CenterOn(gLevels[sTrackLv].wx, gLevels[sTrackLv].wy);
        sSel = SEL_TRACK;
        Redraw();
        return;
    }
    const StoryStep *goal = World_StoryGoal();
    if (goal && !World_StoryLocked()) {                  // the quest: its pin, or the edge arrow
        int gx, gy;
        ToScreen(goal->goal, &gx, &gy);
        bool pin = goal->goal != sTrackLv && OnView(gx, gy - 14) && Ui_In(x, y, gx - 8, gy - 24, 18, 22);
        bool arrow = sArrowX > -100 && Ui_In(x, y, sArrowX - 10, sArrowY - 10, 21, 20);
        if (pin || arrow) {
            if (arrow)
                CenterOn(gLevels[goal->goal].wx, gLevels[goal->goal].wy);
            sSel = sSel == SEL_QUEST && pin ? -1 : SEL_QUEST;   // tap the pin again: close the card
            if (arrow) Redraw(); else Overlay();
            return;
        }
    } else if (goal && World_StoryLocked() && sSel == SEL_QUEST) {
        sSel = -1;
    }
    if (Ui_In(x, y, BTN_ZOUT_X, BTN_Z_Y - 2, BTN_Z_W, BTN_Z_H + 4)) { SetZoom(sZoom - 1); return; }
    if (Ui_In(x, y, BTN_ZIN_X, BTN_Z_Y - 2, BTN_Z_W, BTN_Z_H + 4))  { SetZoom(sZoom + 1); return; }
    if (sSel >= 0 && sGoX >= 0 && Ui_In(x, y, sGoX, CARD_Y + 28, BTN_GO_W, BTN_Z_H + 4)) {
        int to = sSel;
        u16 rock = sTeleItem;
        Ui_GoHome();
        if (rock != ITEM_NONE) {                        // the Teleport Rock: a charge, a sparkle, there
            Player_TeleportDone(rock, to);
            return;
        }
        gMapCause = "worldmap";
        Game_ChangeMap(to);
        return;
    }
    if (sSel != -1 && Ui_In(x, y, 4, CARD_Y, CARD_W, CARD_H))
        return;                                         // on the card
    int d = HitDot(x, y);
    if (d != sSel) {
        sSel = d;
        Overlay();
    }
}

static void Update(const UiTouch *t)
{
    if (FogStep())
        Blit();
    // Ink mode + pen: drags on the map draw a stroke (no panning)
    if (sInk && sTool == 0) {
        bool onMap = t->y >= VIEW_Y + BTN_Z_H + 6 && t->y < TOOL_Y - 2;
        if (t->down && onMap) {
            sStroke = Notes_BeginStroke();
            if (!sStroke)
                Ui_Toast("The map is full of notes: erase some", TC_RED);
            else {
                int wx, wy;
                SToW(t->x, t->y, &wx, &wy);
                Notes_AddPoint(wx, wy);
                sLastSx = t->x; sLastSy = t->y;
            }
            return;
        }
        if (sStroke && t->held) {
            int wx, wy;
            SToW(t->x, t->y, &wx, &wy);
            Notes_AddPoint(wx, wy);
            InkSeg(sLastSx, sLastSy, t->x, t->y);           // draw as you go; Overlay redraws at the end
            sLastSx = t->x; sLastSy = t->y;
            return;
        }
        if (sStroke && t->up) {
            sStroke = false;
            Notes_EndStroke();
            Save_RequestSoon();
            Overlay();
            return;
        }
    }
    if (gUiNav & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT)) {   // menu mode: the D-pad pans
        sVx += (gUiNav & KEY_RIGHT ? 32 : 0) - (gUiNav & KEY_LEFT ? 32 : 0);
        sVy += (gUiNav & KEY_DOWN ? 32 : 0) - (gUiNav & KEY_UP ? 32 : 0);
        Clamp();
        Blit();
        Overlay();
    }
    if (t->down) {
        sDownX = t->x; sDownY = t->y;
        sDownVx = sVx; sDownVy = sVy;
        sDrag = false;
    } else if (t->held) {
        int dx = t->x - sDownX, dy = t->y - sDownY;
        if (!sDrag && dx * dx + dy * dy > 36 && sDownY >= VIEW_Y)
            sDrag = true;
        if (sDrag) {
            int ox = sVx, oy = sVy;
            sVx = sDownVx - dx;
            sVy = sDownVy - dy;
            Clamp();
            if (sVx != ox || sVy != oy) {
                cpuStartTiming(2);              // (no lag when dragging the map) timed
                Blit();
                sDragBlit += cpuGetTiming();
                Overlay();
                u32 tk = cpuEndTiming();
                sDragFrames++;
                sDragTicks += tk;
                if (tk > sDragMax)
                    sDragMax = tk;
            }
        }
    }
    if (t->up && !sDrag)
        Tap(sDownX, sDownY);
    if (t->up) {
        if (sDrag && sDragFrames)
            Log("worldmap drag z%d: %lu redraws, avg %lu us (blit %lu), max %lu us", sZoom, (unsigned long)sDragFrames,
                (unsigned long)(sDragTicks / sDragFrames * 1000 / 33514),
                (unsigned long)(sDragBlit / sDragFrames * 1000 / 33514), (unsigned long)(sDragMax * 1000 / 33514));
        sDragFrames = sDragTicks = sDragMax = sDragBlit = 0;
        sDrag = false;
    }
    // blink the "you are here" frame
    if ((sTick & 63) == 63 && !sDrag)
        ShownBuild();                   // (a quest turned in or a zone visited while the map is open)
    if ((++sTick & 31) == 0 && !sDrag)
        Overlay();
}

static bool Back(void)                      // B: close the card first
{
    if ((sSel == -1 || sSel == sCameFor) && !sInk && !sKey)
        return false;
    sSel = -1;
    sInk = false;
    sKey = false;
    Overlay();
    return true;
}

const UiPageDef gPageWorld = { Open, Update, Close, Back, false };
