// Mystery Boxes (mysterybox.h): the roll and the reveal card.
#include <stdio.h>
#include <string.h>

#include "mysterybox.h"
#include "minigame.h"
#include "fixed.h"
#include "inventory.h"
#include "life.h"
#include "collect.h"
#include "drops.h"
#include "enhance.h"
#include "mail.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_slots.h"
#include "gen/assets.h"

static u16 sBox = ITEM_NONE;        // the box being revealed (its icon shakes)
static u16 sPrize = ITEM_NONE;
static bool sExclusive, sMailed;
static bool sPending;               // a box was opened: show its card on the next frame
static int sT;                      // card frames since it opened


static u16 Roll(bool *exclusive)
{
    *exclusive = false;
    if (MBOX_EXCLUSIVE_COUNT && Rng_Range(100) < MBOX_EXCLUSIVE_PCT) {
        *exclusive = true;
        return gMBoxExclusive[Rng_Range(MBOX_EXCLUSIVE_COUNT)];
    }
    if (MBOX_SCROLL_COUNT && Rng_Range(100) < MBOX_SCROLL_PCT)  // any scroll there is
        return gMBoxScrolls[Rng_Range(MBOX_SCROLL_COUNT)];
    u32 total = 0;
    for (int i = 0; i < WORLD_DROP_COUNT; i++)
        if (!gItems[gWorldDrops[i].item].use->useOpen)
            total += gWorldDrops[i].chancePpm;
    if (!total)
        return ITEM_NONE;
    u32 r = Rng_Range(total);
    for (int i = 0; i < WORLD_DROP_COUNT; i++) {
        if (gItems[gWorldDrops[i].item].use->useOpen)
            continue;
        if (r < gWorldDrops[i].chancePpm)
            return gWorldDrops[i].item;
        r -= gWorldDrops[i].chancePpm;
    }
    return ITEM_NONE;
}

// one plain roll of the world drop table (no box exclusives, no scrolls, no boxes or coffers)
static u16 WorldPick(void)
{
    u32 total = 0;
    for (int i = 0; i < WORLD_DROP_COUNT; i++)
        if (!gItems[gWorldDrops[i].item].use->useOpen)
            total += gWorldDrops[i].chancePpm;
    if (!total)
        return ITEM_NONE;
    u32 r = Rng_Range(total);
    for (int i = 0; i < WORLD_DROP_COUNT; i++) {
        if (gItems[gWorldDrops[i].item].use->useOpen)
            continue;
        if (r < gWorldDrops[i].chancePpm)
            return gWorldDrops[i].item;
        r -= gWorldDrops[i].chancePpm;
    }
    return ITEM_NONE;
}

// a Barrow Reliquary: gear of the first endless dungeon's loot band, its lines rolled as a boss's
static bool Reliquary(u16 item)
{
    int d = 0;
    while (d < DUNGEON_COUNT && !gDungeons[d].endless)
        d++;
    if (d >= DUNGEON_COUNT)
        return false;
    u16 prize = Drops_PickGear(gDungeons[d].lootLo, gDungeons[d].lootHi);
    if (prize == ITEM_NONE)
        return false;
    if (!Inv_HasRoomFor(prize)) {
        Ui_Toast("Bag full", TC_RED);
        return false;
    }
    ItemEnh e;
    memset(&e, 0, sizeof e);
    Enh_DropRoll(prize, 1, &e, Rng_Range);
    if (Inv_AddEquip(prize, &e) < 0) {
        Ui_Toast("Bag full", TC_RED);
        return false;
    }
    Inv_Take(item, 1);
    Collect_Drop(prize);                            // the Collection log counts it (collect.h)
    sMailed = false;
    sBox = item;
    sPrize = prize;
    sExclusive = false;
    sPending = true;
    Save_RequestSoon();
    return true;
}

