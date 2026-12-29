#include "buffbar.h"
#include "bossfight.h"
#include "boon.h"

#include "gfx.h"
#include "player.h"
#include "skill.h"
#include "borrow.h"
#include "asset.h"
#include "life.h"
#include "ailment.h"
#include <string.h>
#include "gen/assets.h"

#define SLOTS 4
#define SIZE  16
// the afflictions hold the corner: the buffs start to their left
static int BuffX(int n) { return 256 - 4 - (n + 1 + Affliction_Shown()) * (SIZE + 2); }

// under a boss's HP and cast bars (and the
// gods' icons), not over their right end: anything above 85 % read as full
int BuffBar_Y(void) { return BossFight_Current() < 0 ? 4 : Boon_On() ? 42 : 25; }

static u16 *sGfx[SLOTS];
u8 gIconAngle[SIZE * SIZE];             // clockwise angle from 12 o'clock, 0..255
static u16 sSlotSkill[SLOTS];           // SkillId shown in each slot, 0xFFFF none
static u32 sSlotSpent[SLOTS];           // the sweep and the time its sprite shows (0xFFFFFFFF: none yet)
static u8 sPx[SIZE * SIZE] ALIGN(4);    // scratch (main RAM: DMA can't read the DTCM stack)
static u8 sTick;
static u8 sShown;                       // the buff icons up now
// food / tonic buffs (life.c) show their item's icon: a slot's id is 0x8000 | item. Each slot keeps its icon.
#define ITEM_SLOT 0x8000
static u16 sItemPal[SLOTS][16];
static u8 sItemPx[SLOTS][SIZE * SIZE];

// Clockwise angle from 12 o'clock as 0..255 (dx right, dy up). Linear within each
// 45-degree octant: plenty for a 16x16 sweep.
static u8 Angle(int dx, int dy)
{
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    int a = ax <= ay ? (ay ? (ax * 32) / ay : 0) : 64 - (ay * 32) / ax;   // 0..64 from the vertical
    if (dx >= 0 && dy >= 0) return (u8)a;                 // top-right
    if (dx >= 0)            return (u8)(128 - a);         // bottom-right
    if (dy < 0)             return (u8)(128 + a);         // bottom-left
    return (u8)(255 - a);                                 // top-left
}

void BuffBar_Init(void)
{
    for (int y = 0; y < SIZE; y++)
        for (int x = 0; x < SIZE; x++)
            gIconAngle[y * SIZE + x] = Angle(2 * x + 1 - SIZE, SIZE - (2 * y + 1));
    for (int i = 0; i < SLOTS; i++) {
        sGfx[i] = oamAllocateGfx(&oamMain, SpriteSize_16x16, SpriteColorFormat_256Color);
        sSlotSkill[i] = 0xFFFF;
        sSlotSpent[i] = 0xFFFFFFFF;
    }
}

// the time left, small, along the icon's foot: "42" (seconds), from 100 s "12m"
enum { BCOL_EDGE = 32, BCOL_INK, BCOL_COUNT };      // its two colours, after the 16 bright + 16 dim
static u32 TimeLabel(u32 left)                      // seconds 1..99, or 0x100 | minutes
{
    u32 s = (left + 59) / 60, m = (s + 59) / 60;
    return s < 100 ? s : 0x100 | (m > 99 ? 99 : m);
}

static void Stamp(u8 *rm, int gx, const u8 *g, int w, bool edge)
{
    const int gy = 10;
    for (int y = 0; y < 5; y++)
        for (int x = 0; x < w; x++) {
            if (!((g[y] >> (w - 1 - x)) & 1))
                continue;
            for (int dy = edge ? -1 : 0; dy <= (edge ? 1 : 0); dy++)
                for (int dx = edge ? -1 : 0; dx <= (edge ? 1 : 0); dx++) {
                    int X = gx + x + dx, Y = gy + y + dy;
                    if (X >= 0 && X < SIZE && Y < SIZE)
                        rm[Y * SIZE + X] = edge ? BCOL_EDGE : BCOL_INK;
                }
        }
}

