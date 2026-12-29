// The upgrade arrow (ui_upgrade.h)
#include "ui_upgrade.h"
#include <stdio.h>
#include "gearlevel.h"
#include "inventory.h"
#include "player.h"
#include "text.h"
#include "ui_slots.h"
#include "gen/assets.h"

// a rough worth to this hero's class, only to tell the weaker of two rings worn (player.c SlotFor); whether a
// piece is an upgrade is gearlevel.c's.
s32 UiUpgrade_Worth(u16 item, const ItemEnh *e)
{
    u8 st[ENH_MAX_LINES], up[ENH_MAX_LINES];
    s32 val[ENH_MAX_LINES], sc = 0;
    const ClassData *c = &gClasses[gPlayer.classId];
    int n = Enh_ItemStats(item, e, st, val, up, ENH_MAX_LINES);
    for (int i = 0; i < n; i++)
        switch (st[i]) {
        case STAT_WATK: sc += c->magic ? 0 : val[i] * 4; break;
        case STAT_MATK: sc += c->magic ? val[i] * 4 : 0; break;
        case STAT_ATTACK_POWER: sc += val[i] * 4; break;
        case STAT_STR: case STAT_DEX: case STAT_INT: case STAT_LUK:
            sc += st[i] == c->apStat[0] ? val[i] * 3 : st[i] == c->apStat[1] ? val[i] : 0;
            break;
        case STAT_MAX_HP: case STAT_MAX_MP: sc += val[i] / 10; break;
        default: sc += Stat_IsPct(st[i]) ? val[i] * 3 : val[i]; break;
        }
    return sc;
}

// a piece in the Bag goes through the per-stack memory
static bool Cmp(u16 item, const ItemEnh *e, GearCmp *g)
{
    int i = e >= gInv.enh && e < gInv.enh + INV_CAP ? (int)(e - gInv.enh) : -1;
    return i >= 0 && gInv.slot[ITYPE_EQUIP][i].item == item ? Gear_CompareBag(i, g) : Gear_Compare(item, e, g);
}

bool UiUpgrade_Is(u16 item, const ItemEnh *e)
{
    GearCmp g;
    return Cmp(item, e, &g) && g.dir > 0;
}

static const char *const kUp[7]   = { "...#...", "..###..", ".#####.", "#######", "..###..", "..###..", "..###.." };
static const char *const kUp2[8]  = { "...#...", "..###..", ".#####.", "###.###", "...#...", "..###..", ".#####.", "###.###" };
static const char *const kDown[7] = { "..###..", "..###..", "..###..", "#######", ".#####.", "..###..", "...#..." };

static void Mark(int x, int y, const GearCmp *g)
{
    const char *const *k = g->dir < 0 ? kDown : g->big ? kUp2 : kUp;
    for (int pass = 0; pass < 2; pass++)
        for (int r = 0; r < (k == kUp2 ? 8 : 7); r++)
            for (int c = 0; c < 7; c++)
                if (k[r][c] == '#') {
                    if (pass == 0)
                        Text_FillRect(x + c - 1, y + r - 1, 3, 3, TC_WHITE);
                    else
                        Text_FillRect(x + c, y + r, 1, 1, g->dir < 0 ? TC_RED : TC_GREEN);
                }
}

// a gear slot's corner: the cross (not for you), the check, or the green arrow (stronger than what you wear; two: by far)
void UiUpgrade_Badge(int x, int y, u16 item, const ItemEnh *e)
{
    GearCmp g;
    if (Cmp(item, e, &g) && g.dir > 0)
        Mark(x, y, &g);
    else
        UiSlot_Badge(x, y, Player_CanEquip(item));
}

int UiUpgrade_SignW(const GearCmp *g)
{
    if (!g->dir)
        return 0;
    char b[8];
    snprintf(b, sizeof b, "%+d", g->lv);
    bool was = Text_IsSmall();
    Text_SetSmall(true);
    int w = 9 + (g->num ? Text_Width(b) + 1 : 0);
    Text_SetSmall(was);
    return w;
}

int UiUpgrade_Sign(int x, int y, const GearCmp *g)
{
    if (!g->dir)
        return x;
    Mark(x + 1, y, g);
    if (!g->num)
        return x + 9;
    char b[8];
    snprintf(b, sizeof b, "%+d", g->lv);
    bool was = Text_IsSmall();
    Text_SetSmall(true);
    x = Text_Draw(x + 10, y, b, g->dir < 0 ? TC_RED : TC_GREEN);
    Text_SetSmall(was);
    return x;
}
