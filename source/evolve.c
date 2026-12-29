#include "evolve.h"
#include <stdio.h>

#include "feel.h"
#include "fx.h"
#include "gfx.h"
#include "hfx.h"
#include "mob.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "skill.h"
#include "text.h"
#include "ui_common.h"

static MobId sShown = MOB_NONE;         // the form last seen (a change = a transformation)
static bool sPathToast;                 // "paths open" said once per session

static bool Evolving(void) { return EVOLVE_COUNT && gPlayer.classId == EVOLVE_CLASS; }

int Evolve_Stage(void)
{
    if (!Evolving())
        return -1;
    int best = -1;
    for (int i = 0; i < EVOLVE_COUNT; i++) {
        const EvolveDef *e = &gEvolve[i];
        if (e->level > gPlayer.level || (e->path && e->path != gPlayer.mobPath))
            continue;
        if (best < 0 || e->level >= gEvolve[best].level)
            best = i;
    }
    return best;
}

MobId Evolve_Form(void)
{
    int s = Evolve_Stage();
    return s >= 0 ? gEvolve[s].form : MOB_NONE;
}

int Evolve_NextStage(u8 path)
{
    if (!Evolving())
        return -1;
    if (!path)
        path = gPlayer.mobPath;
    int best = -1;
    for (int i = 0; i < EVOLVE_COUNT; i++) {
        const EvolveDef *e = &gEvolve[i];
        if (e->level <= gPlayer.level || (e->path && e->path != path))
            continue;
        if (!e->path && path && e->level >= EVOLVE_BRANCH_LV)
            continue;
        if (best < 0 || e->level < gEvolve[best].level)
            best = i;
    }
    return best;
}

void Evolve_AddMods(StatBlock *st)
{
    int s = Evolve_Stage();
    if (s < 0)
        return;
    for (u8 m = 0; m < gEvolve[s].modCount; m++)
        st->v[gEvolve[s].mods[m].stat] += gEvolve[s].mods[m].lo;
}

s32 Evolve_SkillPct(u16 skillId)
{
    int s = Evolve_Stage();
    return s >= 0 && gEvolve[s].skill == skillId ? gEvolve[s].skillPct : 0;
}

bool Evolve_PathOpen(void)
{
    return Evolving() && gPlayer.level >= EVOLVE_BRANCH_LV && !gPlayer.mobPath;
}

u32 Evolve_ChangeCost(void) { return gPlayer.mobPath ? (u32)gPlayer.level * 1000u : 0; }

bool Evolve_SetPath(u8 path)
{
    if (!Evolving() || path < 1 || path > EVOLVE_PATHS || path == gPlayer.mobPath || gPlayer.level < EVOLVE_BRANCH_LV)
        return false;
    u32 cost = Evolve_ChangeCost();
    if (gPlayer.meso < cost) {
        Ui_Toast("Not enough meso", TC_RED);
        return false;
    }
    gPlayer.meso -= cost;
    gPlayer.mobPath = path;
    Player_RecalcStats();
    Save_RequestSoon();
    return true;                        // Evolve_Update plays the transformation next frame
}

void Evolve_Sync(void)
{
    sShown = MOB_NONE;                  // the next Evolve_Update takes the stage quietly (and loads its art)
}

static bool MapUses(MobId s)
{
    for (u32 i = 0; i < gMobCount; i++)
        if (gMobs[i].species == s)
            return true;
    return false;
}

void Evolve_Update(void)
{
    if (!Evolving()) {
        sShown = MOB_NONE;
        return;
    }
    MobId f = Evolve_Form();
    if (f != sShown) {
        MobId old = sShown;
        sShown = f;
        if (!Gfx_Mob(f))
            Mobs_LoadArt(f);                // the new body (a map's species slots keep a spare for it)
        if (old != MOB_NONE && old != f && !Skill_IsFormSpecies(old) && !MapUses(old))
            Gfx_DropMob(old);               // unless this map's monsters use it
        Player_ApplyClassLook();
        Player_RecalcStats();
        if (old != MOB_NONE) {              // a transformation (not the first frame after a load)
            s32 x = FX_INT(gPlayer.body.x), y = Body_DrawFeet(&gPlayer.body);
            Fx_Spawn(FX_BOOM, x, y - 12, false);
            Fx_Spawn(FX_SPARKLE, x, y - 22, false);
            Fx_Spawn(FX_DUST, x, y - 4, false);
            Feel_Shake(4, 20);
            Hfx_Ripple(8, 36);
            Sfx_Play(SND_LEVELUP);
            char b[48];
            snprintf(b, sizeof b, "Evolved: %s", gMobNames[f]);
            Ui_Toast(b, TC_GOLD);
        }
    }
    if (!sPathToast && Evolve_PathOpen()) {
        sPathToast = true;
        Ui_Toast("Evolution: three paths are open", TC_GOLD);
    }
}
