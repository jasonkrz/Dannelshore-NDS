#include "mail.h"
#include "farm.h"
#include "quest.h"
#include <string.h>
#include <time.h>

#include "croft.h"
#include "fixed.h"
#include "inventory.h"
#include "level.h"
#include "node.h"
#include "world.h"
#include "gen/assets.h"
#include "gen/tables.h"

FarmPlot gFarm[FARM_MAX_PLOTS];

void Farm_Reset(void) { memset(gFarm, 0, sizeof gFarm); }

int Farm_SpotHere(void)
{
    int g = Node_NearOfType(NODE_FARM);
    return g < 0 ? -1 : g - gLevel.info->nodeFirst;
}

// every plot can be asked for by its zone, loaded or not (ui_farm.c); the calls without one mean this map's
static FarmPlot *Entry(u16 zone, int spot, int plot)
{
    for (int i = 0; i < FARM_MAX_PLOTS; i++)
        if (gFarm[i].zone == zone && gFarm[i].spot == spot && gFarm[i].plot == plot && (gFarm[i].crop || gFarm[i].care))
            return &gFarm[i];
    return NULL;
}

static FarmPlot *Find(u16 zone, int spot, int plot)
{
    FarmPlot *p = Entry(zone, spot, plot);
    return p && p->crop ? p : NULL;
}

int Farm_LastCrop(u16 zone, int spot, int plot)     // a harvested entry keeps what grew there in `care` (this session)
{
    const FarmPlot *p = Entry(zone, spot, plot);
    return p && !p->crop && p->care <= CROP_COUNT ? p->care - 1 : -1;
}

int Farm_Beds(FarmBed *out, int max)
{
    int n = 0;
    for (int l = 0; l < LEVEL_COUNT; l++) {
        int nth = 0;
        for (int k = 0; k < gLevels[l].nodeCount && n < max; k++)
            if (gNodeSpots[gLevels[l].nodeFirst + k].type == NODE_FARM)
                out[n++] = (FarmBed){ (u16)l, (u8)k, (u8)nth++ };
    }
    return n;
}

u8 Farm_BedLock(const FarmBed *b)
{
    const LevelInfo *li = &gLevels[b->level];
    if (li->zone == CROFT_HOME_ZONE)
        return !Croft_Owned() ? FARM_LOCK_DEED : b->nth >= Croft_Beds() ? FARM_LOCK_BED : FARM_OPEN;
    return World_Visited(b->level) ? FARM_OPEN : FARM_LOCK_ROAD;
}

u32 Farm_GrowSecs(int crop, u8 care) { return gCrops[crop].minutes * 60u * (100u - care / 4u) / 100u; }

u8 Farm_StateAt(u16 zone, int spot, int plot, int *crop, u32 *secsLeft, u8 *pct)
{
    FarmPlot *p = Find(zone, spot, plot);
    *crop = -1; *secsLeft = 0; *pct = 0;
    if (!p)
        return PLOT_EMPTY;
    *crop = p->crop - 1;
    u32 total = Farm_GrowSecs(*crop, p->care), now = (u32)time(NULL);
    if (p->plantedAt > now)                 // the clock went back: growth restarts from now, not "never"
        p->plantedAt = now;
    u32 done = now > p->plantedAt ? now - p->plantedAt : 0;
    if (done >= total) {
        *pct = 100;
        return PLOT_RIPE;
    }
    *secsLeft = total - done;
    *pct = (u8)(done * 100 / total);
    return PLOT_GROWING;
}

bool Farm_PlantAt(u16 zone, int spot, int plot, int crop)
{
    if (Find(zone, spot, plot) || !Inv_Take(gCrops[crop].seed, 1))
        return false;
    FarmPlot *p = Entry(zone, spot, plot);          // its own old entry, else one that remembers nothing, else any free one
    for (int pass = 0; pass < 2 && !p; pass++)
        for (int i = 0; i < FARM_MAX_PLOTS && !p; i++)
            if (!gFarm[i].crop && (pass || !gFarm[i].care))
                p = &gFarm[i];
    if (p) {
        *p = (FarmPlot){ .zone = zone, .spot = (u8)spot, .plot = (u8)plot, .crop = (u8)(crop + 1), .plantedAt = (u32)time(NULL) };
        Daily_On(DAILY_SKILL + LIFE_FARMING);
        return true;
    }
    Inv_Add(gCrops[crop].seed, 1);          // every plot in the world is in use
    return false;
}

