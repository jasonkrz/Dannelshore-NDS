#include "hostile.h"

#include "fixed.h"
#include "gfx.h"
#include "level.h"
#include "mob.h"
#include "nav.h"
#include "player.h"
#include "rep.h"
#include "gen/assets.h"

static u8 sGuards;

u8 Hostile_Guards(void) { return sGuards; }

void Hostile_OnMapChange(void)
{
    sGuards = 0;
    const LevelInfo *li = gLevel.info;
    if (!li || li->rep >= REP_TOWN_COUNT || !Rep_Hostile(li->rep))
        return;
    int l = (int)(li - gLevels);
    if (gRepTowns[li->rep].level != l && li->kind != ZKIND_DISTRICT)
        return;                                         // its rooms: the people inside, no guards
    MobId sp = gHostileGuard[li->rep];
    if (sp >= MOB_SPECIES_COUNT)
        return;
    bool hated = Rep_Bad(li->rep) >= REP_BAD_HATED;
    int want = hated ? HOSTILE_GUARDS_HATED : HOSTILE_GUARDS_HOSTILE;
    u32 lv = gPlayer.level + (hated ? 3 : 1);
    if (lv > 200)
        lv = 200;
    // floors wide enough to walk a beat on, then spread over them, away from where the hero stands
    u8 segs[NAV_MAX_SEGS], ns = 0;
    for (int s = 0; s < gNav.segCount && ns < NAV_MAX_SEGS; s++)
        if (gNav.seg[s].x1 - gNav.seg[s].x0 >= 6)
            segs[ns++] = (u8)s;
    if (!ns)
        return;
    s32 px = FX_INT(gPlayer.body.x);
    for (int i = 0, tries = 0; i < want && tries < want * 4; tries++) {
        const NavSeg *s = &gNav.seg[segs[(tries * 5 + 1) % ns]];
        s32 x0 = s->x0 * 8 + 16, x1 = s->x1 * 8 - 8;
        if (x1 <= x0)
            continue;
        s32 x = x0 + (s32)((u32)(tries * 2654435761u >> 8) % (u32)(x1 - x0));
        if (abs_s32(x - px) < 112 && tries < want * 3)  // not on top of you (a last pass takes what's left)
            continue;
        if (Mobs_SpawnGuard(sp, (u8)lv, (s16)x, (s16)(s->row * 8)) < 0)
            break;
        sGuards++;
        i++;
    }
}
