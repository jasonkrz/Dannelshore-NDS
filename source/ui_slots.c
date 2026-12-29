#include "textfile.h"
#include "gen/tables.h"
#include "heirloom.h"
#include "catchup.h"
#include "ui_slots.h"
#include "gearpower.h"
#include "ui_upgrade.h"
#include "lootfilter.h"
#include "collect.h"
#include "wardrobe.h"
#include "combat.h"
#include "enhance.h"
#include <stdio.h>
#include "player.h"
#include "rep.h"
#include "skill.h"
#include "talent.h"
#include "subgfx.h"
#include "text.h"
#include "gen/assets.h"
#include <stdlib.h>
#include <string.h>
#include "inventory.h"
#include "life.h"
#include "ui_common.h"

static void Disc(int cx, int cy, int r, u8 color)
{
    for (int dy = -r; dy <= r; dy++) {
        int w = 0;
        while ((w + 1) * (w + 1) + dy * dy <= r * r + r)
            w++;
        Text_FillRect(cx - w, cy + dy, 2 * w + 1, 1, color);
    }
}

void UiSlot_Draw(int x, int y, int cell, u8 edge, bool sel)
{
    int r = cell / 2 - 2;
    Text_FillRect(x, y, cell, cell, TC_CLEAR);
    Disc(x + cell / 2, y + cell / 2, r, sel ? TC_GOLD : edge);
    Disc(x + cell / 2, y + cell / 2, r - (sel ? 2 : 1), TC_CLEAR);   // hollow: the icon shows through
}

void UiSlot_Ring(int x, int y, int cell, u8 color)        // a 2 px ring on the text layer (selection)
{
    int r = cell / 2 - 1;
    Disc(x + cell / 2, y + cell / 2, r, color);
    Disc(x + cell / 2, y + cell / 2, r - 2, TC_CLEAR);
}

static bool RingAt(int dx, int dy, int r)
{
    int d4 = 4 * (dx * dx + dy * dy);
    return d4 >= (2 * r - 1) * (2 * r - 1) && d4 < (2 * r + 1) * (2 * r + 1);
}

bool UiSlot_RimAt(int dx, int dy) { return RingAt(dx, dy, UISLOT_RIM_R); }   // shared with the well sprite (subgfx.c)

void UiSlot_SelRing(int x, int y, int cell, u8 color)
{
    int cx = x + cell / 2, cy = y + cell / 2, r = UISLOT_RIM_R + 2;
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (RingAt(dx, dy, UISLOT_RIM_R + 1))
                Text_FillRect(cx + dx, cy + dy, 1, 1, color);
}

void UiSlot_Rim(int x, int y, int cell, u8 color)
{
    int cx = x + cell / 2, cy = y + cell / 2, r = UISLOT_RIM_R + 1;
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (UiSlot_RimAt(dx, dy) && !(dx < 0 && dy > 0))   // (the lower-left quarter: the well, under the item)
                Text_FillRect(cx + dx, cy + dy, 1, 1, color);
}

u8 UiSlot_RimColor(u16 item)
{
    if (item == ITEM_NONE || item == ITEM_EMPTY || item >= ITEM_COUNT || gItems[item].rarity == RARITY_COMMON)
        return TC_CHIP_ON;                                    // brass (the satchel's wood rows)
    return Text_RarityColor(gItems[item].rarity);
}

// a cheap angle (0..255) for dashing circles
static int Angle(int dx, int dy)
{
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    int a = ax + ay ? 32 * ay / (ax + ay) : 0;     // 0..32 within the quadrant (diamond angle)
    if (dx < 0) a = 64 - a;
    if (dy < 0) a = 128 - a;
    return a * 2;
}

void UiSlot_Stitch(int cx, int cy, int r, u8 color)       // dashed thread ring (leather pockets)
{
    int lo = (2 * r - 1) * (2 * r - 1), hi = (2 * r + 1) * (2 * r + 1);
    for (int dy = -r - 1; dy <= r + 1; dy++)
        for (int dx = -r - 1; dx <= r + 1; dx++) {
            int d = 4 * (dx * dx + dy * dy);
            if (d >= lo && d < hi && (Angle(dx, dy) / 10) % 2 == 0)
                Text_FillRect(cx + dx, cy + dy, 1, 1, color);
        }
}

void UiSlot_StitchRect(int x, int y, int w, int h, u8 color)  // dashed thread box: 3 on, 2 off
{
    for (int i = 0; i < w; i++)
        if (i % 5 < 3) {
            Text_FillRect(x + i, y, 1, 1, color);
            Text_FillRect(x + i, y + h - 1, 1, 1, color);
        }
    for (int i = 0; i < h; i++)
        if (i % 5 < 3) {
            Text_FillRect(x, y + i, 1, 1, color);
            Text_FillRect(x + w - 1, y + i, 1, 1, color);
        }
}

void UiSlot_Mini(int cx, int cy, int r, u8 edge)
{
    Disc(cx, cy, r, edge);
    Disc(cx, cy, r - 1, TC_CELL);
}

u8 UiSlot_Edge(u16 item)
{
    if (item == ITEM_NONE || item >= ITEM_COUNT)
        return TC_CHIP_EDGE;
    return gItems[item].rarity == RARITY_COMMON ? TC_MUTED : Text_RarityColor(gItems[item].rarity);
}

void UiCard_Place(int sx, int sy, int cell, int w, int h, int top, int *x, int *y)
{
    *x = sx + cell + 2;
    if (*x + w > 254)
        *x = sx - w - 2;                    // no room on the right: the left side
    if (*x < 2)
        *x = 2;
    *y = sy - 4;
    if (*y + h > 190)
        *y = 190 - h;
    if (*y < top)
        *y = top;
}

void UiCard_HideUnder(int x, int y, int w, int h, int first, int n, int cell, void (*pos)(int i, int *x, int *y))
{
    for (int i = 0; i < n; i++) {
        int cx, cy;
        pos(first + i, &cx, &cy);
        if (cx + cell > x && cx < x + w && cy + cell > y && cy < y + h)
            SubGfx_HideCell((u8)i);
    }
}

void UiSlot_Badge(int x, int y, bool ok)
{
    static const char *const kCheck[6] = { "......#", ".....##", "#...##.", "##.##..", ".###...", "..#...." };
    static const char *const kCross[6] = { "##...##", ".##.##.", "..###..", "..###..", ".##.##.", "##...##" };
    const char *const *g = ok ? kCheck : kCross;
    for (int pass = 0; pass < 2; pass++)            // outline first, then the mark
        for (int r = 0; r < 6; r++)
            for (int c = 0; c < 7; c++)
                if (g[r][c] == '#') {
                    if (pass == 0)
                        Text_FillRect(x + c - 1, y + r - 1, 3, 3, TC_WHITE);   // ink: dark outline
                    else
                        Text_FillRect(x + c, y + r, 1, 1, ok ? TC_GREEN : TC_RED);
                }
}

int gUiSetTierCap = 99;

int UiCard_SetLines(int x, int y, int w, u16 item, bool draw)
{
    u8 set = gItems[item].set;
    if ((int)set >= SET_COUNT)
        return y;
    const SetData *sd = &gSets[set];
    int n = Player_SetWorn(set);
    char b[48];
    // counted up to the last
    // bonus: the full set only when wearing all of it does something (a dungeon set's aura)
    int top = sd->auraName || !sd->tierCount ? sd->slots : sd->tierN[sd->tierCount - 1];
    snprintf(b, sizeof b, "%d/%d", n < top ? n : top, top);   // count right-aligned: always readable
    int cw = Text_Width(b);
    if (draw) {
        Text_DrawRight(x + w, y, b, n ? TC_GREEN : TC_MUTED);
        Text_DrawWrappedN(x, y, w - cw - 4, sd->name, sd->kind == 1 ? TC_RED : TC_GOLD, 2);
    }
    const char *more = Text_WrapSkip(sd->name, w - cw - 4, 1);  // a long set name: two lines, never cut
    y += Text_LineH() * (more && *more ? 2 : 1);
    int t0 = 0, t1 = sd->tierCount;
    if (gUiSetTierCap < sd->tierCount) {          // a tight card: the next tier to reach (then the ones after)
        while (t0 < sd->tierCount - 1 && n >= sd->tierN[t0])
            t0++;
        t1 = t0 + gUiSetTierCap;
        if (t1 > sd->tierCount) t1 = sd->tierCount;
    }
    for (int t = t0; t < t1; t++) {
        int len = snprintf(b, sizeof b, "%u:", sd->tierN[t]);
        for (int m = 0; m < sd->tierModCount[t] && len < (int)sizeof b - 12; m++) {
            const StatMod *sm = &sd->tierMods[t][m];
            len += snprintf(b + len, sizeof b - len, " %s+%d%s", gStatLabel[sm->stat], sm->value, Stat_IsPct(sm->stat) ? "%" : "");
        }
        if (Text_Width(b) > w) {                    // (beta B29) a long tier wraps to a second line
            const char *rest = Text_WrapSkip(b, w, 1);
            if (draw)
                Text_DrawWrappedN(x, y, w, b, n >= sd->tierN[t] ? TC_GREEN : TC_MUTED, 2);
            y += Text_LineH() * (rest && *rest ? 2 : 1);
            continue;
        }
        if (draw)
            Text_DrawFit(x, y, w, b, n >= sd->tierN[t] ? TC_GREEN : TC_MUTED);
        y += Text_LineH();
    }
    if (sd->auraName && t1 == sd->tierCount) {      // a full dungeon set's aura (aura.c), after the last tier
        snprintf(b, sizeof b, "%u: %s aura", sd->slots, sd->auraName);
        if (draw)
            Text_DrawFit(x, y, w, b, n >= sd->slots ? TC_GOLD : TC_MUTED);
        y += Text_LineH();
    }
    return y;
}

