#include "pet.h"
#include "skill.h"
#include <stdio.h>
#include <string.h>

#include "fixed.h"
#include "fx.h"
#include "follower.h"
#include "nav.h"
#include "gfx.h"
#include "level.h"
#include "life.h"
#include "mob.h"
#include "player.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define STRIKE_RANGE  21
#define STRIKE_CD     48        // frames between hits
#define FLOOR_SLACK   10        // a monster's feet this close to the floor counts as on it

_Static_assert(TRAP_COUNT <= 16, "pets: tamed mask / save hold 16 creatures");

static u16 sTamed;              // bit per trap index
static s8 sActive = -1;
static struct {
    bool on;                    // out on a floor of this map (false = with the Hunter, unseen)
    s32 x, y;                   // feet, px
    s32 x0, x1;                 // the floor it patrols (px)
    s8 dir;
    u8 anim, step, tick;
    u32 stride;                 // walk cycle: 1/256 px covered in its current step
    u8 sub;                     // patrol: sub-pixel progress (1/256 px)
    u8 cd, hop;
    u16 idle;                   // patrol: frames until it turns / pauses
} P;

const PetDef *Pet_Def(int trap)
{
    if (trap < 0 || trap >= TRAP_COUNT)
        return NULL;
    u32 h = gMobHash[gTraps[trap].species];
    for (int i = 0; i < PET_COUNT; i++)
        if (gPets[i].mobHash == h)
            return &gPets[i];
    return NULL;
}

bool Pet_Allowed(void) { return gPlayer.classId == CLASS_HUNTER; }
bool Pet_Tamed(int trap) { return trap >= 0 && trap < TRAP_COUNT && ((sTamed >> trap) & 1); }

bool Pet_CanTame(int trap)
{
    return Pet_Allowed() && Pet_Def(trap) && !Pet_Tamed(trap) && gLife.trapCatches[trap] >= PET_CATCHES &&
           gLife.level[LIFE_TRAPPING] >= gTraps[trap].lv + PET_LV_OVER;
}

int Pet_Active(void) { return sActive; }

static void Hide(void) { Gfx_Hide(OAM_PET); }

bool Pet_Out(void) { return P.on; }
MobId Pet_Species(void) { return P.on && sActive >= 0 ? gTraps[sActive].species : MOB_NONE; }

bool Pet_Where(s32 *x, s32 *y)
{
    *x = P.x;
    *y = P.y;
    return P.on;
}

// Send the pet that's with you out onto the floor you stand on (it patrols only that floor).
int Pet_SendOut(void)
{
    if (sActive < 0 || !Pet_Allowed())
        return PET_NONE;
    if (P.on || Follower_On())
        return PET_ALREADY;                         // (a quest's follower has its sprite)
    if (gLevel.info->town)
        return PET_TOWN;
    if (!gPlayer.body.grounded)
        return PET_NO_FLOOR;
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    int seg = Nav_SegBelow(px, py);
    if (seg == NAV_NONE || !Mobs_LoadArt(gTraps[sActive].species))
        return PET_NO_FLOOR;
    const NavSeg *n = &gNav.seg[seg];
    P.x0 = n->x0 * 8 + 4;
    P.x1 = n->x1 * 8 + 4;
    P.x = clamp_s32(px + gPlayer.facing * 16, P.x0, P.x1);
    P.y = n->row * 8;
    P.dir = gPlayer.facing;
    P.anim = ANIM_STAND;
    P.step = P.tick = P.cd = P.hop = 0;
    P.idle = 30;
    P.on = true;
    Fx_Spawn(FX_DUST, P.x, P.y - 8, false);
    return PET_OK;
}

// Call it back to you (from anywhere on the map).
void Pet_CallBack(void)
{
    if (!P.on)
        return;
    Fx_Spawn(FX_DUST, P.x, P.y - 8, false);
    P.on = false;
    Hide();
}

