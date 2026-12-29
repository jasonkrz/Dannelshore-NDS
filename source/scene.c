// Cutscenes -- PLACEHOLDER runner. A scene (content/scenes.json, packed to gScenes /
// gSceneCmds) plays in the map you're on, queued by a quest's turn-in and started once the talk page has
// closed. While it runs the hero takes no input (main.c), the bottom screen shows the speech bubble, and the
// top screen can fade. START skips to the end; story flags are still set.
// staging: walking and facing NPCs, scene-only actors in any NPC's look, camera pans, emotes, the
// scene's own song, letterbox bars, flag branches. A quest's choice is still
// picked on its talk page (voices, the reveal); the scene after it branches on the flags that choice set.
#include "sfx.h"
#include "feel.h"
#include "testmode.h"
#include "scene.h"
#include "save.h"
#include "film.h"
#include <string.h>

#include "autohunt.h"
#include "demo.h"
#include "vision.h"
#include "dmgnum.h"
#include "follower.h"
#include "fx.h"
#include "guide.h"
#include "inventory.h"
#include "player.h"
#include "mob.h"
#include "folk.h"
#include "node.h"
#include "npc.h"
#include "level.h"
#include "gfx.h"
#include "fixed.h"
#include "quest.h"
#include "text.h"
#include "ui_common.h"
#include "textfile.h"
#include "voice.h"
#include "music.h"
#include "log.h"
#include "gen/assets.h"

static int sPending = -1, sScene = -1, sStep;
static int sWait, sFade, sFadeTo, sFadeLeft;
static bool sSaying;
static int sCamMob = -1;                             // camera: looking at gMobs[sCamMob] (-1 = the hero)
static MobId sCamSpecies;
static int sMist;                                    // white mist on the top screen, 0..16
static u16 sBldSaved;
static int sCamWho = -1;                             // camera on a staged NPC / actor (sNpc index), -1 none
static bool sExited;                                 // SC_ACTOR_OFF: the actors have walked off, now they go
static bool sCamBoth;                                // the camera holds them and the hero
static s16 sMeet[NPC_ACTOR_MAX];                     // the NPC an actor stands in for + 1 (SC_MEET), 0 none
static bool sWalkWait;                               // SC_WALK: until they're there
static bool sBars, sMistHold, sStaged;               // letterbox on; the mist handed to a vision; anyone staged
static u16 sBarsSky;
static u8 sHeroAct;                                  // SC_HERO: SCH_*
static int sHeroLeft, sHeroT;                        // its frames left / done
// SCH_ATTACK waits for the player's own A: the drill ended "I watched you swing" with nothing
// pressed. A fresh press (A let go first: the press that closed the speech page doesn't count) starts the swings.
static bool sHeroWaits, sHeroArmed;
static int sAutoLeft;                                // SC_AUTO: frames auto-hunt still hunts
static bool sAutoMine;                               // the scene switched it on (and switches it off)
static s32 sHeroGoal = -1;                           // SC_MARK: the hero walks to this x (-1: none)
static s8 sSide = 1;                                 // ... and which side of them an actor's + is
static bool sMarked;                                 // the hero is there
static u8 sLand, sStuck;                             // turns he has had to come down off a rope; frames against a wall
static s32 sHeroX;
static int sWatch, sWatchT;                          // the wait that is on, frames without any change in it
static bool sPaceWait;                               // SC_PACE 0: waiting for them to walk home
// SC_ASK's menu (below, at DrawMenu)
#define ASK_MAX 4
static int sAskAt = -1;                             // the ASK row (scene step), -1: no menu
static int sAskOpt[ASK_MAX], sAskEnd, sAskN;        // its OPT rows, its ASKEND row, how many
static u8 sAskDone;                                 // bit i: option i answered
static int sAskSel;                                 // highlighted row (sAskN = the way out)
static bool sMenu;                                  // the menu is up
static int sBodyEnd = -1;                           // an answer is playing: the step where it ends (then the menu)

static void SetMist(int level);
static bool Covered(void) { return sFade <= -12 || sMist >= 6; }   // black or thick mist: people may come and go unseen
static void Bars(bool on);
void Scene_Mist(int level) { SetMist(level); }
static void SetMist(int level)
{
    if (level <= 0) {
        if (sMist > 0)
            REG_BLDCNT = sBldSaved;                  // the world's usual blending again
        REG_BLDY = 0;
        sMist = 0;
        return;
    }
    if (sMist <= 0)
        sBldSaved = REG_BLDCNT;
    REG_BLDCNT = BLEND_FADE_WHITE | BLEND_SRC_BG0 | BLEND_SRC_BG1 | BLEND_SRC_BG2 | BLEND_SRC_BG3 |
                 BLEND_SRC_SPRITE | BLEND_SRC_BACKDROP | (sBldSaved & 0x3F00);
    REG_BLDY = (u16)(level > 16 ? 16 : level);
    sMist = level;
}

static int FindMob(MobId species)                    // a shiny one first: the scene is usually about it
{
    int any = -1;
    for (int i = 0; i < gMobCount; i++) {
        if (!Mobs_Alive(i) || gMobs[i].species != species)
            continue;
        if (gMobs[i].shiny)
            return i;
        if (any < 0)
            any = i;
    }
    return any;
}

bool Scene_Camera(s32 *x, s32 *y)
{
    if (sScene >= 0 && sCamWho >= 0 && Npc_StagePos(sCamWho, x, y)) {
        s32 hx = FX_INT(gPlayer.body.x), hy = FX_INT(gPlayer.body.y), ax, ay;
        if (sCamBoth && *x - hx < 220 && hx - *x < 220) {   // the hero, them and whoever else is on: all in the picture
            s32 l = *x < hx ? *x : hx, r = *x > hx ? *x : hx, t = *y < hy ? *y : hy, b = *y > hy ? *y : hy;
            for (int k = 0; k < NPC_ACTOR_MAX; k++) {
                int i = Npc_ActorIndex(k);
                if (i < 0 || Npc_StageHidden(i) || !Npc_StagePos(i, &ax, &ay) || ax - hx > 130 || hx - ax > 130)
                    continue;
                l = ax < l ? ax : l;
                r = ax > r ? ax : r;
                t = ay < t ? ay : t;
                b = ay > b ? ay : b;
            }
            *x = (l + r) / 2;
            *y = (t + b) / 2 > b - 11 ? (t + b) / 2 : b - 11;   // (one of them up a hill: the lowest feet stay above the bar)
        }
        *y -= 24;                                    // (their chest, not their feet)
        return true;
    }
    if (sScene < 0 || sCamMob < 0)
        return false;
    if (sCamMob >= gMobCount || !Mobs_Alive(sCamMob) || gMobs[sCamMob].species != sCamSpecies) {
        sCamMob = FindMob(sCamSpecies);              // it respawned / moved slots
        if (sCamMob < 0)
            return false;
    }
    *x = FX_INT(gMobs[sCamMob].body.x);
    *y = FX_INT(gMobs[sCamMob].body.y);
    return true;
}

// letterbox: window 0 shows the stage between the bars, the bars are the backdrop, black for the scene
static void Bars(bool on)
{
    if (on == sBars)
        return;
    sBars = on;
    if (on) {
        sBarsSky = BG_PALETTE[0];
        BG_PALETTE[0] = 0;
        WIN0_X0 = 0;
        WIN0_X1 = 255;
        WIN0_Y0 = 20;
        WIN0_Y1 = 172;
        REG_WININ = (u16)((REG_WININ & 0xFF00) | 0x3F);   // between the bars: every layer, the mist
        REG_WINOUT = 0;                                   // the bars: nothing (the backdrop)
        REG_DISPCNT |= DISPLAY_WIN0_ON;
    } else {
        REG_DISPCNT &= ~DISPLAY_WIN0_ON;
        BG_PALETTE[0] = sBarsSky;
    }
}