// ------------------------------------------------------------------ Locked Coffers
// Prizes by tier: meso, one or two world drop rolls, and in a Gilded Coffer a gear piece of the hero's band (at least
// Lv 80's) with a boss drop's lines; an Ironbound / Gilded one now and then holds a Golden Skeleton Key (never sold), a
// Gilded one more rarely the Thieves' Lockpick (the tier 3 pick). The card shows the gear, else the rarest roll; the rest
// arrive with a toast.
static const u16 kCofferLv[4] = { 0, 1, 15, 30 };
static const u32 kCofferMeso[4][2] = { { 0, 0 }, { 300, 900 }, { 2000, 5000 }, { 8000, 16000 } };
#define COFFER_KEY_PM2 20           // per mille: an Ironbound Coffer holds a Golden Skeleton Key
#define COFFER_KEY_PM3 60           // ... a Gilded one
#define COFFER_PICK_PM3 25          // per mille: a Gilded Coffer holds the Thieves' Lockpick (none in the bag yet)

int Coffer_Tier(u16 item)
{
    u8 o = item < ITEM_COUNT ? gItems[item].use->useOpen : 0;
    return o >= OPEN_COFFER1 && o <= OPEN_COFFER3 ? o - OPEN_COFFER1 + 1 : 0;
}

int Coffer_Level(u16 item) { return kCofferLv[Coffer_Tier(item)]; }

u16 Coffer_OfTier(int tier)
{
    static u16 sOf[4];
    if (tier < 1 || tier > 3)
        return ITEM_NONE;
    if (!sOf[tier])
        for (int i = 0; i < ITEM_COUNT; i++)
            if (Coffer_Tier((u16)i) == tier) {
                sOf[tier] = (u16)i;
                break;
            }
    return sOf[tier] ? sOf[tier] : ITEM_NONE;
}

static void GiveToast(u16 item)
{
    char b[48];
    u16 left = Inv_Add(item, 1);
    if (left)
        Mail_Overflow(item, left, MSRC_PRIZE);
    Collect_Drop(item);
    snprintf(b, sizeof b, "+ %s", gItems[item].name);
    Ui_Toast(b, Text_RarityColor(gItems[item].rarity));
}

// a skeleton key opens a coffer of its tier or lower outright: no Lockpicking level, no game, no EXP;
// the key is used up. The lowest key that fits.
u16 Coffer_KeyFor(u16 coffer)
{
    static const u16 k[3] = { ITEM_BRASS_SKELETON_KEY, ITEM_SILVER_SKELETON_KEY, ITEM_GOLDEN_SKELETON_KEY };
    for (int t = Coffer_Tier(coffer); t >= 1 && t <= 3; t++)
        if (Inv_Count(k[t - 1]))
            return k[t - 1];
    return ITEM_NONE;
}

bool Coffer_KeyOpen(u16 coffer)
{
    u16 key = Coffer_KeyFor(coffer);
    if (key == ITEM_NONE || !Inv_Count(coffer))
        return false;
    if (Coffer_Tier(coffer) >= 3 && Inv_FirstFree(ITYPE_EQUIP) < 0) {
        Ui_Toast("Bag full", TC_RED);
        return false;
    }
    Inv_Take(key, 1);
    Sfx_Play(SND_CONFIRM);
    return Coffer_Open(coffer);
}

static bool CofferTry(u16 item)
{
    char b[40];
    int lv = Coffer_Level(item);
    // from the bag: no pick, or not the level for it, but a key that fits -> the key
    if ((gLife.level[LIFE_LOCKPICKING] < lv || !Life_ToolReady(LIFE_LOCKPICKING)) && Coffer_KeyFor(item) != ITEM_NONE)
        return Coffer_KeyOpen(item);
    if (gLife.level[LIFE_LOCKPICKING] < lv) {
        snprintf(b, sizeof b, "Needs Lockpicking %d", lv);
        Ui_Toast(b, TC_RED);
        return false;
    }
    if (!Life_ToolReady(LIFE_LOCKPICKING)) {
        snprintf(b, sizeof b, "Needs a %s", gLifeSkills[LIFE_LOCKPICKING].tool);
        Ui_Toast(b, TC_RED);
        return false;
    }
    if (Coffer_Tier(item) >= 3 && Inv_FirstFree(ITYPE_EQUIP) < 0) {    // its gear piece needs a free Equip slot
        Ui_Toast("Bag full", TC_RED);
        return false;
    }
    Mg_StartLock(item);
    return true;
}

