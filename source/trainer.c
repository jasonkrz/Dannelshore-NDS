#include "trainer.h"
#include <string.h>

#include "player.h"
#include "quest.h"
#include "gen/assets.h"
#include "gen/tables.h"

int Trainer_ForNpc(int npc)
{
    if (npc < 0 || npc >= NPC_COUNT || !gNpcs[npc].file)    // visions have no sprite file
        return -1;
    for (int t = 0; t < TRAINER_COUNT; t++)
        if (!strcmp(gTrainers[t].npcFile, gNpcs[npc].file))
            return t;
    return -1;
}

int Trainer_Classes(int trainer, u8 out[TRAINER_MAX_CLASSES])
{
    const TrainerDef *t = &gTrainers[trainer];
    int n = 0;
    for (int i = 0; i < t->classCount; i++)
        for (int c = 0; c < CLASS_COUNT; c++)
            if (gClassHash[c] == t->classes[i]) {
                out[n++] = (u8)c;
                break;
            }
    return n;
}

bool Trainer_Open(int trainer)
{
    return trainer >= 0 && trainer < TRAINER_COUNT && gPlayer.level >= gTrainers[trainer].minLevel &&
           Quest_Flag(QFLAG_CLASSES_EXPLAINED);
}