// daylight re-grades the backdrop colour each minute; while the bars are up it lands here, not on them
bool Scene_BarsSky(u16 c)
{
    if (!sBars)
        return false;
    sBarsSky = c;
    return true;
}

// a step's "who": its sNpc index now, -1 the hero, -2 not here
static int Who(const SceneCmd *c)
{
    int w = (int)(intptr_t)c->s1;
    if (w == SCENE_HERO)
        return -1;
    if (w >= SCENE_ACTOR)
        return Npc_ActorIndex(w - SCENE_ACTOR) >= 0 ? Npc_ActorIndex(w - SCENE_ACTOR) : -2;
    for (int k = 0; k < NPC_ACTOR_MAX; k++)          // come from somewhere else in town: who came
        if (sMeet[k] == w + 1 && Npc_ActorIndex(k) >= 0)
            return Npc_ActorIndex(k);
    int i = Npc_StageIndex(w);
    return i >= 0 ? i : -2;
}

// ---- SC_MARK: where the hero and whoever comes on can stand and be seen: not behind a mailbox or a notice
// board, on a portal or its name, or in front of somebody else; on one floor, the nearest such place
static int MeetOf(int i)                             // the slot somebody who came over is in, -1: they are who they are
{
    for (int k = 0; k < NPC_ACTOR_MAX; k++)
        if (sMeet[k] && Npc_ActorIndex(k) == i)
            return k;
    return -1;
}

#define MARK_REACH 240
#define CROWDED 60
static int sMarkCost;                                // of the place taken: what still hides them there, in 1/6 px
static u8 sThin;                                     // too many people there: 1 it goes dark, 2 they are gone in it, 3 light again; 4 they walk
static bool sPlaced;                                 // the hero took a mark in this scene
static u32 sAway;                                    // ... who (a bit each)
static const SceneDef *sWithout;                     // InTheWay counts only those with a part in this scene
static s32 FloorBy(s32 x, s32 y, int reach)          // the floor within a step of y, -1: none
{
    for (int k = 0; k <= reach; k++)
        for (int s = -1; s <= 1; s += 2)
            if (Level_IsFloor(Level_CollAt(x, y + s * k)) && !Level_IsFloor(Level_CollAt(x, y + s * k - 1)))
                return y + s * k;
    return -1;
}

static s32 sBody = 13;                               // half as wide as whoever stands at x: the hero 13, others 19
static int Covers(s32 x, s32 y, s32 at, s32 atY, s32 half)   // px of a body at x that a thing there hides
{
    s32 d = (x > at ? x - at : at - x), o = sBody + half - d;
    return y - atY > 40 || atY - y > 40 || o <= 0 ? 0 : (int)(o > 26 ? 26 : o);
}

static bool HasPart(const SceneDef *d, int i)        // in that scene, or a thing (a cart, a mailbox, a board ...)
{
    const NpcPlace *pl = Npc_ShownPlace(i);
    s32 l, t, r, b;
    Npc_ArtBox(i, &l, &t, &r, &b);
    u8 o = pl ? gNpcs[pl->npc].opens : NPC_OPENS_MAIL;
    if (r - l > 48 || o == NPC_OPENS_MAIL || o == NPC_OPENS_STORAGE || o == NPC_OPENS_BOARD || o == NPC_OPENS_VAULT ||
        o == NPC_OPENS_FESTOBJ || o == NPC_OPENS_PUNCH || o == NPC_OPENS_CLAW || o == NPC_OPENS_BELL ||
        o == NPC_OPENS_CROFT || o == NPC_OPENS_PETS || o == NPC_OPENS_WARDROBE || o == NPC_OPENS_PROP)
        return true;
    for (int k = 0; k < d->count; k++) {
        const SceneCmd *c = &gSceneCmds[d->first + k];
        if ((c->op == SC_PAN || c->op == SC_STEP || c->op == SC_LEAVE_PX || c->op == SC_EXIT || c->op == SC_WALK ||
             c->op == SC_FACE || c->op == SC_EMOTE || c->op == SC_PACE || c->op == SC_GESTURE || c->op == SC_HIDE) &&
            (int)(intptr_t)c->s1 == pl->npc)
            return true;
    }
    return false;
}

static void BoxNow(int i, s32 *l, s32 *t, s32 *r, s32 *b)    // what is drawn of them where the scene has
{                                                            // them now (Npc_ArtBox: at their own place)
    const NpcPlace *pl = Npc_ShownPlace(i);
    s32 x, y;
    Npc_ArtBox(i, l, t, r, b);
    if (pl && Npc_StagePos(i, &x, &y)) {
        *l += x - pl->x;
        *r += x - pl->x;
        *t += y - pl->y;
        *b += y - pl->y;
    }
}

static int PeopleInTheWay(s32 x, s32 y)
{
    int n = 0;
    for (int i = 0; i < Npc_Count(); i++) {
        s32 l, t, rt, b;
        if (Npc_StageHidden(i) || Npc_Scenery(i) || (sWithout && !HasPart(sWithout, i)))
            continue;
        BoxNow(i, &l, &t, &rt, &b);                  // (a food cart is three times as wide as its cook)
        n += Covers(x, y, (l + rt) / 2, b, rt - l < 24 ? 12 : (rt - l) / 2);
    }
    return n;
}

static int InTheWay(s32 x, s32 y)
{
    int n = PeopleInTheWay(x, y);
    for (int i = 0; gLevel.info && i < gLevel.info->portalCount; i++) {
        const Portal *p = &gPortals[gLevel.info->portalFirst + i];
        if (p->hide)
            continue;
        s32 half = p->dest < LEVEL_COUNT ? (s32)strlen(gLevels[p->dest].name) * 5 / 2 : 14;
        n += Covers(x, y, p->x, p->y, half < 14 ? 14 : half > 30 ? 30 : half);
    }
    for (int i = 0; gLevel.info && i < gLevel.info->nodeCount; i++) {   // (an ore pile lies in front of the feet: less)
        const NodeSpot *s = &gNodeSpots[gLevel.info->nodeFirst + i];
        if (Node_Out(i))
            n += Covers(x, y, s->x, s->y, 10) / 2;
    }
    return n;
}

// whoever stands where the
// hero or an actor will, and has no part in the scene, walks out of the picture round x = at, and back at the end
static bool WayOut(int i, int dir, s32 at)           // the floor goes on to the picture's edge (or the map's)
{
    s32 l, t, r, y;
    Npc_ArtBox(i, &l, &t, &r, &y);
    for (s32 q = (l + r) / 2; q > 4 && q < gLevel.pixelW - 4 && (dir < 0 ? q > at - 170 : q < at + 170); q += 4 * dir)
        if ((y = FloorBy(q, y, 12)) < 0)
            return false;
    return true;
}

