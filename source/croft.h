// The Croft.
// Data: content/croft.json
// (tools/pack_tables.py). Two zones: the home (farm beds, harvest spots, the Croft Ledger = ui_croft.c, the Croft
// Chest = the bank vault) and the grounds (a hunting field of the monsters you picked, at your level).
// A deed (meso, from the Ledger) opens it; Homesteaders get it with the class (Tam's class change, any class at 30).
// Upgrades (meso + materials) add vault slots, farm beds, harvest kinds and monster slots.
#pragma once
#include <nds.h>
#include "data_types.h"

enum CroftKind { CROFT_STORAGE, CROFT_BEDS, CROFT_NODES, CROFT_GROUNDS,          // v45
                 CROFT_STATIONS, CROFT_PADDOCK, CROFT_LIVESTOCK,          // v47; = pack_tables.py
                 CROFT_DUMMY, CROFT_KIND_COUNT };   // the training dummy: v47's spare tier byte
#define CROFT_MOBS 3
#define CROFT_ERRANDS 3

typedef struct { u32 meso; u32 item[3]; u16 count[3]; } CroftTier;    // item = FNV-1a of its key (0 = none)
typedef struct { const char *name; u32 item; u8 perDay; } CroftStock;  // livestock
enum { LURE_SHINY, LURE_RESPAWN, LURE_DROPS };
typedef struct { const char *name; u8 kind; u16 amount; u16 minutes; u16 mesoPerLevel; } CroftLure;

// save v45 (save.h): 36 B
typedef struct {
    u8 owned, tier[4], _p[3];
    u32 mob[CROFT_MOBS];        // the grounds' monsters (species key hashes, 0 = empty slot)
    u32 _r[4];
} CroftSave;
extern CroftSave gCroft;

// save v47 (stations, paddock, livestock, rested EXP, lures, decor): 96 B
typedef struct { u8 trap, hours, _p[2]; u32 start; } CroftErrand;    // trap = gTraps index + 1 (0 = free)
typedef struct {
    u8 tier[4];                 // stations, paddock, livestock, training dummy (was spare)
    u32 rested;                 // bonus EXP waiting (kills pay double until it runs out)
    u32 lureEnd;                // time() the grounds' lure ends
    u8 lure, _p[3];             // its CroftLure index
    u32 stockAt[4];             // livestock: time() counted from (0 = just built)
    CroftErrand errand[CROFT_ERRANDS];
    u32 decor[6];               // placed items (key hashes, 0 = empty)
    u32 _r[4];
} CroftMoreSave;
extern CroftMoreSave gCroftMore;

void Croft_Reset(void);                     // a new hero: no deed
bool Croft_Owned(void);
bool Croft_IsHome(void);                    // the loaded map is the Croft / its grounds
bool Croft_IsGrounds(void);
bool Croft_IsGroundsLevel(u32 levelId);
bool Croft_CanEnter(u32 levelId);           // the grounds want the deed (the home is open: the Ledger sells it)

int Croft_Tier(u8 kind);                    // tiers bought
int Croft_MaxTier(u8 kind);
const CroftTier *Croft_Next(u8 kind);       // the next tier's price, NULL = all built
bool Croft_CanAfford(u8 kind);
bool Croft_Build(u8 kind);                  // pays and builds the next tier
bool Croft_BuyDeed(void);                   // false: level / meso short, or owned
void Croft_OnClass(u8 classId);             // a Homesteader gets the deed with the class

// what the tiers give
int Croft_StorageBonus(void);               // vault slots on top of the banks' (storage.c)
int Croft_Beds(void);                       // farm beds open (3 plots each)
bool Croft_NodeOpen(u8 lifeNode);           // harvest kind built (farm = a bed, see Croft_SpotOpen)
bool Croft_SpotOpen(u8 lifeNode, int nthOfType);   // node.c: may this spot be out today on the home map
int Croft_MobSlots(void);

// the grounds
bool Croft_Eligible(MobId sp);              // killed CROFT_ELIGIBLE_KILLS of it, not a boss
u32 Croft_SwapCost(void);
bool Croft_SetMob(int slot, MobId sp);      // pays the swap
int Croft_MobAt(int slot);                  // species, -1 = empty
// Level_Load on the grounds: its spawn points take the picked species in turn. Returns the species to load
// (count), or 0 = keep the map's own (none picked yet).
int Croft_GroundsSpecies(MobSpawn *spawns, int spawnCount, MobId out[CROFT_MOBS]);
u8 Croft_GroundsLevel(void);                // a spawn's level on the grounds: your level, up to CROFT_LEVELS_BELOW under
int Croft_ExpPct(void);                     // + EXP % on the grounds (Homesteader)
int Croft_RespawnPct(void);                 // + respawn speed % on the grounds (Homesteader, the Stampede lure)
int Croft_DropPct(void);                    // + item drop % on the grounds (the Bounty lure)
int Croft_ShinyMult(void);                  // x shiny chance on the grounds (the Glimmer lure), 1 = none
int Croft_LureLeft(void);                   // seconds the running lure has left (0 = none)
u32 Croft_LureCost(int lure);
bool Croft_BuyLure(int lure);

// home
bool Croft_StationBuilt(u8 station);        // life.c: this life station stands in the yard
int Croft_Comfort(void);                    // decor comfort points
u32 Croft_RestCap(void);
u32 Croft_Rest(u32 secs);                   // offline.c: logged off at home (or in a town, slower) -> rested EXP banked
bool Croft_RestsInTown(void);               // logged off in a town, not at the Croft
u32 Croft_RestedBonus(u32 exp);             // mob.c: a kill's extra EXP from the rested pool (takes it)
// livestock
int Croft_StockReady(int animal);           // items waiting
int Croft_StockCollect(void);               // into the bag (+ Farming EXP); items taken
// paddock errands
int Croft_ErrandSlots(void);
bool Croft_CanForage(int trap);             // trapped at least once
bool Croft_SendErrand(int slot, int trap, int hours);
u32 Croft_ErrandLeft(int slot);             // seconds (0 = back)
int Croft_ErrandCollect(int slot);          // items brought back
// decor
bool Croft_DecorOk(u16 item);               // a cosmetic, or rare+ gear
bool Croft_Place(int slot, u16 item);       // from the bag
bool Croft_Unplace(int slot);               // back to the bag
int Croft_DecorAt(int slot);                // item id, -1 = empty
