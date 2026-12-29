#include "nav.h"
#include <stdlib.h>
#include <string.h>

#include "fixed.h"
#include "level.h"

NavGraph gNav;

static u8 *sSegAt;                      // w*h: segment id of each standable tile, NAV_NONE elsewhere
static u16 sCost[NAV_MAX_SEGS];
static s16 sFirst[NAV_MAX_SEGS];        // first edge on the best path to each segment
static s16 sEntryX[NAV_MAX_SEGS];       // where the path enters that segment (px)
static u16 sBlocked[NAV_MAX_EDGES];     // frames left
static u8 sGroup[NAV_MAX_SEGS];        // floors joined by slopes: one group = one walkable floor
static u16 sBlockedN;                   // edges with frames left: Nav_Tick (every frame, even with auto-hunt off)
                                        // skips its pass over all edges when none are (perf)
static u8 sFails[NAV_MAX_EDGES];        // times each edge has failed on this map (Nav_Fail)

// Physics limits (player.c): jump apex ~28 px, walk 0.9 px/frame.
#define JUMP_UP_ROWS   4                // highest floor a jump reaches (~36 px after the x1.5 world scale)
#define JUMP_GAP_HIGH  3                // max tile gap when also climbing 3 rows
#define JUMP_GAP       4                // max tile gap otherwise
#define JUMP_DOWN_ROWS 12                // side jumps onto lower floors (gap crossing)
#define BODY_HALFW     8                 // the hero's body (player.c Player_Init: halfW 8, h 34) ...
#define BODY_ROWS      5                 // ... spans these tile rows above its feet
#define FAIL_SHIFT_MAX 3                 // Nav_Fail: a failing edge's block doubles each time, up to x8

static inline u8 Coll(int c, int r)
{
    if (c < 0 || c >= gLevel.w || r >= gLevel.h)
        return COLL_SOLID;
    if (r < 0)
        return COLL_NONE;
    return COLL_TYPE(gLevel.coll[r * gLevel.w + c]);   // ladders / vines are ropes here
}

static inline bool Standable(int c, int r)
{
    return r > 0 && r < gLevel.h && Level_IsFloor(Coll(c, r)) && Coll(c, r - 1) != COLL_SOLID;
}

static inline int SegAtTile(int c, int r)
{
    if (c < 0 || c >= gLevel.w || r < 0 || r >= gLevel.h)
        return NAV_NONE;
    return sSegAt[r * gLevel.w + c];
}

// First segment at or below tile row r in column c (what a falling body lands on).
static int LandFrom(int c, int r)
{
    if (c < 0 || c >= gLevel.w)
        return NAV_NONE;
    for (; r < gLevel.h; r++) {
        int s = SegAtTile(c, r);
        if (s != NAV_NONE)
            return s;
        if (Coll(c, r) == COLL_SOLID)
            return NAV_NONE;                // buried wall below: no landing
    }
    return NAV_NONE;
}

int Nav_SegBelow(s32 x, s32 feetY)
{
    if (!sSegAt)
        return NAV_NONE;
    return LandFrom(x >> TILE_SHIFT, (feetY + TILE_SIZE - 1) >> TILE_SHIFT);
}

// (Saltgrass Coast 318 re-test) A grounded body stands on the floor under its centre, or else under one
// of its support points (physics.c StepY: x - halfW + 1, x + halfW - 2): at a ledge's end the centre hangs over the
// gap. Nav_SegBelow from the centre alone named the floor four rows down there, so a hunter on a pillar's edge took
// the crocodiles below for "same floor" and shot level over their heads for half a minute.
int Nav_SegStanding(s32 x, s32 feetY)
{
    if (!sSegAt)
        return NAV_NONE;
    if (!(feetY & (TILE_SIZE - 1))) {
        int r = feetY >> TILE_SHIFT;
        int s = SegAtTile(x >> TILE_SHIFT, r);
        if (s == NAV_NONE)
            s = SegAtTile((x - BODY_HALFW + 1) >> TILE_SHIFT, r);
        if (s == NAV_NONE)
            s = SegAtTile((x + BODY_HALFW - 2) >> TILE_SHIFT, r);
        if (s != NAV_NONE)
            return s;
    }
    return Nav_SegBelow(x, feetY);
}