static void SendAway(const SceneDef *d, u32 marks, s32 at, bool dark)
{
    u32 who = 0, left = 0;
    for (int i = 0; i < Npc_Count() && i < 32; i++) {
        s32 l, t, r, b;
        bool in = false;
        Npc_ArtBox(i, &l, &t, &r, &b);
        if (HasPart(d, i) || Npc_StageHidden(i))
            continue;
        for (int k = -1; k < 3; k++) {
            int m = k < 0 ? 0 : (s8)(marks >> (8 * k)) * 4 * sSide;
            s32 c = (l + r) / 2, y = FX_INT(gPlayer.body.y);
            sBody = k < 0 ? 13 : 19;
            in |= (k < 0 || m) && b - y < 60 && y - b < 60 &&
                  (Covers(at + m, b, c, b, 15) > 2 || (m > 0 ? c > at && c < at + m : c < at && c > at + m));
            sBody = 13;
        }
        if (!in)
            continue;
        int dir = (l + r) / 2 < at ? -1 : 1;
        who |= 1u << i;
        if (!WayOut(i, dir, at)) {
            dir = -dir;
            if (!WayOut(i, dir, at))
                dark = dark || !sThin;               // (nowhere to walk: all of the picture goes dark, nobody just goes)
        }
        if (dir < 0)
            left |= 1u << i;
    }
    if (!sThin && dark) {
        sThin = 1;
        return;
    }
    sStaged = true;
    for (int i = 0; i < Npc_Count() && i < 32; i++) {
        if (!(who >> i & 1))
            continue;
        if (dark)
            Npc_StageHide(i, true);
        else
            Npc_StageAway(i, left >> i & 1 ? -1 : 1, at);
    }
    sThin = dark ? 2 : 4;
    sAway = dark ? 0 : who;
    Log("scene: %s, who %x", dark ? "gone in the dark" : "they walk", (unsigned)who);
}

static bool SendHome(void)                           // they walk back in; those who can't: the dark at the end
{
    s32 at = FX_INT(gPlayer.body.x);
    bool any = false;
    for (int i = 0; i < Npc_Count() && i < 32; i++) {
        s32 l, t, r, b;
        if (!(sAway >> i & 1))
            continue;
        Npc_ArtBox(i, &l, &t, &r, &b);
        int dir = (l + r) / 2 < at ? -1 : 1;
        if (!WayOut(i, dir, at) && !WayOut(i, dir = -dir, at))
            continue;
        Npc_StageBack(i, dir);
        sAway &= ~(1u << i);
        any = true;
    }
    return any;
}

static u32 sMarks;                                   // the places the scene's last mark asked for
static s32 SideCost(s32 x, s32 y, u32 marks, int side)   // how bad those places are, seen from x
{
    s32 cost = 0;
    for (int k = 0; k < 3; k++) {
        int m = (s8)(marks >> (8 * k)) * 4 * side;
        if (!m)
            continue;
        s32 ax = x + m, ay = y, left, dy;
        int mid = 0;
        for (s32 q = x; q != ax && ay >= 0; q += m > 0 ? 4 : -4) {   // the floor on the way there
            ay = FloorBy(q, ay, 10);
            left = ax > q ? ax - q : q - ax;
            if (ay >= 0 && left >= 20 && (m < 0 ? -m : m) - left >= 24) {   // somebody between the two
                int c = PeopleInTheWay(q, ay);
                mid = c > mid ? c : mid;
            }
        }
        if (ay < 0 || ax < 20 || ax > gLevel.pixelW - 20)
            cost += 600;
        else {
            sBody = 19;
            dy = ay > y ? ay - y : y - ay;
            cost += 6 * (InTheWay(ax, ay) + mid) + dy + (dy > 12 ? 3 * (dy - 12) : 0);   // (level ground: all of them in the picture)
            sBody = 13;
        }
    }
    return cost;
}

static s32 PickMark(u32 marks)                       // -> the hero's x; sSide set
{
    s32 hx = FX_INT(gPlayer.body.x), hy = FX_INT(gPlayer.body.y), best = 1 << 30, at = hx;
    sSide = 1;
    sMarkCost = 0;
    if (!gPlayer.body.grounded)
        return hx;
    for (int dir = -1; dir <= 1; dir += 2) {
        s32 y = hy;
        for (int d = 0; d <= MARK_REACH; d += 4) {
            s32 x = hx + dir * d, fy = FloorBy(x, y, d ? 10 : 18);
            if (fy < 0 || x < 20 || x > gLevel.pixelW - 20)
                break;                               // (no further that way: a ledge, a wall, the map's end)
            y = fy;
            for (int side = 1; side >= -1; side -= 2) {
                s32 cost = 6 * InTheWay(x, y) + d / 4 + SideCost(x, y, marks, side);
                if (cost < best) {
                    best = cost;
                    at = x;
                    sSide = (s8)side;
                }
            }
        }
    }
    sMarkCost = best < 1 << 30 ? best : 0;
    Log("scene: mark %d -> %d side %d cost %d", (int)hx, (int)at, sSide, (int)best);
    return at;
}

// a line by somebody the hero stands in front of: first the hero steps aside, to the nearest place that shows
// them both, and turns to them. Scenes that place the hero themselves (SC_MARK, SC_HERO_AT / TO) keep their own places
#define ASIDE_REACH 72
static u8 sAsides;                                   // steps taken in this scene (two at the most)
static bool sAsideOn;                                // on the way now
static bool sOwnPlaces;                              // the scene sets the hero's place

static int Speaker(const char *name)                 // the one on the map who says it, nearest to the hero; -1: nobody there
{
    s32 hx = FX_INT(gPlayer.body.x), x, y, best = 1 << 30;
    int who = -1;
    for (int i = 0; name && i < Npc_Count(); i++) {
        const NpcPlace *pl = Npc_ShownPlace(i);
        if (!pl || Npc_StageHidden(i) || strcmp(gNpcs[pl->npc].name, name) || !Npc_StagePos(i, &x, &y))
            continue;
        s32 d = x > hx ? x - hx : hx - x;
        if (d < best) {
            best = d;
            who = i;
        }
    }
    return who;
}

static bool StepAside(const char *name)              // true: the hero is walking, the line waits
{
    s32 hx = FX_INT(gPlayer.body.x), hy = FX_INT(gPlayer.body.y), l, t, r, b, x, y;
    int i = sOwnPlaces || sPlaced ? -1 : Speaker(name);
    if (i < 0 || !Npc_StagePos(i, &x, &y)) {
        sAsideOn = false;
        return false;
    }
    if (sAsideOn) {                                  // there: turn to them
        sAsideOn = false;
        sHeroGoal = -1;
        gPlayer.facing = x < FX_INT(gPlayer.body.x) ? -1 : 1;
        return false;
    }
    if (sAsides >= 2 || gPlayer.state != PS_GROUND || !gPlayer.body.grounded)
        return false;
    BoxNow(i, &l, &t, &r, &b);
    s32 half = r - l < 24 ? 12 : (r - l) / 2, mid = (l + r) / 2;
    if (Covers(hx, hy, mid, b, half) <= 6)
        return false;
    s32 best = 6 * InTheWay(hx, hy) + 12 * Covers(hx, hy, mid, b, half), to = hx;
    for (int dir = -1; dir <= 1; dir += 2) {
        s32 fy = hy;
        for (int d = 4; d <= ASIDE_REACH; d += 4) {
            s32 at = hx + dir * d;
            fy = FloorBy(at, fy, 10);
            if (fy < 0 || at < 20 || at > gLevel.pixelW - 20 || Level_CollAt(at, fy - 12) == COLL_SOLID)
                break;                               // (a ledge, a wall, the map's end)
            s32 cost = 6 * InTheWay(at, fy) + 12 * Covers(at, fy, mid, b, half) + d / 2;
            if (cost < best) {
                best = cost;
                to = at;
            }
        }
    }
    sAsides++;
    Log("scene: aside %d -> %d for %s", (int)hx, (int)to, name);
    if (to == hx)
        return false;
    sHeroAct = to < hx ? SCH_LEFT : SCH_RIGHT;
    sHeroGoal = to;
    sHeroLeft = 120;                                 // (at the most)
    sStuck = 0;
    sHeroT = 0;
    sHeroWaits = false;
    return sAsideOn = true;
}

