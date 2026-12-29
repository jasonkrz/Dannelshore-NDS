#include "companion.h"
#include "gearpower.h"
#include "skill.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "autohunt.h"
#include "bossfight.h"
#include "combat.h"
#include "fixed.h"
#include "follower.h"
#include "fx.h"
#include "gfx.h"
#include "inventory.h"
#include "level.h"
#include "mob.h"
#include "pet.h"
#include "physics.h"
#include "player.h"
#include "save.h"
#include "scene.h"
#include "testmode.h"
#include "log.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

_Static_assert(COMPANION_COUNT <= COMP_MAX, "companions.json: more pets than the save holds");
_Static_assert(sizeof(CompanionSave) == 276, "CompanionSave is v81's layout");

static CompanionSave S = { .active = 0xFF };

// ------------------------------------------------------------------ the collection

bool Companion_Owned(int id) { return id >= 0 && id < COMPANION_COUNT && (S.owned[id >> 3] & (1u << (id & 7))); }

int Companion_Count(void)
{
    int n = 0;
    for (int i = 0; i < COMPANION_COUNT; i++)
        n += Companion_Owned(i);
    return n;
}

int Companion_Active(void) { return S.active < COMPANION_COUNT && Companion_Owned(S.active) ? S.active : -1; }

// Animal Training (petcare.c) raises a pet's level; every bonus is read through Companion_Scale.
int Companion_Level(int id) { return id >= 0 && id < COMPANION_COUNT && S.level[id] > 1 ? S.level[id] : 1; }
// +2 % of the level-1 bonus a level past 1, rounded: Lv 10 = 1.18x. The top combat pet is
// already worth a little more than the best accessory at Lv 1, so a maxed one
// stays about one strong accessory plus a bit. Was 10 % (1.9x at Lv 10).
#define LV_STEP_PCT 2
s32 Companion_Scale(int id, s32 v) { return (v * (100 + (Companion_Level(id) - 1) * LV_STEP_PCT) + 50) / 100; }

// The pet XP a level takes (one byte each in the save): 35 at Lv 1 .. 155 at Lv 9
int Companion_XpToNext(int lv) { return 20 + 15 * lv; }

int Companion_Xp(int id) { return id >= 0 && id < COMPANION_COUNT ? S.xp[id] : 0; }

// Pet XP from Animal Training (petcare.c): levels up to the cap the skill allows (Companion_LevelCap)
bool Companion_GainXp(int id, int xp)
{
    if (id < 0 || id >= COMPANION_COUNT || !Companion_Owned(id) || xp <= 0)
        return false;
    int lv = Companion_Level(id), cap = Companion_LevelCap(), x = S.xp[id] + xp;
    bool up = false;
    while (lv < cap && x >= Companion_XpToNext(lv)) {
        x -= Companion_XpToNext(lv);
        lv++;
        up = true;
    }
    // (on "Pet XP +44 (at its cap)" at Lv 2: "look into it") at Animal Training's cap the XP still
    // fills the bar, up to one short of the next level, so it levels as soon as Training raises the cap (it was thrown
    // away: "+44" that went nowhere). At COMP_LEVEL_MAX there is no next level: nothing kept.
    if (lv >= COMP_LEVEL_MAX)
        x = 0;
    else if (lv >= cap && x >= Companion_XpToNext(lv))
        x = Companion_XpToNext(lv) - 1;
    S.level[id] = (u8)lv;
    S.xp[id] = (u8)(x > 255 ? 255 : x);
    if (up) {
        Player_RecalcStats();
        Save_RequestSoon();
    }
    return up;
}

// A Hunter pet's strike, every HUNT_CD frames at Lv 1, 12 fewer a level: 5.0 s .. 3.2 s at Lv 10
int Companion_HuntCd(int id) { return HUNT_CD - 12 * (Companion_Level(id) - 1); }

int Companion_ByEgg(u16 item)
{
    for (int i = 0; i < COMPANION_COUNT; i++)
        if (gCompanions[i].egg == item)
            return i;
    return -1;
}

bool Companion_EggWanted(u16 item)
{
    int id = Companion_ByEgg(item);
    return id < 0 || (!Companion_Owned(id) && !Inv_Count(item) && !Nest_Holds(item));
}