int Nav_SegNear(s32 x, s32 feetY, s32 maxDx, s32 *standX)
{
    for (s32 d = 0; d <= maxDx; d += TILE_SIZE)
        for (int side = d ? -1 : 1; side <= 1; side += 2) {
            s32 cx = x + side * d;
            int s = Nav_SegBelow(cx, feetY);
            if (s != NAV_NONE) {
                if (standX)
                    *standX = cx;
                return s;
            }
        }
    return NAV_NONE;
}

// A solid tile in column c beside a body standing on row r stops the body (physics.c StepX tests its whole height).
// A slope tile at the feet doesn't: walking into it steps up onto it (physics.c SlopeUp).
static bool BodyBlocked(int c, int r)
{
    for (int k = r - BODY_ROWS; k < r - 1; k++)
        if (Coll(c, k) == COLL_SOLID)
            return true;
    return Coll(c, r - 1) == COLL_SOLID && !(Level_FlagsAt(c, r - 1) & (COLL_F_SLOPE_R | COLL_F_SLOPE_L));
}

// Where the body can actually stand to take off (beta B70: auto-hunt shuffled under a rope on Saltgrass
// Coast 318 for 70+ s). A rope up a pillar's face hangs in the floor's last column, right against the pillar: its
// take-off (the column's centre) is 4 px past where the 8 px half-width body stops at the wall, so FollowEdge walked
// into the wall for ever and never pressed Up. tools/nav_audit_2026_11_16.py found 187 such edges (ropes, drops,
// jumps) on 110 field maps. Pulled in to the wall, the take-off is still within the rope's grab reach.
static s32 TakeOffX(const NavSeg *s, s32 x)
{
    s32 lo = s->x0 * TILE_SIZE + BODY_HALFW, hi = (s->x1 + 1) * TILE_SIZE - BODY_HALFW;
    if (x > hi && BodyBlocked(s->x1 + 1, s->row))
        x = hi;
    if (x < lo && BodyBlocked(s->x0 - 1, s->row))
        x = lo;
    return x;
}

static void AddEdge(int from, int to, u8 type, s8 dir, s32 x, u16 cost)
{
    if (to == NAV_NONE || to == from || gNav.edgeCount >= NAV_MAX_EDGES || gNav.seg[from].edgeCount == 0xFF)
        return;
    NavSeg *s = &gNav.seg[from];
    if (type != NAV_FALL)                       // (a fall's x is past the ledge: only its cost uses it)
        x = TakeOffX(s, x);
    // one edge per (target, type): keep the first (they're found left to right)
    for (int i = s->firstEdge; i < s->firstEdge + s->edgeCount; i++)
        if (gNav.edge[i].to == to && gNav.edge[i].type == type)
            return;
    gNav.edge[gNav.edgeCount++] = (NavEdge){ (u8)from, (u8)to, type, dir, (s16)x, cost };
    s->edgeCount++;
}

static void BuildSegments(void)
{
    gNav.segCount = 0;
    memset(sSegAt, NAV_NONE, gLevel.w * gLevel.h);
    for (int r = 1; r < gLevel.h; r++) {
        int c = 0;
        while (c < gLevel.w) {
            if (!Standable(c, r)) { c++; continue; }
            int c0 = c;
            while (c < gLevel.w && Standable(c, r))
                c++;
            if (gNav.segCount >= NAV_MAX_SEGS)
                return;
            int id = gNav.segCount++;
            gNav.seg[id] = (NavSeg){ (u16)r, (u16)c0, (u16)(c - 1), 0, 0 };
            memset(sSegAt + r * gLevel.w + c0, id, c - c0);
        }
    }
}

