// Catch-up journals (catchup.h).
#include "catchup.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "expfeed.h"
#include "inventory.h"
#include "player.h"
#include "rep.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

_Static_assert(REP_TOWN_COUNT <= CATCHUP_VAULT_TOWNS, "vault v4 keeps 32 towns");

static u32 sAccount;            // bit = gRepTowns index: at Exalted with some hero of the account (the vault's)
static u32 sDay;                // this hero's last journal day (time / 86400), 0 = never

static u32 Today(void) { return (u32)time(NULL) / 86400u; }

bool Catchup_AccountExalted(int t) { return t >= 0 && t < REP_TOWN_COUNT && ((sAccount >> t) & 1); }

void Catchup_Tick(void)
{
    u32 add = 0;
    for (int t = 0; t < REP_TOWN_COUNT; t++)
        if (!((sAccount >> t) & 1) && Rep_Tier(t) >= REP_EXALTED)
            add |= 1u << t;
    if (!add)
        return;
    sAccount |= add;
    Save_VaultChanged(true);                    // the account's record: the vault now, the hero soon
}

int Catchup_Journal(u16 item)
{
    for (int i = 0; i < CATCHUP_COUNT; i++)
        if (gCatchups[i].journal == item)
            return i;
    return -1;
}

// EXP a read gives this hero now; *reduced: over the town's levels (a smaller share)
static u32 JournalExp(const CatchupDef *c, bool *reduced)
{
    u16 lv = gPlayer.level;
    *reduced = lv > c->hi;
    if (lv >= PLAYER_LEVEL_CAP || lv > c->hi + CATCHUP_REDUCED_LV)
        return 0;
    if (!*reduced)
        return (u32)((u64)Player_ExpToNext(lv) * CATCHUP_JOURNAL_PCT / 100);
    return (u32)((u64)Player_ExpToNext(c->hi) * CATCHUP_REDUCED_PCT / 100);
}

bool Catchup_Use(u16 item)
{
    int i = Catchup_Journal(item);
    if (i < 0)
        return false;
    const CatchupDef *c = &gCatchups[i];
    const char *town = gRepTowns[c->town].name;
    char b[56], n[16];
    bool reduced;
    u32 exp = JournalExp(c, &reduced);
    if (!exp) {
        if (gPlayer.level >= PLAYER_LEVEL_CAP)
            Ui_Toast("No EXP: level cap", TC_MUTED);
        else {
            snprintf(b, sizeof b, "No EXP: above %s's levels", town);
            Ui_Toast(b, TC_MUTED);
        }
        return false;
    }
    if (sDay == Today()) {
        Ui_Toast("A journal was read today", TC_MUTED);
        return false;
    }
    sDay = Today();
    Inv_Take(item, 1);
    Player_AddExp(exp);
    ExpFeed_Gain(exp);
    Ui_FormatThousands(n, sizeof n, exp);
    if (reduced)
        snprintf(b, sizeof b, "+%s EXP (above %s's levels)", n, town);
    else
        snprintf(b, sizeof b, "+%s EXP", n);
    Ui_Toast(b, TC_GOLD);
    Ui_HeaderDirty();
    Save_RequestSoon();
    return true;
}

void Catchup_UseText(u16 item, char *out, int n)
{
    int i = Catchup_Journal(item);
    if (i < 0) {
        out[0] = 0;
        return;
    }
    const CatchupDef *c = &gCatchups[i];
    bool reduced;
    u32 exp = JournalExp(c, &reduced);
    char e[16];
    Ui_FormatThousands(e, sizeof e, exp);
    if (!exp)
        snprintf(out, n, "No EXP: above Lv %u", c->hi + CATCHUP_REDUCED_LV);
    else if (sDay == Today())
        snprintf(out, n, "+%s EXP. Read today", e);
    else
        snprintf(out, n, "+%s EXP%s, once a day", e, reduced ? " (reduced)" : "");
}

int Catchup_TrinketHi(u16 item)
{
    for (int i = 0; i < CATCHUP_COUNT; i++)
        if (gCatchups[i].trinket == item)
            return gCatchups[i].hi;
    return -1;
}

void Catchup_AddMods(StatBlock *s)
{
    for (int slot = 0; slot < SLOT_COUNT; slot++) {
        u16 it = gPlayer.equip[slot];
        if (it == ITEM_NONE)
            continue;
        for (int i = 0; i < CATCHUP_COUNT; i++)
            if (gCatchups[i].trinket == it && gPlayer.level <= gCatchups[i].hi)
                s->v[STAT_EXP_RATE] += CATCHUP_TRINKET_EXP;
    }
}

void Catchup_VaultCapture(u32 out[CATCHUP_VAULT_TOWNS])
{
    memset(out, 0, sizeof(u32) * CATCHUP_VAULT_TOWNS);
    for (int t = 0, k = 0; t < REP_TOWN_COUNT; t++)
        if ((sAccount >> t) & 1)
            out[k++] = gRepTowns[t].hash;
}

void Catchup_VaultApply(const u32 in[CATCHUP_VAULT_TOWNS])
{
    sAccount = 0;
    for (int k = 0; k < CATCHUP_VAULT_TOWNS; k++)
        for (int t = 0; in[k] && t < REP_TOWN_COUNT; t++)
            if (gRepTowns[t].hash == in[k])
                sAccount |= 1u << t;
}

u32 Catchup_Day(void) { return sDay; }
void Catchup_SetDay(u32 day) { sDay = day; }