static void AutoOff(void)
{
    if (sAutoMine && gAutoHunt.enabled)
        AutoHunt_Toggle();
    sAutoMine = false;
    sAutoLeft = 0;
}

void Scene_Input(void *inp, bool autoDrives)
{
    PlayerInput *in = (PlayerInput *)inp;
    if (sAutoLeft > 0 && autoDrives) {               // auto-hunt hunts: its own input stands
        if (--sAutoLeft == 0)
            AutoOff();
        return;
    }
    u16 realHeld = in->held, realPressed = in->pressed;
    in->held = in->pressed = 0;
    in->cast = 0xFF;
    if (sHeroLeft <= 0)
        return;
    if (sHeroAct == SCH_DOWN && gPlayer.body.grounded) {
        sHeroLeft = 0;                               // down already
        return;
    }
    if (sHeroGoal >= 0) {                            // to the mark: there, a step past it, or no way on
        s32 d = sHeroGoal - FX_INT(gPlayer.body.x);
        sStuck = sHeroX == gPlayer.body.x ? sStuck + 1 : 0;
        sHeroX = gPlayer.body.x;
        if (sStuck > 20 || (sHeroAct == SCH_LEFT ? d >= -1 : d <= 1)) {
            sHeroLeft = 0;
            sHeroGoal = -1;
            return;
        }
    }
    if (sHeroWaits) {
        if (!(realHeld & KEY_A))
            sHeroArmed = true;
        else if (sHeroArmed && (realPressed & KEY_A))
            sHeroWaits = false;                      // this press is the first swing
        if (sHeroWaits)
            return;
    }
    sHeroLeft--;
    int t = sHeroT++;
    switch (sHeroAct) {
    case SCH_LEFT:   in->held = KEY_LEFT; break;
    case SCH_RIGHT:  in->held = KEY_RIGHT; break;
    case SCH_DOWN:   in->held = KEY_DOWN; break;
    case SCH_JUMP:   if (t == 0) in->pressed = in->held = KEY_B; else if (t < 8) in->held = KEY_B; break;
    case SCH_ATTACK: if (t % 24 == 0) in->pressed = in->held = KEY_A; break;   // a swing, then the next
    default: break;
    }
}

static int sDip;                                     // > 0: the closing dip coming back up
void Scene_DipTick(void)
{
    // a scene queued behind this one starts at once: the dip went on under it only when it ended, so all of
    // it played in the dark. It comes up under it; the new scene's own fade takes the screen over.
    if (sDip > 0) {
        sDip--;
        if (sScene < 0 || !sFade)
            setBrightness(1, -sDip);
    }
}

static void *sHog;                                   // test runs (hog=): blocks that leave this scene short of memory
static void Hog(bool on)
{
    while (!on && sHog) {
        void *next = *(void **)sHog;
        free(sHog);
        sHog = next;
    }
    while (on && gTest.hog && Log_HeapFreeKb() > gTest.hog) {
        void **p = malloc(2048);
        if (!p)
            break;
        *p = sHog;
        sHog = p;
    }
}

static void EndCommon(void)
{
    Hog(false);
    // whoever the story moves on or brings in now does it in the dark, not in plain sight
    bool dip = !Covered() && !sMistHold && (Npc_RefreshSeen() || sAway || sThin == 2 || sThin == 3);   // (sThin: those sent away are back)
    for (int b = 1; dip && b <= 16; b++) {
        setBrightness(1, -b);
        swiWaitForVBlank();
    }
    Reveal_Forget();
    Voice_End();
    Npc_PaceHome();                                  // walked home, not snapped there
    Demo_End();                                      // (a demonstration skipped half way: the hero back as they were)
    Player_AsPerson(false);
    sPaceWait = sMenu = false;
    sAskAt = sBodyEnd = -1;
    sHeroLeft = 0;
    sHeroWaits = false;
    AutoOff();
    Follower_Force(MOB_NONE);
    Mobs_Stage(MOB_NONE, 0);                         // a scene's monster goes with it
    setBrightness(1, 0);
    if (!sMistHold) {                                // (held: the vision after it lifts them, Scene_MistRelease)
        SetMist(0);
        Bars(false);
        Music_Scene(0);
    }
    if (sStaged && !sMistHold)
        Npc_ActorsOff();                             // everyone home, the actors gone
    sStaged = false;
    sCamWho = -1;
    sWalkWait = sExited = false;
    sCamMob = -1;
    sScene = -1;
    sSaying = false;
    Npc_Refresh();                                   // a flag the scene set may show / hide someone
    if (dip) {
        sDip = 16;
        setBrightness(1, -16);
    }
}

static int sPending2 = -1;                          // a second: a zone's ending after the quest's scene
static s16 sLater[3];                               //  and any after it: a third used to replace the second,
static u8 sLaterN;                                  // and the flags it would have set were lost
void Scene_Queue(int scene)
{
    if (sPending < 0)
        sPending = scene;
    else if (sPending2 < 0 || sPending2 == scene || sPending == scene) {
        if (sPending != scene)
            sPending2 = scene;
    } else {
        for (int i = 0; i < sLaterN; i++)
            if (sLater[i] == scene)
                return;
        if (sLaterN < sizeof sLater / sizeof *sLater)
            sLater[sLaterN++] = (s16)scene;
    }
}
// A lesson (Emberfoot's drill, Brann's classes) still
// shows the bars and keys it teaches.
static bool sLesson;
// (inbox 9: an ape walked up to Halvard and stood in him through his farewell) a story scene has its stage to
// itself; a lesson needs its monsters, and a scene whose camera looks for one shows it.
static bool sLooks;
bool Scene_Alone(void) { return sScene >= 0 ? !sLesson && !sLooks : Vision_Active(); }     // (Leira's mist too)
int Scene_HudOff(void) { return sScene < 0 ? 0 : sLesson ? 2 : 1; }

bool Scene_Uses(int npc)
{
    if (sScene < 0)
        return false;
    const SceneDef *d = &gScenes[sScene];
    for (int i = 0; i < d->count; i++) {
        const SceneCmd *c = &gSceneCmds[d->first + i];
        int k = (int)(intptr_t)c->s1;
        if (k == npc || (c->op == SC_ACTOR_AT && k >> 4 == npc))      // (another step's number may match: it only stays)
            return true;
    }
    return false;
}

bool Scene_Active(void) { return sScene >= 0 || sPending >= 0 || sPending2 >= 0; }
bool Scene_MistHeld(void) { return sMistHold && sScene < 0; }
void Scene_MistRelease(void)
{
    sMistHold = false;
    Npc_ActorsOff();
    Bars(false);
    Music_Scene(0);
}

static TextHold sSaid;                              // the line on screen
static const char *sSayMore;                        // what's left of it: a long line takes the next press for its next page
static const char *sSayWho;                         // ... and who says it

// SC_ASK: a menu of questions; each answer is the rows under its OPT, then the
// menu again, the asked ones grey. The way out (ASKEND) goes on with the scene.
static TextHold sAskHold;
#define ASK_Y 98
#define ASK_H 17