static void BuildEdges(int si)
{
    NavSeg *s = &gNav.seg[si];
    int r = s->row;
    s->firstEdge = gNav.edgeCount;
    s->edgeCount = 0;

    // walk off either end (unless a wall stops you; a 1-tile step up is a JUMP below)
    for (int side = -1; side <= 1; side += 2) {
        int c = side < 0 ? s->x0 - 1 : s->x1 + 1;
        if (c < 0 || c >= gLevel.w || Coll(c, r - 1) == COLL_SOLID || Coll(c, r - 2) == COLL_SOLID)
            continue;
        int to = LandFrom(c, r);
        s32 x = side < 0 ? c * TILE_SIZE + 2 : c * TILE_SIZE + 6;     // past the ledge
        AddEdge(si, to, NAV_FALL, (s8)side, x, 24 + 2 * (to != NAV_NONE ? gNav.seg[to].row - r : 0));
    }

    // drop through one-way tiles: one edge per distinct landing floor
    for (int c = s->x0; c <= s->x1; c++) {
        if (Coll(c, r) != COLL_ONEWAY || r + 1 >= gLevel.h)
            continue;
        // (Laloong Thicket 428, auto-hunt "stuck ... jump and down" at the bridge) not at a one-way
        // run's end against solid ground: Body_TryDrop tests the body's centre, but StepY lands it again on its other
        // support point (x - 7 / x + 6, plus FollowEdge's 3 px slack), still on the solid tile beside. It dropped 0 px,
        // and auto-hunt held Down + B there until the edge timed out (3+ s), again and again.
        if (Coll(c - 1, r) == COLL_SOLID || Coll(c + 1, r) == COLL_SOLID)
            continue;
        int to = LandFrom(c, r + 1);
        if (to != NAV_NONE)
            AddEdge(si, to, NAV_DROP, 0, c * TILE_SIZE + 4, 20 + 2 * (gNav.seg[to].row - r));
    }

    // ropes: grab from the floor below (Up), or from beside a ledge (Down)
    for (int c = s->x0 - 1; c <= s->x1 + 1; c++) {
        bool inside = c >= s->x0 && c <= s->x1;
        if (inside && (Coll(c, r - 2) == COLL_ROPE || Coll(c, r - 1) == COLL_ROPE)) {
            int top = r - 1;
            while (top > 0 && Coll(c, top) != COLL_ROPE) top--;     // to the rope
            while (top > 0 && Coll(c, top - 1) == COLL_ROPE) top--;  // up the rope
            int to = SegAtTile(c, top - 1);
            if (to != NAV_NONE)
                AddEdge(si, to, NAV_ROPE_UP, 0, c * TILE_SIZE + 4, 16 + 6 * (r - gNav.seg[to].row));
        }
        if (!inside && Coll(c, r - 2) == COLL_ROPE &&
            (Coll(c, r - 1) != COLL_SOLID || (Level_FlagsAt(c, r - 1) & (COLL_F_SLOPE_R | COLL_F_SLOPE_L)))) {
            // (a wall there keeps you out of reach; a slope tile you step up onto)
            // a rope just past the end, at chest height (auto-hunt couldn't climb a rope whose foot
            // is on a ramp's slope tile: that column is off the floor's end, and the hop onto the one slope tile
            // could overshoot onto the next, where there was no rope edge at all). Up from the end catches it: the
            // grab reaches 6 px either side (player.c ROPE_GRAB_SLACK); walking into a slope there steps up onto it.
            int top = r - 2;
            while (top > 0 && Coll(c, top - 1) == COLL_ROPE) top--;
            int to = SegAtTile(c, top - 1);
            if (to != NAV_NONE)
                AddEdge(si, to, NAV_ROPE_UP, 0, c < s->x0 ? s->x0 * TILE_SIZE + 2 : s->x1 * TILE_SIZE + 6,
                        18 + 6 * (r - gNav.seg[to].row));
        }
        if (!inside && Coll(c, r) == COLL_ROPE) {
            int bot = r;
            while (bot + 1 < gLevel.h && Coll(c, bot + 1) == COLL_ROPE) bot++;
            int to = LandFrom(c, bot + 1);
            if (to != NAV_NONE)
                AddEdge(si, to, NAV_ROPE_DOWN, 0, c * TILE_SIZE + 4, 16 + 6 * (gNav.seg[to].row - r));
        }
    }

    // jumps: up through one-way floors overhead, or across gaps / up steps to the side
    for (int ti = 0; ti < gNav.segCount; ti++) {
        const NavSeg *t = &gNav.seg[ti];
        int dy = r - t->row;                         // > 0: t is higher
        if (ti == si || dy > JUMP_UP_ROWS || dy < -JUMP_DOWN_ROWS)
            continue;
        int gap = (t->x0 > s->x1) ? t->x0 - s->x1 - 1 : (s->x0 > t->x1) ? s->x0 - t->x1 - 1 : -1;
        if (gap < 0) {
            if (dy <= 0)
                continue;                            // overlapping and lower: that's a fall / drop
            int lo = s->x0 > t->x0 ? s->x0 : t->x0, hi = s->x1 < t->x1 ? s->x1 : t->x1;
            int c = (lo + hi) / 2;
            if (Coll(c, t->row) != COLL_ONEWAY)
                continue;                            // solid ceiling: can't pass through it
            bool clear = true;
            for (int k = t->row + 1; k < r && clear; k++)
                clear = Coll(c, k) != COLL_SOLID;
            if (clear)
                AddEdge(si, ti, NAV_JUMP, 0, c * TILE_SIZE + 4, 18 + 4 * dy);
            continue;
        }
        if (dy < 0 && gap == 0)
            continue;                                // a step down: walking off does it
        if (gap > (dy >= JUMP_UP_ROWS ? JUMP_GAP_HIGH : JUMP_GAP) || (dy < 0 && gap < 1))
            continue;
        s8 dir = t->x0 > s->x1 ? 1 : -1;
        int c = dir > 0 ? s->x1 : s->x0;
        if (Coll(c + dir, r - 1) == COLL_SOLID && gap > 0)
            continue;                                // wall at the edge
        // (Laloong Thicket 428) a one-way floor within jump height over the take-off catches the jump: off
        // the pit's step ledge under the bridge, the hop toward the pit floor landed back on the bridge, then the
        // drop put it on the ledge again, over and over. Walking off / dropping does those moves instead.
        bool caught = false;
        for (int k = r - JUMP_UP_ROWS; k < r && !caught; k++)
            if (k != t->row)
                caught = Coll(c, k) == COLL_ONEWAY || Coll(c + dir, k) == COLL_ONEWAY;
        if (caught)
            continue;
        AddEdge(si, ti, NAV_JUMP, dir, c * TILE_SIZE + 4 - dir * 2, 22 + 4 * (dy > 0 ? dy : 0) + 4 * gap);
    }
}