int Companion_MilestoneNext(void)
{
    int n = Companion_Count();
    for (int i = 0; i < COMP_MILESTONES; i++)
        if (n < gCompMilestones[i].need)
            return gCompMilestones[i].need;
    return 0;
}

static void Grants(void);

bool Companion_Give(int id, bool toast)
{
    if (id < 0 || id >= COMPANION_COUNT || Companion_Owned(id))
        return false;
    S.owned[id >> 3] |= (u8)(1u << (id & 7));
    if (toast) {
        char b[48];
        snprintf(b, sizeof b, "New pet: %s", gCompanions[id].name);
        Ui_Toast(b, TC_GREEN);
    }
    Grants();
    Player_RecalcStats();
    Save_RequestSoon();
    return true;
}

static void Grants(void)                        // the collection milestones' own pets
{
    int n = Companion_Count();
    for (int i = 0; i < COMPANION_COUNT; i++)
        if (gCompanions[i].source == CSRC_COLLECTION && n >= gCompanions[i].grantAt && !Companion_Owned(i)) {
            Companion_Give(i, true);
            return;                             // (Give comes back here for the next)
        }
}

bool Companion_UseEgg(u16 item)
{
    int id = Companion_ByEgg(item);
    if (id < 0)
        return false;
    if (Companion_Owned(id)) {
        Ui_Toast("Already in your menagerie", TC_MUTED);
        return false;
    }
    Ui_Toast("Hatches in the Croft's Pet House", TC_WHITE);
    return false;
}

// ------------------------------------------------------------------ the nests

static NestSave sNest[PET_NESTS];
static const u16 kNestMin[5] = { 5, 15, 30, 180, 720 };         // minutes, by the pet's rarity (common .. legendary)

static u32 NestNow(void) { return (u32)time(NULL); }

int Nest_Egg(int slot)
{
    if (slot < 0 || slot >= PET_NESTS || !sNest[slot].egg)
        return -1;
    for (int i = 0; i < COMPANION_COUNT; i++)
        if (gCompanions[i].egg != ITEM_NONE && gItemHash[gCompanions[i].egg] == sNest[slot].egg)
            return gCompanions[i].egg;
    return -1;
}

u32 Nest_Time(u16 egg)
{
    int id = Companion_ByEgg(egg);
    if (id < 0)
        return 0;
    return gTest.nest ? gTest.nest : kNestMin[gCompanions[id].rarity < 5 ? gCompanions[id].rarity : 4] * 60u;
}

u32 Nest_Left(int slot)
{
    int egg = Nest_Egg(slot);
    if (egg < 0)
        return 0;
    u32 now = NestNow();
    if (sNest[slot].at > now)                   // the clock went back: from now
        sNest[slot].at = now;
    u32 end = sNest[slot].at + Nest_Time((u16)egg);
    return end > now ? end - now : 0;
}

bool Nest_Holds(u16 egg)
{
    for (int i = 0; i < PET_NESTS; i++)
        if (Nest_Egg(i) == egg)
            return true;
    return false;
}

bool Nest_Put(int slot, u16 egg)
{
    int id = Companion_ByEgg(egg);
    if (slot < 0 || slot >= PET_NESTS || Nest_Egg(slot) >= 0 || id < 0 || Companion_Owned(id) || Nest_Holds(egg) ||
        !Inv_Take(egg, 1))
        return false;
    sNest[slot] = (NestSave){ gItemHash[egg], NestNow() };
    Save_RequestSoon();
    return true;
}

int Nest_Hatch(int slot)
{
    int egg = Nest_Egg(slot);
    if (egg < 0 || Nest_Left(slot))
        return -1;
    int id = Companion_ByEgg((u16)egg);
    sNest[slot] = (NestSave){ 0 };
    Companion_Give(id, true);                   // (another hero's the same pet meanwhile: it is the account's already)
    Save_RequestSoon();
    return id;
}

void Nest_Capture(NestSave s[PET_NESTS]) { memcpy(s, sNest, sizeof sNest); }

