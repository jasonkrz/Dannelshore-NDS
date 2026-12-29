#include "testmode.h"
#include "autohunt.h"
#include "guide.h"
#include <stdio.h>
#include <string.h>
#include "gfx.h"
#include "level.h"
#include "mob.h"
#include "nav.h"
#include "skill.h"
#include "text.h"
#include "ui_common.h"

AutoHunt gAutoHunt = { .patrolDir = 1, .rateLevel = -1 };
u8 gAutoUse;

#define SAME_FLOOR_DY  18
#define REPICK_FRAMES  20         // re-plan this often (and whenever the target dies)
#define EDGE_TIMEOUT   (60 * 5)   // an edge that hasn't worked by now is blocked ...
#define EDGE_BLOCK     (60 * 15)  // ... for this long
#define ROPE_TIMEOUT   (60 * 6)
#define RATE_MIN_FRAMES (60 * 15) // 15 s of hunting before the kill rate is trusted (was a minute:
                                  // a lid shut soon after switching auto on had no rate, so nothing was earned)
// Fliers (mob.c): the hunter stands on the floor under a flier's path and fights it when it
// comes low (swoops, or chases once hit), jump-attacks it overhead, and gives up on one it can't hurt.
#define FLIER_GIVEUP   (60 * 12)  // a flier not damaged for this long ...
#define NO_ROUTE_GIVEUP (60 * 4)  // a target on another floor with no route for this long is shunned too
#define FLIER_SHUN     (60 * 20)  // ... is left alone for this long (like a failed edge, nav.c)
#define FLIER_NEAR_PX  56         // a flier over a gap: the floor this far either side of it will do
#define FLIER_COST     40         // a flier up at cruise height costs this much more than a ground mob
#define JUMP_REACH     24         // px a jump attack adds to an attack's reach overhead
// Stall watchdog (2+ minutes jumping under an outlaw on a ledge in Outlaw's
// Pass 436, no kill in 2 minutes by Varro's ledge on Leighwraldi Gate 440): a target that isn't losing HP while the
// hero gets no closer to it and stays on the same floor is given up for FLIER_SHUN, and the edge being tried is
// blocked, whatever the cause (an edge the graph allows that the body can't do, a step the swing can't reach...).
#define STALL_GIVEUP   (60 * 10)
#define STALL_PROGRESS 16         // px closer that counts as progress

static s8 sTarget = -1;
static u8 sRepick;
static s16 sEdge = -1;            // edge being executed (gNav index)
static u16 sEdgeTimer;
static u16 sRopeTimer;
static u16 sNoRoute;            // frames spent on a target on another floor with no edge to follow
static u16 sShun[MAX_MOBS];       // frames a mob is left alone (fliers we couldn't hurt)
static u16 sTargetFrames;         // frames on this target since it last lost HP
static s32 sTargetHp;
static bool sJumpAtk;             // jumped at a flier overhead: attack near the top of the jump
static u8 sJumpPick;
static u16 sStall;                // frames with no progress on this target (STALL_GIVEUP)
static s32 sStallBest, sStallHp;  // closest the hero got (px), the target's HP then
static s16 sStallSeg = -1;        // the floor (nav group) the hero stood on
// Dry spell (beta B8: 2+ minutes pacing the rim over three Kobold Pokers in a pit, Crater Rim Trail 324).
// The stall watchdog above starts over whenever the target changes or the hero changes floor, and with a bunch of
// monsters below the hero the cheapest target flips between them every re-plan while the hero crosses the slope and
// the ledge, so it never fired. This one doesn't care which monster or floor: hunting with no monster losing HP for
// DRY_GIVEUP gives up on the target's whole floor (every monster standing on it) for DRY_SHUN, blocks the edge being
// tried, and hunts elsewhere; the floor is tried again once the time is up.
#define DRY_GIVEUP     (60 * 15)
#define DRY_SHUN       (60 * 40)
static u16 sDry;                  // frames hunting a target with no monster losing HP
// The B8 stall itself (melonDS, debug line "A t1 s2>10 J184/0" for 12 s at a time): a jump edge from the rim (seg 2)
// down to the pit floor (seg 10) that the body can't make. Each try landed back on the rim or on the slope beside it
// (seg 8); "ended up elsewhere" dropped the edge, the next re-plan picked the same edge again and its timer started
// from 0, so EDGE_TIMEOUT never came and the edge was never blocked. Time on an edge now adds up over every try until
// one arrives, and a try that lands somewhere else costs EDGE_MISS_COST frames on top.
#define EDGE_MISS_COST 60
static u16 sEdgeSpent[NAV_MAX_EDGES];   // frames spent on each edge since it last worked
static s32 sHpSeen[MAX_MOBS];     // each monster's HP last frame

