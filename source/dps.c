#include "dps.h"

#include "croft.h"
#include "fixed.h"
#include "level.h"
#include "log.h"
#include "mob.h"
#include "nav.h"
#include "player.h"
#include "gen/assets.h"
#include "gen/tables.h"

static s32 sBucket[DPS_SECS];
static u8 sAt;                          // the bucket of this second
static u8 sFrames;                      // frames into it
static u8 sSecs;                        // seconds with a hit in the window (0: nothing yet)

void Dps_Tick(void)
{
    if (++sFrames < 60)
        return;
    sFrames = 0;
    sAt = (u8)((sAt + 1) % DPS_SECS);
    sBucket[sAt] = 0;
    if (sSecs && sSecs < DPS_SECS)
        sSecs++;
    if (!Dps_Total())
        sSecs = 0;                      // quiet for a full window: the next hit starts over
}

void Dps_Add(s32 dmg)
{
    if (dmg <= 0)
        return;
    if (!sSecs)
        sSecs = 1;
    sBucket[sAt] += dmg;
}

s32 Dps_Total(void)
{
    s32 t = 0;
    for (int i = 0; i < DPS_SECS; i++)
        t += sBucket[i];
    return t;
}

s32 Dps_PerSec(void) { return sSecs ? Dps_Total() / sSecs : 0; }

static void Spawn(s32 x, int row)
{
    u32 lv = gPlayer.level;
    int slot = Mobs_SpawnGuard(MOB_WOODEN_TARGET_DUMMY, (u8)(lv > 200 ? 200 : lv ? lv : 1), (s16)x, (s16)(row * 8));
    if (slot >= 0) {
        gMobs[slot].guard = false;
        gMobs[slot].dummy = true;
        Log("training dummy at x %ld, Lv %lu", (long)x, (unsigned long)lv);
    }
}

void Dps_OnMapChange(void)
{
    const LevelInfo *li = gLevel.info;
    if (!li || MOB_WOODEN_TARGET_DUMMY >= MOB_SPECIES_COUNT)
        return;
    if (li->zone == CROFT_HOME_ZONE) {          // the Croft's, once built (Ledger: Training dummy)
        if (!Croft_Owned() || !Croft_Tier(CROFT_DUMMY))
            return;
        for (int i = 0; i < gMobCount; i++)     // (built while standing here: only one)
            if (gMobs[i].dummy && Mobs_Alive(i))
                return;
        for (int s = 0; s < gNav.segCount; s++) // the floor under the yard right of the cottage door
            if (gNav.seg[s].x0 * 8 <= CROFT_DUMMY_X && gNav.seg[s].x1 * 8 > CROFT_DUMMY_X) {
                Spawn(CROFT_DUMMY_X, gNav.seg[s].row);
                return;
            }
        return;
    }
    if (li->zone != DUMMY_ZONE)
        return;
    // the widest floor, a third of the way along it
    int best = -1, w = 0;
    for (int s = 0; s < gNav.segCount; s++)
        if (gNav.seg[s].x1 - gNav.seg[s].x0 > w) {
            w = gNav.seg[s].x1 - gNav.seg[s].x0;
            best = s;
        }
    if (best < 0 || w < 6)
        return;
    const NavSeg *s = &gNav.seg[best];
    Spawn(s->x0 * 8 + (s->x1 - s->x0) * 8 / 3, s->row);
}
