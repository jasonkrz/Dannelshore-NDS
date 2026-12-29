// Field signposts (sign.h). The board's art is source/gen/signpost.h, mirrored when its top plank points left.
#include "sign.h"
#include <string.h>
#include "gen/assets.h"
#include "gen/tables.h"
#include "gen/signpost.h"
#include "gfx.h"
#include "level.h"
#include "npc.h"
#include "player.h"
#include "scene.h"

_Static_assert(OAM_SIGN == OAM_MARK_EXTRA + 5, "worlddrop.c WD_MAX 5 leaves the last town mark slot to the sign");

#define SIGN_S 64
static u16 *sGfx;
static u8 sPal = 0xFF;
static const SignDef *sSign;            // this field's, drawn into sGfx
static const LevelInfo *sFor;           // the map it was looked up for
static s32 sFeetY;
static u8 sBuf[SIGN_S * SIGN_S / 2];

static int PxAt(int x, int y)           // the tile buffer's pixel offset; the nibble is (x & 1)
{
    return ((y >> 3) * (SIGN_S / 8) + (x >> 3)) * 32 + ((y & 7) * 8 + (x & 7)) / 2;
}

static u8 PxGet(const u8 *b, int x, int y)
{
    u8 v = b[PxAt(x, y)];
    return (x & 1) ? v >> 4 : v & 15;
}

static void PxSet(int x, int y, u8 c)
{
    if (x < 0 || y < 0 || x >= SIGN_S || y >= SIGN_S)
        return;
    int i = PxAt(x, y);
    sBuf[i] = (x & 1) ? (u8)((sBuf[i] & 0x0F) | (c << 4)) : (u8)((sBuf[i] & 0xF0) | c);
}

// the post with its
// pointed planks (the art's top one points right)
static void Render(const SignDef *sg)
{
    if (sg->left) {
        memset(sBuf, 0, sizeof sBuf);
        for (int y = 0; y < SIGN_S; y++)
            for (int x = 0; x < SIGN_S; x++)
                PxSet(SIGN_S - 1 - x, y, PxGet(kSignpostTiles, x, y));
    } else {
        memcpy(sBuf, kSignpostTiles, sizeof sBuf);
    }
    DC_FlushRange(sBuf, sizeof sBuf);
    dmaCopy(sBuf, sGfx, sizeof sBuf);
}

static s32 FeetAt(s32 x)                // the top of the bottom-most solid run in that column (pack_assets.py feet())
{
    s32 r = gLevel.h - 1;
    while (r > 0 && Level_CollAt(x, (r - 1) * 8 + 4) == COLL_SOLID)
        r--;
    return r * 8;
}

void Sign_Free(void)
{
    if (sPal != 0xFF)
        Pal_Free(sPal);
    sPal = 0xFF;
    sFor = NULL;
    sSign = NULL;
    Gfx_Hide(OAM_SIGN);
}

#define SIGN_REACH 20

bool Sign_Near(void)
{
    return sSign && sFor == gLevel.info && Npc_Near() < 0 && gPlayer.body.grounded &&
           abs_s32(FX_INT(gPlayer.body.x) - sSign->x) <= SIGN_REACH && abs_s32(FX_INT(gPlayer.body.y) - sFeetY) <= 16;
}

bool Sign_Read(void)
{
    return Sign_Near() && Npc_SayObject("Signpost", sSign->text);
}

// the talk cue over the post while the hero stands at it (the NPCs' own sprite: none of them is in reach)
static void DrawCue(void)
{
    static u8 tick;
    tick++;
    if (!Sign_Near() || Npc_Talking())
        return;
    s32 sx, sy, bob = ((tick >> 3) & 3) == 3 ? 1 : ((tick >> 3) & 3) == 1 ? -1 : 0;
    if (Gfx_ToScreen(sSign->x - 8, sFeetY - SIGNPOST_FEET - 12 + bob, 16, 16, &sx, &sy))
        oamSet(&oamMain, OAM_NPC_CUE, sx, sy, 0, SPRITE_PAL_UI, SpriteSize_16x16, SpriteColorFormat_16Color,
               Npc_CueGfx(), -1, false, false, false, false, false);
}

void Sign_Draw(void)
{
    if (sFor != gLevel.info) {          // a new map: its sign, if it has one
        Sign_Free();
        sFor = gLevel.info;
        for (int i = 0; gLevel.info && !gLevel.info->town && i < SIGN_COUNT; i++)   // (OAM_SIGN: towns' mark)
            if (gSigns[i].zone == gLevel.info->zone) {
                if ((sPal = Pal_Alloc()) == 0xFF)
                    break;              // no palette to spare: no sign
                Pal_Write(sPal, kSignpostPal);
                if (!sGfx)
                    sGfx = oamAllocateGfx(&oamMain, SpriteSize_64x64, SpriteColorFormat_16Color);
                sSign = &gSigns[i];
                sFeetY = FeetAt(sSign->x);
                Render(sSign);
                break;
            }
    }
    s32 sx, sy;
    if (!sSign || Scene_Active() ||
        !Gfx_ToScreen(sSign->x - SIGN_S / 2, sFeetY - SIGNPOST_FEET + 1, SIGN_S, SIGN_S, &sx, &sy)) {
        Gfx_Hide(OAM_SIGN);
        return;
    }
    // world priority: priority 3 went under the field art (BG1 paints whole scenes at priority 2)
    oamSet(&oamMain, OAM_SIGN, sx, sy, SPRITE_PRIO_WORLD, sPal, SpriteSize_64x64, SpriteColorFormat_16Color, sGfx, -1, false, false,
           false, false, false);
    DrawCue();
}