static void DrawTime(u8 *rm, u32 label)
{
    static const u8 kDigit[10][5] = {
        { 7, 5, 5, 5, 7 }, { 2, 6, 2, 2, 7 }, { 7, 1, 7, 4, 7 }, { 7, 1, 7, 1, 7 }, { 5, 5, 7, 1, 1 },
        { 7, 4, 7, 1, 7 }, { 7, 4, 7, 5, 7 }, { 7, 1, 1, 1, 1 }, { 7, 5, 7, 5, 7 }, { 7, 5, 7, 1, 7 },
    };
    static const u8 kM[5] = { 0, 26, 21, 21, 21 };
    int n = label & 0xFF, w = (n > 9 ? 7 : 3) + (label & 0x100 ? 6 : 0);
    for (int pass = 0; pass < 2; pass++) {
        int x = (SIZE - w + 1) / 2;
        if (n > 9) {
            Stamp(rm, x, kDigit[n / 10], 3, pass == 0);
            x += 4;
        }
        Stamp(rm, x, kDigit[n % 10], 3, pass == 0);
        if (label & 0x100)
            Stamp(rm, x + 4, kM, 5, pass == 0);
    }
}

static void LoadPalette(int slot)
{
    u16 pal[BCOL_COUNT];
    pal[BCOL_EDGE] = RGB15(2, 2, 4);
    pal[BCOL_INK] = RGB15(31, 30, 24);              // (as the key icons': hud.c)
    const u16 *src = sItemPal[slot];
    for (int i = 0; i < 16; i++) {
        u16 c = src[i];
        int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
        pal[i] = c;
        pal[16 + i] = RGB15(r * 2 / 5, g * 2 / 5, b * 2 / 5 + 1);   // spent part: dim, slightly cool
    }
    Gfx_WriteSpriteExtPalette(1 + slot, pal, BCOL_COUNT, 0);
}

// 16x16 8bpp sprite = four 8x8 tiles (64 bytes each), row-major tiles.
static void Upload(int slot, u32 left, u32 total)
{
    static u8 rm[SIZE * SIZE];
    u32 spent256 = (total - left) * 256 / total, label = TimeLabel(left);
    // The pixels depend only on (skill, sweep, time): a long buff's sweep moves every ~half second, so most 4-frame refreshes
    // re-made and re-sent the same 256 bytes (perf).
    if (sSlotSpent[slot] == (label << 16 | spent256))
        return;
    sSlotSpent[slot] = label << 16 | spent256;
    const u8 *src = sItemPx[slot];
    for (int y = 0; y < SIZE; y++)
        for (int x = 0; x < SIZE; x++) {
            int i = y * SIZE + x;
            u8 v = src[i];
            if (v && gIconAngle[i] < spent256)
                v += 16;
            rm[i] = v;
        }
    DrawTime(rm, label);
    for (int y = 0; y < SIZE; y++)
        for (int x = 0; x < SIZE; x++)
            sPx[((y >> 3) * 2 + (x >> 3)) * 64 + (y & 7) * 8 + (x & 7)] = rm[y * SIZE + x];
    DC_FlushRange(sPx, sizeof sPx);
    dmaCopy(sPx, sGfx[slot], sizeof sPx);
}

// the hero's ailments (ailment.c) come first: their icon in the effects palette, the same sweep
#define AIL_SLOT 0x4000
static bool AilmentSlot(int n, u8 k)
{
    u16 id = ITEM_SLOT | AIL_SLOT | k;
    if (sSlotSkill[n] != id) {
        const u8 *px = Ailment_IconPx(k);
        if (!px)
            return false;
        for (int i = 0; i < 16; i++)
            sItemPal[n][i] = i ? SPRITE_PALETTE[16 * SPRITE_PAL_FX + i] : 0;
        for (int y = 0; y < SIZE; y++)          // 4bpp tiles -> the 8bpp row-major icon the sweep reads
            for (int x = 0; x < SIZE; x++) {
                u8 b = px[((y >> 3) * 2 + (x >> 3)) * 32 + (y & 7) * 4 + (x & 7) / 2];
                sItemPx[n][y * SIZE + x] = x & 1 ? b >> 4 : b & 15;
            }
        sSlotSkill[n] = id;
        sSlotSpent[n] = 0xFFFFFFFF;
        LoadPalette(n);
    }
    return true;
}

// the loot lines share the rows the icons drop to in a boss fight: they end left of this
int BuffBar_Left(void)
{
    int n = sShown + Affliction_Shown();
    return !n || BossFight_Current() < 0 ? 256 : 256 - 4 - n * (SIZE + 2);
}

