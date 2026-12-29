#include "physics.h"
#include "level.h"
#include "gadget.h"
#include "player.h"

bool Body_FloorAt(s32 px, s32 feetY)
{
    return Level_IsFloor(Level_CollAt(px, feetY));
}

static bool SolidColumn(s32 px, s32 top, s32 bottom)
{
    for (s32 y = top; y < bottom; y += TILE_SIZE)
        if (Level_CollAt(px, y) == COLL_SOLID)
            return true;
    return Level_CollAt(px, bottom - 1) == COLL_SOLID;
}

// Slopes (bugs lane): a '/' or '\' cell is solid like ground, and the art draws a 45-degree ramp
// over the cells (kit_art.py surface_profile). Walking into one uphill while on the ground steps up onto it,
// a tile at a time, instead of stopping against it: the hero used to stand at the foot of every ramp until he
// jumped (report, 461 Milepost Rise). Only when the body fits one tile up; nothing else changes.
static bool SlopeUp(Body *b, fx *nx, s32 edge, u8 flag, s32 dir)
{
    s32 feet = FX_INT(b->y);
    if (!b->grounded || (feet & (TILE_SIZE - 1)) || Level_CollAt(edge, feet - 1) != COLL_SOLID ||
        !(Level_FlagsAt(edge >> TILE_SHIFT, (feet - 1) >> TILE_SHIFT) & flag))
        return false;
    s32 nf = feet - TILE_SIZE;                      // the slope cell's top
    // one pixel further in, so the feet (StepY's support span is a pixel narrower than this blocking edge) are over
    // the slope cell and it lands there this frame, instead of a frame in the air (jump pose) every step
    s32 x = FX_INT(*nx) + dir;
    if (SolidColumn(x - b->halfW, nf - b->h, nf) || SolidColumn(x + b->halfW - 1, nf - b->h, nf))
        return false;
    *nx = FX_FROM(x);
    b->y = FX_FROM(nf);
    return true;
}

// (beta B68) A knee-high step (one plain solid tile, open above it) is walked up the same way: a stone step
// in Rootworn Cellars 1F stopped the hero dead until a jump.
// everyone's, not only the hero's: a monster chasing him stood in front of every one of them.
static bool StepUp(Body *b, fx *nx, s32 edge, s32 dir)
{
    s32 feet = FX_INT(b->y);
    if (!b->grounded || (feet & (TILE_SIZE - 1)) || Level_CollAt(edge, feet - 1) != COLL_SOLID ||
        Level_CollAt(edge, feet - 1 - TILE_SIZE) == COLL_SOLID)
        return false;
    s32 nf = feet - TILE_SIZE;
    s32 x = FX_INT(*nx) + dir;
    if (SolidColumn(x - b->halfW, nf - b->h, nf) || SolidColumn(x + b->halfW - 1, nf - b->h, nf))
        return false;
    *nx = FX_FROM(x);
    b->y = FX_FROM(nf);
    return true;
}

// Turning round half way down a ramp: the feet follow the middle of the body downhill, so a wide monster's
// back is inside the ramp, and facing uphill again that was a wall for good. With its front already in there, it climbs by
// its middle, as long as the ground from there to its front is this ramp (tried over every map: C:/tmp/lead/slope.py).
static bool ClimbOut(Body *b, fx *nx, s32 edge, u8 flag, s32 dir)
{
    s32 feet = FX_INT(b->y), top = feet - b->h, x0 = FX_INT(b->x);
    if (!b->grounded || (feet & (TILE_SIZE - 1)) || !SolidColumn(dir > 0 ? x0 + b->halfW - 1 : x0 - b->halfW, top, feet))
        return false;
    s32 t = feet >> TILE_SHIFT;
    for (s32 c = x0 >> TILE_SHIFT, end = edge >> TILE_SHIFT; c != end;) {
        c += dir;
        s32 px = c << TILE_SHIFT;
        bool wall = Level_CollAt(px, (t - 1) << TILE_SHIFT) == COLL_SOLID;
        if (!wall && Level_IsFloor(Level_CollAt(px, t << TILE_SHIFT)))
            continue;
        if (!wall || Level_CollAt(px, (t - 2) << TILE_SHIFT) == COLL_SOLID || !(Level_FlagsAt(c, t - 1) & flag))
            return false;
        t--;
    }
    s32 x = FX_INT(*nx);
    if (Level_CollAt(x, feet - 1) != COLL_SOLID)
        return true;
    if (SolidColumn(x, top - TILE_SIZE, feet - TILE_SIZE))
        return false;
    b->y = FX_FROM(feet - TILE_SIZE);
    return true;
}