// Floors joined by slopes.
// Segments are flat runs of one tile row, so a ramp is a staircase of segments a row apart, linked by JUMP
// edges; but the body walks up and down a slope tile by itself. A run that ends against a slope tile rising away from
// it (right end: '/', left end: '\') and the run on top of that tile are one floor: auto-hunt fights across them by
// walking (autohunt.c SameFloor) instead of hopping each step.
static void BuildGroups(void)
{
    for (int i = 0; i < gNav.segCount; i++)
        sGroup[i] = (u8)i;
    for (int i = 0; i < gNav.segCount; i++) {
        const NavSeg *s = &gNav.seg[i];
        int r = s->row;
        for (int side = -1; side <= 1; side += 2) {
            int c = side > 0 ? s->x1 + 1 : s->x0 - 1;
            if (c < 0 || c >= gLevel.w || r < 1)
                continue;
            if (!(Level_FlagsAt(c, r - 1) & (side > 0 ? COLL_F_SLOPE_R : COLL_F_SLOPE_L)))
                continue;
            int t = SegAtTile(c, r - 1);
            if (t == NAV_NONE)
                continue;
            int a = Nav_Group(i), b = Nav_Group(t);
            if (a != b)
                sGroup[a > b ? a : b] = (u8)(a < b ? a : b);
        }
    }
}

