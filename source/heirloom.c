// Heirloom gear: see heirloom.h.
#include "heirloom.h"
#include "inventory.h"
#include "legacy.h"
#include "mail.h"
#include "player.h"
#include "gen/assets.h"
#include "gen/tables.h"

int Heirloom_Of(u16 item)
{
    for (int h = 0; h < HEIRLOOM_COUNT; h++)
        if (gHeirlooms[h].item == item)
            return h;
    return -1;
}

int Heirloom_Lv(void)
{
    int lv = gPlayer.level;
    return lv < 1 ? 1 : lv > HEIRLOOM_SCALE_LV ? HEIRLOOM_SCALE_LV : lv;
}

s32 Heirloom_Value(u16 item, u8 stat, s32 v)
{
    (void)stat;
    if (!v || Heirloom_Of(item) < 0)
        return v;
    s32 s = (v * Heirloom_Lv() + (v > 0 ? HEIRLOOM_SCALE_LV / 2 : -HEIRLOOM_SCALE_LV / 2)) / HEIRLOOM_SCALE_LV;
    return s ? s : (v > 0 ? 1 : -1);
}

bool Heirloom_Owned(int h) { return h >= 0 && h < HEIRLOOM_COUNT && (Legacy_Heirlooms() >> h & 1); }

void Heirloom_Own(int h)
{
    if (h >= 0 && h < HEIRLOOM_COUNT)
        Legacy_OwnHeirloom(h);
}

bool Heirloom_Carried(u16 item)
{
    if (Inv_Count(item))
        return true;
    for (int s = 0; s < SLOT_COUNT; s++)
        if (gPlayer.equip[s] == item)
            return true;
    return false;
}

// a new hero starts with a
// copy of each heirloom the account owns, in the bag (no room: the mail)
int Heirloom_StarterCopies(void)
{
    int n = 0;
    for (int h = 0; h < HEIRLOOM_COUNT; h++) {
        u16 it = gHeirlooms[h].item;
        if (!Heirloom_Owned(h) || it == ITEM_NONE || Heirloom_Carried(it))
            continue;
        if (Inv_Add(it, 1))
            Mail_Overflow(it, 1, 0);
        n++;
    }
    return n;
}

void Heirloom_AddMods(StatBlock *s)
{
    int exp = 0;
    for (int slot = 0; slot < SLOT_COUNT; slot++) {
        int h = gPlayer.equip[slot] == ITEM_NONE ? -1 : Heirloom_Of(gPlayer.equip[slot]);
        if (h >= 0)
            exp += gHeirlooms[h].exp;
    }
    s->v[STAT_EXP_RATE] += exp > HEIRLOOM_EXP_CAP ? HEIRLOOM_EXP_CAP : exp;
}