static void StepX(Body *b)
{
    if (b->vx == 0)
        return;
    fx nx = b->x + b->vx;
    s32 feet = FX_INT(b->y);
    s32 top = feet - b->h;
    if (b->vx > 0) {
        s32 edge = FX_INT(nx) + b->halfW - 1;
        if (SolidColumn(edge, top, feet) && !SlopeUp(b, &nx, edge, COLL_F_SLOPE_R, 1) && !StepUp(b, &nx, edge, 1) &&
            !ClimbOut(b, &nx, edge, COLL_F_SLOPE_R, 1)) {
            nx = FX_FROM((edge & ~(TILE_SIZE - 1)) - b->halfW);
            b->vx = 0;
        }
    } else {
        s32 edge = FX_INT(nx) - b->halfW;
        if (SolidColumn(edge, top, feet) && !SlopeUp(b, &nx, edge, COLL_F_SLOPE_L, -1) && !StepUp(b, &nx, edge, -1) &&
            !ClimbOut(b, &nx, edge, COLL_F_SLOPE_L, -1)) {
            nx = FX_FROM((edge | (TILE_SIZE - 1)) + 1 + b->halfW);
            b->vx = 0;
        }
    }
    b->x = nx;
}

static bool LandsOn(const Body *b, s32 px, s32 rowY)
{
    u8 c = Level_CollAt(px, rowY);
    if (c == COLL_SOLID)
        return true;
    return c == COLL_ONEWAY && rowY != b->dropRowY;
}

static void StepY(Body *b)
{
    s32 left = FX_INT(b->x) - b->halfW + 1;
    s32 right = FX_INT(b->x) + b->halfW - 2;
    s32 oldFeet = FX_INT(b->y);
    fx ny = b->y + b->vy;
    s32 newFeet = FX_INT(ny);

    b->grounded = false;
    if (b->vy >= 0) {
        // Check each tile-top boundary crossed between old and new feet.
        s32 row = (oldFeet + TILE_SIZE - 1) & ~(TILE_SIZE - 1);
        for (; row <= newFeet; row += TILE_SIZE) {
            if (LandsOn(b, left, row) || LandsOn(b, right, row)) {
                ny = FX_FROM(row);
                b->vy = 0;
                b->grounded = true;
                break;
            }
        }
        s32 top;                            // moving platforms (gadget.c): one-way floors too
        if (Gadget_FloorBetween(left, right, oldFeet, FX_INT(ny), b->dropRowY, &top)) {
            ny = FX_FROM(top);
            b->vy = 0;
            b->grounded = true;
        }
    } else {
        s32 head = newFeet - b->h;
        if (Level_CollAt(left, head) == COLL_SOLID || Level_CollAt(right, head) == COLL_SOLID) {
            ny = FX_FROM(((head | (TILE_SIZE - 1)) + 1) + b->h);
            b->vy = 0;
        }
    }
    b->y = ny;

    // Finished dropping once the feet are clearly below the skipped row.
    if (b->dropRowY >= 0 && FX_INT(b->y) > b->dropRowY + TILE_SIZE)
        b->dropRowY = -1;
}

// ---- the drawn ramp (engine lane). The art (kit_art.py surface_profile) draws a slope as one
// 45-degree line through the top centres of the slope cells, running on into the half cells next to them, while
// collision climbs it a whole tile at a time: the feet floated up to 8 px over the line mid-step. Collision stays
// on the tiles (nothing about walls, landing or AI changes); the body is drawn rampDy px lower or higher so its
// feet stand on the line, pixel by pixel.

