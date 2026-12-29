// (affix tiers + rerolls) The Armorer's reforge: pick a gear piece (worn first,
// then the bag), pick one of its bonus lines and pay; two fresh lines are rolled from the piece's own pool at a boss
// drop's odds (enhance.c Enh_ReforgeRoll), and the hero keeps one of them or the old line (Diablo 3's enchanting).
// Leaving before choosing keeps the old line. Opened from the Armorer's page (ui_shop.c the Scrollkeeper's).
// The price rises with each reforge on the piece until a line on it rises a tier, and the count
// shows against the line's pity (enhance.h ENH_PITY_*).
//
// Brannoc's own counter: leather, iron straps and ember light
// (Text_SetSmithLook). Rows 5-8 the strip (his face, name and line), then
//   Pick    left the gear with bonus lines in pockets (3 x 2 a page, worn first, marked), right the piece on the anvil and
//           its lines as plates with an iron / silver / gold tier tag. The bar: the count to the sure tier, the price, Back.
//   Strike  the roll and the save happen at the press (Roll); then only the show: the hammer comes down, sparks, a short
//           stop, and the two fresh plates turn over (STRIKE_END frames; a tap, A or B ends it).
//   Choice  the old line and the two fresh ones as equal plates; the same stat shows its difference.
// Keys: the D-pad walks pockets, then lines; A goes on (piece -> line -> strike -> keep); B goes back a step (in the
// choice: the old line stays).
#include "quest.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "enhance.h"
#include "inventory.h"
#include "loadout.h"
#include "npc.h"
#include "player.h"
#include "fixed.h"
#include "save.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "ui_upgrade.h"
#include "ui_slots.h"
#include "ui_smithy.h"
#include "gen/assets.h"
#include "gen/tables.h"

// the scene (strike and choice)
#define BIG_Y     122
#define BIG_W     78
#define BIG_H     43
#define ANVIL_Y   102
#define PIECE     PPER                      // the piece's big cell (drawn by the drag sprite)
#define CANDS     2
#define OAM_HAMMER 90
#define OAM_FLASH 89                        // (a lower id: in front of the hammer)
#define T_HIT     14                        // the strike's frames
#define T_FLY     20
#define T_TURN1   36
#define T_TURN2   50
#define TURN_LEN  12
#define STRIKE_END 64
#define SPARKS    30
#define SPARK_PX  5                         // a 2 x 2 head and its tail
#define HIT_X     127                       // where the hammer's face meets the piece
#define HIT_Y     101
#define T_HEAT    16                        // frames the embers flare at the blow

typedef struct { u8 worn, idx; } Target;    // worn: idx = EquipSlot, else bag Equip-tab index
enum { V_PICK, V_STRIKE, V_CHOICE };

static Target sT[SLOT_COUNT + INV_CAP];
static u8 sCount, sSel, sPage;
static s8 sLine;                            // the line picked on the piece (-1 none)
static bool sOnLines;                       // the D-pad is on the lines
static u8 sView, sStrikeT, sFocus;          // sFocus: the choice's plate (0 the old line)
static ItemEnh sCand[CANDS];                // each: the piece with line sLine replaced
static bool sOpened;
static u8 sGlowT;                           // a risen tier's glow: frames left
static u8 sRang;                            // bit c: fresh plate c has turned over (its ring is done)
typedef struct { s16 x, y, vx, vy; u8 px[SPARK_PX], py[SPARK_PX], under[SPARK_PX], drawn, life; bool bounced; } Spark;   // 12.4; head and tail,
static u8 sBurstT, sBurstTier;              // and the colours they cover; sBurstT: the burst's frame (0 = none)
static Spark sSpark[SPARKS];
static void *sUnder;                        // the leather and light behind the anvil (Text_Snap), while a strike runs

static u16 TItem(const Target *t) { return t->worn ? gPlayer.equip[t->idx] : gInv.slot[ITYPE_EQUIP][t->idx].item; }
static ItemEnh *TEnh(const Target *t) { return t->worn ? &gPlayer.equipEnh[t->idx] : &gInv.enh[t->idx]; }
static int Pages(void) { return sCount ? (sCount + PPER - 1) / PPER : 1; }

static int Lines(const ItemEnh *e)
{
    int n = 0;
    for (int k = 0; k < ENH_BONUS; k++)
        n += Enh_CanReforge(e, k);
    return n;
}

