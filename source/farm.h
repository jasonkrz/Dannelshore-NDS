// Farming: every farm spot on a map (towns have one, Fertile Fields
// three) is a bed of FARM_BED plots. Plant a seed, it grows in real time (DS clock, so it
// keeps growing while the DS is off), water it once for a faster, bigger harvest.
#pragma once
#include <nds.h>

#define FARM_BED      3         // plots per farm spot
#define FARM_MAX_PLOTS 48       // planted plots remembered across the world (save)

enum { PLOT_EMPTY, PLOT_GROWING, PLOT_RIPE };

typedef struct {
    u16 zone;                   // maps.json zone number
    u8 spot, plot;              // farm spot index on that map, plot in its bed
    u8 crop;                    // gCrops index + 1 (0 = free entry)
    u8 care;                    // watering score 0..100 (0 = not watered)
    bool watered;
    u32 plantedAt;              // time()
} FarmPlot;

extern FarmPlot gFarm[FARM_MAX_PLOTS];

void Farm_Reset(void);
int Farm_SpotHere(void);                // farm spot index the player stands on (map-local), -1 none
u8 Farm_State(int spot, int plot, int *crop, u32 *secsLeft, u8 *pct);
bool Farm_Plant(int spot, int plot, int crop);         // pays the seed
void Farm_Water(int spot, int plot, int score);
bool Farm_Harvest(int spot, int plot, u16 *item, u16 *count, u16 *seeds, u32 *exp);
u32 Farm_GrowSecs(int crop, u8 care);

// the same by zone
// number, whether its map is loaded or not: the page of all plots, and Bouffon's Scrying Orb (ui_farm.c, grist.h GU_SCRYING_ORB)
u8 Farm_StateAt(u16 zone, int spot, int plot, int *crop, u32 *secsLeft, u8 *pct);
bool Farm_PlantAt(u16 zone, int spot, int plot, int crop);
void Farm_WaterAt(u16 zone, int spot, int plot, int score);
bool Farm_HarvestAt(u16 zone, int spot, int plot, u16 *item, u16 *count, u16 *seeds, u32 *exp);
bool Farm_Watered(u16 zone, int spot, int plot);
bool Farm_HarvestFits(int crop);                        // the most it can give, and its seeds, have room in the bag
int Farm_LastCrop(u16 zone, int spot, int plot);        // what was harvested there last (this session), -1 none
typedef struct { u16 level; u8 spot, nth; } FarmBed;    // gLevels index, its node index there, which bed of that map
#define FARM_BEDS_MAX 32
int Farm_Beds(FarmBed *out, int max);                   // every bed in the world, in the order of the maps
enum { FARM_OPEN, FARM_LOCK_ROAD, FARM_LOCK_DEED, FARM_LOCK_BED };   // not visited yet / no Croft / that bed isn't built
u8 Farm_BedLock(const FarmBed *b);

// save v10
typedef struct { u16 zone; u8 spot, plot; u32 seed; u32 plantedAt; u8 care, watered, _p[2]; } FarmSave;
void Farm_Capture(FarmSave out[FARM_MAX_PLOTS]);
void Farm_Apply(const FarmSave in[FARM_MAX_PLOTS]);
