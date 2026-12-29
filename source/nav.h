// Navigation graph for auto-hunt (built once per map from its collision).
//
// Nodes are floor SEGMENTS: runs of standable tiles on one tile row (a floor
// tile with no solid tile above it). Edges are the moves that take the player
// from one segment to another, all of them executed with the same PlayerInput
// a human would press:
//   FALL       walk off a ledge                    (hold left/right)
//   DROP       drop through a one-way platform     (Down + jump)
//   JUMP       jump up onto / across to a platform  (jump + hold toward it)
//   ROPE_UP    climb a rope to the floor on top     (Up)
//   ROPE_DOWN  climb down a rope hanging past a ledge (Down)
// Path search is Dijkstra over <= NAV_MAX_SEGS nodes (cheap enough to rerun a
// few times per second). Edges that fail at runtime can be blocked for a while.
#pragma once
#include <nds.h>

#define NAV_MAX_SEGS  128
#define NAV_MAX_EDGES 640
#define NAV_NONE      0xFF
#define NAV_INF       0xFFFF

enum NavEdgeType { NAV_FALL, NAV_DROP, NAV_JUMP, NAV_ROPE_UP, NAV_ROPE_DOWN };

typedef struct {
    u8 from, to, type;
    s8 dir;                 // FALL / JUMP: direction to hold (0 = straight up)
    s16 x;                  // take-off point (pixels): walk here, then act
    u16 cost;
} NavEdge;

typedef struct {
    u16 row;                // tile row of the floor (feet y = row * 8)
    u16 x0, x1;             // tile columns, inclusive
    u16 firstEdge;
    u8 edgeCount;
} NavSeg;

typedef struct {
    NavSeg seg[NAV_MAX_SEGS];
    NavEdge edge[NAV_MAX_EDGES];
    u16 segCount, edgeCount;
} NavGraph;

extern NavGraph gNav;

void Nav_Build(void);                       // after Level_Load (uses gLevel)
// Segment a body standing / falling at (x, feetY) is on or will land on; NAV_NONE if none.
int Nav_SegBelow(s32 x, s32 feetY);
// A grounded body's floor: under its centre, else under either support point (its centre can hang over a ledge).
int Nav_SegStanding(s32 x, s32 feetY);
// Fliers: the segment under (x, feetY), else the nearest one under a column up to maxDx
// px either side (a flier over a gap). *standX (optional) = the column that found it.
int Nav_SegNear(s32 x, s32 feetY, s32 maxDx, s32 *standX);
// Shortest paths from segment `from`, entering at pixel x. Afterwards Nav_Cost(s) is the cost
// to reach s (NAV_INF = unreachable) and Nav_FirstEdge(s) the edge to take first.
void Nav_Search(int from, s32 x);
u16 Nav_Cost(int seg);
int Nav_Group(int seg);                     // the walkable floor (segments joined by slopes) seg is part of
int Nav_FirstEdge(int seg);                 // -1 = already there / unreachable
void Nav_Block(int edge, u16 frames);       // stop using an edge that keeps failing
void Nav_Fail(int edge, u16 frames);        // an edge failed: block it for frames, doubled per earlier failure (x8 max)
void Nav_Tick(void);                        // once per frame: block timers