static void DrawSay(const SceneCmd *c, const char *text)
{
    if (c)
        sSayWho = c->s1;
    Ui_PagePanel();
    Text_FillRect(0, 41, 256, 151, TC_CLEAR);
    Text_Pill(8, 60, 240, 104, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_Draw(18, 66, sSayWho ? sSayWho : "", TC_GOLD);
    Voice_Speaker(sSayWho);                          // the words appear in the speaker's voice
    Reveal_Forget();                                 // (a line said again starts again)
    sSayMore = Reveal_Text(18, 66 + TEXT_LINE_H + 4, 220, text ? text : "", 7);
    Text_DrawRight(242, 176, "A \x81 next", TC_MUTED);
    Text_Draw(14, 176, "START: skip", TC_MUTED);
}

static void DrawMenu(void)
{
    Reveal_Clear();
    const SceneDef *d = &gScenes[sScene];
    const SceneCmd *ask = &gSceneCmds[d->first + sAskAt];
    Ui_PagePanel();
    Text_FillRect(0, 41, 256, 151, TC_CLEAR);
    Text_Pill(8, 46, 240, 46, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_Draw(18, 50, ask->s1 ? ask->s1 : "", TC_GOLD);
    if (ask->s2)
        Reveal_Text(18, 50 + TEXT_LINE_H + 2, 220, Text_Hold(&sAskHold, ask->s2), 2);
    for (int i = 0; i <= sAskN; i++) {
        const SceneCmd *o = &gSceneCmds[d->first + (i < sAskN ? sAskOpt[i] : sAskEnd)];
        bool sel = i == sAskSel, done = i < sAskN && (sAskDone & (1u << i));
        int y = ASK_Y + i * ASK_H;
        Text_Pill(12, y, 232, ASK_H - 2, sel ? TC_CHIP_ON : TC_CHIP_OFF, sel ? TC_GOLD : done ? TC_CHIP_OFF : TC_CHIP_EDGE);
        Text_DrawFit(18, y + 1, 220, o->s1 ? o->s1 : "", done ? TC_MUTED : i == sAskN ? TC_WHITE : TC_GOLD);
    }
}

static void OpenMenu(void)
{
    sMenu = true;
    sAskSel = sAskN;                                 // the first question not yet asked, else the way out
    for (int i = 0; i < sAskN; i++)
        if (!(sAskDone & (1u << i))) {
            sAskSel = i;
            break;
        }
    DrawMenu();
}

// the menu's input: true = something was chosen (the scene goes on from sStep)
static bool MenuInput(const UiTouch *t)
{
    const SceneDef *d = &gScenes[sScene];
    int pick = -1;
    if (t->down && t->x >= 12 && t->x < 244 && t->y >= ASK_Y && t->y < ASK_Y + (sAskN + 1) * ASK_H)
        pick = (t->y - ASK_Y) / ASK_H;
    else if (gUiKeysDown & KEY_A)
        pick = sAskSel;
    else if (gUiKeysDown & (KEY_UP | KEY_DOWN)) {
        int s = sAskSel + ((gUiKeysDown & KEY_DOWN) ? 1 : -1);
        if (s >= 0 && s <= sAskN) {
            sAskSel = s;
            DrawMenu();
        }
        return false;
    }
    if (pick < 0 || pick > sAskN)
        return false;
    sMenu = false;
    if (pick == sAskN) {                             // the way out
        sStep = sAskEnd + 1;
        sAskAt = -1;
        return true;
    }
    const SceneCmd *o = &gSceneCmds[d->first + sAskOpt[pick]];
    sStep = sAskOpt[pick] + 1;
    sBodyEnd = sStep + o->a;
    if (sAskDone & (1u << pick)) {                   // asked before: he says so, then says it again
        const SceneCmd *e = &gSceneCmds[d->first + sAskEnd];
        sSayWho = gSceneCmds[d->first + sAskAt].s1;
        DrawSay(NULL, e->s2 ? Text_Hold(&sSaid, e->s2) : "");
        sSaying = true;
        return false;
    }
    sAskDone |= (u8)(1u << pick);
    return true;
}

static void StartAsk(int at)
{
    const SceneDef *d = &gScenes[sScene];
    sAskAt = at;
    sAskN = 0;
    sAskDone = 0;
    int k = at + 1;
    while (k < d->count && gSceneCmds[d->first + k].op == SC_OPT) {
        if (sAskN < ASK_MAX)
            sAskOpt[sAskN++] = k;
        k += 1 + gSceneCmds[d->first + k].a;
    }
    sAskEnd = k;                                     // (the packer puts the ASKEND here)
    OpenMenu();
}

static void Open(void) { Ui_PagePanel(); }
static const UiPageDef gPageScene;

// (the bottom screen blank after an origin's opening, talk refused until another page opened)
// A scene that ends hands home with a page transition; the page swap waits for the cover. A scene queued on that frame
// (the world-boss banner waits for !Scene_Active, then queues Emberfoot's briefing) switched back to this page before
// the swap ran, so the swap closed "the old scene page" (Close: ending the new scene at once) and opened this page with
// no scene: a blank panel that owns the keys. Now Close leaves a scene alone while this page is the one opening, and a
// scene page with no scene and none to come goes home.

static u32 sLowKb;                                   // test runs: the least heap free while this scene plays
static void Finish(bool skipped)
{
    const SceneDef *d = &gScenes[sScene];
    if (gTest.on)
        Log("test: scene %d %s, lowest heap %lu KB", sScene, skipped ? "skipped" : "ended", (unsigned long)sLowKb);
    Save_RequestSoon();                              // the flags it set
    if (skipped)                                     // what the rest of the scene would have set
        for (int i = sStep; i < d->count; i++) {
            const SceneCmd *c = &gSceneCmds[d->first + i];
            if (c->op == SC_SET)
                Quest_SetFlag(c->a);
        }
    // skipping the talk isn't skipping the film it leads to (the ending is only told there): START skips that too
    for (int i = sStep; skipped && i < d->count; i++) {
        const SceneCmd *c = &gSceneCmds[d->first + i];
        if ((c->op == SC_IF && !Quest_Flag(c->a)) || c->op == SC_ELSE)
            i += (int)(intptr_t)c->s1;
        else if (c->op == SC_FILM) {
            Film_Request(c->s1);
            break;
        }
    }
    EndCommon();
    Ui_GoHome();
}

// no wait lasts for ever: true once this one (its count: what is left of it) has stood still for n frames
static bool Stalled(int count, int n)
{
    if (count != sWatch) {
        sWatch = count;
        sWatchT = 0;
    }
    if (++sWatchT < n)
        return false;
    sWatchT = 0;
    Log("scene: %d, step %d: a wait cut short", sScene, sStep);
    return true;
}

static void Update(const UiTouch *t)
{
    if (sScene < 0) {
        if (sPending < 0 && sPending2 < 0 && Ui_CurrentPage() == &gPageScene)
            Ui_GoHome();                             // (never left up blank)
        return;
    }
    const SceneDef *d = &gScenes[sScene];
    if (gUiKeysDown & KEY_START) {
        Finish(true);
        return;
    }
    if (!sSaying && !sMenu)                          // (perf, wave 4F) between lines (a walk-in, a wait):
        for (int i = sStep; i < d->count && i < sStep + 8; i++)   // the next speaker's voice read ahead (voice.c)
            if (gSceneCmds[d->first + i].op == SC_SAY) {
                Voice_Prefetch(gSceneCmds[d->first + i].s1);
                break;
            }
    if (sFadeLeft > 0) {                             // a fade in progress
        sFadeLeft--;
        sFade = sFadeTo + (sFade - sFadeTo) * sFadeLeft / (sFadeLeft + 1);
        if (!sFadeLeft) sFade = sFadeTo;
        setBrightness(1, sFade);
        return;
    }
    if (sWait > 0) { sWait--; return; }
    if (sHeroLeft > 0 || sAutoLeft > 0) {            // the hero is busy (Scene_Input counts the frames)
        if (sHeroWaits || !Stalled(sHeroLeft + sAutoLeft, 600))
            return;
        sHeroLeft = 0;
        sHeroGoal = -1;
        AutoOff();
    }
    bool press = t->down || (gUiKeysDown & KEY_A);
    if (Reveal_Tick(press))
        return;                                      // a press while the words appear: all of them, the voice cut
    if (sSaying) {
        if (!press)
            return;
        if (sSayMore && *sSayMore) {
            DrawSay(NULL, sSayMore);
            return;
        }
        sSaying = false;
    }
    if (sWalkWait) {                                 // someone walking to their mark
        if (Npc_StageBusy()) {
            if (!Stalled(-1, 1500))                  // (25 s: the longest walk there is, right across a town)
                return;
            Npc_StageSettle();
        }
        sWalkWait = false;
    }
    if (sPaceWait) {                                 // someone walking home first
        if (Npc_PaceBusy()) {
            if (!Stalled(-2, 600))
                return;
            Npc_PaceStop();
        }
        sPaceWait = false;
    }
    if (sMenu && !MenuInput(t))
        return;
    while (sStep < d->count) {
        if (sBodyEnd >= 0 && sStep >= sBodyEnd) {    // an answer said: the questions again
            sBodyEnd = -1;
            OpenMenu();
            return;
        }
        const SceneCmd *c = &gSceneCmds[d->first + sStep++];
        switch (c->op) {
        case SC_RISE: Mobs_Stage((MobId)(c->a < 0 ? MOB_NONE : c->a), (s32)(intptr_t)c->s1); break;
        case SC_SAY:
            if (StepAside(c->s1)) {
                sStep--;                             // (back here when they are there)
                return;
            }
            DrawSay(c, c->s2 ? Text_Hold(&sSaid, c->s2) : "");
            sSaying = true;
            return;
        case SC_WAIT: sWait = c->a; return;
        case SC_FADE_OUT: sFadeTo = -16; sFadeLeft = c->a > 0 ? c->a : 1; return;
        case SC_FADE_IN:  sFadeTo = 0;   sFadeLeft = c->a > 0 ? c->a : 1; return;
        case SC_SET:  Quest_SetFlag(c->a); Save_RequestSoon(); break;   // its quest is saved on arriving: this too
        case SC_CAMERA:
            sCamSpecies = (MobId)c->a;
            sCamMob = c->a < 0 ? -1 : FindMob((MobId)c->a);
            sWait = 40;                              // the camera glides over before anyone speaks
            return;
        case SC_MIST: SetMist(c->a); break;
        case SC_NPCS: Npc_Refresh(); break;
        case SC_PERSON: Player_AsPerson(c->a != 0); break;
        case SC_HERO:
            sHeroAct = (u8)(uintptr_t)c->s1;
            sHeroLeft = c->a;
            sHeroT = 0;
            sHeroWaits = sHeroAct == SCH_ATTACK;
            sHeroArmed = false;
            return;
        case SC_HURT: {                              // (Emberfoot's mace slips)
            s32 dmg = Player_MaxHp() * c->a / 100;
            if (dmg >= gPlayer.hp)
                dmg = gPlayer.hp - 1;
            if (dmg > 0) {
                gPlayer.hp -= dmg;
                DmgNum_Spawn(FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y) - gPlayer.body.h - 12, dmg, DMG_TAKEN);
            }
            sWait = 30;
            return;
        }
        case SC_USE:
            if (!Inv_Count((u16)c->a))
                Inv_Add((u16)c->a, 1);
            Player_UseItem((u16)c->a);
            sWait = 40;
            return;
        case SC_AUTO:
            if (!gAutoHunt.enabled) {
                AutoHunt_Toggle();
                sAutoMine = true;
            }
            sAutoLeft = c->a;
            return;
        case SC_TIP:                                 // what the scene just taught: no card for it later
            for (int i = 0; i < gGuideTipCount; i++)
                if (!strcmp(gGuideTips[i].title, c->s1))
                    Guide_MarkSeen(i);
            break;
        case SC_FOLLOW:
            // a cameo: they pop in at your side, unless they're standing on this map already (an NPC here): then
            // they just speak from where they are
            if (c->a >= 0 && Npc_HereNamed(gMobNames[c->a]))
                break;
            if (c->a >= 0 && !Gfx_Mob((MobId)c->a) && Npc_StageRoom())
                sStaged = true;                              // (whoever made room comes back at its end)
            if (c->a >= 0 && !Covered())                     // always: they used to pop in
                Follower_Arrive((MobId)c->a);                // walks up from a little way off
            else
                Follower_Force(c->a < 0 ? MOB_NONE : (MobId)c->a);
            if (c->a >= 0) {
                sWait = Covered() ? 30 : 80;
                return;
            }
            break;
        case SC_LEAVE: Follower_Leave(); break;
        case SC_PACE:
            Npc_Pace((int)(uintptr_t)c->s1, c->a);
            if (c->a <= 0 && Npc_PaceBusy()) {
                sPaceWait = true;
                return;
            }
            break;
        case SC_ASK: StartAsk(sStep - 1); return;
        case SC_DEMO:
            if (c->a >= 0)
                Demo_Start((u8)c->a, (u16)(uintptr_t)c->s1);
            else
                Demo_End();
            sWait = 20;
            return;
        case SC_WALK: {
            int w = Who(c);
            if (w < 0)
                break;
            sStaged = true;
            Npc_StageWalk(w, c->a);
            sWalkWait = true;
            return;
        }
        case SC_FACE:
            if (Who(c) == -1 && c->a)
                gPlayer.facing = c->a < 0 ? -1 : 1;
            if (Who(c) >= 0) {
                sStaged = true;
                Npc_StageFace(Who(c), c->a);
            }
            break;
        case SC_MARK: {
            if (!sMarked && !gPlayer.body.grounded && sLand < 30) {   // on a rope, or still falling: down first (4 s at most)
                sLand++;
                sHeroAct = SCH_DOWN;
                sHeroGoal = -1;
                sHeroLeft = 8;
                sHeroT = 0;
                sHeroWaits = false;
                sStep--;
                return;
            }
            if (!sMarked) {
                u32 marks = sMarks = (u32)(uintptr_t)c->s1;
                sWithout = sThin == 1 ? d : NULL;
                s32 x = FX_INT(gPlayer.body.x), to = PickMark(marks);
                if (sThin == 1) {
                    SendAway(d, marks, to, true);
                } else if (sMarkCost >= CROWDED && !sThin && !Covered()) {
                    int with = sMarkCost;
                    sWithout = d;
                    to = PickMark(marks);
                    if (sMarkCost < with - 12)
                        SendAway(d, marks, to, false);
                    sWithout = NULL;
                    if (!sThin)
                        to = PickMark(marks);        // (no better without them: they stay)
                    if (sThin == 1) {
                        sFadeTo = -16;
                        sFadeLeft = 12;
                        sStep--;
                        return;
                    }
                }
                sWithout = NULL;
                sMarked = sPlaced = true;
                if (to - x > 3 || x - to > 3) {
                    sHeroAct = to < x ? SCH_LEFT : SCH_RIGHT;
                    sHeroGoal = to;
                    sHeroLeft = 200;                 // (at the most)
                    sStuck = 0;
                    sHeroT = 0;
                    sHeroWaits = false;
                    sStep--;                         // (back here when they are there)
                    return;
                }
            }
            sHeroGoal = -1;
            gPlayer.facing = sSide;
            sMarked = false;                         // (another mark in the same scene: chosen anew)
            if (sThin == 2) {
                sThin = 3;
                sFadeTo = 0;
                sFadeLeft = 12;
                return;
            }
            if (sThin == 4 && Npc_StageBusy()) {
                sWalkWait = true;                    // (until the last of them is out of the picture)
                return;
            }
            break;
        }
        case SC_PAN:
            sCamWho = Who(c);
            if (sCamWho < 0)
                sCamWho = -1;
            sCamMob = -1;
            sCamBoth = c->a;
            sWait = 40;
            return;
        case SC_EMOTE:
            if (Who(c) >= -1) {
                Npc_Emote(Who(c), (char)c->a, 60);
                sWait = 50;
                return;
            }
            break;
        case SC_HIDE:
            if (Who(c) >= 0) {
                sStaged = true;
                if (c->a)
                    Npc_StageHide(Who(c), true);
                else if (MeetOf(Who(c)) >= 0) {          // from somewhere else in town: off again
                    if (Covered()) {
                        Npc_StageHide(Who(c), true);
                        break;
                    }
                    sCamWho = -1;
                    Npc_StageExit(Who(c), 0);
                    sWalkWait = true;
                    return;
                } else {
                    Npc_StageHome(Who(c));               // (one who walked off walks back)
                    if (Covered())
                        break;
                    sWalkWait = true;
                    return;
                }
            }
            break;
        case SC_MUSIC: Music_Scene(c->a < 0 ? 0 : gSceneSongs[c->a]); break;
        case SC_BARS: Bars(c->a != 0); break;
        case SC_IF:
            if (!Quest_Flag(c->a))
                sStep += (int)(intptr_t)c->s1;       // to its else (or past its end)
            break;
        case SC_ELSE: sStep += (int)(intptr_t)c->s1; break;   // the if's rows ran: past the else's
        case SC_ACTOR: {
            int k = (int)(intptr_t)c->s1, slot = k & 15, dx = ((k >> 4) - 1024) * sSide;
            sStaged = true;
            bool here = Npc_ActorIndex(slot) >= 0;           // (only a new look for one already on)
            s32 ax = FX_INT(gPlayer.body.x) + dx;
            if (ax < 24 || ax > gLevel.pixelW - 24) {        // the hero at the map's edge: the other side of
                ax -= 2 * dx;                                // them (Leira stood off screen in her second vision)
                if (sPlaced)                                 // and the rest of the scene the other way round too
                    sSide = (s8)-sSide;
            }
            int i = Npc_ActorOn(slot, c->a, ax, FX_INT(gPlayer.body.y));
            if (i < 0)
                break;
            Npc_StageFace(i, 0);
            if (Covered() || here)
                break;
            Npc_StageEnter(i);                               // nobody pops in: they walk on
            sWalkWait = true;
            if (sStep < d->count && gSceneCmds[d->first + sStep].op == SC_ACTOR)
                break;                                       // (two of them: together)
            return;
        }
        case SC_ACTOR_AT: {
            int k = (int)(intptr_t)c->s1, slot = k & 15, at = Npc_StageIndex(k >> 4);
            s32 x, y;
            sStaged = true;
            if (at < 0 || !Npc_StagePos(at, &x, &y)) {
                x = FX_INT(gPlayer.body.x) + 48;
                y = FX_INT(gPlayer.body.y);
            } else
                Npc_StageHide(at, true);
            int i = Npc_ActorOn(slot, c->a, x, y);
            if (i >= 0)
                Npc_StageFace(i, 0);
            break;
        }
        case SC_MEET: {                              // where the hero can be seen too: they come over
            int w = Who(c), a = c->a, slot = NPC_ACTOR_MAX - 1;
            s32 x, y, hx = FX_INT(gPlayer.body.x), hy = FX_INT(gPlayer.body.y), left = hx - 128;
            if (w < 0 || !Npc_StagePos(w, &x, &y))
                break;
            left = left > gLevel.pixelW - 256 ? gLevel.pixelW - 256 : left < 0 ? 0 : left;
            int dir = x < hx ? -1 : 1;
            if (x > left + 16 && x < left + 240 && y - hy < 100 && hy - y < 100) {   // in the picture with the hero
                if (a > 0)
                    gPlayer.facing = sSide = (s8)dir;
                break;
            }
            if (a > 0) {
                if (sPlaced && SideCost(hx, hy, sMarks, dir) > SideCost(hx, hy, sMarks, sSide) + 12)
                    dir = sSide;                     // (less room on the side they live on)
                gPlayer.facing = sSide = (s8)dir;
            } else {                                 // (the second of two: the hero between them)
                dir = -sSide;
                a = -a;
            }
            while (slot >= 0 && Npc_ActorIndex(slot) >= 0)
                slot--;
            if (slot < 0)
                break;
            sStaged = true;
            Npc_StageHide(w, true);                  // (out of the picture: nobody sees it)
            int i = Npc_ActorOn(slot, (int)(intptr_t)c->s1, hx + dir * a, hy);
            if (i < 0) {
                Npc_StageHide(w, false);
                break;
            }
            sMeet[slot] = (s16)((int)(intptr_t)c->s1 + 1);
            Npc_StageFace(i, 0);
            Log("scene: %s comes over, side %d", gNpcs[(int)(intptr_t)c->s1].name, dir);
            if (Covered())
                break;
            Npc_StageEnter(i);
            sWalkWait = true;
            return;
        }
        case SC_LOOK: Npc_ActorLook((int)(intptr_t)c->s1, c->a); sWait = 10; return;
        case SC_ACTOR_OFF:
            if (!sExited && !Covered()) {                    // nobody pops out: they walk off first
                sCamWho = -1;
                for (int k = 0; k < NPC_ACTOR_MAX; k++)
                    Npc_StageExit(Npc_ActorIndex(k), 0);
                SendHome();                          // (as the actors walk off)
                sExited = sWalkWait = true;
                sStep--;
                return;
            }
            sExited = false;
            memset(sMeet, 0, sizeof sMeet);
            Npc_ActorsOff();
            break;
        case SC_STEP:
        case SC_LEAVE_PX:
        case SC_EXIT: {
            int w = Who(c);
            if (w < 0)
                break;
            sStaged = true;
            if (c->op == SC_STEP)
                Npc_StageStep(w, c->a);
            else if (c->op == SC_LEAVE_PX)
                Npc_StageLeave(w, c->a);
            else {
                if (sCamWho == w)
                    sCamWho = -1;                            // (the camera stays with the hero, so they do go out of sight)
                s32 wx, wy;
                int way = c->a;
                if (way >= 2)                               // past the hero and off on the other side
                    way = Npc_StagePos(w, &wx, &wy) && wx > FX_INT(gPlayer.body.x) ? -1 : 1;
                Npc_StageExit(w, way);
                Npc_StageRun(w, c->a == 3 ? 2 : 0);
            }
            sWalkWait = true;
            if (c->op == SC_EXIT && sStep < d->count && gSceneCmds[d->first + sStep].op == SC_EXIT)
                break;                                       // (together)
            return;
        }
        case SC_MIST_HOLD: sMistHold = true; break;
        case SC_POSE:                                // they keep it till the next, or a = 0
            if (Who(c) >= 0) {
                sStaged = true;
                Npc_StagePose(Who(c), c->a);
            }
            break;
        case SC_FEEL:
            Sfx_Play((SfxId)(c->a & 0xFF));
            if (c->a >> 8)
                Feel_Shake((u8)(c->a >> 8), 14);
            break;
        case SC_PUFF: {
            s32 x, y;
            if (Who(c) >= 0 && Npc_StagePos(Who(c), &x, &y))
                Fx_Spawn(FX_DUST, x + c->a, y - 5, c->a < 0);
            break;
        }
        case SC_HERO_AT:                             // (the scene has faded out, or they are off the picture)
            gPlayer.body.x = FX_FROM(c->a);
            gPlayer.body.y = FX_FROM((int)(intptr_t)c->s1);
            gPlayer.body.vx = gPlayer.body.vy = 0;
            gPlayer.body.rampDy = 0;
            break;
        case SC_HERO_TO: {                           // a scene that knows its map: Valderoth taken between two riders
            s32 d = c->a - FX_INT(gPlayer.body.x);
            if (d >= -3 && d <= 3)
                break;
            sHeroAct = d < 0 ? SCH_LEFT : SCH_RIGHT;
            sHeroGoal = c->a;
            sHeroLeft = 200;                         // (at the most)
            sStuck = 0;
            sHeroT = 0;
            sHeroWaits = false;
            return;
        }
        case SC_ACTOR_IN: {
            int k = (int)(intptr_t)c->s1;
            sStaged = true;
            int i = Npc_ActorOn(k & 15, c->a, k >> 5, FX_INT(gPlayer.body.y));
            if (i >= 0) {
                Npc_StageFace(i, 0);
                Npc_StageBack(i, k & 16 ? 1 : -1);
                Npc_StageRun(i, 0);
                sWalkWait = true;
            }
            if (sStep < d->count && gSceneCmds[d->first + sStep].op == SC_ACTOR_IN)
                break;                               // (two of them: together)
            return;
        }
        case SC_CLIMB:                               // (the Unsteady Tower)
        case SC_TOPPLE:
        case SC_DROP: {
            int w = Who(c);
            if (w < 0)
                break;
            sStaged = true;
            if (c->op == SC_CLIMB)
                Npc_StageClimb(w, c->a);
            else {                                   // (the scene goes on while it falls: whoever is there can jump)
                Npc_StageFall(w, c->op == SC_TOPPLE ? c->a : 0, c->op == SC_DROP ? c->a : 0);
                break;
            }
            sWalkWait = true;
            return;
        }
        case SC_FILM:                                // the main loop plays it (Film_RunPending), then
            Hog(false);
            Film_Request(c->s1);                     // the scene goes on (no file: it just goes on)
            sWait = 1;
            return;
        case SC_GESTURE: {                           // once through; on with the scene when the pose is reached
            int w = Who(c), f = 0;
            if (w >= 0) {
                sStaged = true;
                f = Npc_StageGesture(w, c->a);
            } else if (w == -2 && Follower_On() && (int)(intptr_t)c->s1 < SCENE_HERO &&
                       !strcmp(gNpcs[(int)(intptr_t)c->s1].name, gMobNames[Follower_Species()]))
                f = Follower_Gesture(c->a);          // (Sir Emberfoot at your side)
            if (!f)
                break;
            sWait = f;
            return;
        }
        case SC_OPT: sStep += c->a; break;           // (not reached in order: answers play from the menu)
        case SC_ASKEND: sAskAt = -1; break;
        }
    }
    Finish(false);
}

static void Close(void)
{
    if (sScene < 0 || Ui_CurrentPage() == &gPageScene)
        return;                                      // Finish() already ran / the page reopens for the next scene
    const SceneDef *d = &gScenes[sScene];
    for (int i = sStep; i < d->count; i++) {
        const SceneCmd *c = &gSceneCmds[d->first + i];
        if (c->op == SC_SET)
            Quest_SetFlag(c->a);
    }
    Save_RequestSoon();
    EndCommon();
}

static const UiPageDef gPageScene = { Open, Update, Close, NULL, true };

void Scene_Tick(void)
{
    if (gTest.on && sScene >= 0) {
        u32 kb = Log_HeapFreeKb();
        sLowKb = kb < sLowKb ? kb : sLowKb;
        Hog(true);
    }
    if (sPending < 0 && sPending2 >= 0) {
        sPending = sPending2;
        sPending2 = -1;
        if (sLaterN) {
            sPending2 = sLater[0];
            memmove(sLater, sLater + 1, --sLaterN * sizeof *sLater);
        }
    }
    if (sPending < 0 || sScene >= 0 || Npc_Talking() || Ui_IsPushed())
        return;                                      // after the talk bubble has closed
    sScene = sPending;
    sPending = -1;
    // a story boss just fell, his art still up: his song is over anyway, and a Necromancer had 25 KB left here
    if (Log_HeapFreeKb() < 48 && Music_BossSong() && Music_EvictHold())
        Music_RoomAgain();
    if (gTest.on)
        Log("test: scene %d begins, heap free %lu KB", sScene, (unsigned long)(sLowKb = Log_HeapFreeKb()));
    sStep = 0;
    Hog(true);
    sLesson = sLooks = sMarked = false;
    sSide = 1;
    sHeroGoal = -1;
    sLand = sThin = 0;
    sPlaced = sAsideOn = sOwnPlaces = false;
    sAsides = 0;
    sAway = 0;
    memset(sMeet, 0, sizeof sMeet);
    sWithout = NULL;
    for (int i = 0; i < Npc_Count(); i++)
        Npc_StageRun(i, 0);
    sWatchT = 0;
    for (int i = 0; i < gScenes[sScene].count; i++) {
        u8 op = gSceneCmds[gScenes[sScene].first + i].op;
        sLooks |= op == SC_CAMERA;
        sOwnPlaces |= op == SC_MARK || op == SC_HERO_AT || op == SC_HERO_TO;
        sLesson |= op == SC_HURT || op == SC_USE || op == SC_AUTO || op == SC_TIP || op == SC_DEMO;
    }
    if (!sLesson)
        Sfx_SkillFree();                             // the fight's cast sounds go as they fall silent: room for the song and the voices
    sWait = sFadeLeft = 0;
    sFade = 0;
    // a vision's talk ran straight into this
    // scene: whoever its mist held on stage goes now. Before, only a scene that staged someone itself cleared them
    if (sMistHold)
        Npc_ActorsOff();
    // the strollers go before anyone else comes: in the dark if one of them is in the picture
    if (Folk_Seen() && !Covered()) {
        for (int b = 1; b <= 16; b++) {
            setBrightness(1, -b);
            swiWaitForVBlank();
        }
        Folk_Leave();
        if (gSceneCmds[gScenes[sScene].first].op == SC_FADE_OUT)
            sFade = -16;                             // (it opens in the dark anyway)
        else
            sWait = sDip = 16;
    }
    Folk_Leave();
    sSaying = sMenu = sPaceWait = sWalkWait = sMistHold = false;
    sAskAt = sBodyEnd = -1;
    Ui_SwitchPage(&gPageScene);
}
