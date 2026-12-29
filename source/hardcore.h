// Hardcore heroes (death = "Fallen memorial"). A hero made with
// Hardcore on has one life: the first fall ends them. Their save stays as a memorial (name, class, level, where they
// fell and to what, when), shown as a tombstone in the camp (charsel.c); it can't be played again, only laid to rest
// (Delete). The flag and the fall live in the save (v86 HardcoreSave).
#pragma once
#include <nds.h>

typedef struct {
    u8 on;                          // made with Hardcore on
    u8 fallen;                      // fell: a memorial now
    u16 level;                      // the level they fell at
    u32 killer;                     // the monster species' hash that landed the blow (0 = none / a hazard)
    u32 map;                        // the map's hash where they fell
    u32 at;                         // time() of the fall
} HardcoreSave;                     // 16 B

extern HardcoreSave gHardcore;
extern u16 gLastHitBy;              // MobId of the last monster to hit the hero (MOB_NONE: a hazard); set by mob.c

static inline bool Hardcore_On(void) { return gHardcore.on; }
void Hardcore_Fall(void);           // the hero fell: record it (Death_Start calls it for a Hardcore hero)
// the Hardcore title a hero of that level has earned (legacy.c's Ironblood / Unbroken / Deathless), NULL none
static inline const char *Hardcore_Title(u16 level)
{
    return level >= 100 ? "the Deathless" : level >= 50 ? "the Unbroken" : level >= 20 ? "Ironblood" : NULL;
}