void Nav_Build(void)
{
    // (perf) the same map again (a door opening): its buffer is kept. A new block taken with the song in
    // memory lands among the song's and splits that room when the song goes (the "largest block" crashes)
    static u32 cap;
    u32 need = (u32)gLevel.w * gLevel.h;
    if (!sSegAt || need > cap) {
        free(sSegAt);
        sSegAt = malloc(need);
        cap = sSegAt ? need : 0;
    }
    gNav.segCount = gNav.edgeCount = 0;
    memset(sBlocked, 0, sizeof sBlocked);
    memset(sFails, 0, sizeof sFails);
    sBlockedN = 0;
    if (!sSegAt)
        return;
    BuildSegments();
    for (int i = 0; i < gNav.segCount; i++)
        BuildEdges(i);
    BuildGroups();
}

int Nav_Group(int seg)
{
    if (seg < 0 || seg >= gNav.segCount)
        return NAV_NONE;
    while (sGroup[seg] != seg)
        seg = sGroup[seg];
    return seg;
}

void Nav_Search(int from, s32 x)
{
    static bool done[NAV_MAX_SEGS];
    for (int i = 0; i < gNav.segCount; i++) {
        sCost[i] = NAV_INF;
        sFirst[i] = -1;
        done[i] = false;
    }
    if (from < 0 || from >= gNav.segCount)
        return;
    sCost[from] = 0;
    sEntryX[from] = (s16)x;
    // The open set (reached, not done) as a list (perf): picking the next segment used to scan every
    // segment each step, O(n^2) = up to 16k steps every re-plan (20 frames). Same pick as that scan: the lowest cost,
    // ties to the lowest index, so the paths (and tie-breaks) are unchanged.
    static u8 open[NAV_MAX_SEGS];
    int nOpen = 0;
    open[nOpen++] = (u8)from;
    while (nOpen) {
        int bi = 0;
        for (int k = 1; k < nOpen; k++) {
            int i = open[k], b = open[bi];
            if (sCost[i] < sCost[b] || (sCost[i] == sCost[b] && i < b))
                bi = k;
        }
        int u = open[bi];
        open[bi] = open[--nOpen];
        done[u] = true;
        const NavSeg *s = &gNav.seg[u];
        for (int e = s->firstEdge; e < s->firstEdge + s->edgeCount; e++) {
            const NavEdge *E = &gNav.edge[e];
            if (sBlocked[e] || done[E->to])
                continue;
            u32 walk = abs_s32(E->x - sEntryX[u]) / 2;          // px walked to the take-off
            u32 c = sCost[u] + walk + E->cost;
            if (c < sCost[E->to]) {
                if (sCost[E->to] == NAV_INF)
                    open[nOpen++] = E->to;                      // first reached: open
                sCost[E->to] = c > 0xFFFE ? 0xFFFE : (u16)c;
                sFirst[E->to] = u == from ? e : sFirst[u];
                sEntryX[E->to] = E->x;
            }
        }
    }
}

u16 Nav_Cost(int seg) { return seg >= 0 && seg < gNav.segCount ? sCost[seg] : NAV_INF; }
int Nav_FirstEdge(int seg) { return seg >= 0 && seg < gNav.segCount ? sFirst[seg] : -1; }

void Nav_Block(int edge, u16 frames)
{
    if (edge >= 0 && edge < gNav.edgeCount) {
        sBlockedN += (frames != 0) - (sBlocked[edge] != 0);
        sBlocked[edge] = frames;
    }
}

// (beta B70) An edge that fails again is blocked twice as long each time (up to x8): a flat 15 s block
// let auto-hunt walk back to the same broken take-off every 20 s for as long as it ran.
void Nav_Fail(int edge, u16 frames)
{
    if (edge < 0 || edge >= gNav.edgeCount)
        return;
    u8 n = sFails[edge] < FAIL_SHIFT_MAX ? sFails[edge] : FAIL_SHIFT_MAX;
    u32 f = (u32)frames << n;
    Nav_Block(edge, f > 0xFFFF ? 0xFFFF : (u16)f);
    if (sFails[edge] < 0xFF)
        sFails[edge]++;
}

void Nav_Tick(void)
{
    if (!sBlockedN)
        return;
    for (int i = 0; i < gNav.edgeCount; i++)
        if (sBlocked[i] && --sBlocked[i] == 0)
            sBlockedN--;
}