void Nest_Apply(const NestSave *s)
{
    if (s)
        memcpy(sNest, s, sizeof sNest);
    else
        memset(sNest, 0, sizeof sNest);
}

static void Drop(void);

void Companion_SetActive(int id)
{
    if (id >= 0 && !Companion_Owned(id))
        return;
    if (id != Companion_Active())
        Drop();
    S.active = id < 0 ? 0xFF : (u8)id;
    Player_RecalcStats();
    Save_RequestSoon();
}

// ------------------------------------------------------------------ bonuses

void Companion_AddMods(StatBlock *s)
{
    int a = Companion_Active();
    if (a >= 0) {
        const CompanionDef *d = &gCompanions[a];
        for (int i = 0; i < d->modCount; i++)
            s->v[d->mods[i].stat] += (Companion_Scale(a, d->mods[i].value) * (100 + gPw[PWX_PET_BONUS]) + 50) / 100;   // Kinship
    }
    int n = Companion_Count();
    for (int i = 0; i < COMP_MILESTONES; i++)
        if (n >= gCompMilestones[i].need)
            Stats_Add(s, gCompMilestones[i].mods, gCompMilestones[i].count);
}

int Companion_AilResist(u8 kind)
{
    int a = Companion_Active();
    return a >= 0 && kind < 8 && (gCompanions[a].ailMask & (1u << kind)) ? Companion_Scale(a, gCompanions[a].ailPct) : 0;
}
int Companion_PotionPct(void) { int a = Companion_Active(); return a >= 0 ? Companion_Scale(a, gCompanions[a].potionPct) : 0; }
int Companion_WardPct(void) { int a = Companion_Active(); return a >= 0 ? Companion_Scale(a, gCompanions[a].wardPct) : 0; }
int Companion_RestedPct(void) { int a = Companion_Active(); return a >= 0 ? Companion_Scale(a, gCompanions[a].restedPct) : 0; }

// ------------------------------------------------------------------ the pet at your side
// Walks like a quest follower (follower.c: a body on the ground, walk / stand with a wide gap between the two, a
// stride per distance walked, pops over to another floor or when far behind); a flier floats at the hero's shoulder.

#define BEHIND      34          // px behind the hero (a quest follower stands at 26: it stands a little further back)
#define WALK_START  14
#define WALK_STOP   2
#define STILL_HOLD  8
#define WALK_REF    346
#define HALF_W      6
#define BODY_H      20
#define FAR_X       180
#define FLOOR_DY    16
#define POP_WAIT    40
#define LOAD_WAIT   20          // frames after a map change before it asks for a slot (the map's townsfolk first)
#define HUNT_RANGE  90          // a hunter goes for a monster this close to the hero ...
#define HUNT_DY     24          // ... on the hero's floor
#define DASH_SPEED  (4 * 256)
#define DASH_MAX    45
#define FLY_UP      28          // a flier floats this far over the hero's feet

static struct {
    bool on;                    // out on this map, its sprite loaded
    bool mine;                  // it loaded its species (so it gives the slot back); false: the map had it already
    MobId sp;
    s8 id;
    Body body;
    s32 x, y;                   // feet px (a flier: where it floats)
    s32 fx, fy;                 // a flier's position, 1/256 px
    s8 dir;
    u8 anim, step, tick;
    u32 stride;
    bool walking;
    u8 still, settle, wait;
    u16 cd;                     // a hunter's strike
    s8 dash;                    // the mob it dashes at + 1 (0: none)
    u8 dashT, hop;
} C = { .id = -1 };

bool Companion_Shown(void) { return C.on; }

static void Hide(void) { Gfx_Hide(OAM_COMPANION); }

static bool SpeciesInUse(MobId sp)              // by anything but the pet (the map's monsters, the others at your side)
{
    if (Pet_Species() == sp || Follower_Species() == sp)
        return true;
    for (int i = 0; i < gMobCount; i++)
        if (gMobs[i].species == sp && gMobs[i].state != MS_DEAD)
            return true;
    return false;
}

static void Drop(void)                          // off the map: its slot goes back (when it's the pet's own)
{
    if (C.on && C.mine && !SpeciesInUse(C.sp))
        Gfx_DropMob(C.sp);
    if (C.on)
        Hide();
    C.on = false;
    C.mine = false;
}