void AutoHunt_Toggle(void)
{
    gAutoHunt.enabled = !gAutoHunt.enabled;
    gAutoHunt.patrolTimer = 0;
    sTarget = -1;
    sEdge = -1;
    if (gAutoHunt.enabled)
        gAutoHunt.sessionFrames = gAutoHunt.sessionKills = gAutoHunt.sessionExp = gAutoHunt.sessionMeso = 0;
}

// The player's switch (SELECT, the header chip, the Auto button): a town or other map without spawn points has
// nothing to hunt (it switched on in a town and just stood there).
// (beta B45) also a jump quest (Thornspire Climb: its listed mobs never spawn) and a safe gathering zone
static bool BossHere(void)                           // an arena of its own holds nobody but its boss
{
    for (u32 i = 0; i < gMobCount; i++)
        if (gMobs[i].boss && gMobs[i].state < MS_DIE)
            return true;
    return false;
}

static bool NothingToHunt(void)
{
    return (gLevel.hdr && gLevel.hdr->spawnCount == 0 && !(gLevel.info && gLevel.info->kind == ZKIND_BOSS && BossHere())) ||
           (gLevel.info && (gLevel.info->safe || gLevel.info->kind == ZKIND_JUMP));
}

// a dungeon floor is played by hand.
// Walking in with auto-hunt on pauses it; it comes back on at the next map with monsters outside the dungeon.
static bool sDungeonPaused;

static bool InDungeon(void)
{
    if (gTest.dungeonAuto)                          // test runs: auto-hunt on dungeon floors too
        return false;
    return gLevel.info && gLevel.info->dungeon != 0xFF;
}

void AutoHunt_TogglePlayer(void)
{
    if (!gAutoHunt.enabled && InDungeon()) {
        Ui_Toast("No auto-hunt in dungeons", TC_RED);
        return;
    }
    if (!gAutoHunt.enabled && NothingToHunt()) {
        Ui_Toast("Nothing to hunt here", TC_RED);
        return;
    }
    sDungeonPaused = false;
    AutoHunt_Toggle();
    Guide_MarkSeen(GUIDE_TIP_AUTOHUNT);         // the header chip stops spelling it out
}

void AutoHunt_OnMapChange(void)
{
    Nav_Build();
    sTarget = -1;
    sEdge = -1;
    sStall = 0;
    sDry = 0;
    memset(sShun, 0, sizeof sShun);
    memset(sEdgeSpent, 0, sizeof sEdgeSpent);
    memset(sHpSeen, 0, sizeof sHpSeen);
    gAutoHunt.mapFrames = gAutoHunt.mapKills = 0;
    if (gAutoHunt.enabled && InDungeon()) {
        AutoHunt_Toggle();
        sDungeonPaused = true;
        Ui_Toast("Auto-hunt: off in dungeons", TC_GOLD);
        return;
    }
    if (sDungeonPaused && !InDungeon() && !NothingToHunt() && !gAutoHunt.enabled) {
        sDungeonPaused = false;
        AutoHunt_Toggle();
        Ui_Toast("Auto-hunt: on", TC_GOLD);
        return;
    }
    if (gAutoHunt.enabled && NothingToHunt() && gLevel.info && !gLevel.info->town)
        Ui_Toast("Nothing to hunt here", TC_RED);  // (beta B45: it paced a jump quest for 75 s without a word)
}

// ------------------------------------------------------------------ attended / unattended (docs/DROPS.md)
static bool sDriving;             // auto-hunt chose this frame's input (no manual keys)
static bool sWoke;                // this frame's input ended an unattended stretch
static bool sAfkToastShown;       // the "drops are reduced" toast: once per play session

void AutoHunt_SetDriving(bool driving) { sDriving = driving; }
bool AutoHunt_Driving(void) { return sDriving; }

void AutoHunt_NoteInput(bool any)
{
    sWoke = any && AutoHunt_Unattended();
    if (sWoke)
        Ui_HeaderDirty();                        // the chip goes back to AUTO
    if (any)
        gAutoHunt.idleFrames = 0;
}

bool AutoHunt_Unattended(void) { return gAutoHunt.enabled && gAutoHunt.idleFrames >= AUTOHUNT_AFK_FRAMES; }
bool AutoHunt_JustWoke(void) { return sWoke; }