bool Coffer_Open(u16 item)
{
    int tier = Coffer_Tier(item);
    if (!tier || !Inv_Take(item, 1))
        return false;
    u16 show = ITEM_NONE, more[3];
    int nMore = 0;
    bool mailed = false;
    if (tier >= 3) {                                // a gear piece, lines rolled as a boss's
        int top = gPlayer.level > 80 ? gPlayer.level : 80;
        u16 gear = Drops_PickGear(top - 6, top + 1);
        if (gear != ITEM_NONE) {
            ItemEnh e;
            memset(&e, 0, sizeof e);
            Enh_DropRoll(gear, 1, &e, Rng_Range);
            if (Inv_AddEquip(gear, &e) >= 0) {
                Collect_Drop(gear);
                show = gear;
            }
        }
    }
    for (int i = 0; i < (tier >= 2 ? 2 : 1); i++) {
        u16 it = WorldPick();
        if (it == ITEM_NONE)
            continue;
        if (show == ITEM_NONE || (Inv_TabOf(show) != ITYPE_EQUIP && gItems[it].rarity > gItems[show].rarity)) {
            if (show != ITEM_NONE)
                more[nMore++] = show;
            show = it;
        } else {
            more[nMore++] = it;
        }
    }
    u32 pm = tier == 2 ? COFFER_KEY_PM2 : tier == 3 ? COFFER_KEY_PM3 : 0;
    if (pm && Rng_Range(1000) < pm && nMore < 3)
        more[nMore++] = ITEM_GOLDEN_SKELETON_KEY;
    if (tier >= 3 && !Inv_Count(ITEM_THIEVES_LOCKPICK) && Rng_Range(1000) < COFFER_PICK_PM3 && nMore < 3)
        more[nMore++] = ITEM_THIEVES_LOCKPICK;
    u32 meso = kCofferMeso[tier][0] + Rng_Range(kCofferMeso[tier][1] - kCofferMeso[tier][0] + 1);
    gPlayer.meso += meso;
    char b[32];
    snprintf(b, sizeof b, "+%lu meso", (unsigned long)meso);
    Ui_Toast(b, TC_GOLD);
    if (show != ITEM_NONE && Inv_TabOf(show) != ITYPE_EQUIP) {
        u16 left = Inv_Add(show, 1);
        mailed = left != 0;
        if (left)
            Mail_Overflow(show, left, MSRC_PRIZE);
        Collect_Drop(show);
    }
    for (int i = 0; i < nMore; i++)
        GiveToast(more[i]);
    Save_RequestSoon();
    if (show == ITEM_NONE)
        return true;
    sMailed = mailed;
    sBox = item;
    sPrize = show;
    sExclusive = false;
    sPending = true;
    return true;
}

bool MysteryBox_Use(u16 item)
{
    if (!Inv_Count(item))
        return false;
    if (gItems[item].use->useOpen == OPEN_RELIQUARY)
        return Reliquary(item);
    if (Coffer_Tier(item))
        return CofferTry(item);
    bool ex;
    u16 prize = Roll(&ex);
    if (prize == ITEM_NONE)
        return false;
    Inv_Take(item, 1);
    u16 left = Inv_Add(prize, 1);
    sMailed = left != 0;
    if (left)
        Mail_Overflow(prize, left, MSRC_PRIZE);     // a full bag: it comes by mail
    sBox = item;
    sPrize = prize;
    sExclusive = ex;
    sPending = true;
    Save_RequestSoon();
    return true;
}