bool Companion_GiveRoom(void)
{
    if (!C.on || !C.mine)
        return false;
    Drop();
    C.wait = 120;
    return true;
}

void Companion_OnMapChange(void)
{
    Drop();
    C.wait = LOAD_WAIT;
}

static void SetAnim(u8 a)
{
    if (C.anim != a) {
        C.anim = a;
        C.step = C.tick = 0;
        C.stride = 0;
    }
}

static void PlaceBy(s32 px, s32 py)
{
    s32 x = px - gPlayer.facing * BEHIND;
    bool ok = x > 8 && x < gLevel.pixelW - 8 && Body_FloorAt(x, py) && Level_CollAt(x, py - 1) != COLL_SOLID;
    C.x = ok ? x : px;
    C.y = py;
    C.body = (Body){ .x = FX_FROM(C.x), .y = FX_FROM(C.y), .halfW = HALF_W, .h = BODY_H, .grounded = true,
                     .dropRowY = -1 };
    C.fx = C.x * 256;
    C.fy = (C.y - FLY_UP) * 256;
    C.dir = gPlayer.facing;
    C.walking = false;
    Fx_Spawn(FX_DUST, C.x, C.y - 8, false);
}

static bool GroundAhead(s8 d)
{
    s32 feet = C.y, ahead = C.x + d * (HALF_W + 2);
    return (feet & (TILE_SIZE - 1)) || Body_FloorAt(ahead, feet) || Body_RampAhead(ahead, feet, d, false);
}

static s32 Walk(s8 d, s32 v)
{
    s32 x0 = C.body.x;
    C.body.vx = d && GroundAhead(d) ? d * v : 0;
    Body_Step(&C.body, true);
    C.x = FX_INT(C.body.x);
    C.y = FX_INT(C.body.y);
    return abs_s32(C.body.x - x0);
}

static bool Away(void)                          // it stays home: no map, a boss fight on, a scene
{
    return !gLevel.info || BossFight_Current() >= 0 || Scene_Active();
}

// A hunter's mark: the nearest live monster near the hero on their floor, not a boss or a boss's add, with more than
// 1 HP (it never lands the killing blow). Unattended auto-hunt: it doesn't hunt.
static int HuntTarget(s32 px, s32 py)
{
    if (AutoHunt_Unattended())
        return -1;
    int best = -1;
    s32 bd = HUNT_RANGE + 1;
    for (int i = 0; i < gMobCount; i++) {
        const Mob *m = &gMobs[i];
        if (!Mobs_Alive(i) || m->boss || m->add || m->hp <= 1 || m->lured)
            continue;
        s32 mx = FX_INT(m->body.x), my = FX_INT(m->body.y);
        s32 d = abs_s32(mx - px);
        if (d < bd && abs_s32(my - py) <= HUNT_DY) {
            bd = d;
            best = i;
        }
    }
    return best;
}

static void Strike(int t)
{
    const CompanionDef *d = &gCompanions[C.id];
    // a nip: small jaws, the blow lands when they shut (skill.c's bite queue)
    AttackSpec atk = { .skillPct = Pw_Plus(PWX_PET_DMG, d->huntPct), .action = 0xFF, .hits = 1, .hitFx = FX_NONE, .noKill = true };
    if (gTest.powers)
        Log("test: pet strike %d%%", atk.skillPct);
    Skill_PetBite(t, &atk, C.dir);
    C.cd = (u16)Companion_HuntCd(C.id);
    C.hop = 10;
}

