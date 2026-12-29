#include "follower.h"
#include <stdlib.h>

#include "fixed.h"
#include "fx.h"
#include "gfx.h"
#include "level.h"
#include "mob.h"
#include "npc.h"
#include "pet.h"
#include "physics.h"
#include "player.h"
#include "quest.h"
#include "scene.h"
#include "vision.h"

#define BEHIND     26       // px behind the hero it walks to
// it used to walk whenever it was more
// than CLOSE px off its spot and stand the moment it was within it: behind a walking hero the gap hovers right
// there, so it flipped walk / stand every few frames and each flip restarted the walk cycle. Now it starts walking
// only once it's WALK_START behind and stops only within WALK_STOP (a wide gap between the two), moves in
// sub-pixels at a speed that eases with the distance, and keeps its walk pose through a pause of up to STILL_HOLD
// frames.
#define WALK_START 14       // px off its spot before it starts walking
#define WALK_STOP  2        // ... and how close it gets before it stops
#define CLOSE_X    16       // ... or, beside a standing hero, when it's closer than this (it stood behind them)
#define STILL_HOLD 8        // frames standing still before the stand pose replaces the walk cycle
// the walk cycle played on a clock whatever his speed: at a
// catch-up jog (up to 3.5 px a frame) he glided on one stride for 10 frames, and through a pause his legs kept
// stepping in place. Now each step of the cycle comes after the distance the hero covers in that step's delay
// (WALK_REF = player.c WALK_SPEED, whose walk1 has the same delays), so his feet keep pace with the ground and
// stopped, he holds the stride he's in.
#define WALK_REF   346      // 1/256 px a frame: the hero's walk (1.35 px)
// it was moved by hand along one pixel row: it couldn't walk up or down a ramp (on a hill it stood at
// the foot while the hero climbed, then popped over in a puff, and hung in the air where the ground fell away).
// Now it has a body like a monster's (physics.c): walking sets its speed, Body_Step carries it up and down ramps,
// and it is drawn on the ramp's line.
#define HALF_W     6        // its body: narrow, so it stands close to ledges like the hero
#define BODY_H     24
#define FAR_X      200      // further than this (same floor): pop over
#define FLOOR_DY   16       // the hero's feet this far off its floor: another floor, pop over
#define POP_WAIT   40       // frames the hero must stand on the new floor first (not mid-hop)

static struct {
    bool on;
    MobId sp;
    Body body;              // feet: body.x, body.y (fx)
    s32 x, y;               // feet (px, FX_INT of the body's)
    s8 dir;
    u8 anim, step, tick;
    u32 stride;             // walk cycle: 1/256 px covered in its current step
    bool walking;           // between WALK_START and WALK_STOP
    u8 still;               // frames it hasn't moved
    u8 settle;              // frames the hero has been grounded on another floor
} F;

bool Follower_On(void) { return F.on; }
MobId Follower_Species(void) { return F.on ? F.sp : MOB_NONE; }
static MobId sForced = MOB_NONE;    // a scene's companion (Follower_Force)
static u8 sLeaving;                 // frames left walking away (Follower_Leave)
#define LEAVE_FRAMES 110

static bool sArrive;                // placed a little way off, to walk up (Follower_Arrive)
static s32 sRest = BEHIND;          // px from the hero it stands at (an arrival: clear of the NPCs there)
void Follower_Force(MobId sp) { sForced = sp; }
void Follower_Arrive(MobId sp)
{
    sForced = sp;
    sArrive = !F.on || F.sp != sp;  // (already at your side: it stays there)
}
void Follower_Leave(void)
{
    if (F.on)
        sLeaving = LEAVE_FRAMES;
}

static void Hide(void) { Gfx_Hide(OAM_PET); }

void Follower_OnMapChange(void)
{
    F.on = false;           // placed again next to the hero once the map is up
    Hide();
    // it was only loaded
    // once the hero landed, after Folk_OnMapChange: in a city during a festival (Frostfall dresses the townsfolk in
    // three looks) the strollers took the last sprite palettes and he never came ("no room for species ...
    // emberfoot_companion"). His species now loads here, before the townsfolk (main.c's order), like the mount's.
    MobId want = sForced != MOB_NONE ? sForced : gLevel.info ? Quest_Follower() : MOB_NONE;
    if (want != MOB_NONE)
        Mobs_LoadArt(want);
}