// ------------------------------------------------------------------ the reveal card
// (and "show the item
// received above the box where it can be tapped to see the mini tooltip"). On the touch screen, where the page's
// sprites are free (the bag's wells / a minigame's props aren't up): the gift box (tools/claw_art.py gift_lid /
// gift_body, the box's own MapleStory icon cut in two, x2) wobbles and hops, the lid pops off spinning, confetti
// bursts out of it (48 pieces, six colours, falling like paper), and the prize rises out of the open box to float over
// it. Tap the prize: its item card. A or the button: open another.

#define CARD_Y   44
#define BOX_CX   128
#define LID_CY   113                    // the lid's sprite centre when closed (its art ends on the body's top band)
#define BODY_CY  139                    // the body's (art y 120..158)
#define MOUTH_Y  124
#define PRIZE_CY 94                     // the prize floats here (the big icon at 2x: y 70..118)
#define SHAKE_T  40                     // frames the box wobbles before it pops
#define RISE_T   16                     // frames the prize takes to rise out
#define BTN_Y    172
#define OAM_LID  56                     // the bag wells' / gauges' range: free on this page
#define OAM_BODY 57
#define OAM_CONF 58
#define CONF_N   64                     // (OAM 58..121: the header icons start at 124)
#define CONF_TOP 54                     // confetti stays under the title strip (beta B3: it flew over the name)
#define MX_LID   2                      // affine matrices (0: the drag sprite, 1: the hero preview)
#define MX_BODY  3

typedef struct { s32 x, y, vx, vy; u8 kind, life, flip; } Conf;   // 24.8
static Conf sConf[CONF_N];
static s32 sLidX, sLidY, sLidVx, sLidVy;
static int sLidDeg;
static bool sCardUp;                    // the prize's item card is showing
static u16 sRays[3 * 64];               // the sunburst's colours as loaded (claw_art.py reveal: 3 rings x 64 slices)
static u8 sRayStep;
static u8 sTintT;                       // 0..16: how far the rays have turned to the prize's rarity colour

