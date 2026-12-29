// Debug page (MapleStory DS keeps DumpVramAllocator / DumpObjectManager / DumpMemoryEx for
// the same reason). Hold SELECT (~3/4 s) or press L + R + SELECT to open or close it. Live numbers for budgeting art:
// heap, streamed sprite VRAM, the palette pool, loaded species and what is on the map.
#include <malloc.h>
#include <stdio.h>

#include "sfx.h"
#include "testmode.h"
#include "worldboss.h"
#include "bossfight.h"
#include "autohunt.h"
#include "debug.h"
#include "gfx.h"
#include "level.h"
#include "mob.h"
#include "game.h"
#include "npc.h"
#include "prof.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

static bool sOpen;
static u16 sTick;
static u32 sPeakStream;

static void Row(int y, const char *label, const char *value, u8 col)
{
    Text_FillRect(8, y, 240, 12, TC_CLEAR);
    Text_Draw(12, y, label, TC_MUTED);
    Text_DrawRight(244, y, value, col);
}

static void Draw(void)
{
#ifdef DEBUG_PROF
    Prof_DrawPage(42);                  // profiler builds: the frame profile takes the page (prof.c)
    return;
#endif
    char b[64];
    int y = 44;
    struct mallinfo mi = mallinfo();
    u32 heapTotal = (u32)(getHeapLimit() - getHeapStart());
    u32 used = (u32)mi.uordblks, arena = (u32)mi.arena;
    u32 freeKb = ((u32)(getHeapLimit() - getHeapEnd()) + (arena - used)) / 1024;   // never grown + holes
    snprintf(b, sizeof b, "%lu KB used, %lu KB free", (unsigned long)(used / 1024), (unsigned long)freeKb);
    Row(y, "Heap", b, freeKb < 512 ? TC_RED : TC_WHITE); y += 13;
    snprintf(b, sizeof b, "arena %lu KB of %lu KB", (unsigned long)(arena / 1024), (unsigned long)(heapTotal / 1024));
    Row(y, "", b, TC_MUTED); y += 13;
#ifdef DEBUG_UIPERF
    extern u32 gPerfHeapMax, gPerfArenaPeak;
    snprintf(b, sizeof b, "peak %lu KB, arena peak %lu KB", (unsigned long)(gPerfHeapMax / 1024),
             (unsigned long)(gPerfArenaPeak / 1024));
    Row(y, "", b, TC_MUTED); y += 13;
    extern const char *Save_LoadDetail(void);
    Row(y, "Save", Save_LoadDetail(), TC_MUTED); y += 13;
#endif

    u32 vram;
    u32 cells = Gfx_StreamCells(&vram);
    snprintf(b, sizeof b, "%lu cells, %lu KB", (unsigned long)cells, (unsigned long)(vram / 1024));
    Row(y, "Streamed sprites", b, TC_WHITE); y += 13;
    if (gStreamBytes > sPeakStream)
        sPeakStream = gStreamBytes;
    snprintf(b, sizeof b, "%lu B now, peak %lu B", (unsigned long)gStreamBytes, (unsigned long)sPeakStream);
    Row(y, "Uploads / vblank", b, sPeakStream > 48 * 1024 ? TC_RED : TC_WHITE); y += 13;

    snprintf(b, sizeof b, "%u of %u free", Pal_FreeCount(), PAL_POOL_COUNT);
    Row(y, "Sprite palettes", b, Pal_FreeCount() == 0 ? TC_RED : TC_WHITE); y += 13;

    int species = 0;
    u32 artRam = 0;
    for (int s = 0; s < MOB_SPECIES_COUNT; s++) {
        const MobGfx *g = Gfx_Mob((MobId)s);   // (bughunt: was (u8): species 256+ counted twice / never)
        if (g) {
            species++;
            artRam += g->bytes;         // (the MOB2 file, tile-sparse)
        }
    }
    snprintf(b, sizeof b, "%d/%d, art %lu, cry %lu KB", species, MOB_SLOTS, (unsigned long)(artRam / 1024),
             (unsigned long)(Sfx_MobRamBytes() / 1024));   // + the mob cries in RAM
    Row(y, "Species loaded", b, species >= MOB_SLOTS ? TC_RED : TC_WHITE); y += 13;

    int alive = 0;
    for (u32 i = 0; i < gMobCount; i++)
        alive += gMobs[i].state < MS_DIE;
    snprintf(b, sizeof b, "%d of %u, NPC %d, cry %lu/%lu #%d", alive, gMobCount, Npc_Count(),
             (unsigned long)gSfxMobHits, (unsigned long)gSfxMobDies,
             gSfxMobLast == 0xFFFF ? -1 : (int)gSfxMobLast);   // hit / death cries, the last sample
    Row(y, "Monsters", b, TC_WHITE); y += 13;

    snprintf(b, sizeof b, "%s", gLevel.info ? gLevel.info->name : "-");
    Row(y, "Map", b, TC_WHITE); y += 13;
    Boss_DebugText(b, sizeof b);                // (beta B61) the arena boss's counters
    Row(y, "Boss", b, TC_GOLD); y += 13;
    snprintf(b, sizeof b, "%s, %u changes", gMapCause, gMapChanges);
    Row(y, "Last map change", b, TC_GOLD); y += 13;
    AutoHunt_DebugText(b, sizeof b);            // (beta B72) auto-hunt's mode / target / edge
    Row(y, "Auto", b, TC_GREEN); y += 13;
    if (gTest.on) {                              // a melonDS test run's <rom>.test (testmode.h)
        snprintf(b, sizeof b, "dungeon auto %d, boss kills %u, god %d", gTest.dungeonAuto, gTest.bossKills, gTest.god);
        Row(y, "Test", b, TC_RED); y += 13;
        Row(y, "World boss", WorldBoss_DebugText(), TC_RED); y += 13;   // worldboss.c
    }
}

static void Open(void)
{
    sOpen = true;
    Ui_PagePanel();
    Draw();
}

static void Close(void) { sOpen = false; }

static void Update(const UiTouch *t)
{
    (void)t;
    if ((++sTick & 15) == 0)            // 4 refreshes a second
        Draw();
}

const UiPageDef gPageDebug = { Open, Update, Close };

void Debug_Tick(u16 down, u16 held)
{
    if (!(down & KEY_SELECT) || (held & (KEY_L | KEY_R)) != (KEY_L | KEY_R) || (!sOpen && BossFight_Casting()))
        return;
    if (sOpen) {
        Ui_PopPage();
        return;
    }
    if (Ui_IsPushed())
        Ui_PopPage();                   // over anything: close what is on top first
    Ui_PushPage(&gPageDebug);
}

bool Debug_Open(void) { return sOpen; }