static inline bool SolidCell(s32 tx, s32 ty)
{
    return Level_CollAt(tx << TILE_SHIFT, ty << TILE_SHIFT) == COLL_SOLID;
}

// a ground cell with open air above it (the art's "top" cells)
static inline bool TopCell(s32 tx, s32 ty)
{
    return SolidCell(tx, ty) && !SolidCell(tx, ty - 1);
}

static inline bool SlopeCell(s32 tx, s32 ty)
{
    return (Level_FlagsAt(tx, ty) & (COLL_F_SLOPE_R | COLL_F_SLOPE_L)) && SolidCell(tx, ty);
}

// |k + 0.5 - 4| for pixel column k of a cell, rounded half to even like the art's numpy round: the art's slope is
// a 2 px stair, and the feet sit on exactly those pixels
static const u8 kRampOff[TILE_SIZE] = { 4, 2, 2, 0, 0, 2, 2, 4 };

// The drawn ground line (px) under pixel column px, whose top cell is at row ty; -1 if that half cell is not on a
// ramp (plain ground: its tile top). The line joins two neighbouring top cell centres one row apart when either
// cell is a slope (kit_art.py surface_profile: top_near, then the slope test).
static s32 RampLine(s32 px, s32 ty)
{
    s32 tx = px >> TILE_SHIFT, k = px & (TILE_SIZE - 1);
    s32 nx = tx + (k < TILE_SIZE / 2 ? -1 : 1);
    for (s32 yy = ty - 1; yy <= ty + 1; yy++)
        if (TopCell(nx, yy)) {
            if (yy != ty && (SlopeCell(tx, ty) || SlopeCell(nx, yy)))
                return (ty << TILE_SHIFT) + (yy - ty) * kRampOff[k];
            return -1;
        }
    return -1;
}

s32 Ramp_DrawY(s32 x, s32 feet)
{
    if (feet & (TILE_SIZE - 1))
        return feet;
    s32 tx = x >> TILE_SHIFT, r = feet >> TILE_SHIFT;
    for (s32 ty = r - 1; ty <= r + 3; ty++)
        if (Level_IsFloor(Level_CollAt(x, ty << TILE_SHIFT))) {
            s32 line = SolidCell(tx, ty) && !SolidCell(tx, ty - 1) ? RampLine(x, ty) : -1;
            return line >= 0 ? line : feet;
        }
    return feet;
}

#define RAMP_EASE_AIR 2     // px a frame the drawn offset fades once the feet leave the ramp (a jump, a knockback)

// Where the body is drawn: a grounded body over a ramp has its feet on the line under its centre. The tiles put
// the feet on the highest cell under the body's width, so the centre's own top cell is that row or a few below
// (a wide monster).
static void RampDraw(Body *b)
{
    s32 target = 0;
    s32 feet = FX_INT(b->y);
    s32 cx = FX_INT(b->x);
    // standing on the map's tiles (not a moving platform that happens to stop on a tile line over a ramp)
    if (b->grounded && !(feet & (TILE_SIZE - 1)) &&
        (Level_IsFloor(Level_CollAt(cx, feet)) || Level_IsFloor(Level_CollAt(cx - b->halfW + 1, feet)) ||
         Level_IsFloor(Level_CollAt(cx + b->halfW - 2, feet)))) {
        s32 tx = cx >> TILE_SHIFT, r = feet >> TILE_SHIFT;
        for (s32 ty = r - 1; ty <= r + 3; ty++)
            if (Level_IsFloor(Level_CollAt(cx, ty << TILE_SHIFT))) {   // the first floor under the centre: a
                if (SolidCell(tx, ty) && !SolidCell(tx, ty - 1)) {      // one-way ledge over a ramp keeps 0
                    s32 line = RampLine(cx, ty);
                    if (line >= 0)
                        target = clamp_s32(line - feet, -TILE_SIZE, 4 * TILE_SIZE);
                }
                break;
            }
        b->rampDy = (s8)target;                         // the line is continuous: follow it exactly
        return;
    }
    if (b->rampDy > RAMP_EASE_AIR)       b->rampDy -= RAMP_EASE_AIR;
    else if (b->rampDy < -RAMP_EASE_AIR) b->rampDy += RAMP_EASE_AIR;
    else                                 b->rampDy = 0;
}

