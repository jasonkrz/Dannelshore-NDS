// the upgrade sign: what a piece of gear would do for this hero (gearlevel.h). One look everywhere.
#pragma once
#include <nds.h>
#include "gearlevel.h"

bool UiUpgrade_Is(u16 item, const ItemEnh *e);                       // stronger for this hero than what sits in its slot
s32  UiUpgrade_Worth(u16 item, const ItemEnh *e);                    // rough worth to this hero's class (player.c: the weaker ring)
void UiUpgrade_Badge(int x, int y, u16 item, const ItemEnh *e);      // a slot's corner: cross / check / green arrow (two: by far)
// beside a name or a level: the arrow (green up, two in one, red down) and the item levels, "+14"; nothing when about even
int  UiUpgrade_Sign(int x, int y, const GearCmp *g);                 // -> the x after it
int  UiUpgrade_SignW(const GearCmp *g);
