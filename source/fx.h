// Skill effect sprites (tools/make_fx.py): one-shot animations in the world
// (hit bursts, claws, explosions, auras) plus status icons over mobs.
// All frames are resident in main sprite VRAM (~13 KB), one shared palette.
#pragma once
#include <nds.h>
#include "gen/assets.h"

void Fx_Init(void);                 // load fx/fx.bin into VRAM (once)
void Fx_Clear(void);                // map change
// Play effect `fx` once, centred on world (x, y). flip = mirror (faces left).
void Fx_Spawn(u8 fx, s32 x, s32 y, bool flip);
void Fx_Update(void);
void Fx_Draw(void);                 // one-shots, then status icons over mobs
// Draw one frame of an effect sprite centred on world (cx, cy) with a given OAM id.
void Fx_DrawAt(int oamId, u8 fx, u8 frame, s32 cx, s32 cy, bool flip);
u16 *Fx_Frame(u8 fx, u8 frame);
void Fx_DropAt(int oamId);      // (gfx.c Gfx_LineBudget) the effect an OAM id shows is over

// the chomp: a pair of jaws
// (FX_BITE, the lower one the upper flipped both ways) appears open over monster `mob` (or at x, y if mob < 0),
// snaps shut FX_CHOMP_SNAP frames later with a little overshoot, grinds, and fades (~0.35 s). It follows the monster
// while it lives. The caller lands the blow when the jaws meet (skill.c BiteSnap). delay: frames before it shows
// (a crit's second chomp). Paused with the world in hitstop, so the jaws hold shut through the stop.
#define FX_CHOMP_SNAP 6
void Fx_Chomp(int mob, s32 x, s32 y, u8 delay);
void Fx_ChompLetGo(int mob);        // the jaws shut on `mob` skip the rest of their grind and fade (a crit's second)

// (the rest of the bite family) the chomp's kinds:
// the jaw (make_fx.py bite_family) and its timing. skill.c's bite queue lands each blow on its kind's snap.
enum ChompKind {
    CHOMP_BITE,         // the Mob's Bite: white 32x16 jaws, snap on 6, a grind (~0.35 s)
    CHOMP_SMALL,        // a nip: 16x8 jaws, snap on 3, 9 frames (Frenzy, the pets, the dog)
    CHOMP_QUICK,        // the 32x16 jaws at the nip's pace (Beast Cleave's pack, Fanged Rupture, Stolen Fang)
    CHOMP_SHADOW,       // Sneak Bite: dark purple jaws held wide, shut in one frame (snap on 4)
    CHOMP_FERAL,        // Ferocious Bite: 64x32 green jaws, a slow wide gape, snap on 8, a long grind
    CHOMP_KIND_COUNT
};
// dx: the jaws sit this far from the monster's middle (Sneak Bite bites from its far side)
void Fx_ChompKind(int mob, s32 x, s32 y, u8 delay, u8 kind, s8 dx);
u8 Fx_ChompSnap(u8 kind);           // the frame a kind's jaws meet
void Fx_FangFly(s32 x, s32 y);      // Stolen Fang: a tooth glinting from (x, y) back to the hero (~0.25 s)
