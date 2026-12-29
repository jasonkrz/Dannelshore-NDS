#include "feel.h"
#include "fixed.h"

s32 gShakeX, gShakeY;
u8 gShakeMode = SHAKE_FULL;

static u8 sStop;                        // hitstop frames left
static u8 sStopAge;                     // Feel_HitstopAge: requests count from this many frames ago
static bool sFrozen;                    // this frame is a hitstop frame
static u8 sShakeLeft, sShakeTotal, sShakeStr;

void Feel_HitstopAge(u8 frames) { sStopAge = frames; }

void Feel_Hitstop(u8 frames)
{
    frames = frames > sStopAge ? (u8)(frames - sStopAge) : 0;
    if (frames > sStop)
        sStop = frames;
}

bool Feel_Frozen(void) { return sFrozen; }

void Feel_Shake(u8 strength, u8 frames)
{
    if (gShakeMode == SHAKE_OFF)                // Save & Options "Shake": Off, or Low = half
        return;
    if (gShakeMode == SHAKE_LOW)
        strength = (u8)(strength > 1 ? strength / 2 : 1);
    // a stronger shake replaces a weaker one; a weaker one never cuts a strong one short
    s32 now = sShakeTotal ? sShakeStr * sShakeLeft / sShakeTotal : 0;
    if (strength < now)
        return;
    sShakeStr = strength;
    sShakeLeft = sShakeTotal = frames ? frames : 1;
}

bool gFrameHeavy;

void Feel_Tick(void)
{
    gFrameHeavy = false;
    sFrozen = sStop > 0;
    if (sStop)
        sStop--;
    if (sShakeLeft) {
        s32 a = sShakeStr * sShakeLeft / sShakeTotal;   // linear ease-out
        // alternate sides each frame (a buzz, not a drift); the y kick is half as strong
        gShakeX = (sShakeLeft & 1) ? a : -a;
        gShakeY = (sShakeLeft & 2) ? a / 2 : -(a / 2);
        sShakeLeft--;
    } else {
        gShakeX = gShakeY = 0;
    }
}

void Feel_SquashScale(SquashKind kind, u8 left, u8 total, s32 *sx, s32 *sy)
{
    *sx = *sy = 256;
    if (!total || !left)
        return;
    s32 t = left * 256 / total;                 // 256 at the start, 0 at the end
    switch (kind) {
    case SQ_HIT:                                // flattened by the blow, springs back
        *sx = 256 + t * 70 / 256;
        *sy = 256 - t * 60 / 256;
        break;
    case SQ_WINDUP: {                           // gathers itself: crouches lower and lower
        s32 g = 256 - t;                        // grows over the wind-up
        *sx = 256 + g * 50 / 256;
        *sy = 256 - g * 45 / 256;
        break;
    }
    case SQ_LAUNCH:                             // stretched upward as it leaves the ground
        *sx = 256 - t * 50 / 256;
        *sy = 256 + t * 70 / 256;
        break;
    case SQ_LAND:                               // lands heavily
        *sx = 256 + t * 80 / 256;
        *sy = 256 - t * 70 / 256;
        break;
    default:
        break;
    }
}

void Feel_OamLeaning(int oamId, int affineId, s32 x, s32 y, int prio, int pal, SpriteSize size, SpriteColorFormat fmt,
                     const void *gfx, u8 w, u8 h, bool flip, bool hide, s32 sx, s32 sy, s32 deg8)
{
    if (hide || !deg8) {
        Feel_OamScaled(oamId, affineId, x, y, prio, pal, size, fmt, gfx, w, h, flip, hide, sx, sy);
        return;
    }
    s32 a = deg8 * 32768 / (360 * 8), ix = (1 << 16) / sx, iy = (1 << 16) / sy;
    oamRotateScale(&oamMain, affineId, flip ? -a : a, flip ? -ix : ix, iy);
    s32 dy = (s32)h * (256 - sy) / 512, dx = ((s32)h * sy / 512 * deg8 * 143) >> 16;      // (143 / 65536: 1/8 degree in radians)
    oamSet(&oamMain, oamId, x - w / 2 + dx, y - h / 2 + dy, prio, pal, size, fmt, gfx, affineId, true, false, false, false, false);
}

// A sprite tilted by deg8 (1/8 degree, + = clockwise on screen) about its centre (a mount leaning into a
// gallop, nose up on a jump, rearing when hit). Double-size, so the corners aren't clipped.
void Feel_OamRotated(int oamId, int affineId, s32 x, s32 y, int prio, int pal, SpriteSize size,
                     SpriteColorFormat fmt, const void *gfx, u8 w, u8 h, bool flip, bool hide, s32 deg8)
{
    if (hide || deg8 == 0) {
        oamSet(&oamMain, oamId, x, y, prio, pal, size, fmt, gfx, -1, false, hide, flip, false, false);
        return;
    }
    // libnds: angle in 1/32768 of a turn; a negative x scale mirrors (affine sprites ignore hflip), which also
    // mirrors the turn, so a flipped sprite turns the other way to keep "+" clockwise on screen
    s32 a = deg8 * 32768 / (360 * 8);
    oamRotateScale(&oamMain, affineId, flip ? -a : a, flip ? -(1 << 8) : (1 << 8), 1 << 8);
    oamSet(&oamMain, oamId, x - w / 2, y - h / 2, prio, pal, size, fmt, gfx, affineId, true,
           false, false, false, false);
}

void Feel_OamScaled(int oamId, int affineId, s32 x, s32 y, int prio, int pal, SpriteSize size,
                    SpriteColorFormat fmt, const void *gfx, u8 w, u8 h, bool flip, bool hide,
                    s32 sx, s32 sy)
{
    if (hide || (sx == 256 && sy == 256)) {     // plain sprite (libnds asserts on hidden affine)
        oamSet(&oamMain, oamId, x, y, prio, pal, size, fmt, gfx, -1, false, hide, flip, false, false);
        return;
    }
    // Hardware takes the inverse scale (8.8); a negative x scale mirrors (affine sprites ignore hflip).
    s32 ix = (1 << 16) / sx, iy = (1 << 16) / sy;
    oamRotateScale(&oamMain, affineId, 0, flip ? -ix : ix, iy);
    // Double-size: the sprite is drawn in a 2w x 2h box centred on the original one. Scaling is
    // about the centre, so move it down by the height lost to keep the feet on the ground.
    s32 dy = (s32)h * (256 - sy) / 512;
    oamSet(&oamMain, oamId, x - w / 2, y - h / 2 + dy, prio, pal, size, fmt, gfx, affineId, true,
           false, false, false, false);
}