static void SetAnim(u8 a)
{
    if (F.anim != a) {
        F.anim = a;
        F.step = F.tick = 0;
        F.stride = 0;
    }
}

static bool Gesturing(void) { return F.anim == ANIM_HIT || F.anim == ANIM_DIE || F.anim == ANIM_ATTACK; }   // (a companion is never hit)

int Follower_Gesture(int g)
{
    const MobGfx *m = F.on ? Gfx_Mob(F.sp) : NULL;
    u8 a = g ? ANIM_DIE : ANIM_HIT;
    if (!m || !m->hdr.anims[a].count || m->hdr.anims[a].first == m->hdr.anims[ANIM_STAND].first)
        return 0;                                           // (no gestures of its own: those slots hold the stand)
    AnimRange r = m->hdr.anims[a];
    int wait = 0, at = 0, best = 0;
    for (int k = 0; k < r.count; k++) {                     // the longest step is the pose
        if (m->delay[r.first + k] > best) {
            best = m->delay[r.first + k];
            wait = at;
        }
        at += m->delay[r.first + k];
    }
    F.anim = 0xFF;                                          // (from its start, if it was in one)
    SetAnim(a);
    return wait + 14;
}

// his helmet slips now and then while he stands (npc.c SlipTick has the one in the towns)
#define SLIP_MIN  (25 * 60)
#define SLIP_MORE (65 * 60)
static u16 sSlipIn;                 // frames stood until the next one; 0: not drawn yet
static void SlipTick(void)
{
    const MobGfx *m = Gfx_Mob(F.sp);
    if (!m || !m->hdr.anims[ANIM_ATTACK].count)
        return;
    if (Npc_Talking() || Scene_Active() || Vision_Active() || sLeaving) {
        if (F.anim == ANIM_ATTACK)
            SetAnim(ANIM_STAND);
        return;
    }
    if (F.still < 255 || F.anim != ANIM_STAND)
        return;
    if (!sSlipIn)
        sSlipIn = (u16)(SLIP_MIN + Rng_Range(SLIP_MORE));
    else if (sSlipIn > 1)
        sSlipIn--;
    else if (F.step == 0) {
        sSlipIn = 0;
        SetAnim(ANIM_ATTACK);
    }
}

static void PlaceBy(s32 px, s32 py)
{
    s32 x = px - gPlayer.facing * BEHIND;
    bool ok = x > 8 && x < gLevel.pixelW - 8 && Body_FloorAt(x, py) && Level_CollAt(x, py - 1) != COLL_SOLID;
    F.x = ok ? x : px;      // (behind the hero if there's ground at their height there; else at their feet)
    F.y = py;
    F.body = (Body){ .x = FX_FROM(F.x), .y = FX_FROM(F.y), .halfW = HALF_W, .h = BODY_H, .grounded = true,
                     .dropRowY = -1 };
    F.dir = gPlayer.facing;
    Fx_Spawn(FX_DUST, F.x, F.y - 8, false);
}

// May it walk on in direction d: ground ahead at its feet, a ramp going down, or mid-step (physics decides)?
// A wall or a ramp up is Body_Step's (it stops against one, steps up the other). Never off a floor's edge.
static bool GroundAhead(s8 d)
{
    s32 feet = F.y, ahead = F.x + d * (HALF_W + 2);
    return (feet & (TILE_SIZE - 1)) || Body_FloorAt(ahead, feet) || Body_RampAhead(ahead, feet, d, false);
}

// Walks at v (1/256 px a frame) in direction d (0: stands); -> 1/256 px it moved.
static s32 Walk(s8 d, s32 v)
{
    s32 x0 = F.body.x;
    F.body.vx = d && GroundAhead(d) ? d * v : 0;
    Body_Step(&F.body, true);
    F.x = FX_INT(F.body.x);
    F.y = FX_INT(F.body.y);
    return abs_s32(F.body.x - x0);
}