static void DrawButtons(void)
{
    char b[32];
    u32 more = sBox != ITEM_NONE && !Coffer_Tier(sBox) ? Inv_Count(sBox) : 0;   // (a coffer: another pick, not here)
    Text_FillRect(0, BTN_Y - 2, 256, 20, TC_CLEAR);
    if (more) {
        snprintf(b, sizeof b, "Open another (%lu)", (unsigned long)more);
        Text_Pill(28, BTN_Y, 120, 16, TC_CHIP_ON, TC_GOLD);
        Text_DrawCentered(88, BTN_Y + 2, b, TC_GOLD);
    }
    Text_Pill(160, BTN_Y, 64, 16, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(192, BTN_Y + 2, "Back", TC_WHITE);
}

static void DrawTitle(void)
{
    Text_FillRect(0, 40, 256, BTN_Y - 42, TC_CLEAR);
    Text_DrawCentered(128, 42, gItems[sBox != ITEM_NONE ? sBox : 0].name, TC_GOLD);
}

static void DrawPrizeText(void)
{
    char b[48];
    const ItemData *it = &gItems[sPrize];
    Text_FillRect(0, 40, 256, 16, TC_CLEAR);       // the prize's name in the navy title row, in its rarity's colour
    snprintf(b, sizeof b, sExclusive ? "\x82 %s \x82" : "%s", it->name);   // (stars: a box exclusive)
    Text_SetSmall(Text_Width(b) > 240);
    Text_DrawCentered(128, Text_LineH() < TEXT_LINE_H ? 45 : 42, b, Text_RarityColor(it->rarity));
    Text_SetSmall(false);
    if (sMailed)
        Ui_Toast("Bag full: sent by mail", TC_RED);
}

// a Locked Coffer opens as a chest (claw_art.chest_parts: the Wooden Coffer's catalog chest cut in two),
// the Ironbound one tinted steel and the Gilded one gold; every other box is the purple gift
static u8 BoxBody(void) { return Coffer_Tier(sBox) ? UISPR_CHEST_BODY : UISPR_GIFT_BODY; }
static u8 BoxLid(void) { return Coffer_Tier(sBox) ? UISPR_CHEST_LID : UISPR_GIFT_LID; }

static void ChestTint(void)                         // after a draw (a sprite's colours load with it)
{
    static const u16 kTint[4] = { 0, 0, RGB15(19, 22, 27), RGB15(31, 23, 6) };
    static const u8 kPct[4] = { 0, 0, 80, 45 };
    int t = Coffer_Tier(sBox);
    if (t)
        SubGfx_UiTint(UISPR_CHEST_BODY, kTint[t], kPct[t]);
}

static void Box(int lidDy, int deg, int hop, int bodyScale)
{
    SubGfx_UiSpin(OAM_BODY, BoxBody(), BOX_CX, BODY_CY + hop, MX_BODY, deg / 2, bodyScale, 0, true);
    if (lidDy > -1000)
        SubGfx_UiSpin(OAM_LID, BoxLid(), BOX_CX + deg / 3, LID_CY + hop + lidDy, MX_LID, deg, 256, 0, true);
    ChestTint();
}

static void ConfettiBurst(int from, int to)
{
    for (int i = from; i < to; i++) {
        Conf *c = &sConf[i];
        c->x = (BOX_CX - 4 + (int)Rng_Range(17) - 8) << 8;
        c->y = (MOUTH_Y - 4) << 8;
        c->vx = (s32)Rng_Range(1800) - 900;              // -3.5..3.5 px / frame
        c->vy = -(s32)(640 + Rng_Range(1300));            // up 2.5..7.5
        c->kind = (u8)(i % 6);
        c->life = (u8)(70 + Rng_Range(40));
        c->flip = (u8)Rng_Range(2);
    }
}

static void ConfettiStep(void)
{
    for (int i = 0; i < CONF_N; i++) {
        Conf *c = &sConf[i];
        if (!c->life) {
            SubGfx_UiEx(OAM_CONF + i, UISPR_CONFETTI_0, 0, 0, 0, false, false);
            continue;
        }
        c->life--;
        c->vy += 22;                                     // paper: a light pull ...
        if (c->vy > 300)
            c->vy = 300;                                 // ... and a slow flutter down
        c->vx = c->vx * 15 / 16 + ((c->life >> 3) & 1 ? 24 : -24);   // drag + a side-to-side sway
        c->x += c->vx;
        c->y += c->vy;
        if ((c->life & 7) == 0)
            c->flip ^= 1;
        int x = c->x >> 8, y = c->y >> 8;
        bool show = c->life && y < 190 && y >= CONF_TOP && x > -8 && x < 256;   // (above the card: hidden until it
                                                                                 // falls back in)
        if (!show && y >= 190)
            c->life = 0;
        SubGfx_UiEx(OAM_CONF + i, UISPR_CONFETTI_0 + c->kind, x, y, 0, c->flip, show);
    }
}

static void HideAll(void)
{
    SubGfx_DragEx(1, 0, 0, 0, 0, false);
    SubGfx_UiEx(OAM_LID, BoxLid(), 0, 0, 0, false, false);
    SubGfx_UiEx(OAM_BODY, BoxBody(), 0, 0, 0, false, false);
    for (int i = 0; i < CONF_N; i++)
        SubGfx_UiEx(OAM_CONF + i, UISPR_CONFETTI_0, 0, 0, 0, false, false);
    Ui_HideItemCard();
}

static void Start(void)
{
    sT = 0;
    sTintT = 0;
    sCardUp = false;
    memset(sConf, 0, sizeof sConf);
    HideAll();
    // the big icon set: MapleStory's own 32 px icon, shown at a
    // clean 2x (the small 16 px one blown up looked soft)
    SubGfx_UseBig();
    SubGfx_SetCellBig(1, sPrize, 0, 0, true);       // loads it (hidden); the drag sprite draws it
    SubGfx_HideCell(1);
    DrawTitle();
    DrawButtons();
    Box(0, 0, 0, 256);
    if (Coffer_Tier(sBox))
        sT = SHAKE_T;                               // a picked coffer: its lock already gave, it pops at once
}

// once it pops the rays turn the prize's rarity colour: silver, green, blue,
// violet, orange-gold (each colour keeps its brightness; the gold cores stay bright)
static u16 Tinted(u16 c)
{
    static const u8 kTint[5][3] = { { 27, 28, 31 }, { 9, 30, 12 }, { 8, 19, 31 }, { 22, 10, 31 }, { 31, 19, 4 } };
    if (!sTintT || sPrize == ITEM_NONE)
        return c;
    const u8 *k = kTint[gItems[sPrize].rarity < 5 ? gItems[sPrize].rarity : 0];
    int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    int L = r > g ? (r > b ? r : b) : (g > b ? g : b);
    int tr = k[0] * L / 31, tg = k[1] * L / 31, tb = k[2] * L / 31;
    r += (tr - r) * sTintT / 16;
    g += (tg - g) * sTintT / 16;
    b += (tb - b) * sTintT / 16;
    return (u16)RGB15(r, g, b);
}

static void Rays(void)                          // turn the sunburst: each ring's 64 colours shift one slice
{
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 64; k++)
            BG_PALETTE_SUB[16 + r * 64 + k] = Tinted(sRays[r * 64 + (k + sRayStep) % 64]);
    sRayStep = (u8)((sRayStep + 1) % 64);
}