static void Build(void)                     // the piece picked stays picked, wherever it is in the new list
{
    Target was = sCount ? sT[sSel] : (Target){ 0, 0xFF };
    int n = 0;
    for (int s = 0; s < SLOT_COUNT; s++)
        if (gPlayer.equip[s] != ITEM_NONE && Lines(&gPlayer.equipEnh[s]))
            sT[n++] = (Target){ 1, (u8)s };
    for (int i = 0; i < INV_CAP; i++)
        if (gInv.slot[ITYPE_EQUIP][i].item != ITEM_EMPTY && Lines(&gInv.enh[i]))
            sT[n++] = (Target){ 0, (u8)i };
    sCount = (u8)n;
    int at = -1;
    for (int i = 0; i < n; i++)
        if (sT[i].worn == was.worn && sT[i].idx == was.idx)
            at = i;
    if (at < 0) {
        at = 0;
        sLine = -1;
        sOnLines = false;
    }
    sSel = (u8)at;
    if (sPage >= Pages())
        sPage = (u8)(Pages() - 1);
}

// a tier's tag (15 x 9): T1 dark iron with light text, T2 bright silver, T3 gold; apart in grey as well
static void Tag(int x, int y, int tier)
{
    static const u8 kEdge[4] = { 0, TC_CHIP_EDGE, TC_SHADOW, TC_SHADOW }, kF[4] = { 0, TC_SHADOW, TC_WHITE, TC_LEGEND },
                    kLo[4] = { 0, TC_SHADOW, TC_MUTED, TC_LEGEND }, kHi[4] = { 0, TC_CHIP_OFF, TC_WHITE, TC_GOLD },
                    kInk[4] = { 0, TC_WHITE, TC_SHADOW, TC_SHADOW };
    char b[4] = { 'T', (char)('0' + tier), 0 };
    if (tier < 1 || tier > 3)
        return;
    Text_Pill(x, y, 15, 9, kF[tier], kEdge[tier]);
    Text_FillRect(x + 1, y + 1, 13, 1, kHi[tier]);
    Text_FillRect(x + 1, y + 7, 13, 1, kLo[tier]);
    Text_SetSmall(true);
    Text_DrawPlainCentered(x + 8, y + 2, b, kInk[tier]);
    Text_SetSmall(false);
}

static void DrawStrip(void)
{
    static const u8 kEmber[][2] = { { 206, 48 }, { 222, 44 }, { 231, 51 }, { 240, 43 }, { 247, 48 } };
    Smithy_Leather(STRIP_Y, BAND1_Y, 60);
    for (unsigned i = 0; i < sizeof kEmber / 2; i++)
        Text_FillRect(kEmber[i][0], kEmber[i][1], 1, 1, EMBER);
    int k = Npc_Keeper(NPC_OPENS_ARMORY);
    Text_Pill(4, 41, 36, 28, TC_CHIP_ON, TC_LEGEND);
    SubGfx_NpcFace(k, 6, 37, true);
    Text_Draw(46, 43, k < 0 ? "the Armorer" : gNpcs[k].name, TC_GOLD);
    Text_DrawFit(46, 57, 206, "\"I rework bonus lines for meso.\"", TC_MUTED);
    Smithy_Strap(BAND1_Y);
}

// ------------------------------------------------------------------ the bar

static void DrawBar(void)
{
    char b[24];
    Smithy_Leather(BAR_Y, 192, 40);
    if (sCount) {
        const Target *t = &sT[sSel];
        const ItemEnh *e = TEnh(t);
        int tier = sLine >= 0 ? Enh_Tier(e, sLine) : 0, at = sLine >= 0 ? Enh_PityAt(tier) : 0;
        Text_SetSmall(true);
        Text_Draw(5, 174, "Reforges", TC_MUTED);
        if (at)
            snprintf(b, sizeof b, "%u / %d", (unsigned)e->rf, at);
        else
            snprintf(b, sizeof b, "%u", (unsigned)e->rf);
        Text_DrawRight(107, 174, b, TC_WHITE);
        Text_SetSmall(false);
        if (at) {                                       // the count to the sure tier, that tier's tag at its end
            int w = 84 * (e->rf < at ? e->rf : at) / at;
            Text_Pill(4, 181, 88, 8, TC_SHADOW, TC_CHIP_EDGE);
            if (w) {
                Text_FillRect(6, 183, w, 4, EMBER);
                Text_FillRect(6, 183, w, 1, TC_GOLD);
            }
            Tag(94, 181, tier + 1);
        }
        if (sView == V_PICK) {
            u32 cost = Enh_ReforgePrice(TItem(t), e->rf);
            bool pay = cost <= gPlayer.meso, can = sLine >= 0 && pay;
            Text_Pill(ACT_X, BAR_Y, ACT_W, 19, can ? TC_CHIP_ON : TC_CHIP_OFF, can ? EMBER : TC_CHIP_EDGE);
            Text_DrawCentered(ACT_X + ACT_W / 2, BAR_Y - 1, "Reforge", can ? TC_WHITE : TC_MUTED);
            Ui_FormatThousands(b, sizeof b, cost);
            Text_SetSmall(true);
            int x = ACT_X + (ACT_W - Text_Width(b) - 7) / 2;
            Text_FillRect(x, 184, 4, 4, pay ? TC_GOLD : TC_RED);                      // a coin
            Text_FillRect(x + 1, 183, 2, 6, pay ? TC_GOLD : TC_RED);
            Text_Draw(x + 7, 183, b, pay ? TC_GOLD : TC_RED);
            Text_SetSmall(false);
        }
    }
    Ui_BackPill();
}