int UiCard_ClassRow(int x, int y, int w, u16 item, bool draw)
{
    u16 m = Player_ItemClassMask(item), all = (u16)((1u << CLASS_COUNT) - 1);
    const ClassData *me = &gClasses[gPlayer.classId];
    bool weapon = gItems[item].slot == SLOT_WEAPON;
    if ((weapon ? me->noWeapons : me->noArmor) && !Skill_Unlocked(weapon ? UNLOCK_WEAPONS : UNLOCK_ARMOR)) {
        if (draw)                                   // the Mob: no gear until its passive unlocks it
            Text_DrawFit(x, y, w, weapon ? "Your form can't hold it yet" : "Your form can't wear it yet", TC_RED);
        return y + Text_LineH();
    }
    if ((m & all) == all) {
        if (draw)
            Text_Draw(x, y, "All classes", TC_MUTED);
        return y + Text_LineH();
    }
    int n = 0, pitch = 0;
    for (int c = 0; c < CLASS_COUNT; c++)
        if (c != CLASS_BEGINNER) {                  // Beginner = no class yet (beta 16c B4: the Mob listed too)
            char tag[4] = { gClasses[c].name[0], gClasses[c].name[1], gClasses[c].name[2], 0 };   // (beta B29: "Ne" read "Me")
            int tw = Text_Width(tag) + 4;
            if (tw > pitch) pitch = tw;
            n++;
        }
    int per = w / pitch, rows = (n + per - 1) / per;
    per = (n + rows - 1) / rows;                    // balanced: 8 tags = 8 x 1 or 4 x 2
    int k = 0;
    for (int c = 0; c < CLASS_COUNT; c++) {
        if (c == CLASS_BEGINNER)
            continue;
        char tag[4] = { gClasses[c].name[0], gClasses[c].name[1], gClasses[c].name[2], 0 };
        int cx = x + (k % per) * pitch, cy = y + (k / per) * Text_LineH();
        k++;
        bool ok = (m >> c) & 1, me = c == gPlayer.classId;
        if (draw) {
            Text_Draw(cx, cy, tag, me ? (ok ? TC_GREEN : TC_RED) : ok ? TC_WHITE : TC_MUTED);   // muted reads on parchment and leather
            if (me)
                Text_FillRect(cx, cy + Text_LineH() - 2, Text_Width(tag), 1, ok ? TC_GREEN : TC_RED);   // you
        }
    }
    return y + rows * Text_LineH();
}

void UiSlot_Icon(u8 cell, u16 item, int x, int y, bool dim)
{
    UiSlot_Mini(x + 8, y + 8, 9, UiSlot_Edge(item));
    SubGfx_SetCell(cell, item, x, y, dim);
}

// Equip details (moved from ui_bag.c, for the Free Market's stall cards): slot + level, who can wear
// it, quality / scroll slots, then the stats with their upgrades (blue = scrolled, green = crafted), each with the
// change vs what you wear in that slot (green = better, red = worse), then stats you'd lose. Returns the y after.
static bool sGearDraw;
static int GT(int x, int y, const char *s, u8 c) { return sGearDraw ? Text_Draw(x, y, s, c) : x + Text_Width(s); }
static void GTR(int rx, int y, const char *s, u8 c) { if (sGearDraw) Text_DrawRight(rx, y, s, c); }

// a piece's skill bonus, "+2 Rend" (skill.c Skill_GearBonus); its class named when others can wear it
static int SkillLines(int x, int y, int w, u16 item, const ItemEnh *enh, bool draw)
{
    const ItemData *it = &gItems[item];
    for (int k = 0; enh && k < ENH_BONUS && enh->bv[k]; k++)   // crafted "+1 <skill>", green like
        if (Enh_IsSkill(enh, k)) {                                // the other crafted bonuses
            char l[40];
            Enh_BonusLabel(enh, k, l, sizeof l);
            if (draw)
                Text_DrawFit(x, y, w, l, TC_GREEN);
            y += Text_LineH();
        }
    if (it->bonusSkill >= SKILL_COUNT || !it->bonusLevels)
        return y;
    const SkillData *sk = &gSkills[it->bonusSkill];
    char b[64];
    if (Player_ItemClassMask(item) == BIT(sk->classId))
        snprintf(b, sizeof b, "+%u %s", it->bonusLevels, sk->name);
    else
        snprintf(b, sizeof b, "+%u %s (%s)", it->bonusLevels, sk->name, gClasses[sk->classId].name);
    int lines = draw ? Text_DrawWrappedN(x, y, w, b, TC_GOLD, 2) : *Text_WrapSkip(b, w, 1) ? 2 : 1;
    return y + lines * Text_LineH();
}

// (gearpower.h) what the smith made of a piece and what it is good for: the level it was raised to, the power
// on it (muted: worn, but two others already work), the monsters it is good against, the power it teaches
static int PowerLines(int x, int y, int w, u16 item, const ItemEnh *enh, bool draw)
{
    const ItemData *it = &gItems[item];
    if (it->type != ITYPE_EQUIP)
        return y;
    char b[80];
    if (enh && enh->up && Gear_RaisedLv(item, enh) > it->reqLevel) {
        snprintf(b, sizeof b, "Raised to Lv %d", Gear_RaisedLv(item, enh));
        if (draw)
            Text_DrawFit(x, y, w, b, TC_BLUE);
        y += Text_LineH();
    }
    int p = Pw_Of(enh);
    if (p >= 0 && p < GEAR_POWER_COUNT) {
        // (a third one worn does nothing: UI state, not a hint)
        bool rest = enh >= gPlayer.equipEnh && enh < gPlayer.equipEnh + SLOT_COUNT && !Pw_Working(enh - gPlayer.equipEnh);
        snprintf(b, sizeof b, rest ? "%s (at rest): %s" : "%s: %s", gGearPowers[p].name, gGearPowers[p].line);
        int lines = draw ? Text_DrawWrappedN(x, y, w, b, rest ? TC_MUTED : TC_GOLD, 3)
                  : !*Text_WrapSkip(b, w, 1) ? 1 : !*Text_WrapSkip(b, w, 2) ? 2 : 3;
        y += lines * Text_LineH();
    }
    if (it->bane && it->bane < SLAY_GROUPS) {
        snprintf(b, sizeof b, "+%d%% against %s", PW_BANE_PCT, gSlayPlural[it->bane]);
        if (draw)
            Text_DrawFit(x, y, w, b, TC_GREEN);
        y += Text_LineH();
    }
    p = Pw_Teaches(item);
    if (p >= 0) {
        snprintf(b, sizeof b, Pw_Known(p) ? "Teaches %s (known)" : "Teaches %s", gGearPowers[p].name);
        int lines = draw ? Text_DrawWrappedN(x, y, w, b, Pw_Known(p) ? TC_MUTED : TC_LEGEND, 2) : *Text_WrapSkip(b, w, 1) ? 2 : 1;
        y += lines * Text_LineH();
    }
    return y;
}

int UiCard_SkillBonus(int x, int y, int w, u16 item, const ItemEnh *enh, bool draw)
{
    return PowerLines(x, SkillLines(x, y, w, item, enh, draw), w, item, enh, draw);
}

