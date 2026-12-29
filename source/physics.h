// Shared platformer body for the player and mobs.
// Position is the FEET (bottom-centre), matching the sprite origin anchors.
#pragma once
#include "fixed.h"

#define GRAVITY      FX(0.30)
#define MAX_FALL     FX(6)

typedef struct {
    fx x, y;
    fx vx, vy;
    u8 halfW, h;         // collision box: [x-halfW, x+halfW) x [y-h, y)
    bool grounded;
    s16 dropRowY;        // one-way row being dropped through (-1 = none)
    s8 rampDy;           // drawn feet - physics feet (px): on a ramp the feet stand on the art's 45-degree line,
                         // while collision stays on the tile tops (Body_Step; 0 off ramps). Zero it when you
                         // move a body by hand (warps, ropes): Body_Step sets it again.
} Body;

// Where the feet are drawn (px): on the ramp's line, not the tile step under it. Sprites, the camera, bars and
// numbers use this; collision and AI keep FX_INT(b->y).
s32 Ramp_DrawY(s32 x, s32 feet);    // the drawn ground under x for something standing at feet (RampDraw's line)
static inline s32 Body_DrawFeet(const Body *b) { return FX_INT(b->y) + b->rampDy; }

// Walking AI (mobs): may a grounded body with its feet at `feet` walk on at column `ahead` (its leading edge) in
// direction dir, up or down a ramp, where a plain step would be a wall or a ledge?
bool Body_RampAhead(s32 ahead, s32 feet, s32 dir, bool up);

// Integrates velocity with gravity and resolves against level tiles.
// One-way platforms only stop downward motion when the feet cross the
// tile's top edge this frame (so you can jump up through them).
void Body_Step(Body *b, bool applyGravity);

// Begin dropping through the one-way platform under the feet (if any).
bool Body_TryDrop(Body *b);

// Is there floor directly under a pixel position (feet)?
bool Body_FloorAt(s32 px, s32 feetY);
