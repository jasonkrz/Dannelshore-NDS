#include "hardcore.h"
#include <time.h>
#include "level.h"
#include "log.h"
#include "player.h"
#include "gen/assets.h"

HardcoreSave gHardcore;
u16 gLastHitBy = MOB_NONE;

void Hardcore_Fall(void)
{
    if (!gHardcore.on || gHardcore.fallen)
        return;
    gHardcore.fallen = 1;
    gHardcore.level = gPlayer.level;
    gHardcore.killer = gLastHitBy < MOB_SPECIES_COUNT ? gMobHash[gLastHitBy] : 0;
    gHardcore.map = gLevel.info ? gLevelHash[gLevel.info - gLevels] : 0;
    gHardcore.at = (u32)time(NULL);
    Log("hardcore: %s fell at Lv %u (%s)", gPlayer.name, (unsigned)gPlayer.level,
        gLevel.info ? gLevel.info->name : "?");
}