// what a piece needs of a stat to be worn (after the Mob class's cuts); 0 where no stat counts: a
// Homesteader, a subclass's own weapon family (player.c Player_CanEquip)
static u16 NeedStat(u16 item, int s)
{
    const ItemData *it = &gItems[item];
    if (it->type != ITYPE_EQUIP || gPlayer.classId == CLASS_HOMESTEADER ||
        (it->slot == SLOT_WEAPON && Talent_SpecGrants(it->weaponType)))
        return 0;
    return Player_ReqStat(item, s);
}

static const char *const kReqStat[4] = { "STR", "DEX", "INT", "LUK" };

int UiCard_ReqLine(int x, int y, int w, u16 item, bool draw)
{
    char b[16];
    int rx = x;
    for (int s = 0; s < 4; s++) {
        u16 need = NeedStat(item, s);
        if (!need)
            continue;
        if (rx == x) {
            if (draw)
                Text_Draw(x, y, "Req", TC_MUTED);
            rx = x + Text_Width("Req") + 4;
        }
        snprintf(b, sizeof b, "%s %u", kReqStat[s], need);
        if (rx + Text_Width(b) > x + w) {           // (four stats: a second line)
            y += Text_LineH();
            rx = x + Text_Width("Req") + 4;
        }
        if (draw)
            Text_Draw(rx, y, b, gPlayer.stats.v[STAT_STR + s] >= need ? TC_WHITE : TC_RED);
        rx += Text_Width(b) + 6;
    }
    return rx > x ? y + Text_LineH() : y;
}

// an item's req_rep as a line: "Requires Exalted with Frostwick" / "Requires Hated by the Encampment"
const char *UiCard_RepReq(u16 item, char *b, size_t n)
{
    const ItemData *it = &gItems[item];
    if (!it->reqRepTown) {
        b[0] = 0;
        return b;
    }
    snprintf(b, n, "Requires %s %s %s", Rep_ReqName(it->reqRep), it->reqRep >= REP_TIER_COUNT ? "by" : "with",
             gRepTowns[it->reqRepTown - 1].name);
    return b;
}

const char *UiCard_WhyNot(u16 item, char *b, size_t n)  // the first of Player_CanEquip's checks it fails, in its order
{
    const ItemData *it = &gItems[item];
    const ClassData *c = &gClasses[gPlayer.classId];
    bool weapon = it->slot == SLOT_WEAPON;
    if (gPlayer.level < it->reqLevel) {
        snprintf(b, n, "Needs Lv %u", it->reqLevel);
        return b;
    }
    if (!Player_ItemRepOk(item)) {                      // "Requires Exalted with Frostwick"
        UiCard_RepReq(item, b, n);
        return b;
    }
    if (weapon ? c->noWeapons : c->noArmor) {
        if (!Skill_Unlocked(weapon ? UNLOCK_WEAPONS : UNLOCK_ARMOR)) {
            snprintf(b, n, weapon ? "Your form can't hold it yet" : "Your form can't wear it yet");
            return b;
        }
    } else if (!(Player_ItemClassMask(item) & BIT(gPlayer.classId))) {
        snprintf(b, n, "Not for %s%s", c->name, gPlayer.classId == CLASS_SAMURAI ? "" : "s");
        return b;
    }
    if (!Talent_WeaponOk(item)) {
        snprintf(b, n, "The subclass can't use it");
        return b;
    }
    for (int s = 0; s < 4; s++)
        if (gPlayer.stats.v[STAT_STR + s] < NeedStat(item, s)) {
            snprintf(b, n, "Needs %s %u", kReqStat[s], NeedStat(item, s));
            return b;
        }
    snprintf(b, n, "Requirements not met");
    return b;
}

// (R8) a bonus line's tier after its stat: "T1" muted, "T2" white, "T3" gold
static const char *const kTierTag[4] = { "", "T1", "T2", "T3" };
static const u8 kTierCol[4] = { TC_MUTED, TC_MUTED, TC_WHITE, TC_GOLD };
const char *UiTier_Tag(int t) { return kTierTag[t < 0 || t > 3 ? 0 : t]; }
u8 UiTier_Col(int t) { return kTierCol[t < 0 || t > 3 ? 0 : t]; }

// (life tools are equipment, their card as gear's) a life skill tool's card: "Fishing Tool" muted with
// "Equipped" on the right, then one line per knob it changes (blue; red for a drawback), and against the tool picked
// for that skill the difference on the right, green / red, as gear against what is worn.
int UiCard_Tool(int x, int y, int w, u16 item, bool draw)
{
    char b[40];
    int right = x + w, sk = Life_ToolSkill(item);
    sGearDraw = draw;
    snprintf(b, sizeof b, "%s Tool", sk >= 0 ? gLifeSkills[sk].name : "");
    GT(x, y, b, TC_MUTED);
    if (Life_ToolEquipped(item))
        GTR(right, y, "Equipped", TC_GREEN);
    y += Text_LineH();
    // what it's for, on every tool: the skill can't be done without one
    if (sk >= 0) {
        snprintf(b, sizeof b, "Needed for %s", gLifeSkills[sk].name);
        GT(x, y, b, TC_WHITE);
        y += Text_LineH();
    }
    u16 on = Life_ToolOn(sk);
    bool cmp = on && on != item;                    // (a tool worn is out of the bag since 12-17, so none compared)
    for (int k = 0; k < LTK_COUNT; k++) {
        int v = Life_ToolDelta(item, k), d = v - (cmp ? Life_ToolDelta(on, k) : 0);
        if (!v && !(cmp && d))
            continue;
        if (k >= LTK_TWIN) {                        // (fork CC) a legendary's quality: a gold line, no number
            if (v)
                GT(x, y, k == LTK_LEGEND ? Life_ToolLegendLabel(item) : Life_ToolKnobLabel(k), TC_GOLD), y += Text_LineH();
            continue;
        }
        snprintf(b, sizeof b, k == LTK_HITS ? "%s %+d" : "%s %+d%%", Life_ToolKnobLabel(k), v);
        GT(x, y, b, v < 0 ? TC_RED : TC_BLUE);
        if (cmp && d) {
            snprintf(b, sizeof b, "%+d", d);
            GTR(right, y, b, d > 0 ? TC_GREEN : TC_RED);
        }
        y += Text_LineH();
    }
    // its specialties: "Sewing +20%", one line each, compared as the knobs are
    for (int w = LW_NONE + 1; w < LW_COUNT; w++) {
        int v = Life_ToolWorkDelta(item, w), d = v - (cmp ? Life_ToolWorkDelta(on, w) : 0);
        if (!v && !(cmp && d))
            continue;
        snprintf(b, sizeof b, "%s %+d%%", Life_ToolWorkLabel(w), v);
        GT(x, y, b, TC_BLUE);
        if (cmp && d) {
            snprintf(b, sizeof b, "%+d", d);
            GTR(right, y, b, d > 0 ? TC_GREEN : TC_RED);
        }
        y += Text_LineH();
    }
    return y;
}

// what a gear piece is: its slot ("Coat"), or a weapon's type, "One-Handed" / "Two-Handed" as 1H / 2H
const char *UiCard_GearKind(const ItemData *it)
{
    if (it->slot != SLOT_WEAPON || it->weaponType >= WEAPON_TYPE_COUNT)
        return gSlotInfo[it->slot].name;
    const char *n = gWeaponTypes[it->weaponType].name;
    static char b[24];
    if (!strncmp(n, "One-Handed ", 11) || !strncmp(n, "Two-Handed ", 11)) {
        snprintf(b, sizeof b, "%cH %s", n[0] == 'O' ? '1' : '2', n + 11);
        return b;
    }
    return n;
}