u8 AutoHunt_KillMode(void)
{
    if (!gAutoHunt.enabled || Player_LastCastManual())
        return PLAY_MANUAL;                      // the killing attack came from the player's own input
    return AutoHunt_Unattended() ? PLAY_UNATTENDED : PLAY_ATTENDED;
}

void AutoHunt_Tick(void)
{
    Nav_Tick();
    if (gAutoHunt.idleFrames < 0xFFFFFFFF)
        gAutoHunt.idleFrames++;
    if (!gAutoHunt.enabled)
        return;
    if (gAutoHunt.idleFrames == AUTOHUNT_AFK_FRAMES) {    // just went unattended
        Ui_HeaderDirty();
        if (!sAfkToastShown && DROP_UNATTENDED_ITEM_PCT < 100) {   // (AFK loot is full, no toast)
            char b[64];
            snprintf(b, sizeof b, "AFK: %u%% item drops until you press a button", (unsigned)DROP_UNATTENDED_ITEM_PCT);
            Ui_ToastFor(b, TC_GOLD, 300);
            sAfkToastShown = true;
        }
    }
    gAutoHunt.sessionFrames++;
    // the chip is drawn only when the header is
    // dirty: it showed "--" for the measuring minute and then kept it. Now the minute's end and every 10 s after.
    if (gAutoHunt.sessionFrames >= 3600 && gAutoHunt.sessionFrames % 600 == 0)
        Ui_HeaderDirty();
    if (!sDriving)
        return;                                  // steered by hand: not a sample of what auto-hunt does alone
    gAutoHunt.mapFrames++;
    if (gAutoHunt.mapFrames >= RATE_MIN_FRAMES && gAutoHunt.mapFrames % 300 == 0) {
        gAutoHunt.rate = (u32)((u64)gAutoHunt.mapKills * 216000 / gAutoHunt.mapFrames);
        gAutoHunt.rateLevel = gLevel.info - gLevels;
    }
}

void AutoHunt_OnKill(u32 exp, u32 meso, bool manual)
{
    if (!gAutoHunt.enabled)
        return;
    gAutoHunt.sessionKills++;
    if (!manual)
        gAutoHunt.mapKills++;                    // the kills/hour sample: auto-hunt's own kills only
    gAutoHunt.sessionExp += exp;
    gAutoHunt.sessionMeso += meso;
}

u32 AutoHunt_ExpPerHour(void)
{
    // 60 fps * 3600 s; (beta 16c: it read high right after loading and fell for two minutes) a minute
    // of hunting before extrapolating, so a quick first kill or two doesn't read as the hour's pace
    if (gAutoHunt.sessionFrames < 3600)
        return 0;
    return (u32)((u64)gAutoHunt.sessionExp * 216000 / gAutoHunt.sessionFrames);
}

u32 AutoHunt_RateFor(s32 level)
{
    return gAutoHunt.rateLevel == level ? gAutoHunt.rate : 0;
}

// ------------------------------------------------------------------ targeting

static int MobSeg(const Mob *m)
{
    if (Mob_IsFlier(m))                          // the floor under it (or near it, over a gap)
        return Nav_SegNear(FX_INT(m->body.x), FX_INT(m->body.y), FLIER_NEAR_PX, NULL);
    return Nav_SegBelow(FX_INT(m->body.x), FX_INT(m->body.y));
}

// How far above the feet the attack auto-hunt picked reaches (the hit boxes in skill.c); 0 = not an attack.
static s32 AttackTop(u8 pick)
{
    if (pick == HOTKEY_BASIC)
        return gWeaponTypes[Player_WeaponType()].action == ACTION_SHOOT ? 21 : 33;
    const SkillData *s = Skill_Def(pick);
    if (!s || s->kind != SK_ATTACK)
        return 0;
    switch (s->shape) {
    case SHAPE_MELEE:  return 36;
    case SHAPE_BREATH: return 45;
    case SHAPE_RANGED:
    case SHAPE_AURA:   return 60;
    default:           return 21;        // projectiles fly at chest height
    }
}