static void Open(void)
{
    SubGfx_Acquire();
    Ui_PagePanel();
    Mg_SceneShow(MGSCENE_REVEAL);
    Mg_NavyStrips(21);                              // the title row and the buttons' row in the header's navy
    for (int i = 0; i < 3 * 64; i++)
        sRays[i] = BG_PALETTE_SUB[16 + i];
    sRayStep = 0;
    Start();
}

static void Close(void)
{
    HideAll();
    Mg_SceneHide();
    SubGfx_Release();
}

static void Again(void)
{
    if (sBox == ITEM_NONE || !Player_UseItem(sBox))
        return;
    sPending = false;                               // this card shows it
    Start();
}

// (beta B4: "only name and count") the prize's full card, like the Bag's: name, rarity, then the gear's
// slot / level / stats / set, or what it does and its description
#define FC_TX 2                         // in tiles: the navy card (the strips' 9-slice) over the rays
#define FC_TY 7
#define FC_TW 28
#define FC_TH 13
#define FC_X (FC_TX * 8)
#define FC_Y (FC_TY * 8)
#define FC_W (FC_TW * 8)
#define FC_H (FC_TH * 8)
static void FullCard(u16 item) { UiCard_Full(item, FC_TX, FC_TY, FC_TW, FC_TH); }

static void CardOff(void)
{
    sCardUp = false;
    UiCard_FullOff(FC_TX, FC_TY, FC_TW, FC_TH);     // the rays back where the card was
    DrawTitle();
    DrawPrizeText();
    DrawButtons();
}