static s32 FollowWalk(s32 px, s32 py)           // -> 1/256 px walked
{
    s32 y0 = C.y, moved = 0;
    s8 hdir = gPlayer.body.vx > 0 ? 1 : gPlayer.body.vx < 0 ? -1 : 0;
    s32 side = hdir ? -hdir : (C.x >= px ? 1 : -1);
    s32 goal = px + side * BEHIND, dx = goal - C.x, adx = abs_s32(dx);
    bool yield = hdir && dx * hdir < 0;
    if (yield || (C.walking && adx <= WALK_STOP))
        C.walking = false;
    else if (!C.walking && (adx > WALK_START || (!hdir && abs_s32(px - C.x) < 16)))
        C.walking = true;
    if (abs_s32(px - C.x) > FAR_X && gPlayer.body.grounded && abs_s32(py - C.y) <= FLOOR_DY) {
        PlaceBy(px, py);
        return 0;
    }
    s8 d = 0;
    s32 v = 0;
    if (C.walking) {
        d = dx > 0 ? 1 : -1;
        v = clamp_s32(adx * 256 / 8, 200, 3 * 256 + 128);
        v = v < adx * 256 ? v : adx * 256;
        C.dir = d;
    } else {
        C.dir = yield ? hdir : (px >= C.x ? 1 : -1);
    }
    moved = Walk(d, v);
    if (d && !moved && C.still >= STILL_HOLD)
        C.dir = px >= C.x ? 1 : -1;
    if (!gPlayer.body.grounded || abs_s32(py - C.y) <= FLOOR_DY || abs_s32(py - C.y) < abs_s32(py - y0)) {
        C.settle = 0;
    } else if (++C.settle >= POP_WAIT) {
        PlaceBy(px, py);
        C.settle = 0;
    }
    return moved;
}

static s32 FollowFly(s32 px, s32 py)
{
    s32 gx = (px - gPlayer.facing * (BEHIND - 8)) * 256, gy = (py - FLY_UP) * 256;
    if (abs_s32(gx - C.fx) > FAR_X * 256 || abs_s32(gy - C.fy) > 120 * 256) {
        PlaceBy(px, py);
        return 0;
    }
    s32 ox = C.fx;
    C.fx += (gx - C.fx) / 10;
    C.fy += (gy - C.fy) / 10;
    if (abs_s32(gx - C.fx) > 512)
        C.dir = gx > C.fx ? 1 : -1;
    else
        C.dir = px * 256 >= C.fx ? 1 : -1;
    C.x = C.fx / 256;
    C.y = C.fy / 256 + FLY_UP;                  // (feet: the sprite floats FLY_UP over them when drawn)
    return abs_s32(C.fx - ox);
}