bool Body_RampAhead(s32 ahead, s32 feet, s32 dir, bool up)
{
    if (feet & (TILE_SIZE - 1))
        return false;
    s32 tx = ahead >> TILE_SHIFT, r = feet >> TILE_SHIFT;
    if (up)                         // the cell in front is a slope rising this way, with room above it
        return SlopeCell(tx, r - 1) && (Level_FlagsAt(tx, r - 1) & (dir > 0 ? COLL_F_SLOPE_R : COLL_F_SLOPE_L)) &&
               !SolidCell(tx, r - 2);
    // down: the first ground below (a wide body's front can be rows down a long ramp) is a slope falling this way,
    // or the flat foot of one (the cell behind it, a row up, is that slope)
    u8 down = dir > 0 ? COLL_F_SLOPE_L : COLL_F_SLOPE_R;
    for (s32 ty = r + 1; ty <= r + 4; ty++)
        if (SolidCell(tx, ty))
            return !SolidCell(tx, ty - 1) &&
                   ((SlopeCell(tx, ty) && (Level_FlagsAt(tx, ty) & down)) ||
                    (SlopeCell(tx - dir, ty - 1) && (Level_FlagsAt(tx - dir, ty - 1) & down)));
    return false;
}

void Body_Step(Body *b, bool applyGravity)
{
    if (applyGravity) {
        b->vy += GRAVITY;
        if (b->vy > MAX_FALL)
            b->vy = MAX_FALL;
    }
    StepX(b);
    // ... and walking down a ramp, the feet follow it a tile at a time instead of dropping off each step (a frame or
    // two of the jump pose per tile): no floor under the middle of the body, a slope cell right under that, or the
    // flat foot of the ramp with the last slope cell just behind (the hero used to drop the last 8 px over ~7
    // frames there)
    s32 cx = FX_INT(b->x), feet = FX_INT(b->y);
    if (b->grounded && b->vx != 0 && !(feet & (TILE_SIZE - 1)) && !Level_IsFloor(Level_CollAt(cx, feet)) &&
        Level_CollAt(cx, feet + TILE_SIZE) == COLL_SOLID) {
        // (downhill only: '\' rises to the left, so it goes down walking right; going up, the middle of the body
        // trails the step it just took and must not be pulled back onto it)
        u8 down = b->vx > 0 ? COLL_F_SLOPE_L : COLL_F_SLOPE_R;
        s32 tx = cx >> TILE_SHIFT, r = feet >> TILE_SHIFT, back = tx - (b->vx > 0 ? 1 : -1);
        if ((Level_FlagsAt(tx, r + 1) & down) || (SlopeCell(back, r) && (Level_FlagsAt(back, r) & down)))
            b->y += FX_FROM(TILE_SIZE);
    }
    StepY(b);
    RampDraw(b);
}

bool Body_TryDrop(Body *b)
{
    s32 feet = FX_INT(b->y);
    s32 x = FX_INT(b->x);
    // Only one-way floors can be dropped through, and only if there is
    // somewhere to land (never drop through the bottom of the map).
    s32 plat = Gadget_PlatformUnder(x - b->halfW + 1, x + b->halfW - 2, feet);
    if (plat >= 0) {                        // a moving platform: drop off it
        b->dropRowY = (s16)plat;
        b->grounded = false;
        b->vy = FX(0.75);
        return true;
    }
    if (Level_CollAt(x, feet) != COLL_ONEWAY || feet + TILE_SIZE >= gLevel.pixelH)
        return false;
    b->dropRowY = (s16)(feet & ~(TILE_SIZE - 1));
    b->grounded = false;
    b->vy = FX(0.75);
    return true;
}