void Pet_Toggle(void)
{
    if (sActive < 0 || !Pet_Allowed())
        return;
    const char *name = gMobNames[gTraps[sActive].species];
    char b[48];
    if (P.on) {
        Pet_CallBack();
        snprintf(b, sizeof b, "%s came back", name);
        Ui_Toast(b, TC_MUTED);
        return;
    }
    switch (Pet_SendOut()) {
    case PET_OK:       snprintf(b, sizeof b, "%s guards this floor", name); break;
    case PET_TOWN:     snprintf(b, sizeof b, "No monsters to guard against in town"); break;
    default:           snprintf(b, sizeof b, "Stand on a floor to send %s out", name); break;
    }
    Ui_Toast(b, TC_GOLD);
}

void Pet_OnMapChange(void)
{
    P.on = false;                                   // a new map: it comes along with you, send it out again
    Hide();
}

bool Pet_SetActive(int trap)
{
    if (trap >= 0 && (!Pet_Tamed(trap) || !Pet_Allowed()))
        return false;
    Pet_CallBack();
    sActive = (s8)trap;
    Player_RecalcStats();
    Save_RequestSoon();
    return true;
}

bool Pet_Tame(int trap)
{
    if (!Pet_CanTame(trap))
        return false;
    sTamed |= (u16)BIT(trap);
    return Pet_SetActive(trap);
}

void Pet_AddMods(StatBlock *s)
{
    const PetDef *d = sActive >= 0 && Pet_Allowed() ? Pet_Def(sActive) : NULL;
    for (int i = 0; d && i < d->modCount; i++)
        s->v[d->mods[i].stat] += d->mods[i].value;
}