int UiCard_Gear(int x, int y, int w, u16 item, const ItemEnh *enh, bool draw)
{
    const ItemData *it = &gItems[item];
    char b[40];
    int lim = y + 9 * Text_LineH(), right = x + w;
    sGearDraw = draw;
    if (it->ilvl)                                   // (R4) "Coat iLvl 54"
        snprintf(b, sizeof b, "%s  iLvl %d", UiCard_GearKind(it), Gear_Level(item, enh));
    else
        snprintf(b, sizeof b, "%s%s", it->type == ITYPE_CASH ? "Cash " : "", UiCard_GearKind(it));
    GT(x, y, b, TC_MUTED);
    GearCmp gc;                                     // beside it, whether it is better for this hero
    if (draw && it->ilvl && Gear_Compare(item, enh, &gc)) {
        bool small = Text_LineH() == TEXT_SMALL_LINE_H;
        int sx = x + Text_Width(b) + 4, room = right - sx - (it->reqLevel ? 36 : 0);
        if (UiUpgrade_SignW(&gc) > room)
            gc.num = false;
        Text_SetSmall(small);
        if (UiUpgrade_SignW(&gc) <= room)
            UiUpgrade_Sign(sx, y, &gc);
        Text_SetSmall(small);
    }
    if (it->reqLevel) {
        snprintf(b, sizeof b, "Lv %u", it->reqLevel);
        GTR(right, y, b, gPlayer.level >= it->reqLevel ? TC_WHITE : TC_RED);
    }
    y += Text_LineH();
    bool flow = gUiSetTierCap < 0;             // the tightest card: stats several to a line, and who can
    if (it->type == ITYPE_EQUIP && !(flow && (Player_ItemClassMask(item) & BIT(gPlayer.classId))))   // wear it only when
        y = UiCard_ClassRow(x, y, w, item, draw);                                                    // you can't
    {                                          // the stats it needs, red when unmet
        int ry = UiCard_ReqLine(x, y, w, item, draw);
        lim += ry - y;
        y = ry;
    }
    if (it->reqRepTown) {                      // the standing it needs; worn without it: its stats are off
        char rb[56];
        bool ok = Player_ItemRepOk(item);
        if (sGearDraw)
            Text_DrawFit(x, y, w, UiCard_RepReq(item, rb, sizeof rb), ok ? TC_WHITE : TC_RED);
        y += Text_LineH();
        lim += Text_LineH();
        if (!ok && gPlayer.equip[Player_SlotFor(item)] == item) {
            GT(x, y, "Inactive: no stats while worn", TC_RED);
            y += Text_LineH();
            lim += Text_LineH();
        }
    }
    if (it->type == ITYPE_CASH) {
        GT(x, y, "Cosmetic: no stats", TC_MUTED);
        return y + Text_LineH();
    }
    if (Enh_QualityName(enh) || it->upgrades) {
        int qx = x;
        if (Enh_QualityName(enh))
            qx = GT(x, y, Enh_QualityName(enh), Enh_QualityColor(enh));
        if (it->upgrades) {
            snprintf(b, sizeof b, "Slots %d/%u", Enh_SlotsLeft(item, enh), it->upgrades);
            if (qx > x && qx + 6 + Text_Width(b) > right)
                y += Text_LineH();                       // "Exquisite" + slots don't fit on one line
            GTR(right, y, b, TC_MUTED);
        }
        y += Text_LineH();
    }
    u8 slot = Player_SlotFor(item);
    u16 worn = gPlayer.equip[slot];
    const ItemEnh *wenh = worn != ITEM_NONE ? &gPlayer.equipEnh[slot] : NULL;
    static u8 st[ENH_MAX_LINES], up[ENH_MAX_LINES], wst[ENH_MAX_LINES], wup[ENH_MAX_LINES];
    static s32 val[ENH_MAX_LINES], wval[ENH_MAX_LINES];
    int n = Enh_ItemStats(item, enh, st, val, up, ENH_MAX_LINES);
    int wn = worn != ITEM_NONE ? Enh_ItemStats(worn, wenh, wst, wval, wup, ENH_MAX_LINES) : 0;
    bool mine = !it->reqClassMask || ((it->reqClassMask >> gPlayer.classId) & 1) || gPlayer.classId == CLASS_HOMESTEADER;
    if (it->weaponType != WEAPON_NONE && gPlayer.classId != CLASS_HOMESTEADER && !gClasses[gPlayer.classId].noWeapons &&
        !(gWeaponTypes[it->weaponType].classMask & BIT(gPlayer.classId)))
        mine = false;                                   // a weapon family your class can't hold (a Hunter's spear)
    if (!mine)                                          // (beta B29) not your class's: no "+36" vs yours
        wn = 0;
    int fx = x;                                         // (flow: where the next one goes)
    const bool tight = flow;
    int rows = n;                                       // its own stats + those only the worn piece has
    for (int j = 0; j < wn; j++) {
        bool have = !wval[j];
        for (int i = 0; i < n; i++)
            have |= st[i] == wst[j];
        rows += !have;
    }
    if (y + (rows - 1) * Text_LineH() > lim)            // more than the list has lines for (a boss outfit has up to 12):
        flow = true;                                    // several to a line, none left out
    // several to a line: each line takes the next stat, then whichever later ones still fit beside it
    u64 left = 0;
    for (int j = 0; j < wn; j++) {                      // (the worn piece's own ones come after)
        bool have = !wval[j];
        for (int i = 0; i < n; i++)
            have |= st[i] == wst[j];
        if (!have)
            left |= 1ull << (n + j);
    }
    left |= (1ull << n) - 1;
    for (int i = 0; flow && left; i = i < n + wn - 1 ? i + 1 : 0) {
        if (!i && fx > x)                               // (once through: the next line)
            fx = x, y += Text_LineH();
        if (!(left >> i & 1))
            continue;
        char dt[12] = "";
        int tt = 0;
        s32 d;
        if (i < n) {
            snprintf(b, sizeof b, "%s +%ld%s", gStatLabel[st[i]], (long)val[i], Stat_IsPct(st[i]) ? "%" : "");
            d = val[i];
            for (int j = 0; j < wn; j++)
                if (wst[j] == st[i])
                    d -= wval[j];
            if (d && mine)
                snprintf(dt, sizeof dt, "%+ld", (long)d);
            tt = up[i] ? Enh_StatTier(enh, st[i]) : 0;
        } else {
            d = -wval[i - n];
            snprintf(b, sizeof b, "%s %+ld", gStatLabel[wst[i - n]], (long)d);
        }
        if (fx > x && fx + Text_Width(b) + (tt ? 3 + Text_Width(kTierTag[tt]) : 0) + (dt[0] ? 3 + Text_Width(dt) : 0) > right)
            continue;
        left &= ~(1ull << i);
        fx = GT(fx, y, b, i >= n ? d > 0 ? TC_GREEN : TC_RED : up[i] & 1 ? TC_BLUE : up[i] ? TC_GREEN : TC_WHITE);
        if (tt)
            fx = GT(fx + 3, y, kTierTag[tt], kTierCol[tt]);
        if (dt[0])
            fx = GT(fx + 3, y, dt, d > 0 ? TC_GREEN : TC_RED);
        fx += 5;
    }
    for (int i = 0; i < n && !flow; i++) {
        bool pct = Stat_IsPct(st[i]);
        snprintf(b, sizeof b, "%s +%ld%s", gStatLabel[st[i]], (long)val[i], pct ? "%" : "");
        s32 d = val[i];
        for (int j = 0; j < wn; j++)
            if (wst[j] == st[i])
                d -= wval[j];
        int ex = GT(x, y, b, up[i] & 1 ? TC_BLUE : up[i] ? TC_GREEN : TC_WHITE);
        int tt = up[i] ? Enh_StatTier(enh, st[i]) : 0;
        if (tt)
            GT(ex + 3, y, kTierTag[tt], kTierCol[tt]);
        if (d && mine) {
            snprintf(b, sizeof b, "%+ld", (long)d);
            GTR(right, y, b, d > 0 ? TC_GREEN : TC_RED);
        }
        y += Text_LineH();
        if (y <= lim && Player_GearStatNote(st[i], val[i], b, sizeof b) && Text_Width(b) + 6 <= w) {
            GT(x + 6, y, b, TC_MUTED);                  // what Cooldown Cut / Buff Time on gear adds to damage
            y += Text_LineH();
            lim += Text_LineH();                        // (no stat gives way to it)
        }
    }
    for (int j = 0; j < wn && !flow; j++) {             // stats only the worn piece has
        bool have = false;
        for (int i = 0; i < n; i++)
            have |= st[i] == wst[j];
        if (have || !wval[j])
            continue;
        GT(x, y, gStatLabel[wst[j]], TC_MUTED);
        snprintf(b, sizeof b, "%+ld", (long)-wval[j]);
        GTR(right, y, b, -wval[j] > 0 ? TC_GREEN : TC_RED);
        y += Text_LineH();
    }
    if (fx > x)
        y += Text_LineH();
    for (int i = 0; i < n && flow && !tight; i++)       // what Cooldown Cut / Buff Time adds, where there is room
        if (y <= lim && Player_GearStatNote(st[i], val[i], b, sizeof b) && Text_Width(b) <= w) {
            GT(x, y, b, TC_MUTED);
            y += Text_LineH();
        }
    int chi = Catchup_TrinketHi(item);                  // a town Medallion's EXP, to the town's top level
    if (chi >= 0) {
        snprintf(b, sizeof b, "EXP +%d%% to Lv %d", CATCHUP_TRINKET_EXP, chi);
        GT(x, y, b, gPlayer.level <= chi ? TC_GREEN : TC_MUTED);
        y += Text_LineH();
    }
    int hl = Heirloom_Of(item);                         // an heirloom: as the tooltip (UiTip_Panel) says it
    if (hl >= 0) {
        snprintf(b, sizeof b, "Heirloom: stats at Lv %d", Heirloom_Lv());
        GT(x, y, b, TC_GOLD);
        y += Text_LineH();
        snprintf(b, sizeof b, "EXP +%d%% (%d%% max)", gHeirlooms[hl].exp, HEIRLOOM_EXP_CAP);
        GT(x, y, b, gPlayer.level < PLAYER_LEVEL_CAP ? TC_GREEN : TC_MUTED);
        y += Text_LineH();
    }
    return UiCard_SkillBonus(x, y, w, item, enh, draw);
}