// Cheapest living mob to reach: same floor by distance, others by path cost.
static int PickTarget(int mySeg, s32 px, s32 py)
{
    int best = -1;
    u32 bestC = 0xFFFFFFFF;
    if (mySeg != NAV_NONE)
        Nav_Search(mySeg, px);
    for (u32 i = 0; i < gMobCount; i++) {
        const Mob *m = &gMobs[i];
        if (m->state >= MS_DIE || Mob_Gone(m) || sShun[i] || m->world || m->festBoss)  // never a world boss: that fight is by hand
            continue;
        s32 mx = FX_INT(m->body.x), my = FX_INT(m->body.y);
        u32 c;
        int ms = MobSeg(m);
        // the same floor as SameFloor says: with both on known segments, the segment decides. The height
        // test alone picked a mob on the platform just below (East Forest of Dead Trees 213, the ladder top): no route
        // to it, so the hero stood over it for minutes
        bool same = ms != NAV_NONE && mySeg != NAV_NONE ? Nav_Group(ms) == Nav_Group(mySeg) : abs_s32(my - py) <= SAME_FLOOR_DY;
        if (same)
            c = abs_s32(mx - px) / 2;
        else if (mySeg != NAV_NONE && ms != NAV_NONE && Nav_Cost(ms) != NAV_INF)
            c = Nav_Cost(ms) + 40 + abs_s32(mx - px) / 8;
        else
            continue;
        if (Mob_IsFlier(m) && my + MOB_FLY_HURT_PAD < py - 24)
            c += FLIER_COST;                     // up out of reach: ground mobs first
        if (m->boss)                             // (qa) a den's boss before its respawning minions:
            c /= 4;                              // 463's Gigatoad sat on a ledge while auto fought toads for minutes
        if (m->totem)                            // a boss's totem before the boss (bossfight.c MECH_TOTEM)
            c /= 16;
        if (c < bestC) { bestC = c; best = i; }
    }
    return best;
}

static bool SameFloor(const Mob *m, int mySeg, s32 py)
{
    if (Mob_IsFlier(m))
        return MobSeg(m) == mySeg && mySeg != NAV_NONE;
    int ms = MobSeg(m);
    // a walker on a *different* known segment is not on our floor even when it is
    // only a step or two higher (slopes / terraces are 1-row steps): fighting it walked us into the step
    // forever; the nav path (a jump edge) gets us up. The height test stays for mobs / us off any segment.
    if (ms != NAV_NONE && mySeg != NAV_NONE)
        return Nav_Group(ms) == Nav_Group(mySeg);   // a ramp's steps are one floor
    return abs_s32(FX_INT(m->body.y) - py) <= SAME_FLOOR_DY;
}

// ------------------------------------------------------------------ input

// (auto should "be safer, further away") with a ranged attack, auto-hunt keeps a monster that
// comes close at arm's length: a short step back (if the floor goes on behind), at most every couple of seconds so
// it still fights. A player can do better by hand; auto plays it safe.
#define KITE_RANGED_REACH 96              // the pick reaches this far: a ranged attack
#define KITE_NEAR_PX      34              // a monster this close (centre to centre) is too close
#define KITE_STEP_FRAMES  16
#define KITE_EVERY_FRAMES 120
static u8 sKiteT, sKiteCd;

// No hits
// (Outside the Castle 110): a thrown stone flies at chest height and a slope or a step between the hero
// and the target stops every one, while the hero stands in "reach". The watchdogs above only gave up on targets.
// Now NOHIT_CASTS attacks with no monster losing HP step it up: 1, that attack is left alone for NOHIT_AVOID (the next
// best, or the basic one, comes up) and the hero closes in to touching distance for NOHIT_CLOSE; 2, it jumps at the
// target as well; 3, the target is left (FLIER_SHUN) and another picked.
#define NOHIT_CASTS   5
#define NOHIT_AVOID   (60 * 12)
#define NOHIT_CLOSE   (60 * 8)
#define NOHIT_CLOSE_PX 10         // reach while closing in: the attack starts at the monster's edge
static u8 sNoHitCasts, sNoHitStage;
static s8 sNoHitMob = -1;
static u16 sClose;
static bool sHurtNow;             // GetInput: a monster lost HP this frame
static bool sHop;                 // stage 2: jump at it once
static char sMode;                // (defined below: the debug page letter)

static bool FloorBehind(s32 px, s8 dir)
{
    s32 py = FX_INT(gPlayer.body.y), x = px + dir * 18;
    for (s32 y = py - 2; y <= py + 6; y++)
        if (Level_IsFloor(Level_CollAt(x, y)))
            return true;
    return false;
}