// nearest living monster standing on the pet's floor
static int Target(void)
{
    int best = -1;
    s32 bd = 0x7FFFFFFF;
    for (int i = 0; i < gMobCount; i++) {
        if (!Mobs_Alive(i))
            continue;
        s32 mx = FX_INT(gMobs[i].body.x), my = FX_INT(gMobs[i].body.y);
        if (mx < P.x0 - 8 || mx > P.x1 + 8 || abs_s32(my - P.y) > FLOOR_SLACK)
            continue;
        s32 d = abs_s32(mx - P.x);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

static void SetAnim(u8 a)
{
    if (P.anim == a)
        return;
    P.anim = a;
    P.step = P.tick = 0;
    P.stride = 0;
}

void Pet_Update(void)
{
    if (P.on && (!Pet_Allowed() || sActive < 0)) {   // class changed: it goes home
        P.on = false;
        Hide();
    }
    if (!P.on)
        return;
    if (P.cd) P.cd--;
    if (P.hop) P.hop--;
    int t = Target();
    bool moving = false;
    s32 moved = 0;                                  // 1/256 px walked this frame (paces the walk cycle)
    if (t >= 0) {                                   // chase along its floor, never off it
        s32 gx = clamp_s32(FX_INT(gMobs[t].body.x), P.x0, P.x1), dx = gx - P.x;
        if (abs_s32(dx) > STRIKE_RANGE - 4) {
            s32 step = abs_s32(dx) < 3 ? abs_s32(dx) : 3;
            P.x += dx > 0 ? step : -step;
            moving = true;
            moved = step * 256;
        }
        P.dir = dx >= 0 ? 1 : -1;
        if (abs_s32(FX_INT(gMobs[t].body.x) - P.x) <= STRIKE_RANGE && !P.cd) {
            const PetDef *d = Pet_Def(sActive);
            AttackSpec atk = { .skillPct = d ? d->attackPct : 50, .action = 0xFF, .hits = 1, .hitFx = FX_HIT };
            atk.hitFx = FX_NONE;                    // a nip: the blow lands when its jaws shut
            Skill_PetBite(t, &atk, P.dir);
            P.cd = STRIKE_CD;
            P.hop = 10;
        }
    } else {                                        // patrol: stroll, pause, turn at the ends
        if (P.idle)
            P.idle--;
        if (!P.idle) {
            if (P.anim == ANIM_MOVE) {
                P.idle = 40 + Rng_Range(80);       // pause
                SetAnim(ANIM_STAND);
            } else {
                P.idle = 60 + Rng_Range(100);      // walk a while
                if (Rng_Range(2)) P.dir = -P.dir;
                SetAnim(ANIM_MOVE);
            }
        }
        if (P.anim == ANIM_MOVE) {                  // half a pixel a frame
            moved = 128;
            P.sub += 128;
            if (P.sub < 128) {                      // (wrapped: a whole pixel)
                P.x += P.dir;
                if (P.x <= P.x0 || P.x >= P.x1) {
                    P.x = clamp_s32(P.x, P.x0, P.x1);
                    P.dir = -P.dir;
                }
            }
        }
        moving = P.anim == ANIM_MOVE;
    }
    // chasing a mob that moves, it stepped and stopped every few frames, restarting its walk cycle each
    // time (the followers' stutter): a pause of a few frames keeps the walk going
    static u8 sStill;
    sStill = moving ? 0 : (u8)(sStill < 255 ? sStill + 1 : 255);
    SetAnim(moving || P.hop || (t >= 0 && P.anim == ANIM_MOVE && sStill < 8) ? ANIM_MOVE : ANIM_STAND);
    const MobGfx *g = Gfx_Mob(gTraps[sActive].species);
    if (!g)
        return;
    const AnimRange *r = &g->hdr.anims[P.anim];
    if (!r->count)
        return;
    // the walk cycle went on a clock whatever its pace: chasing at 3 px a frame it glided on each
    // stride, and through a pause its legs kept stepping in place. Walking, a step of the cycle now comes after the
    // distance the creature covers in that step's delay at its own walking speed (its legs at most twice as quick:
    // the chase is faster than any of them walks); stopped, it holds its stride. The pounce plays on the clock.
    if (P.anim == ANIM_MOVE && (moved || !P.hop)) {
        s32 ref = gMobStats[gTraps[sActive].species].speed;
        ref = ref < 96 ? 96 : ref;
        P.stride += (u32)(moved < 2 * ref ? moved : 2 * ref);
        for (u32 need; P.stride >= (need = g->delay[r->first + P.step] * (u32)ref);) {
            P.stride -= need;
            if (++P.step >= r->count)
                P.step = 0;
        }
    } else if (++P.tick >= g->delay[r->first + P.step]) {
        P.tick = 0;
        if (++P.step >= r->count)
            P.step = 0;
    }
}

void Pet_Draw(void)
{
    const MobGfx *g = P.on ? Gfx_Mob(gTraps[sActive].species) : NULL;
    if (!g || !g->hdr.anims[P.anim].count) {
        Gfx_Hide(OAM_PET);
        return;
    }
    MobId species = gTraps[sActive].species;
    u8 frame = g->seq[g->hdr.anims[P.anim].first + P.step];
    bool flip = P.dir > 0;                          // source art faces left
    s32 ox = flip ? g->hdr.w - g->hdr.originX : g->hdr.originX;
    s32 lift = P.hop ? (P.hop * (10 - P.hop)) / 4 : 0;     // little pounce arc
    s32 sx, sy;
    bool vis = Gfx_ToScreen(P.x - ox, P.y - lift - g->hdr.originY, g->hdr.w, g->hdr.h, &sx, &sy);
    oamSet(&oamMain, OAM_PET, sx, sy, SPRITE_PRIO_WORLD, Gfx_MobPal(species), g->size, SpriteColorFormat_16Color,
           Gfx_MobFrameIf(OAM_PET, species, frame, vis), -1, false, !vis, flip, false, false);
}

void Pet_Capture(u32 tamed[16], u32 *active)
{
    memset(tamed, 0, sizeof(u32) * 16);
    for (int t = 0, k = 0; t < TRAP_COUNT && k < 16; t++)
        if (Pet_Tamed(t))
            tamed[k++] = gMobHash[gTraps[t].species];
    *active = sActive >= 0 ? gMobHash[gTraps[sActive].species] : 0;
}

void Pet_Apply(const u32 tamed[16], u32 active)
{
    sTamed = 0;
    sActive = -1;
    for (int t = 0; t < TRAP_COUNT && t < 16; t++) {
        u32 h = gMobHash[gTraps[t].species];
        for (int k = 0; k < 16; k++)
            if (tamed[k] && tamed[k] == h)
                sTamed |= (u16)BIT(t);
        if (active && h == active && Pet_Tamed(t))
            sActive = (s8)t;
    }
}