void UiCard_Full(u16 item, int tx, int ty, int tw, int th)
{
    const ItemData *it = &gItems[item];
    char b[48];
    int X = tx * 8, Y = ty * 8, W = tw * 8, H = th * 8;
    Text_FillRect(X, Y, W, H, TC_CLEAR);            // over a page's own text (the Quests page's rewards)
    Ui_Box(tx, ty, tw, th, gUi9_ribbon);
    Text_SetRowsDark(ty, ty + th, true);
    UiSlot_Icon(ITEM_CARD_CELL, item, X + 7, Y + 7, false);
    u8 rc = Text_RarityColor(it->rarity);
    Text_DrawEllipsis(X + 30, Y + 4, W - 36, it->name, rc == TC_WHITE ? TC_BLUE : rc);
    const char *rn = Text_RarityName(it->rarity);
    unsigned long have = (unsigned long)Inv_Count(item);
    snprintf(b, sizeof b, "%s%sYou have %lu", rn ? rn : "", rn ? " - " : "", have);
    Text_Draw(X + 30, Y + 16, b, TC_MUTED);
    int x = X + 8, y = Y + 32, w = W - 16;
    if (it->type == ITYPE_EQUIP || it->type == ITYPE_CASH) {
        bool small = UiCard_Gear(x, y, w, item, NULL, false) > Y + H - 4;   // a long stat list: the small font
        Text_SetSmall(small);
        if (small && UiCard_Gear(x, y, w, item, NULL, false) > Y + H - 4)
            gUiSetTierCap = -1;                         // ... and several stats to a line
        y = UiCard_Gear(x, y, w, item, NULL, true);
        gUiSetTierCap = 99;
        if (y < Y + H - 22 && UiCard_SetLines(x, y, w, item, false) <= Y + H - 4)
            UiCard_SetLines(x, y, w, item, true);
        Text_SetSmall(false);
    } else {
        Player_UseText(item, b, sizeof b);
        if (b[0] && strcmp(b, "-")) {
            Text_DrawEllipsis(x, y, w, b, TC_GREEN);
            y += Text_LineH();
        }
        if (it->desc)
            Text_DrawWrappedN(x, y, w, Item_Desc(item), TC_WHITE, (Y + H - 4 - y) / Text_LineH());
    }
}

void UiCard_FullOff(int tx, int ty, int tw, int th)
{
    Ui_HideItemCard();
    Text_FillRect(tx * 8, ty * 8, tw * 8, th * 8, TC_CLEAR);
    Text_SetRowsDark(ty, ty + th, false);
    Ui_ClearPanelRows(ty, ty + th);
}

static int CardLines(int x, int y, int w, const char *s, u8 c, int max, bool draw)   // wrapped; the y after
{
    int n = 0;
    for (const char *p = s; p && *p && n < max; n++)
        p = Text_WrapSkip(p, w, 1);
    if (draw)
        Text_DrawWrappedN(x, y, w, s, c, max);
    return y + n * Text_LineH();
}

static int CardBody(u16 item, int x, int y, bool draw)
{
    const ItemData *it = &gItems[item];
    const int w = UICARD_W - 12;
    char b[48];
    bool small = Text_WrapSkip(it->name, w, 2) && *Text_WrapSkip(it->name, w, 2);   // a long name: small type
    Text_SetSmall(small);
    y = CardLines(x, y, w, it->name, Text_RarityColor(it->rarity), 4, draw) + (small ? 2 : 0);
    Text_SetSmall(false);
    const char *rn = Text_RarityName(it->rarity);
    if (rn) {
        if (draw)
            Text_Draw(x, y, rn, Text_RarityColor(it->rarity));
        y += TEXT_LINE_H;
    }
    if (it->type == ITYPE_EQUIP || it->type == ITYPE_CASH) {
        Text_SetSmall(true);                        // stats + set in the small font, as in the Bag
        y = UiCard_Gear(x, y, w, item, NULL, draw);      // its stats, each with the change against what you wear
        y = UiCard_SetLines(x, y, w, item, draw);
        Text_SetSmall(false);
    } else {
        Player_UseText(item, b, sizeof b);
        if (b[0] && strcmp(b, "-"))
            y = CardLines(x, y, w, b, TC_GREEN, 2, draw) + 2;
        if (it->desc)
            y = CardLines(x, y, w, Item_Desc(item), TC_MUTED, 8, draw);
    }
    return y;
}

void UiCard_ItemAt(u16 item, int sx, int sy, int cell, int top, int *x, int *y, int *w, int *h)
{
    int hh = CardBody(item, 0, 0, false) + 8;
    for (int cap = 2; hh > 190 - top && cap >= 0; cap--) {
        gUiSetTierCap = cap;                        // too tall: fewer set-bonus lines (as the Bag does)
        hh = CardBody(item, 0, 0, false) + 8;
    }
    UiCard_Place(sx, sy, cell, UICARD_W, hh, top, x, y);
    Text_Pill(*x, *y, UICARD_W, hh, TC_CHIP_OFF, TC_CHIP_EDGE);
    CardBody(item, *x + 6, *y + 4, true);
    gUiSetTierCap = 99;
    *w = UICARD_W;
    *h = hh;
}

// ------------------------------------------------------------------ the dark tooltip
#define TIP_TW 17                                   // 136 px: most names on one line
static bool sTipDraw;
static u8 sTipTight;                                // how tight (TipWhere, for TipDraw)
static const ItemEnh *sTipEnh;                      // UiTip_ShowEnh: the piece's own upgrades
static int TipT(int x, int y, const char *s, u8 c) { return sTipDraw ? Text_Draw(x, y, s, c) : x + Text_Width(s); }

// ("I only want the check mark to
// show / be green if its been catalogued ... an icon to show that it hasn't been added to wardrobe yet that makes it
// very clear it hasn't been stored") by the name of a piece the Wardrobe can hold (Wardrobe_Storable): a coat hanger,
// green once it is kept there, red while it isn't. Potions, materials and the like: no mark.
static void TipGlyph(int x, int y, const char *const *g, int rows, int cols, u8 ink)
{
    for (int pass = 0; pass < 2; pass++)            // dark outline first, then the mark
        for (int r = 0; r < rows; r++)
            for (int c = 0; c < cols; c++)
                if (g[r][c] == '#') {
                    if (pass == 0)
                        Text_FillRect(x + c - 1, y + r - 1, 3, 3, TC_SHADOW);
                    else
                        Text_FillRect(x + c, y + r, 1, 1, ink);
                }
}

static void TipWardrobeMark(int x, int y, bool kept)
{

    static const char *const kHanger[7] = { "...##..", "..#..#.", ".....#.", "....#..", "..##.#.", ".#....#", "#######" };
    TipGlyph(x, y, kHanger, 7, 7, kept ? TC_GREEN : TC_RED);
}

void UiSlot_WardrobeMark(int x, int y, u16 item)
{
    if (Wardrobe_Storable(item))
        TipWardrobeMark(x, y, Wardrobe_Has(item));
}

// favourites (lootfilter.h Fav_*): a 7x7 star, gold when on, muted when off (the card's toggle) ...
static const char *const kFavStar[7] = { "...#...", "..###..", "#######", ".#####.", "..###..", ".##.##.", ".#...#." };
void UiSlot_FavStar(int x, int y, bool on) { TipGlyph(x, y, kFavStar, 7, 7, on ? TC_GOLD : TC_MUTED); }

// ... and a 5x5 one on a grid slot's icon
void UiSlot_FavMark(int x, int y)
{
    static const char *const kSmall[5] = { "..#..", ".###.", "#####", ".###.", ".#.#." };
    TipGlyph(x, y, kSmall, 5, 5, TC_GOLD);
}