static void Fight(PlayerInput *out, const Mob *m, s32 px)
{
    s32 dx = FX_INT(m->body.x) - px;
    s32 reach;
    s8 mi = (s8)(m - gMobs);
    if (mi != sNoHitMob || sHurtNow) {              // a new target, or something is getting hit: all is well
        if (mi != sNoHitMob)
            sNoHitStage = 0, sClose = 0;
        sNoHitMob = mi;
        sNoHitCasts = 0;
    }
    if (sClose)
        sClose--;
    else
        sNoHitStage = 0;
    // best usable skill (buffs/summons first, then the hardest-hitting attack, else basic)
    u8 pick = Skill_AutoPick(abs_s32(dx), &reach);
    if (sKiteCd)
        sKiteCd--;
    if (sClose) {                                   // closing in: no stepping back
        sKiteT = 0;
        if (reach < 0x7FFF && reach > NOHIT_CLOSE_PX)
            reach = NOHIT_CLOSE_PX;
        if (sHop && gPlayer.body.grounded) {        // stage 2: a jump at it
            sHop = false;
            out->held = dx > 0 ? KEY_RIGHT : KEY_LEFT;
            out->pressed = KEY_B;
            return;
        }
    }
    if (sKiteT) {                                   // stepping back
        sKiteT--;
        out->held = dx > 0 ? KEY_LEFT : KEY_RIGHT;
        return;
    }
    if (reach >= KITE_RANGED_REACH && reach < 0x7FFF && abs_s32(dx) < KITE_NEAR_PX && !sKiteCd &&
        FloorBehind(px, dx > 0 ? -1 : 1)) {
        sKiteT = KITE_STEP_FRAMES;
        sKiteCd = KITE_EVERY_FRAMES;
        out->held = dx > 0 ? KEY_LEFT : KEY_RIGHT;
        return;
    }
    // a hit box connects when it overlaps the monster's body: reach to its centre is the attack's
    // reach plus its half width. Swinging from the tip of the weapon keeps the hero out of its touch box
    // (hero halfW + its halfW) instead of walking into it.
    if (reach < 0x7FFF)
        reach += m->body.halfW - 4;
    s8 want = dx >= 0 ? 1 : -1;
    if (abs_s32(dx) <= reach) {
        if (gPlayer.facing != want && reach < 0x7FFF)
            out->held = want > 0 ? KEY_RIGHT : KEY_LEFT;   // turn, then attack
        else if (!gAutoHunt.attackCooldown && gPlayer.state != PS_ATTACK) {
            out->cast = pick;
            gAutoHunt.attackCooldown = 6;
            if (reach < 0x7FFF && ++sNoHitCasts >= NOHIT_CASTS) {   // swinging at nothing: step it up
                sNoHitCasts = 0;
                if (pick != HOTKEY_BASIC)
                    Skill_AutoAvoid(pick, NOHIT_AVOID);
                if (++sNoHitStage >= 3) {
                    sShun[mi] = FLIER_SHUN;
                    sTarget = -1;
                    sRepick = 0;
                    sNoHitStage = 0;
                    sClose = 0;
                    sMode = 'H';
                } else {
                    sClose = NOHIT_CLOSE;
                    sHop = sNoHitStage == 2;
                }
            }
        }
    } else {
        out->held = want > 0 ? KEY_RIGHT : KEY_LEFT;
    }
}

static void Toward(PlayerInput *out, s32 dx)
{
    out->held = dx > 0 ? KEY_RIGHT : KEY_LEFT;
}