void Companion_Update(void)
{
    int a = Companion_Active();
    if (a < 0 || Away()) {
        if (C.on)
            Drop();
        return;
    }
    const CompanionDef *d = &gCompanions[a];
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    if (C.wait) {
        C.wait--;
        return;
    }
    if (!C.on || C.id != a) {
        if (C.on)
            Drop();
        if (!gPlayer.body.grounded)
            return;                             // (it comes out once the hero is on the ground)
        bool had = Gfx_Mob(d->mob) != NULL;
        if (!Gfx_AddMob(d->mob)) {
            C.wait = 120;                       // no slot or palette: hidden, asks again in 2 s
            return;
        }
        C.on = true;
        C.mine = !had;
        C.sp = d->mob;
        C.id = (s8)a;
        C.anim = 0xFF;
        SetAnim(ANIM_STAND);
        PlaceBy(px, py);
        C.cd = (u16)(Companion_HuntCd(C.id) / 2);
        C.dash = 0;
        C.still = STILL_HOLD;
    }
    bool flier = d->flags & COMPF_FLIER;
    s32 moved = 0;
    if (C.cd)
        C.cd--;
    if (C.hop)
        C.hop--;
    if (C.dash) {                               // a hunter's dash: straight at its mark, then the strike
        int t = C.dash - 1;
        if (!Mobs_Alive(t) || gMobs[t].hp <= 1 || ++C.dashT > DASH_MAX) {
            C.dash = 0;
        } else {
            s32 tx = FX_INT(gMobs[t].body.x), ty = FX_INT(gMobs[t].body.y);
            s32 dx = tx - C.x;
            C.dir = dx >= 0 ? 1 : -1;
            s32 step = abs_s32(dx) < 4 ? abs_s32(dx) : 4;
            C.x += dx > 0 ? step : -step;
            moved = step * 256;
            if (!flier)
                C.y = ty;
            C.fx = C.x * 256;
            C.fy = (C.y - FLY_UP) * 256;
            if (abs_s32(tx - C.x) <= 14) {
                Strike(t);
                C.dash = 0;
            }
        }
        if (!C.dash && !flier) {                // back on its feet where it stopped
            bool ground = Body_FloorAt(C.x, C.y);
            if (!ground) {
                PlaceBy(px, py);
            } else {
                C.body = (Body){ .x = FX_FROM(C.x), .y = FX_FROM(C.y), .halfW = HALF_W, .h = BODY_H,
                                 .grounded = true, .dropRowY = -1 };
            }
        }
    } else {
        if ((d->flags & COMPF_HUNTER) && !C.cd) {
            int t = HuntTarget(px, py);
            if (t >= 0 && (flier || abs_s32(FX_INT(gMobs[t].body.y) - C.y) <= HUNT_DY)) {
                C.dash = (s8)(t + 1);
                C.dashT = 0;
            } else {
                C.cd = 30;                      // nothing in reach: looks again in half a second
            }
        }
        if (!C.dash)
            moved = flier ? FollowFly(px, py) : FollowWalk(px, py);
    }
    C.still = moved ? 0 : (u8)(C.still < 255 ? C.still + 1 : 255);
    bool walkPose = flier || moved || (C.anim == ANIM_MOVE && C.walking && C.still < STILL_HOLD);
    SetAnim(walkPose ? ANIM_MOVE : ANIM_STAND);
    const MobGfx *g = Gfx_Mob(C.sp);
    if (!g)
        return;
    const AnimRange *r = &g->hdr.anims[C.anim];
    if (!r->count) {
        if (C.anim == ANIM_MOVE)
            SetAnim(ANIM_STAND);
        return;
    }
    if (C.anim == ANIM_MOVE && !flier) {
        C.stride += (u32)moved;
        for (u32 need; C.stride >= (need = g->delay[r->first + C.step] * WALK_REF);) {
            C.stride -= need;
            if (++C.step >= r->count)
                C.step = 0;
        }
    } else if (++C.tick >= g->delay[r->first + C.step]) {
        C.tick = 0;
        if (++C.step >= r->count)
            C.step = 0;
    }
}

void Companion_Draw(void)
{
    const MobGfx *g = C.on ? Gfx_Mob(C.sp) : NULL;
    if (!g || C.anim >= MOB_ANIM_COUNT || !g->hdr.anims[C.anim].count) {
        if (C.on)
            Hide();
        return;
    }
    bool flier = gCompanions[C.id].flags & COMPF_FLIER;
    u8 frame = g->seq[g->hdr.anims[C.anim].first + C.step];
    bool flip = C.dir > 0;                      // source art faces left
    s32 ox = flip ? g->hdr.w - g->hdr.originX : g->hdr.originX;
    s32 feet = flier ? C.y - FLY_UP : C.dash ? C.y : Body_DrawFeet(&C.body);
    feet -= C.hop > 5 ? 10 - C.hop : C.hop;     // the strike's little pounce
    s32 sx, sy;
    bool vis = Gfx_ToScreen(C.x - ox, feet - g->hdr.originY, g->hdr.w, g->hdr.h, &sx, &sy);
    oamSet(&oamMain, OAM_COMPANION, sx, sy, SPRITE_PRIO_WORLD, Gfx_MobPal(C.sp), g->size, SpriteColorFormat_16Color,
           Gfx_MobFrameIf(OAM_COMPANION, C.sp, frame, vis), -1, false, !vis, flip, false, false);
}

// ------------------------------------------------------------------ save (v81)

void Companion_Capture(CompanionSave *s) { *s = S; }

void Companion_Apply(const CompanionSave *s)
{
    S = *s;
    for (int i = COMPANION_COUNT; i < COMP_MAX; i++)    // (bits past the library: never set)
        S.owned[i >> 3] &= (u8)~(1u << (i & 7));
    if (S.active != 0xFF && !Companion_Owned(S.active))
        S.active = 0xFF;
    Drop();
    C.id = -1;
}

void Companion_Reset(void)
{
    memset(&S, 0, sizeof S);
    S.active = 0xFF;
    Nest_Apply(NULL);
    Drop();
    C.id = -1;
}