static void Update(const UiTouch *t)
{
    int f = sT++;
    if (f > SHAKE_T && sTintT < 16 && (f & 1))
        sTintT++;                                   // the rays turn to the prize's rarity over ~half a second
    if ((f & 3) == 0 || (f > SHAKE_T && sTintT < 16))
        Rays();                                     // ~55 degrees a second
    if (f < SHAKE_T) {                              // the box wobbles harder, hops, the lid strains
        int amp = 2 + f * 7 / SHAKE_T;
        int deg = ((f >> 2) & 1) ? amp : -amp;
        int hop = f >= 20 ? -(int)((f & 7) < 4 ? (f & 3) : 4 - (f & 3)) : 0;
        Box(f > 30 ? -(f - 30) / 3 : 0, deg, hop, 256);
        if ((t->down && t->y > CARD_Y && t->y < BTN_Y - 4) || (gUiNav & KEY_A))
            sT = SHAKE_T;                           // skip to the pop
        return;
    }
    int p = f - SHAKE_T;
    if (p == 0) {                                   // pop: the lid flies, the confetti bursts
        sLidX = BOX_CX << 8;
        sLidY = (LID_CY - 4) << 8;
        // (beta B3: it rose through the banner over the prize's name) a low arc, thrown off to the side:
        // it peaks about 30 px up, under the banner, and leaves the screen sideways
        sLidVx = Rng_Range(2) ? 560 : -560;
        sLidVy = -(17 << 6);
        sLidDeg = 0;
        ConfettiBurst(0, 40);
    }
    if (p == 7)
        ConfettiBurst(40, CONF_N);                  // a second, smaller pop
    // the lid: up, over and away, spinning
    if (sLidY < (200 << 8)) {
        sLidVy += 80;
        sLidX += sLidVx;
        sLidY += sLidVy;
        sLidDeg += sLidVx > 0 ? -13 : 13;
        SubGfx_UiSpin(OAM_LID, BoxLid(), sLidX >> 8, sLidY >> 8, MX_LID, sLidDeg, 256, 0, sLidY < (200 << 8));
    }
    // the open box: a squash as it pops, then still
    int sq = p < 4 ? 256 + p * 10 : p < 10 ? 296 - (p - 4) * 7 : 256;
    SubGfx_UiSpin(OAM_BODY, BoxBody(), BOX_CX, BODY_CY, MX_BODY, 0, sq, 0, !sCardUp);   // (under the card: off)
    ChestTint();
    ConfettiStep();
    // the prize rises out of the box and floats over it
    if (!sCardUp) {
        int s, cy;
        if (p <= RISE_T) {
            s = 48 + (576 - 48) * p / RISE_T;           // 0.2x -> 2.25x ...
            cy = MOUTH_Y - (MOUTH_Y - PRIZE_CY) * p / RISE_T;
        } else {
            int q = p - RISE_T;
            s = q < 6 ? 576 - q * 11 : 512;             // ... settling at 2x
            cy = PRIZE_CY + ((p >> 5) & 1);             // a slow bob
        }
        SubGfx_DragEx(1, BOX_CX, cy, s, 0, true);
    }
    if (p == RISE_T)
        DrawPrizeText();
    if (p < RISE_T)
        return;
    if (gUiNav & KEY_B) {
        if (sCardUp)
            CardOff();
        else
            Ui_PopPage();
        return;
    }
    bool more = sBox != ITEM_NONE && !Coffer_Tier(sBox) && Inv_Count(sBox);
    if (more && ((gUiNav & KEY_A) || (t->down && Ui_In(t->x, t->y, 28, BTN_Y - 2, 120, 20)))) {
        Again();
        return;
    }
    if (t->down && Ui_In(t->x, t->y, 160, BTN_Y - 2, 64, 20)) {
        Ui_PopPage();
        return;
    }
    if (!t->down)
        return;
    if (sCardUp) {                                  // any tap closes the card
        CardOff();
        return;
    }
    if (Ui_In(t->x, t->y, BOX_CX - 22, PRIZE_CY - 22, 44, 44)) {    // the prize: its item card
        sCardUp = true;
        SubGfx_DragEx(1, 0, 0, 0, 0, false);
        FullCard(sPrize);
    }
}

static const UiPageDef gPageMysteryBox = { Open, Update, Close, NULL, true, true };

void MysteryBox_Update(void)
{
    if (!sPending)
        return;
    const UiPageDef *pg = Ui_CurrentPage();
    if (pg == &gPageMysteryBox) {                   // already up (Open another): nothing to push
        sPending = false;
        return;
    }
    if (pg && pg->ownKeys)                          // a minigame / talk: wait until it closes
        return;
    sPending = false;
    Ui_PushPage(&gPageMysteryBox);
}