void Farm_WaterAt(u16 zone, int spot, int plot, int score)
{
    FarmPlot *p = Find(zone, spot, plot);
    if (!p || p->watered)
        return;
    p->watered = true;
    p->care = (u8)clamp_s32(score, 0, 100);
    Daily_On(DAILY_SKILL + LIFE_FARMING);
}

bool Farm_Watered(u16 zone, int spot, int plot)
{
    const FarmPlot *p = Find(zone, spot, plot);
    return p && p->watered;
}

static u32 SlotsFor(u16 item, u32 n, u32 freeSlots)     // free slots n of it would open, after its own stacks are full
{
    u32 max = Inv_MaxStack(item), own = Inv_Room(item) - freeSlots * max;
    return n <= own ? 0 : (n - own + max - 1) / max;
}

bool Farm_HarvestFits(int crop)
{
    const CropDef *c = &gCrops[crop];
    u8 ta = Inv_TabOf(c->crop), tb = Inv_TabOf(c->seed);
    u32 fa = gInv.capacity[ta] - Inv_Used(ta), fb = gInv.capacity[tb] - Inv_Used(tb);
    u32 a = SlotsFor(c->crop, c->yieldMax + 1u, fa), b = SlotsFor(c->seed, c->backMax, fb);
    return ta == tb ? a + b <= fa : a <= fa && b <= fb;
}

bool Farm_HarvestAt(u16 zone, int spot, int plot, u16 *item, u16 *count, u16 *seeds, u32 *exp)
{
    int crop;
    u32 left;
    u8 pct;
    if (Farm_StateAt(zone, spot, plot, &crop, &left, &pct) != PLOT_RIPE)
        return false;
    FarmPlot *p = Find(zone, spot, plot);
    const CropDef *c = &gCrops[crop];
    *item = c->crop;
    *count = (u16)(c->yieldMin + Rng_Range(c->yieldMax - c->yieldMin + 1) + (p->care >= 70));
    *seeds = (u16)(c->backMin + Rng_Range(c->backMax - c->backMin + 1));
    *exp = c->exp + c->exp * p->care / 200;
    Mail_Overflow(*item, Inv_Add(*item, *count), MSRC_CRAFT);          // no room: the Maple Post keeps it
    if (*seeds)
        Mail_Overflow(c->seed, Inv_Add(c->seed, *seeds), MSRC_CRAFT);
    *p = (FarmPlot){ .zone = zone, .spot = (u8)spot, .plot = (u8)plot, .care = (u8)(crop + 1) };    // (Farm_LastCrop)
    Daily_On(DAILY_SKILL + LIFE_FARMING);
    return true;
}

u8 Farm_State(int spot, int plot, int *crop, u32 *secsLeft, u8 *pct)
{
    return Farm_StateAt(gLevel.info->zone, spot, plot, crop, secsLeft, pct);
}
bool Farm_Plant(int spot, int plot, int crop) { return Farm_PlantAt(gLevel.info->zone, spot, plot, crop); }
void Farm_Water(int spot, int plot, int score) { Farm_WaterAt(gLevel.info->zone, spot, plot, score); }
bool Farm_Harvest(int spot, int plot, u16 *item, u16 *count, u16 *seeds, u32 *exp)
{
    return Farm_HarvestAt(gLevel.info->zone, spot, plot, item, count, seeds, exp);
}

void Farm_Capture(FarmSave out[FARM_MAX_PLOTS])
{
    for (int i = 0; i < FARM_MAX_PLOTS; i++) {
        const FarmPlot *p = &gFarm[i];
        out[i] = (FarmSave){ 0 };
        if (p->crop)
            out[i] = (FarmSave){ p->zone, p->spot, p->plot, gItemHash[gCrops[p->crop - 1].seed], p->plantedAt,
                                 p->care, p->watered, { 0, 0 } };
    }
}

// a plot that moved to its town's district: what was planted there grows on in the new bed
static u16 PlotZone(u16 zone) { return zone == 400 ? 407 : zone; }       // Oakhaven -> Oakhaven Green

void Farm_Apply(const FarmSave in[FARM_MAX_PLOTS])
{
    Farm_Reset();
    for (int i = 0; i < FARM_MAX_PLOTS; i++) {
        if (!in[i].seed)
            continue;
        for (int c = 0; c < CROP_COUNT; c++)
            if (gItemHash[gCrops[c].seed] == in[i].seed)
                gFarm[i] = (FarmPlot){ PlotZone(in[i].zone), in[i].spot, in[i].plot, (u8)(c + 1), in[i].care, in[i].watered != 0,
                                       in[i].plantedAt };
    }
}