void BuffBar_Draw(void)
{
    sTick++;
    int n = 0;
    for (u8 k = 0; k < AIL_COUNT && n < SLOTS; k++) {
        u16 total, left = Ailment_Ticks(k, &total);
        if (!left || !total || !AilmentSlot(n, k))
            continue;
        if ((sTick & 3) == 0 || sTick == 1)
            Upload(n, left, total);
        bool blink = left < 2 * 60 && (sTick & 8);
        oamSet(&oamMain, OAM_BUFF_FIRST + n, BuffX(n), BuffBar_Y(), 0, 1 + n,
               SpriteSize_16x16, SpriteColorFormat_256Color, sGfx[n], -1, false, blink, false, false, false);
        n++;
    }
    for (u8 i = 0; i < Skill_Count() && n < SLOTS; i++) {
        u32 left, total;
        if (!Skill_BuffTimer(i, &left, &total))
            continue;
        u16 id = Skill_IdAt(i);             // (a borrowed technique: its own icon)
        if (sSlotSkill[n] != id) {
            sSlotSkill[n] = id;
            sSlotSpent[n] = 0xFFFFFFFF;          // new skill in this slot: its pixels go out
            const u8 *ic = Asset_SkillMini(id);  // read once, kept here while the buff runs
            memcpy(sItemPal[n], ic, 32);
            Asset_Unnibble(sItemPx[n], ic + 32, SIZE * SIZE);
            LoadPalette(n);
        }
        if ((sTick & 3) == 0 || sTick == 1)
            Upload(n, left, total);
        bool blink = left < 3 * 60 && (sTick & 8);
        oamSet(&oamMain, OAM_BUFF_FIRST + n, BuffX(n), BuffBar_Y(), 0, 1 + n,
               SpriteSize_16x16, SpriteColorFormat_256Color, sGfx[n], -1, false, blink, false, false, false);
        n++;
    }
    for (int b = 0; b < LIFE_BUFFS && n < SLOTS; b++) {
        const LifeBuff *lb = &gLifeBuff[b];
        if (!lb->ticks || !lb->total)
            continue;
        u16 id = ITEM_SLOT | lb->item;
        if (sSlotSkill[n] != id) {
            const u8 *ic = Asset_Icon(gItems[lb->item].icon);
            if (!ic)
                continue;
            memcpy(sItemPal[n], ic, 32);
            sItemPal[n][0] = 0;
            memcpy(sItemPx[n], ic + 32, SIZE * SIZE);
            sSlotSkill[n] = id;
            sSlotSpent[n] = 0xFFFFFFFF;
            LoadPalette(n);
        }
        if ((sTick & 3) == 0 || sTick == 1)
            Upload(n, lb->ticks, lb->total);
        bool blink = lb->ticks < 3 * 60 && (sTick & 8);
        oamSet(&oamMain, OAM_BUFF_FIRST + n, BuffX(n), BuffBar_Y(), 0, 1 + n,
               SpriteSize_16x16, SpriteColorFormat_256Color, sGfx[n], -1, false, blink, false, false, false);
        n++;
    }
    for (int w = 0; w < WARD_SLOTS && n < SLOTS; w++) {     // (boss prep) the running wards, as the food
        u16 item;
        u32 left, total;
        if (!Ward_Slot(w, &item, &left, &total) || !total)
            continue;
        u16 id = ITEM_SLOT | item;
        if (sSlotSkill[n] != id) {
            const u8 *ic = Asset_Icon(gItems[item].icon);
            if (!ic)
                continue;
            memcpy(sItemPal[n], ic, 32);
            sItemPal[n][0] = 0;
            memcpy(sItemPx[n], ic + 32, SIZE * SIZE);
            sSlotSkill[n] = id;
            sSlotSpent[n] = 0xFFFFFFFF;
            LoadPalette(n);
        }
        if ((sTick & 3) == 0 || sTick == 1)
            Upload(n, left, total);
        bool blink = left < 3 * 60 && (sTick & 8);
        oamSet(&oamMain, OAM_BUFF_FIRST + n, BuffX(n), BuffBar_Y(), 0, 1 + n,
               SpriteSize_16x16, SpriteColorFormat_256Color, sGfx[n], -1, false, blink, false, false, false);
        n++;
    }
    sShown = (u8)n;
    for (; n < SLOTS; n++) {
        sSlotSkill[n] = 0xFFFF;
        sSlotSpent[n] = 0xFFFFFFFF;
        Gfx_Hide(OAM_BUFF_FIRST + n);
    }
}
