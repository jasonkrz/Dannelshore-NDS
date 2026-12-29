// Game feel (after studying MapleStory DS): hitstop, screen shake and squash & stretch.
//  - Hitstop: the world simulation pauses for a few frames on impact (effects and UI keep running),
//    so hits land with weight. Key presses during a stop are kept for the next simulated frame.
//  - Shake: a decaying offset added to the world layers and world sprites (never the HUD).
//  - Squash & stretch: sprites drawn through an OAM affine matrix (double-size), scaled about
//    their feet. Each user owns one matrix id (FEEL_AFFINE_*).
#pragma once
#include <nds.h>

enum { SHAKE_FULL, SHAKE_LOW, SHAKE_OFF };   // Save & Options "Shake" (save.h SAVEOPT2_SHAKE_*)
extern u8 gShakeMode;
extern s32 gShakeX, gShakeY;            // added by Gfx_ToScreen and Camera_Apply

void Feel_Hitstop(u8 frames);           // the longest request wins
// until set back to 0, hitstop requests are taken as made `frames` frames ago (the map ultimate's hits
// spread over the frozen frames after its cast ask for the freeze the cast frame would have)
void Feel_HitstopAge(u8 frames);
bool Feel_Frozen(void);                 // world sim paused this frame
void Feel_Shake(u8 strength, u8 frames);    // strength px at the start, eases out
void Feel_Tick(void);                   // once per frame, before the simulation
// (perf) a heavy piece of work already ran this frame (the autosave's snapshot, an area effect's load):
// the bottom screen's periodic refresh waits a frame rather than make this one late. Feel_Tick clears it.
extern bool gFrameHeavy;

// Affine matrix ids (32 per screen). Mobs use FEEL_AFFINE_MOB + their sprite's index (0..MOB_OAMS-1).
#define FEEL_AFFINE_MOB     0           // .. 17
#define FEEL_AFFINE_PLAYER  20
#define FEEL_AFFINE_MOUNT   21          // the ridden creature's lean / tilt (mount.c)

// Squash shape: scale (8.8, 256 = 1.0) for an effect `t` (0..256) of the way through.
typedef enum { SQ_NONE, SQ_HIT, SQ_WINDUP, SQ_LAUNCH, SQ_LAND } SquashKind;
// Scale for a squash of `kind` with `left` of `total` ticks to go.
void Feel_SquashScale(SquashKind kind, u8 left, u8 total, s32 *sx, s32 *sy);
// Draw a 16-colour or 256-colour sprite with a scale anchored at its bottom-centre (the feet).
// x, y = screen top-left as the unscaled sprite would be drawn. Hidden sprites never use affine.
void Feel_OamScaled(int oamId, int affineId, s32 x, s32 y, int prio, int pal, SpriteSize size,
                    SpriteColorFormat fmt, const void *gfx, u8 w, u8 h, bool flip, bool hide,
                    s32 sx, s32 sy);
// scaled as above and leaning by deg8 (1/8 degree, + = clockwise on screen) about its feet
void Feel_OamLeaning(int oamId, int affineId, s32 x, s32 y, int prio, int pal, SpriteSize size, SpriteColorFormat fmt,
                     const void *gfx, u8 w, u8 h, bool flip, bool hide, s32 sx, s32 sy, s32 deg8);
// tilted by deg8 (1/8 degree, + = clockwise on screen) about its centre, double-size (mount.c)
void Feel_OamRotated(int oamId, int affineId, s32 x, s32 y, int prio, int pal, SpriteSize size,
                     SpriteColorFormat fmt, const void *gfx, u8 w, u8 h, bool flip, bool hide, s32 deg8);