// A flier over this floor: fight it once it's low enough for the attack we'd use; while it cruises
// overhead, wait under it (staying on the floor) and jump-attack when a jump brings it into reach.
static void FightFlier(PlayerInput *out, const Mob *m, int seg, s32 px, s32 py)
{
    s32 mx = FX_INT(m->body.x), my = FX_INT(m->body.y) + MOB_FLY_HURT_PAD, dx = mx - px;   // (attacks reach below it)
    s32 lo = gNav.seg[seg].x0 * TILE_SIZE + 6, hi = gNav.seg[seg].x1 * TILE_SIZE + 2;
    s32 reach;
    u8 pick = Skill_AutoPick(abs_s32(dx), &reach);
    s32 top = AttackTop(pick);
    if (reach >= 0x7FFF || (top && my > py - top + 2 && my - MOB_FLY_HURT_PAD - m->body.h < py + 8)) {
        Fight(out, m, px);                       // a buff / summon, or low enough: like any mob
        if (((out->held & KEY_RIGHT) && px >= hi) || ((out->held & KEY_LEFT) && px <= lo))
            out->held = 0;                       // ... but don't walk off the floor after it
        return;
    }
    // under its path, a little to one side: a jump attack from there doesn't bump into it
    s8 face = dx >= 0 ? 1 : -1;
    s32 off = m->body.halfW + gPlayer.body.halfW + 4;
    if (off > reach + m->body.halfW / 2)
        off = 0;                                 // too short a reach to stand off: right under it
    s32 want = clamp_s32(mx - face * off, lo, hi);
    if (abs_s32(want - px) > 10) {
        Toward(out, want - px);
        return;
    }
    if (gPlayer.facing != face && abs_s32(dx) > 6) {
        out->held = face > 0 ? KEY_RIGHT : KEY_LEFT;
        return;
    }
    if (top && abs_s32(dx) <= reach + m->body.halfW / 2 && my > py - top - JUMP_REACH &&
        !gAutoHunt.attackCooldown && gPlayer.state != PS_ATTACK) {
        out->pressed = KEY_B;                    // jump at it; attack near the top (AutoHunt_GetInput)
        sJumpAtk = true;
        sJumpPick = pick;
    }
}

// Walk to an edge's take-off point and perform it.
static void FollowEdge(PlayerInput *out, const NavEdge *E, s32 px)
{
    s32 dx = E->x - px;
    switch (E->type) {
    case NAV_FALL:
        Toward(out, E->dir);                                    // walk off the end
        return;
    case NAV_JUMP:
        if (E->dir) {
            // run toward the gap; jump at (or past) the take-off point
            Toward(out, E->dir);
            if (dx * E->dir <= 4)
                out->pressed = KEY_B;
            return;
        }
        if (abs_s32(dx) > 3) { Toward(out, dx); return; }
        if (abs_s32(gPlayer.body.vx) < FX(0.45))
            out->pressed = KEY_B;                               // straight up through the floor above
        return;
    case NAV_DROP:
        if (abs_s32(dx) > 3) { Toward(out, dx); return; }
        out->held = KEY_DOWN;
        out->pressed = KEY_B;
        return;
    case NAV_ROPE_UP:
        // (beta B70) Up as soon as the rope is in grab reach (player.c ROPE_GRAB_SLACK), as a player
        // would: the exact take-off can sit against a wall the body can't walk into
        if (abs_s32(dx) > 2 && !(abs_s32(dx) <= 8 && Player_RopeAhead())) { Toward(out, dx); return; }
        out->held = KEY_UP;
        return;
    case NAV_ROPE_DOWN:
        // stand at the very edge with the body centre over the rope (feet still on the floor)
        if (abs_s32(dx) > 1) {
            if (abs_s32(dx) > 6 || abs_s32(gPlayer.body.vx) < FX(0.3))
                Toward(out, dx);                                // nudge, let friction settle
            return;
        }
        out->held = KEY_DOWN;
        return;
    }
}

static void Patrol(PlayerInput *out)
{
    if (gLevel.info && gLevel.info->town)           // carried into a town: it stands (it walked off from the NPC you were at)
        return;
    if (gAutoHunt.patrolTimer == 0) {
        gAutoHunt.patrolDir = -gAutoHunt.patrolDir;
        gAutoHunt.patrolTimer = 90 + Rng_Range(90);
    }
    gAutoHunt.patrolTimer--;
    out->held = gAutoHunt.patrolDir > 0 ? KEY_RIGHT : KEY_LEFT;
}

static char sMode = '-';          // the debug page (AutoHunt_DebugText): what the last frame did
static u16 sModeHeld;
static u8 sModeCast = 0xFF;

