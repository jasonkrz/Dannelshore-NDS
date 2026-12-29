// The plague's spread (plague.h).
#include "plague.h"
#include "level.h"
#include "quest.h"
#include "gen/assets.h"

int Plague_Stage(void)
{
    int stage = -1;
    for (int s = 0; s < PLAGUE_STAGES; s++)
        if (gQuest.state[gPlagueAfter[s]] == QS_DONE ||
            (gPlagueAfterOr[s] < QUEST_COUNT && gQuest.state[gPlagueAfterOr[s]] == QS_DONE))
            stage = s;
    return stage;
}

int Plague_Look(void)
{
    if (Plague_Stage() < 0)
        return PLAGUE_NONE;
    if ((PLAGUE_GREY_Q >= 0 && gQuest.state[PLAGUE_GREY_Q] == QS_DONE) ||
        (PLAGUE_GREY_OR_Q >= 0 && gQuest.state[PLAGUE_GREY_OR_Q] == QS_DONE))
        return PLAGUE_GREY;
    if (PLAGUE_RENEW_Q >= 0 && gQuest.state[PLAGUE_RENEW_Q] == QS_DONE)
        return PLAGUE_RENEW;
    return PLAGUE_ROT;
}

int Plague_ZoneLevel(int level)
{
    int look = Plague_Look();
    if (look == PLAGUE_NONE || look == PLAGUE_RENEW || level < 0)
        return 0;
    int stage = Plague_Stage();
    for (int i = 0; i < PLAGUE_ZONES; i++)
        if (gPlagueZone[i] == level && gPlagueStage[i] <= stage) {
            if (look == PLAGUE_GREY)
                return 4;
            int d = 1 + stage - gPlagueStage[i];
            return d > 4 ? 4 : d;
        }
    return 0;
}

int Plague_LevelStage(int level)
{
    int stage = Plague_Stage();
    if (stage < 0 || level < 0)
        return -1;
    for (int i = 0; i < PLAGUE_ZONES; i++)
        if (gPlagueZone[i] == level && gPlagueStage[i] <= stage)
            return gPlagueStage[i];
    return -1;
}

bool Plague_Here(void)
{
    return gLevel.info && Plague_ZoneLevel((int)(gLevel.info - gLevels)) > 0;
}