// ------------------------------------------------------------------ picking

static void DrawPockets(void)
{
    char b[12];
    int pages = Pages();
    bool prev = sPage > 0, next = sPage + 1 < pages;
    Text_Pill(4, 77, 62, 14, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(35, 78, "Gear", TC_GREEN);
    Text_Pill(PG_PREV_X, 77, PG_W, 14, TC_CHIP_OFF, prev ? TC_CHIP_EDGE : TC_CELL);
    Text_DrawCentered(PG_PREV_X + PG_W / 2, 78, "<", prev ? TC_GOLD : TC_MUTED);
    Text_FillRect(PG_PREV_X + PG_W, 77, PG_NEXT_X - PG_PREV_X - PG_W, 14, TC_CELL);
    snprintf(b, sizeof b, "%d/%d", sPage + 1, pages);
    Text_SetSmall(true);
    Text_DrawCentered((PG_PREV_X + PG_W + PG_NEXT_X) / 2, 81, b, pages > 1 ? TC_WHITE : TC_MUTED);
    Text_SetSmall(false);
    Text_Pill(PG_NEXT_X, 77, PG_W, 14, TC_CHIP_OFF, next ? TC_CHIP_EDGE : TC_CELL);
    Text_DrawCentered(PG_NEXT_X + PG_W / 2, 78, ">", next ? TC_GOLD : TC_MUTED);
    for (int c = 0; c < PPER; c++) {
        int x, y, i = sPage * PPER + c;
        Smithy_PocketPos(c, &x, &y);
        Text_FillRect(x - 2, y - 2, PCELL + 4, PCELL + 4, TC_CELL);
        if (i >= sCount) {
            SubGfx_SetWell((u8)c, x, y, 0xFF);
            SubGfx_HideCell((u8)c);
            UiSlot_Mini(x + PCELL / 2, y + PCELL / 2, PCELL / 2, TC_CHIP_EDGE);
            continue;
        }
        const Target *t = &sT[i];
        u16 item = TItem(t);
        UiSlot_Ring(x - 1, y - 1, PCELL + 2, i == sSel ? EMBER : TC_CHIP_EDGE);        // (its middle is clear: the well)
        SubGfx_SetWell((u8)c, x, y, gItems[item].rarity);
        SubGfx_SetCellBigEx((u8)c, item, x + 3, y + 3, 2, false);
        if (t->worn) {
            Text_SetSmall(true);
            int w = Text_Width("Worn") + 4;
            Text_FillRect(x + (PCELL - w) / 2, y + 23, w, 8, TC_SHADOW);
            Text_DrawCentered(x + PCELL / 2, y + 24, "Worn", TC_GREEN);
            Text_SetSmall(false);
        }
    }
}

static void LinePlace(const ItemEnh *e, int k, int *y, int *h)
{
    int n = 0;
    while (n < ENH_BONUS && e->bv[n])
        n++;
    *h = n > 3 ? 11 : 13;
    *y = n > 3 ? 121 + k * 11 : 122 + k * 14;
}

static void DrawCard(void)
{
    char b[40];
    Text_Pill(CARD_X, GOODS_Y, CARD_W, 91, TC_CELL, TC_CHIP_EDGE);
    Smithy_Rivet(CARD_X + 2, 77);
    Smithy_Rivet(CARD_X + CARD_W - 5, 77);
    if (!sCount) {
        SubGfx_DragEx(PIECE, 0, 0, 0, 0, false);
        Smithy_Glow(183, 128, 34, 20, BAND2_Y - 2);
        Smithy_Anvil(184, 122);
        Text_DrawCentered(CARD_X + CARD_W / 2, 86, "No gear with", TC_MUTED);
        Text_DrawCentered(CARD_X + CARD_W / 2, 98, "bonus lines", TC_MUTED);
        return;
    }
    const Target *t = &sT[sSel];
    const ItemEnh *e = TEnh(t);
    Smithy_Glow(142, 104, 27, 20, 120);
    Smithy_Anvil(148, 104);
    SubGfx_SetCellBig(PIECE, TItem(t), 0, 0, true);     // loaded, hidden: the drag sprite draws it scaled
    SubGfx_DragEx(PIECE, 145, 95, 304, 0, true);
    int y = Smithy_Name(178, 79, 72, TItem(t), TEnh(t));
    if (y <= 110) {                                     // the item level moves with the lines
        Text_SetSmall(true);
        snprintf(b, sizeof b, t->worn ? "iLvl %d  Worn" : "iLvl %d", Gear_Level(TItem(t), e));
        Text_Draw(178, y + 2, b, TC_MUTED);
        Text_SetSmall(false);
    }
    for (int k = 0; k < ENH_BONUS && e->bv[k]; k++) {
        int py, h;
        LinePlace(e, k, &py, &h);
        bool ok = Enh_CanReforge(e, k), on = k == sLine;
        if (ok) {
            Smithy_Plate(PLATE_X, py, PLATE_W, h, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? EMBER : TC_CHIP_EDGE);
            Tag(PLATE_X + 3, py + (h - 9) / 2, Enh_Tier(e, k));
        }
        Enh_BonusLabel(e, k, b, sizeof b);
        Text_DrawFit(PLATE_X + 22, py - (h == 11), PLATE_W - 25, b, on ? TC_WHITE : ok ? TC_GREEN : TC_MUTED);
    }
}

static u8 *sHamArt;                                     // the hammer's frames, while it swings
static void HammerOff(void)
{
    SubGfx_UiEx(OAM_HAMMER, UISPR_HAMMER, 0, 0, 0, false, false);
    free(sHamArt);
    sHamArt = NULL;
}

static void DrawPick(void)
{
    sView = V_PICK;
    Build();
    HammerOff();
    Smithy_Leather(GOODS_Y, BAND2_Y, 90);
    DrawPockets();
    DrawCard();
    Smithy_Strap(BAND2_Y);
    DrawBar();
}

// ------------------------------------------------------------------ the strike and the choice

static const ItemEnh *Src(int c) { return c ? &sCand[c - 1] : TEnh(&sT[sSel]); }
static bool Risen(int c) { return c && Enh_Tier(&sCand[c - 1], sLine) > Enh_Tier(TEnh(&sT[sSel]), sLine); }
static int BigX(int c) { return 7 + c * 82; }

// plate c (0 the old line, 1 and 2 the fresh ones), w px wide (it turns over), its face or its back
static void BigPlate(int c, int w, bool back)
{
    char b[40], d[12] = "";
    int x0 = BigX(c), x = x0 + (BIG_W - w) / 2, y = BIG_Y;
    Text_FillRect(x0, y, BIG_W, BIG_H, TC_CELL);
    bool on = sView == V_CHOICE && c == sFocus, up = !back && Risen(c), lit = up && sGlowT;
    u8 edge = lit && (sGlowT & 4) ? TC_WHITE : on ? EMBER : up ? TC_GOLD : TC_CHIP_EDGE;
    Smithy_Plate(x, y, w, BIG_H, on || lit ? TC_CHIP_ON : TC_CHIP_OFF, edge);
    if (w < BIG_W)
        return;
    if (back) {                                         // the smith's mark
        Smithy_Rivet(x + 3, y + 3);
        Smithy_Rivet(x + BIG_W - 6, y + 3);
        Smithy_Rivet(x + 3, y + BIG_H - 6);
        Smithy_Rivet(x + BIG_W - 6, y + BIG_H - 6);
        UiSlot_Mini(x + BIG_W / 2, y + BIG_H / 2, 9, TC_CHIP_EDGE);
        Text_FillRect(x + 34, y + 17, 11, 5, TC_CHIP_EDGE);
        Text_FillRect(x + 34, y + 17, 11, 1, TC_WHITE);
        Text_FillRect(x + 38, y + 22, 3, 7, TC_LEGEND);
        return;
    }
    const ItemEnh *e = Src(c), *old = Src(0);
    Text_SetSmall(true);
    Text_Draw(x + 5, y + 4, c ? "New" : "Now", TC_MUTED);
    int lv = Gear_Level(TItem(&sT[sSel]), e), was = Gear_Level(TItem(&sT[sSel]), old);
    if (!c)
        snprintf(b, sizeof b, "iLvl %d", lv);
    else if (lv != was)                                 // a new line: only where the piece's level moves
        snprintf(b, sizeof b, "iLvl %d %+d", lv, lv - was);
    else
        b[0] = 0;
    Text_DrawCentered(x + BIG_W / 2, y + 34, b, lv > was ? TC_GREEN : lv < was ? TC_RED : TC_MUTED);
    Text_SetSmall(false);
    Tag(x + BIG_W - 19, y + 3, Enh_Tier(e, sLine));
    Enh_BonusLabel(e, sLine, b, sizeof b);              // "+4% Crit": the number under the stat
    char *stat = strchr(b, ' ');
    if (stat) {
        *stat++ = 0;
        int sw = Text_Width(stat);
        Text_DrawFit(x + (sw < BIG_W - 8 ? (BIG_W - sw) / 2 : 4), y + 12, BIG_W - 8, stat, TC_WHITE);
    }
    if (c && (e->bs[sLine] & 0x3F) == (old->bs[sLine] & 0x3F) && e->bv[sLine] != old->bv[sLine])
        snprintf(d, sizeof d, "%+d", e->bv[sLine] - old->bv[sLine]);
    int vw = Text_Width(b), dw = d[0] ? Text_Width(d) + 5 : 0, vx = x + (BIG_W - vw - dw) / 2;
    Text_Draw(vx, y + 22, b, !c ? TC_MUTED : Enh_Tier(e, sLine) == 3 ? TC_GOLD : TC_GREEN);
    if (d[0])
        Text_Draw(vx + vw + 5, y + 22, d, d[0] == '+' ? TC_GREEN : TC_RED);
}

#define UNDER 12, 12, 8, 3                              // tiles: x 96..159, y 96..119 (the anvil, also jolted)
static void SparksOff(void);

static void AnvilDone(void)                             // the snap is this page's memory
{
    free(sUnder);
    sUnder = NULL;
}

static void DrawAnvil(int dy)                           // the anvil and the piece on it, dy px down (the blow's jolt)
{
    SparksOff();                                        // (they put back what they cover: off before that changes)
    if (sUnder)
        Text_Unsnap(sUnder, UNDER);                     // (frees it)
    sUnder = Text_Snap(UNDER);
    if (!sUnder)
        dy = 0;                                         // (no memory for what is behind it: it stands still)
    Smithy_Anvil(130, ANVIL_Y + dy);
    SubGfx_DragExPrio(PIECE, 128, ANVIL_Y - 11 + dy, 352, 0, 1, true);
}

static void DrawScene(void)
{
    for (int c = 0; c < PPER; c++) {
        SubGfx_SetWell((u8)c, 0, 0, WELL_HIDE);
        SubGfx_HideCell((u8)c);
    }
    AnvilDone();
    Text_FillRect(0, GOODS_Y, 256, BAND2_Y - GOODS_Y, TC_CELL);
    Smithy_Glow(128, 106, 74, 32, 120);
    DrawAnvil(0);
    Smithy_Name(8, 79, 84, TItem(&sT[sSel]), TEnh(&sT[sSel]));
    for (int c = 0; c <= CANDS; c++)
        BigPlate(c, BIG_W, c && sView == V_STRIKE);
    Smithy_Strap(BAND2_Y);
    DrawBar();
}

static void SparksOff(void)                             // what they covered, last drawn first
{
    for (int i = SPARKS - 1; i >= 0; i--)
        for (int k = SPARK_PX - 1; k >= 0; k--) {
            Spark *s = &sSpark[i];
            if (s->drawn & BIT(k))
                Text_FillRect(s->px[k], s->py[k], 1, 1, s->under[k]);
            s->drawn &= (u8)~BIT(k);
        }
}

// sparks thrown from (x, y); tier 0: hot
// from the hammer, white through yellow and orange to dark red; 2 / 3: a risen plate's few, in its silver or gold
static void Burst(int x, int y, int n, int tier)
{
    SparksOff();
    sBurstTier = (u8)tier;
    sBurstT = 1;
    for (int i = 0; i < SPARKS; i++) {
        Spark *s = &sSpark[i];
        *s = (Spark){ .x = (s16)(x << 4), .y = (s16)(y << 4), .life = i < n ? (u8)(tier ? 14 + Rng_Range(8) : 22 + Rng_Range(14)) : 0 };
        int out = tier ? 4 + (int)Rng_Range(20) : 14 + (int)Rng_Range(44);      // clear of the hammer, both ways
        s->vx = (s16)(i & 1 ? out : -out);
        s->vy = (s16)-((tier ? 16 : 14) + (int)Rng_Range(tier ? 16 : 34));
    }
}

static u8 SparkCol(int t)
{
    if (sBurstTier)
        return t < 10 ? (sBurstTier == 3 ? TC_GOLD : TC_WHITE) : sBurstTier == 3 ? TC_LEGEND : TC_MUTED;
    return t < 10 ? TC_WHITE : t < 20 ? TC_GOLD : t < 30 ? EMBER : TC_CHIP_ON;
}

static void SparkStep(void)                             // one frame; over the open leather only, never the name or the plates
{
    if (!sBurstT)
        return;
    SparksOff();
    int t = sBurstT++;
    bool any = false;
    for (int i = 0; i < SPARKS; i++) {
        Spark *s = &sSpark[i];
        if (t >= s->life)
            continue;
        any = true;
        int tx = s->x >> 4, ty = s->y >> 4;             // a cooler tail where it was
        s->x += s->vx;
        s->y += s->vy;
        s->vy += 3;
        int hx = s->x >> 4, hy = s->y >> 4;
        if (!sBurstTier && s->vy > 0 && !s->bounced && hy >= ANVIL_Y - 2 && hx > 99 && hx < 155) {
            s->vy = (s16)(-s->vy * 3 / 4 - 6);          // once, off the anvil's face
            s->bounced = true;
        }
        for (int k = 0; k < SPARK_PX; k++) {
            int x = k == 4 ? tx : hx + (k & 1), y = k == 4 ? ty : hy + (k >> 1);
            if (x < 3 || x > 252 || y < GOODS_Y || y >= BIG_Y - 1 || (x < 95 && y < 115) || (y >= ANVIL_Y && x > 96 && x < 156))
                continue;
            s->px[k] = (u8)x;
            s->py[k] = (u8)y;
            s->under[k] = Text_Peek(x, y);
            s->drawn |= BIT(k);
            Text_FillRect(x, y, 1, 1, SparkCol(k == 4 ? t + 7 : t));
        }
    }
    if (!any)
        sBurstT = 0;
}

static void Flash(int f)                                // the white-hot flash where the hammer lands (the mine's glint), -1 = off
{
    if (f >= 0)
        SubGfx_UiFrame(UISPR_GLINT, f);
    SubGfx_UiSpin(OAM_FLASH, UISPR_GLINT, HIT_X, HIT_Y, 3, 0, 448, 0, f >= 0);
}

static void ShowOff(void)                               // the strike's effects end now
{
    SparksOff();
    sBurstT = 0;
    Flash(-1);
    HammerOff();
    Text_SmithHeat(0);
}

// (lead: "one proper smith's hammer ... clear of the text") Brannoc's own, a frame per angle (tools/post_show.py
// smith_hammer): a = the frame, its grip on the screen; the head never passes above the strap (y 71).
#define GRIP_X 52                                       // in the 64 x 64 sprite
#define GRIP_Y 47
static void Hammer(int frame)
{
    static const u8 kGrip[6][2] = { { 194, 112 }, { 197, 117 }, { 184, 106 }, { 172, 97 }, { 164, 89 }, { 167, 98 } };
    static s8 up = -1;                                  // the frame in the sprite
    if (!sHamArt) {
        up = -1;
        sHamArt = Asset_Load("ui/bd_smith_hammer.bin", NULL);
        if (!sHamArt)
            return;
    }
    if (up != frame) {
        const ShowFrame *f = (const ShowFrame *)(sHamArt + 40) + frame;
        SubGfx_UiFrom(UISPR_HAMMER, (const u16 *)(sHamArt + 8), sHamArt + f->off, f->w, f->h, f->x, f->y);
        up = (s8)frame;
    }
    SubGfx_UiEx(OAM_HAMMER, UISPR_HAMMER, kGrip[frame][0] - GRIP_X, kGrip[frame][1] - GRIP_Y, 0, false, true);
}

static void Ring(int c, bool burst)                     // fresh plate c shows its face for the first time
{
    if (sRang & BIT(c))
        return;
    sRang |= BIT(c);
    if (Risen(c)) {
        if (burst)
            Burst(BigX(c) + BIG_W / 2, BIG_Y - 3, 8, Enh_Tier(&sCand[c - 1], sLine));
        sGlowT = 40;
        Sfx_Play(SND_QUEST_DONE);                       // a risen tier rings out
    } else
        Sfx_Play(SND_CURSOR);
}

static void Turn(int c, int t)                          // t: 0 .. TURN_LEN
{
    int half = TURN_LEN / 2, w = t < half ? BIG_W - (BIG_W - 6) * t / half : 6 + (BIG_W - 6) * (t - half) / half;
    if (t == TURN_LEN)
        Ring(c, true);
    BigPlate(c, w & ~1, t < half);
}

static void ToChoice(bool cut)                          // cut: the player skipped the rest, it ends at once
{
    if (cut)
        ShowOff();
    Ring(1, false);
    Ring(2, false);
    sView = V_CHOICE;
    sFocus = 0;
    sStrikeT = 0;
    if (cut)
        DrawScene();
    else
        for (int c = 0; c <= CANDS; c++)                // (a last plate's sparks may still fly over them)
            BigPlate(c, BIG_W, false);
    AnvilDone();
}

static void StrikeStep(void)
{
    static const u8 kSwing[T_HIT] = { 0, 0, 0, 1, 1, 1, 1, 1, 1, 0, 2, 2, 3, 3 };
    int t = sStrikeT++;
    if (t < T_HIT)
        Hammer(kSwing[t]);
    else if (t == T_HIT) {
        Hammer(4);
        DrawAnvil(2);
        Flash(1);
        Burst(HIT_X, HIT_Y - 2, SPARKS, 0);
        Sfx_PlayPitch(SND_HIT, 760);
    } else if (t == T_HIT + 3) {
        Flash(2);
    } else if (t == T_HIT + 5)
        Flash(-1);
    if (t == T_FLY)                                     // (T_HIT .. T_FLY: anvil and hammer stand still, the blow's stop)
        DrawAnvil(0);
    if (t >= T_HIT && t <= T_HIT + T_HEAT)
        Text_SmithHeat((T_HIT + T_HEAT - t) * 100 / T_HEAT);
    if (t == T_FLY + 4)
        Hammer(5);
    if (t == T_FLY + 9)
        HammerOff();
    SparkStep();
    if (t >= T_TURN1 && t <= T_TURN1 + TURN_LEN)
        Turn(1, t - T_TURN1);
    if (t >= T_TURN2 && t <= T_TURN2 + TURN_LEN)
        Turn(2, t - T_TURN2);
    if (sStrikeT >= STRIKE_END)
        ToChoice(false);
}

static void Roll(void)
{
    if (!sCount || sLine < 0)
        return;
    const Target *t = &sT[sSel];
    u16 item = TItem(t);
    ItemEnh *e = TEnh(t);
    u32 cost = Enh_ReforgePrice(item, e->rf);
    if (!Enh_CanReforge(e, sLine))
        return;
    if (cost > gPlayer.meso) {
        Sfx_Play(SND_MENU_CLOSE);
        Ui_Toast("Not enough meso", TC_RED);
        return;
    }
    int at = Enh_PityAt(Enh_Tier(e, sLine));
    bool pity = at && e->rf + 1 >= at;              // (the first fresh line: its own stat a tier up)
    u8 rf = e->rf < 255 ? (u8)(e->rf + 1) : 255;
    for (int c = 0; c < CANDS; c++) {
        sCand[c] = *e;
        sCand[c].rf = rf;
        u8 bs, tier;
        s8 bv;
        if (!Enh_ReforgeRoll(item, e, sLine, pity && c == 0, c ? &sCand[0] : NULL, &bs, &bv, &tier, Rng_Range))
            return;
        sCand[c].bs[sLine] = bs;
        sCand[c].bv[sLine] = bv;
        Enh_SetTier(&sCand[c], sLine, tier);
    }
    gPlayer.meso -= cost;
    Daily_On(DAILY_GEAR);
    e->rf = rf;                                     // (paid: counted even if the old line is kept)
    Ui_HeaderDirty();
    Sfx_Play(SND_SWING_HEAVY);
    Save_Write();                                   // at once: the meso and the count are on the card
    sView = V_STRIKE;
    sStrikeT = sGlowT = sRang = 0;
    ShowOff();
    DrawScene();
}

static void Choose(int c)                           // 0 = the old line, 1 and 2 the fresh ones
{
    const Target *t = &sT[sSel];
    ItemEnh *e = TEnh(t);
    char b[48], l[32];
    if (c) {
        int was = Enh_Tier(e, sLine);
        Sfx_Play(SND_CONFIRM);
        u16 item = TItem(t), old = Loadout_Print(item, e);
        *e = sCand[c - 1];
        Loadout_Repoint(item, old, Loadout_Print(item, e));   // a loadout that names it names it still
        if (Enh_Tier(e, sLine) > was)
            e->rf = 0;                              // (a tier rose: the price and the count start again)
        Enh_BonusLabel(e, sLine, l, sizeof l);
        snprintf(b, sizeof b, "Reforged: %s T%d", l, Enh_Tier(e, sLine));
        Ui_Toast(b, Enh_Tier(e, sLine) == 3 ? TC_GOLD : TC_GREEN);
        if (t->worn)
            Player_RecalcStats();
        gInvStamp++;
    } else {
        Sfx_Play(SND_MENU_CLOSE);
        Ui_Toast("Old line kept", TC_MUTED);
    }
    sGlowT = 0;
    ShowOff();
    Save_Write();                                   // at once: a kept line can't be lost to a quick quit
    DrawPick();
}

// ------------------------------------------------------------------ page

static void Open(void)
{
    Ui_PagePanel();
    Text_SetRowsDark(STRIP_Y / 8, 24, false);
    Text_SetSmithLook();
    SubGfx_Acquire();
    SubGfx_UseBig();
    Smithy_Lining(true);
    sCount = sSel = sPage = 0;
    sLine = -1;
    sOnLines = false;
    sGlowT = 0;
    sOpened = true;
    DrawStrip();
    DrawPick();
}

static void Close(void)                             // (left before choosing: the old line stays)
{
    sOpened = false;
    sView = V_PICK;
    AnvilDone();
    ShowOff();
    SubGfx_DragEx(PIECE, 0, 0, 0, 0, false);
    Smithy_Lining(false);
    SubGfx_Release();
    Text_SetShop(false);
}

static bool Back(void)                              // B; false = leave the page
{
    if (sView == V_STRIKE)
        ToChoice(true);
    else if (sView == V_CHOICE)
        Choose(0);
    else if (sOnLines) {
        sOnLines = false;
        sLine = -1;
        DrawCard();
        DrawBar();
    } else
        return false;
    return true;
}

static void Pick(int i)
{
    sSel = (u8)i;
    sPage = (u8)(i / PPER);
    sLine = -1;
    sOnLines = false;
    Sfx_Play(SND_CURSOR);
    DrawPockets();
    DrawCard();
    DrawBar();
}

static void PickLine(int k)
{
    sLine = (s8)k;
    sOnLines = true;
    Sfx_Play(SND_CURSOR);
    DrawCard();
    DrawBar();
}

static void StepLine(int dir)                       // to the next line that can be reforged, if there is one that way
{
    const ItemEnh *e = TEnh(&sT[sSel]);
    for (int k = sLine + dir; k >= 0 && k < ENH_BONUS; k += dir)
        if (Enh_CanReforge(e, k)) {
            PickLine(k);
            return;
        }
}

static void PickKeys(u16 nav)
{
    if (sOnLines) {
        if (nav & KEY_A)
            Roll();
        else if (nav & KEY_UP)
            StepLine(-1);
        else if (nav & KEY_DOWN)
            StepLine(1);
        else if (nav & KEY_LEFT)
            Back();
        return;
    }
    int c = sSel % PPER, i = sSel;
    if (nav & KEY_A) {
        StepLine(1);
        return;
    }
    if (nav & KEY_LEFT)
        i = c % PCOLS ? i - 1 : sPage ? i - PPER + PCOLS - 1 : i;
    else if (nav & KEY_RIGHT) {
        if (c % PCOLS < PCOLS - 1 && i + 1 < sCount)
            i++;
        else if (c % PCOLS == PCOLS - 1 && sPage + 1 < Pages())
            i += PPER - PCOLS + 1;
        else {                                      // past the last pocket: the lines
            StepLine(1);
            return;
        }
    } else if (nav & KEY_UP)
        i = c >= PCOLS ? i - PCOLS : i;
    else if (nav & KEY_DOWN)
        i = c < PCOLS && sPage * PPER + PCOLS < sCount ? i + PCOLS : i;
    if (i >= sCount)
        i = sCount - 1;
    if (i != sSel)
        Pick(i);
}

static void Update(const UiTouch *t)
{
    if (!sOpened)                                   // not built yet (the transition's cover): nothing to touch
        return;
    u16 nav = gUiNav;
    if (sView == V_STRIKE) {
        if (sGlowT)
            sGlowT--;
        if ((nav & KEY_A) || t->down)
            ToChoice(true);
        else
            StrikeStep();
        return;
    }
    if (sView == V_CHOICE) {
        SparkStep();
        if (sGlowT && (--sGlowT & 3) == 0)
            for (int c = 1; c <= CANDS; c++)
                if (Risen(c))
                    BigPlate(c, BIG_W, false);
        if (sStrikeT < 24) {                    // the press that skipped the strike, repeated, doesn't also choose
            sStrikeT++;
            return;
        }
        int f = sFocus + ((nav & KEY_RIGHT) != 0) - ((nav & KEY_LEFT) != 0);
        if (f != sFocus && f >= 0 && f <= CANDS) {
            int was = sFocus;
            sFocus = (u8)f;
            Sfx_Play(SND_CURSOR);
            BigPlate(was, BIG_W, false);
            BigPlate(f, BIG_W, false);
        }
        if (nav & KEY_A)
            Choose(sFocus);
        else if (t->down && Ui_BackHit(t))
            Choose(0);
        else if (t->down)
            for (int c = 0; c <= CANDS; c++)
                if (Ui_In(t->x, t->y, BigX(c), BIG_Y, BIG_W, BIG_H)) {
                    Choose(c);
                    return;
                }
        return;
    }
    if (sCount && nav & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN | KEY_A)) {
        PickKeys(nav);
        return;
    }
    if (!t->down)
        return;
    if (Ui_BackHit(t)) {
        Ui_PopPage();
        return;
    }
    if (!sCount)
        return;
    for (int d = -1; d <= 1; d += 2)
        if (Ui_In(t->x, t->y, (d < 0 ? PG_PREV_X : PG_NEXT_X) - 2, 75, PG_W + 4, 18) && sPage + d >= 0 && sPage + d < Pages()) {
            Pick((sPage + d) * PPER);
            return;
        }
    for (int c = 0; c < PPER; c++) {
        int x, y, i = sPage * PPER + c;
        Smithy_PocketPos(c, &x, &y);
        if (i < sCount && Ui_In(t->x, t->y, x - 2, y - 2, PCELL + 4, PCELL + 4)) {
            if (i != sSel)
                Pick(i);
            return;
        }
    }
    if (UiTip_Tap(t, TItem(&sT[sSel]), CARD_X + 2, GOODS_Y + 2, CARD_W - 4, 44, 44))
        return;
    const ItemEnh *e = TEnh(&sT[sSel]);
    for (int k = 0; k < ENH_BONUS && e->bv[k]; k++) {
        int y, h;
        LinePlace(e, k, &y, &h);
        if (Ui_In(t->x, t->y, PLATE_X, y, PLATE_W, h) && Enh_CanReforge(e, k)) {
            PickLine(k);
            return;
        }
    }
    if (Ui_In(t->x, t->y, ACT_X, BAR_Y - 1, ACT_W, 21))
        Roll();
}

const UiPageDef gPageReforge = { Open, Update, Close, Back, false, true };   // navKeys: the D-pad drives the page