static void GetInput(PlayerInput *out)
{
    out->held = out->pressed = 0;
    out->cast = 0xFF;
    if (gPlayer.state == PS_CHANNEL)
        return;                                  // never interrupt a Hearth
    if (gAutoHunt.attackCooldown)
        gAutoHunt.attackCooldown--;
    bool hurt = false;                           // dry spell: did any monster lose HP since last frame?
    for (u32 i = 0; i < gMobCount && i < MAX_MOBS; i++) {
        bool alive = gMobs[i].state < MS_DIE;
        if ((alive && gMobs[i].hp < sHpSeen[i]) || (!alive && sHpSeen[i] >= 0))
            hurt = true;                         // hit, or killed
        sHpSeen[i] = alive ? gMobs[i].hp : -1;
    }
    sHurtNow = hurt;
    if (hurt || sTarget < 0)
        sDry = 0;
    else if (sDry < 0xFFFF)
        sDry++;

    const Body *b = &gPlayer.body;
    s32 px = FX_INT(b->x), py = FX_INT(b->y);
    const NavEdge *E = sEdge >= 0 ? &gNav.edge[sEdge] : NULL;

    if (gPlayer.state == PS_ROPE) {
        sMode = 'R';
        // climb the way the plan says; off-plan ropes: climb down
        out->held = (E && E->type == NAV_ROPE_UP) ? KEY_UP : KEY_DOWN;
        if (++sRopeTimer > ROPE_TIMEOUT) {      // stuck (rope top with nothing above): jump off
            if (sEdge >= 0)
                Nav_Fail(sEdge, EDGE_BLOCK);
            sEdge = -1;
            out->held = gAutoHunt.patrolDir > 0 ? KEY_RIGHT : KEY_LEFT;
            out->pressed = KEY_B;
            sRopeTimer = 0;
        }
        return;
    }
    sRopeTimer = 0;

    if (!b->grounded) {
        sMode = 'A';
        if (sJumpAtk && b->vy > -FX(1.2) && gPlayer.state != PS_ATTACK) {
            out->cast = sJumpPick;               // jump attack at a flier, near the top of the jump
            sJumpAtk = false;
            gAutoHunt.attackCooldown = 6;
        }
        if (E && E->type == NAV_JUMP && E->dir)
            Toward(out, E->dir);                 // carry the jump across
        return;
    }
    sJumpAtk = false;
    for (int i = 0; i < gMobCount; i++)
        if (sShun[i])                            // never a story boss: a sheep spell and a stun outlast the
            sShun[i] = i < gMobCount && Mob_IsLore(&gMobs[i]) ? 0 : sShun[i] - 1;   // watchdogs, and the hero wandered off for 40 s

    int mySeg = Nav_SegStanding(px, py);
    if (E) {
        if (mySeg == E->to) {
            sEdgeSpent[sEdge] = 0;               // arrived: it works
            sEdge = -1;
            E = NULL;
            sRepick = 0;
        } else if (mySeg != E->from) {           // ended up elsewhere: re-plan, and the miss counts against it
            u32 t = sEdgeSpent[sEdge] + EDGE_MISS_COST;
            sEdgeSpent[sEdge] = (u16)(t < 0xFFFF ? t : 0xFFFF);
            if (sEdgeSpent[sEdge] > EDGE_TIMEOUT) {
                Nav_Fail(sEdge, EDGE_BLOCK);
                sEdgeSpent[sEdge] = 0;
            }
            sEdge = -1;
            E = NULL;
            sRepick = 0;
        } else if (++sEdgeTimer, ++sEdgeSpent[sEdge] > EDGE_TIMEOUT) {
            Nav_Fail(sEdge, EDGE_BLOCK);
            sEdgeSpent[sEdge] = 0;
            sEdge = -1;
            E = NULL;
            sRepick = 0;
        }
    }

    if (sTarget >= 0 && (sTarget >= gMobCount || gMobs[sTarget].state >= MS_DIE))
        sTarget = -1;
    if (sTarget >= 0 && Mob_IsFlier(&gMobs[sTarget])) {   // a flier we can't hurt: give it up for a while
        if (gMobs[sTarget].hp < sTargetHp)
            sTargetFrames = 0;
        sTargetHp = gMobs[sTarget].hp;
        if (++sTargetFrames > FLIER_GIVEUP) {
            sShun[sTarget] = FLIER_SHUN;
            sTarget = -1;
            sEdge = -1;
            E = NULL;
        }
    }
    if (sTarget < 0 || sRepick == 0) {
        s8 was = sTarget;
        sTarget = (s8)PickTarget(mySeg, px, py);
        if (sTarget != was) {
            sTargetFrames = 0;
            sStall = 0;
            sTargetHp = sTarget >= 0 ? gMobs[sTarget].hp : 0;
        }
        sRepick = REPICK_FRAMES;
        if (sTarget >= 0 && !SameFloor(&gMobs[sTarget], mySeg, py) && mySeg != NAV_NONE) {
            int e = Nav_FirstEdge(MobSeg(&gMobs[sTarget]));
            if (e != sEdge) {
                sEdge = (s16)e;
                sEdgeTimer = 0;
            }
            E = sEdge >= 0 ? &gNav.edge[sEdge] : NULL;
        } else {
            sEdge = -1;
            E = NULL;
        }
    }
    sRepick--;

    if (sTarget >= 0 && sDry > DRY_GIVEUP) {     // dry spell: leave that floor's monsters for a while
        int ts = MobSeg(&gMobs[sTarget]);
        for (u32 i = 0; i < gMobCount; i++) {
            if (gMobs[i].state >= MS_DIE)
                continue;
            int s = MobSeg(&gMobs[i]);
            if ((int)i == sTarget || (ts != NAV_NONE && s != NAV_NONE && Nav_Group(s) == Nav_Group(ts)))
                sShun[i] = DRY_SHUN;
        }
        if (sEdge >= 0)
            Nav_Fail(sEdge, EDGE_BLOCK);
        sTarget = -1;
        sEdge = -1;
        sRepick = 0;
        sStall = 0;
        sDry = 0;
        sMode = 'D';
        Patrol(out);
        return;
    }
    if (sTarget >= 0) {                          // stall watchdog
        const Mob *t = &gMobs[sTarget];
        s32 d = abs_s32(FX_INT(t->body.x) - px) + abs_s32(FX_INT(t->body.y) - py);
        s16 g = mySeg != NAV_NONE ? (s16)Nav_Group(mySeg) : -1;
        if (sStall == 0 || t->hp < sStallHp || g != sStallSeg || d < sStallBest - STALL_PROGRESS) {
            sStall = 1;
            sStallBest = d;
            sStallHp = t->hp;
            sStallSeg = g;
        } else if (++sStall > STALL_GIVEUP) {
            sShun[sTarget] = FLIER_SHUN;
            if (sEdge >= 0)
                Nav_Fail(sEdge, EDGE_BLOCK);
            sTarget = -1;
            sEdge = -1;
            sRepick = 0;
            sStall = 0;
            sMode = 'S';
            Patrol(out);
            return;
        }
    } else {
        sStall = 0;
    }

    if (sTarget < 0) {
        sMode = 'P';
        if (!NothingToHunt())                    // a safe zone or a town: stands still, still on for the next map
            Patrol(out);                         // nothing alive anywhere: wait for respawns
        return;
    }
    const Mob *m = &gMobs[sTarget];
    if (Mob_IsFlier(m) && mySeg != NAV_NONE && SameFloor(m, mySeg, py)) {
        sMode = 'L';
        FightFlier(out, m, mySeg, px, py);
        return;
    }
    if (!SameFloor(m, mySeg, py) && !E) {              // another floor and no way there: leave it
        if (++sNoRoute > NO_ROUTE_GIVEUP) {            // be a while (like a flier out of reach) and pick again
            sShun[sTarget] = FLIER_SHUN;
            sTarget = -1;
            sNoRoute = 0;
            sRepick = 0;
            sMode = 'N';
            Patrol(out);
            return;
        }
    } else {
        sNoRoute = 0;
    }
    if (SameFloor(m, mySeg, py) || !E) {
        sMode = 'F';
        Fight(out, m, px);
        return;
    }
    sMode = 'E';
    FollowEdge(out, E, px);
}

