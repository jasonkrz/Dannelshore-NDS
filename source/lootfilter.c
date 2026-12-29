// The Bag's loot filter and "mark to sell": see lootfilter.h.
#include "lootfilter.h"
#include <string.h>

#include "gearlevel.h"
#include "inventory.h"
#include "player.h"
#include "gen/assets.h"

LootFilter gLootFilter;

static u32 sMarks[SELL_MARKS];          // item key hashes (gItemHash), 0 = empty

void LootFilter_Reset(void)
{
    u8 n = gLootFilter.count;
    memset(&gLootFilter, 0, sizeof gLootFilter);
    gLootFilter.count = n;
}

bool LootFilter_Any(void)
{
    const LootFilter *f = &gLootFilter;
    return f->rarityOff || f->typeOff || f->weaponOff || f->classOff || f->myClassOnly || f->range || f->upgradesOnly;
}

const char *LootFilter_RangeName(u8 r)
{
    static const char *const k[LOOT_RANGES] = { "Any level", "Within 10", "Within 20", "Within 30" };
    return k[r < LOOT_RANGES ? r : 0];
}

// by what the piece does for this hero (gearlevel.c). The filter sees a drop before its bonus lines are rolled,
// so both pieces are looked at without theirs.
bool LootFilter_Better(u16 item)
{
    u8 slot = gItems[item].slot;
    return slot >= SLOT_COUNT || gPlayer.equip[Player_SlotFor(item)] == ITEM_NONE || Gear_Gain(item, NULL, true) > 0;
}

bool LootFilter_Keeps(u16 item)
{
    const LootFilter *f = &gLootFilter;
    const ItemData *d = &gItems[item];
    if (!d->price)
        return true;                                  // unsellable (quest pieces, keys, tokens): always kept
    if (d->rarity < 8 && ((f->rarityOff >> d->rarity) & 1))
        return false;
    if ((f->typeOff >> Inv_TabOf(item)) & 1)
        return false;
    if (d->type != ITYPE_EQUIP)
        return true;
    if (d->slot == SLOT_WEAPON && d->weaponType < 16 && ((f->weaponOff >> d->weaponType) & 1))
        return false;
    u16 mask = Player_ItemClassMask(item);
    if (f->myClassOnly && !((mask >> gPlayer.classId) & 1))
        return false;
    u16 all = (u16)((1u << CLASS_COUNT) - 1);
    if (f->classOff && mask && (mask & all) != all) {   // gear for particular classes: kept if any of them is ticked
        bool any = false;
        for (int c = 0; c < CLASS_COUNT && !any; c++)
            any = ((mask >> c) & 1) && !((f->classOff >> c) & 1);
        if (!any)
            return false;
    }
    if (f->range && d->reqLevel + 10 * f->range < gPlayer.level)
        return false;
    if (f->upgradesOnly && !LootFilter_Better(item))
        return false;
    return true;
}

// ------------------------------------------------------------------ marks

static int Find(u32 h)
{
    for (int i = 0; i < SELL_MARKS; i++)
        if (sMarks[i] == h)
            return i;
    return -1;
}

bool SellMark_Is(u16 item) { return item < ITEM_COUNT && Find(gItemHash[item]) >= 0; }

void SellMark_Toggle(u16 item)
{
    if (item >= ITEM_COUNT)
        return;
    int i = Find(gItemHash[item]);
    if (i >= 0) {
        sMarks[i] = 0;
        return;
    }
    i = Find(0);
    if (i >= 0)
        sMarks[i] = gItemHash[item];
}

int SellMark_Count(void)
{
    int n = 0;
    for (int i = 0; i < SELL_MARKS; i++)
        n += sMarks[i] != 0;
    return n;
}

void SellMark_Capture(u32 out[SELL_MARKS]) { memcpy(out, sMarks, sizeof sMarks); }
void SellMark_Apply(const u32 in[SELL_MARKS]) { memcpy(sMarks, in, sizeof sMarks); }

// ------------------------------------------------------------------ favourites

bool Fav_Toggle(ItemEnh *e, u16 item)
{
    if (!e)
        return false;
    e->fav = !e->fav;
    if (e->fav && SellMark_Is(item))
        SellMark_Toggle(item);                      // a favourite isn't marked to sell
    gInvStamp++;
    return e->fav;
}

void Fav_ClearKey(u16 item)
{
    for (int i = 0; i < gInv.capacity[ITYPE_EQUIP]; i++)
        if (gInv.slot[ITYPE_EQUIP][i].item == item && gInv.enh[i].fav) {
            gInv.enh[i].fav = 0;
            gInvStamp++;
        }
}