void Follower_Update(void)
{
    MobId want = gLevel.info ? Quest_Follower() : MOB_NONE;
    if (sForced != MOB_NONE)
        want = sForced;
    if (want == MOB_NONE && F.on && (Scene_Active() || sLeaving))
        want = F.sp;                                        // its quest just ended: stays for the scene / its exit
    s32 moved = 0;                                          // 1/256 px walked this frame (paces the walk cycle)
    if (sLeaving && F.on) {                                 // walking off: away from the hero, then gone
        s8 d = FX_INT(gPlayer.body.x) >= F.x ? -1 : 1;
        moved = Walk(d, 2 * 256);
        F.dir = d;
        s32 sx, sy;
        bool vis = Gfx_ToScreen(F.x - 16, F.y - 32, 32, 32, &sx, &sy);
        if (--sLeaving == 0 || (!vis && sLeaving < LEAVE_FRAMES - 20)) {
            Fx_Spawn(FX_DUST, F.x, F.y - 8, false);
            Hide();
            F.on = false;
            sLeaving = 0;
            sForced = MOB_NONE;
            return;
        }
        want = F.sp;
    }
    if (want == MOB_NONE) {
        if (F.on) {
            Fx_Spawn(FX_DUST, F.x, F.y - 8, false);         // off on their own business
            Hide();
        }
        F.on = false;
        return;
    }
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    if (!F.on || F.sp != want) {
        if (!gPlayer.body.grounded || !Mobs_LoadArt(want))
            return;                                         // (wait for the hero to land / a free slot)
        if (Pet_Out())
            Pet_CallBack();                                 // the pet steps aside: they share a sprite
        F.sp = want;
        F.on = true;
        F.anim = 0xFF;
        SetAnim(ANIM_STAND);
        PlaceBy(px, py);
        sRest = BEHIND;
        if (sArrive) {                                      // a little way off, ahead of the hero first:
            sArrive = false;                                // it walks up to them (the scene waits for it). It stops
            static const s16 kOff[] = { 84, 60, 36 };       // at the nearest spot no NPC's art covers (town NPCs
            bool done = false;                              // 5-10 draw over its sprite), up to 82 px off
            s8 first = gPlayer.facing;
            for (s32 d = BEHIND; d <= 82 && !done; d += 14)
                for (int k = 0; k < 2 && !done; k++) {
                    s8 sd = k ? (s8)-gPlayer.facing : gPlayer.facing;
                    s32 x = px + sd * d;
                    if (x > 8 && x < gLevel.pixelW - 8 && Body_FloorAt(x, py) && !Npc_StandsNear(x, 8)) {
                        first = sd;
                        sRest = d;
                        done = true;
                    }
                }
            done = false;
            for (int side = 0; side < 2 && !done; side++)
                for (int k = 0; k < 3 && !done; k++) {
                    s32 x = px + (side ? -first : first) * (sRest + kOff[k]);
                    if (x > 8 && x < gLevel.pixelW - 8 && Body_FloorAt(x, py) && Level_CollAt(x, py - 1) != COLL_SOLID) {
                        F.x = x;
                        F.body.x = FX_FROM(x);
                        F.dir = x > px ? -1 : 1;
                        done = true;
                    }
                }
        }
        F.settle = 0;
        F.walking = false;
        F.still = STILL_HOLD;
    }
    if (!sLeaving) {                                        // (walking off: moved above)
        s32 y0 = F.y;
        // behind a walking hero (the way they're moving: a knock-back isn't a turn); beside a standing one on
        // whichever side it's already on (beta B06: it walked into the hero when they turned round)
        s8 hdir = gPlayer.body.vx > 0 ? 1 : gPlayer.body.vx < 0 ? -1 : 0;
        s32 side = hdir ? -hdir : (F.x >= px ? 1 : -1);
        s32 goal = px + side * (Scene_Active() ? sRest : BEHIND), dx = goal - F.x, adx = abs_s32(dx);
        // its spot is back the way the hero is coming from (the hero turned round, or walks its way):
        // it used to dash back through the hero at a jog, stop, turn and set off again, a stop-start dance on every
        // turn. Now it turns the hero's way and lets them pass; once its spot is ahead of it, it falls in behind.
        bool yield = hdir && dx * hdir < 0;
        if (yield || (F.walking && adx <= WALK_STOP))
            F.walking = false;
        else if (!F.walking && (adx > WALK_START || (!hdir && abs_s32(px - F.x) < CLOSE_X)))
            F.walking = true;
        if (abs_s32(px - F.x) > FAR_X && gPlayer.body.grounded && abs_s32(py - F.y) <= FLOOR_DY) {
            PlaceBy(px, py);                                // fell far behind: catch up
            F.walking = false;
        } else {
            s8 d = 0;
            s32 v = 0;
            if (F.walking) {
                d = dx > 0 ? 1 : -1;
                // speed (1/256 px a frame): a calm walk near its spot, up to a jog when far behind
                v = clamp_s32(adx * 256 / 8, 200, 3 * 256 + 128);
                v = v < adx * 256 ? v : adx * 256;
                F.dir = d;
            } else if (yield) {
                F.dir = hdir;
            } else {
                F.dir = px >= F.x ? 1 : -1;                 // there: face the hero
            }
            moved = Walk(d, v);                             // (standing still too: its body keeps its footing)
            if (d && !moved && F.still >= STILL_HOLD)
                F.dir = px >= F.x ? 1 : -1;                 // its spot is past a ledge / a wall: it waits facing the hero
        }
        // the hero is on another floor (not one it's climbing a ramp to): once they've stood there a while, it pops
        // over
        if (!gPlayer.body.grounded || abs_s32(py - F.y) <= FLOOR_DY || abs_s32(py - F.y) < abs_s32(py - y0)) {
            F.settle = 0;
        } else if (++F.settle >= POP_WAIT) {
            PlaceBy(px, py);
            F.settle = 0;
            F.walking = false;
        }
    }
    // the walk pose while it walks; a frame or two without a step (a sub-pixel, a floor's edge) keeps the stride
    F.still = moved ? 0 : (u8)(F.still < 255 ? F.still + 1 : 255);
    bool walkPose = moved || (F.anim == ANIM_MOVE && (F.walking || sLeaving) && F.still < STILL_HOLD);
    SetAnim(walkPose ? ANIM_MOVE : Gesturing() ? F.anim : ANIM_STAND);
    SlipTick();
    const MobGfx *g = Gfx_Mob(F.sp);
    if (!g)
        return;
    const AnimRange *r = &g->hdr.anims[F.anim];
    if (!r->count) {
        if (F.anim == ANIM_MOVE)
            SetAnim(ANIM_STAND);                            // (no walk frames: it glides on its stand)
        return;
    }
    if (F.anim == ANIM_MOVE) {                              // a stride per distance walked (WALK_REF)
        F.stride += (u32)moved;
        for (u32 need; F.stride >= (need = g->delay[r->first + F.step] * WALK_REF);) {
            F.stride -= need;
            if (++F.step >= r->count)
                F.step = 0;
        }
    } else if (++F.tick >= g->delay[r->first + F.step]) {
        F.tick = 0;
        if (++F.step >= r->count) {
            F.step = 0;
            if (Gesturing())
                SetAnim(ANIM_STAND);
        }
    }
}

void Follower_Draw(void)
{
    const MobGfx *g = F.on ? Gfx_Mob(F.sp) : NULL;
    if (!g || !g->hdr.anims[F.anim].count) {
        if (F.on)
            Hide();
        return;
    }
    u8 frame = g->seq[g->hdr.anims[F.anim].first + F.step];
    bool flip = F.dir > 0;                                  // source art faces left
    s32 ox = flip ? g->hdr.w - g->hdr.originX : g->hdr.originX;
    s32 sx, sy;
    bool vis = Gfx_ToScreen(F.x - ox, Body_DrawFeet(&F.body) - g->hdr.originY, g->hdr.w, g->hdr.h, &sx, &sy);
    Gfx_Shift(g, frame, flip, &sx, &sy);
    oamSet(&oamMain, OAM_PET, sx, sy, SPRITE_PRIO_WORLD, Gfx_MobPal(F.sp), g->size, SpriteColorFormat_16Color,
           Gfx_MobFrameIf(OAM_PET, F.sp, frame, vis), -1, false, !vis, flip, false, false);
}
