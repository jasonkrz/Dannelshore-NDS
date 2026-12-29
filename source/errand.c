#include "errand.h"
#include <stdio.h>

#include "fixed.h"
#include "level.h"
#include "mail.h"
#include "questfeed.h"
#include "rep.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

#define PENDING_FRAMES (60 * 20)       // (its line may wait its turn; only that line takes a tap)
#define ERRAND_REP     60
#define ERRAND_FEED_KEY 0xFFFF         // questfeed.h: its line (quests use quest * 4 + goal)

static ErrandSave sE, sOffer;
static u16 sPending;

bool Errand_Active(void) { return sE.active; }
const ErrandSave *Errand_Get(void) { return &sE; }
bool Errand_Pending(void) { return sPending > 0 && !sE.active; }
void Errand_Tick(void) { if (sPending) sPending--; }

bool Errand_Offer(u8 look, int town, char *say, int n)
{
    if (sE.active || town < 0)
        return false;
    // a field that belongs to this town, with monsters
    u16 pick[64], np = 0;
    for (u32 l = 0; l < LEVEL_COUNT && np < 64; l++) {
        const LevelInfo *li = &gLevels[l];
        if (li->rep == town && li->kind == ZKIND_FIELD && !li->safe && !li->town && li->mobLvMax)
            pick[np++] = (u16)l;
    }
    sOffer = (ErrandSave){ .active = 1, .look = look, .town = (u8)town };
    if (np && Rng_Range(4)) {
        const LevelInfo *li = &gLevels[pick[Rng_Range(np)]];
        sOffer.kind = ERRAND_KILL;
        sOffer.level = (u16)(li - gLevels);
        sOffer.need = (u16)(15 + Rng_Range(4) * 5);
        u32 lv = li->mobLvMax;
        sOffer.meso = 150 + lv * lv * 6 + sOffer.need * lv * 4;
        if (lv > 25) {                              // past Lv 25 as
            u32 more = (lv - 20) / 5 * 5;           // many more as the level over 20: 45-60 at Lv 50, 105-120 at 110
            sOffer.need = (u16)(sOffer.need + more);
            sOffer.meso += more * lv * 2;
        }
        snprintf(say, n, "Could you thin out the monsters in %s? (tap to help)", li->name);
    } else {
        sOffer.kind = ERRAND_LIFE;
        sOffer.need = (u16)(3 + Rng_Range(3));
        sOffer.meso = 300 + sOffer.need * 150;
        snprintf(say, n, "Could you help out around %s? Fish, mine, cook... (tap to help)", gRepTowns[town].name);
    }
    sPending = PENDING_FRAMES;
    return true;
}

bool Errand_AcceptPending(void)
{
    if (!Errand_Pending())
        return false;
    sE = sOffer;
    sPending = 0;
    char b[64];
    Errand_Goal(b, sizeof b);
    char t[80];
    snprintf(t, sizeof t, "Errand: %s", b);
    Ui_Toast(t, TC_GOLD);
    Save_RequestSoon();
    return true;
}

void Errand_Drop(void)
{
    sE.active = 0;
    Save_RequestSoon();
}

void Errand_Goal(char *out, int n)
{
    if (!sE.active) {
        out[0] = 0;
        return;
    }
    if (sE.kind == ERRAND_KILL)
        snprintf(out, n, "Defeat monsters in %s %u/%u", gLevels[sE.level].name, sE.have, sE.need);
    else
        snprintf(out, n, "Life-skill jobs near %s %u/%u", gRepTowns[sE.town].name, sE.have, sE.need);
}

static void Progress(void)
{
    if (++sE.have < sE.need) {
        char b[24];                                 // on the top screen, as a quest's count
        snprintf(b, sizeof b, "Errand %u/%u", sE.have, sE.need);
        QuestFeed_Push(ERRAND_FEED_KEY, b, false);
        Save_RequestSoon();
        return;
    }
    sE.active = 0;                                  // done: the reward comes by mail
    Mail_Send(MAIL_ERRAND, (u16)(sE.look | sE.town << 8), NULL, NULL, 0, sE.meso);
    Rep_Add(sE.town, ERRAND_REP);
    Ui_Toast("Errand done! Your reward is in the mail", TC_GREEN);
    Save_RequestSoon();
}

void Errand_OnKill(void)
{
    if (sE.active && sE.kind == ERRAND_KILL && gLevel.info && (u16)(gLevel.info - gLevels) == sE.level)
        Progress();
}

void Errand_OnLife(void)
{
    if (sE.active && sE.kind == ERRAND_LIFE && Rep_Here() == sE.town)
        Progress();
}

void Errand_Capture(ErrandSave *out) { *out = sE; }

void Errand_Apply(const ErrandSave *in)
{
    sE = *in;
    if (sE.town >= REP_TOWN_COUNT || (sE.kind == ERRAND_KILL && sE.level >= LEVEL_COUNT))
        sE.active = 0;
}