// the card's star toggle: a 13 x 13 chip, its top-left at (x, y)
void UiSlot_FavChip(int x, int y, bool on)
{
    Text_Pill(x, y, 13, 13, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
    UiSlot_FavStar(x + 3, y + 3, on);
}

// enh: that piece's own upgrades (NULL: the plain item). tight: a page's gear card, where the stats take the small
// font and the set lines go when `room` px can't hold them (a tap on its icon opens the whole tooltip); 2:
// closer lines, several stats to each, and the last of what you'd lose is cut
static int TipBody(u16 item, const ItemEnh *enh, int x, int y, int w, int room, int tight, bool draw)
{
    const ItemData *it = &gItems[item];
    char b[48];
    const int y0 = y, lh = tight == 2 ? TEXT_SMALL_LINE_H : tight ? TEXT_SMALL_LINE_H + 2 : TEXT_LINE_H;
    sTipDraw = draw;
    u8 rc = Text_RarityColor(it->rarity);
    Enh_Name(b, sizeof b, item, enh && !Enh_Empty(enh) ? enh : NULL);
    bool mark = Wardrobe_Storable(item);            // the wardrobe mark takes the name line's right end
    int nw = w - (mark ? 11 : 0);
    bool small = Text_Width(b) > nw;                // the name on one line: the small font if it must
    Text_SetSmall(small);
    if (draw) {
        Text_DrawEllipsis(x, y + (small ? 2 : 0), nw, b, rc);
        if (mark)
            TipWardrobeMark(x + w - 8, y + (small ? 2 : 0), Wardrobe_Has(item));
    }
    Text_SetSmall(false);
    y += TEXT_LINE_H + 1;
    if (Life_ToolSkill(item) >= 0) {                // a life skill tool: the Bag's gear-style card
        Text_SetSmall(true);
        y = UiCard_Tool(x, y, w, item, draw);
        Text_SetSmall(false);
        if (it->desc)
            y = CardLines(x, y + 2, w, Item_Desc(item), TC_WHITE, 8, draw);
        return y;
    }
    bool gear = it->type == ITYPE_EQUIP || it->type == ITYPE_CASH;
    const char *rn = Text_RarityName(it->rarity);
    snprintf(b, sizeof b, "%s%s%s", rn ? rn : "", rn ? " " : "",
             gear ? UiCard_GearKind(it) : gInvTabName[Inv_TabOf(item)]);   // the Bag tab it lives in: Life too
    char lv[12] = "";
    if (gear && it->reqLevel)
        snprintf(lv, sizeof lv, "Lv %u", it->reqLevel);
    small = Text_Width(b) + 6 + Text_Width(lv) > w; // "Uncommon GlovesLv 20" ran together
    Text_SetSmall(small);
    TipT(x, y + (small ? 2 : 0), b, TC_MUTED);
    if (draw && lv[0])
        Text_DrawRight(x + w, y + (small ? 2 : 0), lv, gPlayer.level >= it->reqLevel ? TC_MUTED : TC_RED);
    Text_SetSmall(false);
    y += TEXT_LINE_H + 3;
    if (SellMark_Is(item)) {                        // marked to sell in the Bag
        TipT(x, y, "$ Marked to sell", TC_GOLD);
        y += TEXT_LINE_H;
    }
    if (Enh_Fav(enh)) {                             // this piece is a favourite (lootfilter.h)
        if (draw)
            UiSlot_FavStar(x, y + 2, true);
        TipT(x + 10, y, "Favourite", TC_GOLD);
        y += TEXT_LINE_H;
    }
    if (!gear) {
        Player_UseText(item, b, sizeof b);
        if (b[0] && strcmp(b, "-"))
            y = CardLines(x, y, w, b, TC_GREEN, 2, draw) + 2;
        if (it->desc)
            y = CardLines(x, y, w, Item_Desc(item), TC_WHITE, 8, draw);
        return y;
    }
    if (it->type == ITYPE_CASH) {
        TipT(x, y, "Cosmetic: no stats", TC_MUTED);
        return y + TEXT_LINE_H;
    }
    bool mine = !it->reqClassMask || ((it->reqClassMask >> gPlayer.classId) & 1) || gPlayer.classId == CLASS_HOMESTEADER;
    if (it->weaponType != WEAPON_NONE && gPlayer.classId != CLASS_HOMESTEADER && !gClasses[gPlayer.classId].noWeapons &&
        !(gWeaponTypes[it->weaponType].classMask & BIT(gPlayer.classId)))
        mine = false;
    if (!mine) {                                    // who can, when you can't
        Text_SetSmall(true);
        y = UiCard_ClassRow(x, y, w, item, draw) + 1;
        Text_SetSmall(false);
    }
    {                                               // the stats it needs, red when unmet
        Text_SetSmall(true);
        int ry = UiCard_ReqLine(x, y, w, item, draw);
        if (ry > y)
            y = ry + 2;
        Text_SetSmall(false);
    }
    Text_SetSmall(tight);
    if (enh && !Enh_Empty(enh)) {                   // this piece's: its quality, the scrolls left
        int qx = x;
        if (Enh_QualityName(enh))
            qx = TipT(x, y, Enh_QualityName(enh), Enh_QualityColor(enh)) + 6;
        if (it->upgrades) {
            snprintf(b, sizeof b, "Slots %d/%u", Enh_SlotsLeft(item, enh), it->upgrades);
            TipT(qx, y, b, TC_MUTED);
        }
        y += lh;
    }
    u8 slot = Player_SlotFor(item);
    u16 worn = gPlayer.equip[slot];
    static u8 st[ENH_MAX_LINES], up[ENH_MAX_LINES], wst[ENH_MAX_LINES], wup[ENH_MAX_LINES];
    static s32 val[ENH_MAX_LINES], wval[ENH_MAX_LINES];
    int n = Enh_ItemStats(item, enh, st, val, up, ENH_MAX_LINES);
    int wn = mine && worn != ITEM_NONE ? Enh_ItemStats(worn, &gPlayer.equipEnh[slot], wst, wval, wup, ENH_MAX_LINES) : 0;
    int lx = x, bonus = 0;
    for (int i = 0; i < n; i++) {                   // "+115 ATT (-30)": the change right after it
        bool pct = Stat_IsPct(st[i]);
        char dt[16] = "";
        snprintf(b, sizeof b, "+%ld%s %s", (long)val[i], pct ? "%" : "", gStatLabel[st[i]]);
        s32 d = val[i];
        for (int j = 0; j < wn; j++)
            if (wst[j] == st[i])
                d -= wval[j];
        if (d && mine)
            snprintf(dt, sizeof dt, "(%+ld)", (long)d);
        if (lx > x && (tight < 2 || lx + Text_Width(b) + (dt[0] ? 4 + Text_Width(dt) : 0) > x + w)) {
            lx = x;                                 // (tightest: several to a line)
            y += lh;
        }
        lx = TipT(lx, y, b, up[i] & 1 ? TC_BLUE : up[i] ? TC_GREEN : TC_WHITE);   // (scrolled / crafted: the Bag's)
        int tt = up[i] ? Enh_StatTier(enh, st[i]) : 0;
        if (tt)
            lx = TipT(lx + 3, y, kTierTag[tt], kTierCol[tt]);                  // (R8) its tier
        if (dt[0])
            lx = TipT(lx + 4, y, dt, d > 0 ? TC_GREEN : TC_RED);
        lx += 6;
        if (tight < 2 && Player_GearStatNote(st[i], val[i], b, sizeof b)) {   // what it adds to damage
            y += lh;
            Text_SetSmall(true);
            lx = TipT(x + 6, y + (tight ? 0 : 2), b, TC_MUTED);
            Text_SetSmall(tight);
        }
    }
    if (lx > x && tight < 2) {                      // (what you'd lose on its own lines, but in the tightest)
        lx = x;
        y += lh;
    }
    if (tight == 2) {                               // (kept for "+2 Rend")
        Text_SetSmall(true);
        bonus = UiCard_SkillBonus(0, 0, w, item, enh, false);
    }
    for (int j = 0; j < wn; j++) {                  // what the worn piece has and this doesn't: lost
        bool have = false;
        for (int i = 0; i < n; i++)
            have |= st[i] == wst[j];
        if (have || !wval[j])
            continue;
        snprintf(b, sizeof b, "(%+ld %s)", (long)-wval[j], gStatLabel[wst[j]]);
        if (lx > x && (!tight || lx + Text_Width(b) > x + w)) {   // (tight: several to a line)
            lx = x;
            y += lh;
        }
        if (tight == 2 && y + lh + bonus > y0 + room)
            break;
        lx = TipT(lx, y, b, -wval[j] > 0 ? TC_GREEN : TC_RED) + 4;
    }
    if (lx > x)
        y += lh;
    Text_SetSmall(true);
    int chi = Catchup_TrinketHi(item);              // a town Medallion's EXP, to the town's top level
    if (chi >= 0) {
        snprintf(b, sizeof b, "EXP +%d%% to Lv %d", CATCHUP_TRINKET_EXP, chi);
        TipT(x, y, b, gPlayer.level <= chi ? TC_GREEN : TC_MUTED);
        y += TEXT_SMALL_LINE_H + 1;
    }
    int hl = Heirloom_Of(item);                     // an heirloom: the level its stats are at, its EXP
    if (hl >= 0) {
        snprintf(b, sizeof b, "Heirloom: stats at Lv %d", Heirloom_Lv());
        TipT(x, y, b, TC_GOLD);
        y += TEXT_SMALL_LINE_H + 1;
        snprintf(b, sizeof b, "EXP +%d%% (%d%% max)", gHeirlooms[hl].exp, HEIRLOOM_EXP_CAP);
        TipT(x, y, b, gPlayer.level < PLAYER_LEVEL_CAP ? TC_GREEN : TC_MUTED);
        y += TEXT_SMALL_LINE_H + 1;
    }
    y = UiCard_SkillBonus(x, y, w, item, enh, draw);
    if (!tight || UiCard_SetLines(x, y + 2, w, item, false) <= y0 + room)
        y = UiCard_SetLines(x, y + 2, w, item, draw);
    Text_SetSmall(false);
    return y;
}

static void TipEdge(int X, int Y, int W, int H, u8 c)   // a 1 px edge, every other pixel: the rarity, dimmed
{
    for (int x = X; x < X + W; x++) {
        if (!(x & 1)) Text_FillRect(x, Y, 1, 1, c);
        if (x & 1) Text_FillRect(x, Y + H - 1, 1, 1, c);
    }
    for (int y = Y; y < Y + H; y++) {
        if (!(y & 1)) Text_FillRect(X, y, 1, 1, c);
        if (y & 1) Text_FillRect(X + W - 1, y, 1, 1, c);
    }
}

// Too tall: the small font, then fewer set-bonus lines, then closer lines (gUiSetTierCap left set for the drawing)
static u8 TipTight(u16 item, const ItemEnh *enh, int w, int room)
{
    for (u8 tight = 1; tight <= 2; tight++)
        for (int cap = 3; cap >= 1; cap--) {
            gUiSetTierCap = cap == 3 ? 99 : cap;
            if (TipBody(item, enh, 0, 0, w, 999, tight, false) <= room ||
                (cap == 1 && TipBody(item, enh, 0, 0, w, room, tight, false) <= room))   // (without its set)
                return tight;
        }
    return 2;
}

// Where the tooltip goes (tiles) and how tall; leaves gUiSetTierCap set for the drawing (it resets it)
static void TipWhere(u16 item, int sx, int sy, int cell, int top, int fixTx, int fixTw, int *tx, int *ty, int *tw,
                     int *th)
{
    const int TW = fixTx >= 0 ? fixTw : TIP_TW, maxH = (192 - top) / 8 * 8;
    int w = TW * 8 - 14;
    sTipTight = 0;
    int hh = TipBody(item, sTipEnh, 0, 0, w, 0, 0, false) + 12;
    for (int cap = 2; hh > maxH && cap >= 0; cap--) {
        gUiSetTierCap = cap;                        // too tall: fewer set-bonus lines
        hh = TipBody(item, sTipEnh, 0, 0, w, 0, 0, false) + 12;
    }
    if (hh > maxH) {                                //  still: the small font, as UiTip_Panel
        sTipTight = TipTight(item, sTipEnh, w, maxH - 12);
        hh = TipBody(item, sTipEnh, 0, 0, w, maxH - 12, sTipTight, false) + 12;
    }
    int x, y, H = (hh + 7) / 8;
    if (H > (192 - top) / 8)
        H = (192 - top) / 8;
    UiCard_Place(sx, sy, cell, TW * 8, H * 8, top, &x, &y);
    *tx = fixTx >= 0 ? fixTx : (x + 4) / 8;
    if (*tx + TW > 32) *tx = 32 - TW;
    if (*tx < 0) *tx = 0;
    *ty = (y + 4) / 8;
    if (*ty * 8 < top) *ty = (top + 7) / 8;
    if (*ty + H > 24) *ty = 24 - H;
    *tw = TW;
    *th = H;
}

static void TipDraw(u16 item, int tx, int ty, int tw, int th)
{
    int X = tx * 8, Y = ty * 8;
    Text_FillRect(X, Y, tw * 8, th * 8, TC_CLEAR);
    Ui_Box(tx, ty, tw, th, gUi9_ribbon);
    Text_SetRectDark(tx, ty, tw, th, true);
    if (gItems[item].rarity)
        TipEdge(X + 2, Y + 2, tw * 8 - 4, th * 8 - 4, Text_RarityColor(gItems[item].rarity));
    TipBody(item, sTipEnh, X + 7, Y + 5, tw * 8 - 14, th * 8 - 12, sTipTight, true);
    gUiSetTierCap = 99;
}

void UiTip_Panel(u16 item, const ItemEnh *enh, int tx, int ty, int tw, int th)
{
    int X = tx * 8, Y = ty * 8, w = tw * 8 - 14, room = th * 8 - 10;
    u8 tight = TipBody(item, enh, 0, 0, w, 0, 0, false) > room ? TipTight(item, enh, w, room) : 0;
    Text_FillRect(X, Y, tw * 8, th * 8, TC_CLEAR);
    Ui_Box(tx, ty, tw, th, gUi9_ribbon);
    Text_SetRectDark(tx, ty, tw, th, true);
    if (gItems[item].rarity)
        TipEdge(X + 2, Y + 2, tw * 8 - 4, th * 8 - 4, Text_RarityColor(gItems[item].rarity));
    TipBody(item, enh, X + 7, Y + 5, w, room, tight, true);
    gUiSetTierCap = 99;
}

void UiCard_Tooltip(u16 item, int sx, int sy, int cell, int top, int fixTx, int fixTw, int *tx, int *ty, int *tw,
                    int *th)
{
    TipWhere(item, sx, sy, cell, top, fixTx, fixTw, tx, ty, tw, th);
    TipDraw(item, *tx, *ty, *tw, *th);
}

void UiCard_TooltipOff(int tx, int ty, int tw, int th)
{
    Text_FillRect(tx * 8, ty * 8, tw * 8, th * 8, TC_CLEAR);
    Text_SetRectDark(tx, ty, tw, th, false);
}

// ------------------------------------------------------------------ UiTip
// One tooltip at a time, over any page: what was under it (text, panel tiles, sprites) is saved and put back
// exactly, so a page needs no redraw. ui_sub.c closes it on the next tap / A / B before the page sees input.
static struct {
    bool up;
    int tx, ty, tw, th;
    void *text;
    u16 *ui;
    SpriteEntry oam[128];
} sTip;

static void SpriteBox(const SpriteEntry *e, int *x, int *y, int *w, int *h)
{
    static const u8 kW[3][4] = { { 8, 16, 32, 64 }, { 16, 32, 32, 64 }, { 8, 8, 16, 32 } };
    static const u8 kH[3][4] = { { 8, 16, 32, 64 }, { 8, 8, 16, 32 }, { 16, 32, 32, 64 } };
    int sh = e->shape < 3 ? e->shape : 0, sz = e->size;
    *w = kW[sh][sz];
    *h = kH[sh][sz];
    if (e->isRotateScale && e->isSizeDouble) {
        *w *= 2;
        *h *= 2;
    }
    *x = e->x >= 256 ? e->x - 512 : e->x;
    *y = e->y >= 192 ? e->y - 256 : e->y;
}

static bool SpriteOff(const SpriteEntry *e) { return !e->isRotateScale && e->isHidden; }

static bool sNote;                              // the box up is a guide note (UiTip_ShowNote), not an item

// What the box will cover (text, panel tiles, sprites) is saved, and the sprites under it hidden. False: no RAM
static bool TipSave(int tx, int ty, int tw, int th)
{
    sTip.text = Text_Snap(tx, ty, tw, th);
    sTip.ui = malloc(tw * th * sizeof(u16));
    if (!sTip.text || !sTip.ui) {               // no room to save the page: no tooltip (the page stays usable)
        if (sTip.text)
            Text_Unsnap(sTip.text, tx, ty, tw, th);
        free(sTip.ui);
        sTip.text = NULL;
        sTip.ui = NULL;
        gUiSetTierCap = 99;
        return false;
    }
    u16 *map = Ui_MapForEdit();
    for (int r = 0; r < th; r++)
        memcpy(&sTip.ui[r * tw], &map[(ty + r) * 32 + tx], tw * sizeof(u16));
    memcpy(sTip.oam, oamSub.oamMemory, sizeof sTip.oam);
    int X = tx * 8, Y = ty * 8, W = tw * 8, H = th * 8;
    for (int i = 0; i < 128; i++) {             // sprites draw over text: hide the ones the box covers
        SpriteEntry *e = &oamSub.oamMemory[i];
        if (SpriteOff(e))
            continue;
        int x, y, w, h;
        SpriteBox(e, &x, &y, &w, &h);
        int ox = (x + w < X + W ? x + w : X + W) - (x > X ? x : X);    // how far they overlap
        int oy = (y + h < Y + H ? y + h : Y + H) - (y > Y ? y : Y);
        if (ox > 6 && oy > 6) {                 // (a big sprite's transparent edge grazing it stays: the mob portrait)
            e->isRotateScale = false;
            e->isHidden = true;
        }
    }
    sTip.up = true;
    sTip.tx = tx; sTip.ty = ty; sTip.tw = tw; sTip.th = th;
    return true;
}

void UiTip_ShowEnh(u16 item, const ItemEnh *enh, int sx, int sy, int cell, int top, int fixTx, int fixTw)
{
    if (item >= ITEM_COUNT)
        return;
    UiTip_Hide();
    int tx, ty, tw, th;
    sTipEnh = enh;
    TipWhere(item, sx, sy, cell, top, fixTx, fixTw, &tx, &ty, &tw, &th);
    if (TipSave(tx, ty, tw, th)) {
        sNote = false;
        TipDraw(item, tx, ty, tw, th);
    }
    sTipEnh = NULL;
}

void UiTip_Show(u16 item, int sx, int sy, int cell, int top, int fixTx, int fixTw)
{
    UiTip_ShowEnh(item, NULL, sx, sy, cell, top, fixTx, fixTw);
}

static int NoteLines(const char *s, int w)
{
    int n = 0;
    while (s && *s && n < 40) {
        s = Text_WrapSkip(s, w, 1);
        n++;
    }
    return n;
}

// a guide tip
// in the item tooltip's navy box, centred over the page it explains; closes like a tooltip (tap, A or B)
#define NOTE_TW 28
static u16 sNoteLeft;
void UiTip_ShowNote(const char *title, const char *text)
{
    UiTip_Hide();
    sNoteLeft = 0;
    int inner = NOTE_TW * 8 - 16, room = 192 - UI_HEADER_H - 8;
    int n = NoteLines(text, inner);
    bool small = 6 + TEXT_LINE_H + 4 + n * TEXT_LINE_H + 7 > room;
    if (small) {                                    // a long one: all of it, in the small font
        Text_SetSmall(true);
        n = NoteLines(text, inner);
        Text_SetSmall(false);
    }
    int lh = small ? TEXT_SMALL_LINE_H + 1 : TEXT_LINE_H;
    int h = 6 + TEXT_LINE_H + 4 + n * lh + 7;
    int th = (h + 7) / 8, rows = 24 - UI_HEADER_H / 8;
    if (th > rows)
        th = rows;
    int tx = (32 - NOTE_TW) / 2, ty = UI_HEADER_H / 8 + (rows - th) / 2;
    if (!TipSave(tx, ty, NOTE_TW, th))
        return;
    sNote = true;
    int X = tx * 8, Y = ty * 8;
    Text_FillRect(X, Y, NOTE_TW * 8, th * 8, TC_CLEAR);
    Ui_Box(tx, ty, NOTE_TW, th, gUi9_ribbon);
    Text_SetRectDark(tx, ty, NOTE_TW, th, true);
    TipEdge(X + 2, Y + 2, NOTE_TW * 8 - 4, th * 8 - 4, TC_GOLD);
    Text_DrawCentered(X + NOTE_TW * 4, Y + 6, title, TC_GOLD);
    Text_SetSmall(small);
    Text_DrawWrappedN(X + 8, Y + 6 + TEXT_LINE_H + 4, inner, text, TC_WHITE, n);
    Text_SetSmall(false);
}

static u16 sNoteLeft;                           // frames a note in play stays, 0 = a page's own note
void UiTip_ShowNoteFor(const char *title, const char *text, u16 frames)
{
    UiTip_ShowNote(title, text);
    sNoteLeft = UiTip_Up() ? frames : 0;
}

bool UiTip_NoteTick(void)
{
    if (!sTip.up || !sNote || !sNoteLeft)
        return true;
    if (!--sNoteLeft)
        UiTip_Hide();
    return false;
}

bool UiTip_NoteUp(void) { return sTip.up && sNote && !sNoteLeft; }

bool UiTip_Up(void) { return sTip.up; }

// Items a page drew for show (rewards, drops, prizes): UiTip_Spot adds one, UiTip_TapSpots opens the tapped one
#define TIP_SPOTS 24
static struct { u16 item; s16 x, y; u8 w, h; } sSpot[TIP_SPOTS];
static u8 sSpots;

void UiTip_ClearSpots(void) { sSpots = 0; }

void UiTip_Spot(u16 item, int x, int y, int w, int h)
{
    if (item < ITEM_COUNT && sSpots < TIP_SPOTS)
        sSpot[sSpots++] = (typeof(sSpot[0])){ item, (s16)x, (s16)y, (u8)w, (u8)h };
}

void UiTip_Icon(u8 cell, u16 item, int x, int y)
{
    UiSlot_Icon(cell, item, x, y, false);
    UiTip_Spot(item, x - 1, y - 1, 18, 18);
}

bool UiTip_TapSpots(const UiTouch *t, int top)
{
    for (int i = 0; t->down && i < sSpots; i++)
        if (Ui_In(t->x, t->y, sSpot[i].x, sSpot[i].y, sSpot[i].w, sSpot[i].h)) {
            UiTip_Show(sSpot[i].item, sSpot[i].x, sSpot[i].y, sSpot[i].w, top, -1, 0);
            return true;
        }
    return false;
}

bool UiTip_Tap(const UiTouch *t, u16 item, int x, int y, int w, int h, int top)
{
    if (!t->down || item >= ITEM_COUNT || !Ui_In(t->x, t->y, x, y, w, h))
        return false;
    UiTip_Show(item, x, y, 16, top, -1, 0);
    return true;
}

void UiTip_Hide(void)
{
    if (!sTip.up)
        return;
    sTip.up = false;
    Text_Unsnap(sTip.text, sTip.tx, sTip.ty, sTip.tw, sTip.th);
    u16 *map = Ui_MapForEdit();
    for (int r = 0; r < sTip.th; r++)
        memcpy(&map[(sTip.ty + r) * 32 + sTip.tx], &sTip.ui[r * sTip.tw], sTip.tw * sizeof(u16));
    free(sTip.ui);
    sTip.text = NULL;
    sTip.ui = NULL;
    for (int i = 0; i < 128; i++)               // put back only the sprites it hid
        if (SpriteOff(&oamSub.oamMemory[i]) && !SpriteOff(&sTip.oam[i]))
            oamSub.oamMemory[i] = sTip.oam[i];
}

int UiHold_Step(UiHold *h, const UiTouch *t)
{
    h->replaying = false;
    if (!h->on)
        return UIHOLD_NONE;
    if (t->held && !t->up) {
        int dx = t->x - h->x, dy = t->y - h->y;
        if (dx * dx + dy * dy > 64) {           // slid away: neither
            h->on = false;
            return UIHOLD_NONE;
        }
        if (++h->n < UIHOLD_FRAMES)
            return UIHOLD_WAIT;
        h->on = false;
        return UIHOLD_LONG;
    }
    h->on = false;                              // let go in time: the tap
    h->replaying = true;
    return UIHOLD_TAP;
}

bool UiHold_Begin(UiHold *h, const UiTouch *t)
{
    if (h->replaying) {
        h->replaying = false;
        return false;
    }
    h->on = true;
    h->x = (s16)t->x;
    h->y = (s16)t->y;
    h->n = 0;
    return true;
}

void UiTip_Drop(void)                           // a page change: forget it (the new page draws over everything)
{
    if (!sTip.up)
        return;
    sTip.up = false;
    free(sTip.text);
    free(sTip.ui);
    sTip.text = NULL;
    sTip.ui = NULL;
}