void AutoHunt_GetInput(PlayerInput *out)
{
    sMode = '-';
    GetInput(out);
    sModeHeld = out->held;
    sModeCast = out->cast;
}

// (beta B72) One line for the debug page (L + R + SELECT): mode (P patrol, F fight, E edge, L flier,
// N/S given up, D dry spell (a floor left, beta B8), R rope, A air), target mob, hero / target floor, the edge (type@x, timer), keys held, cast.
void AutoHunt_DebugText(char *buf, int n)
{
    if (!gAutoHunt.enabled) {
        snprintf(buf, n, "off");
        return;
    }
    const Body *b = &gPlayer.body;
    int my = Nav_SegStanding(FX_INT(b->x), FX_INT(b->y));
    int ts = sTarget >= 0 && sTarget < (s8)gMobCount ? MobSeg(&gMobs[sTarget]) : -1;
    static const char kType[] = "FDJUW";
    const NavEdge *E = sEdge >= 0 ? &gNav.edge[sEdge] : NULL;
    snprintf(buf, n, "%c t%d s%d>%d %c%d/%u k%03X c%d x%ld", sMode, sTarget, my == NAV_NONE ? -1 : my,
             ts == NAV_NONE ? -1 : ts, E ? kType[E->type] : '-', E ? E->x : 0, sEdgeTimer, sModeHeld & 0x3FF,
             sModeCast == 0xFF ? -1 : sModeCast, (long)FX_INT(b->x));
}
