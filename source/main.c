// Dannelshore: A Cresthill Story (was "Oak Story") -- milestone 1 engine slice.
//
// Frame order: vblank -> VRAM/OAM commits (OAM, player frame, HUD, scroll)
// -> input -> simulate -> stage draw state for the next vblank. All VRAM
// writes happen right after vblank so nothing tears.
#include <stdio.h>
#include <time.h>
#include <nds.h>

#include "tower.h"
#include "legacy.h"
#include "demo.h"
#include "watchdog.h"
#include "sfx.h"
#include "asset.h"
#include "autohunt.h"
#include "dmgnum.h"
#include "fx.h"
#include "game.h"
#include "film.h"
#include "ui_ending.h"
#include "festival.h"
#include "dungeon.h"
#include "mount.h"
#include "folk.h"
#include "hostile.h"
#include "dps.h"
#include "mail.h"
#include "heirloom.h"
#include "bossfight.h"
#include "gfx.h"
#include "hud.h"
#include "level.h"
#include "mob.h"
#include "npc.h"
#include "vision.h"
#include "portal.h"
#include "sign.h"
#include "buffbar.h"
#include "boon.h"
#include "spellfx.h"
#include "ailment.h"
#include "player.h"
#include "subgfx.h"
#include "save.h"
#include "skill.h"
#include "ui_common.h"
#include "updater.h"
#include "worlddrop.h"
#include "croftdecor.h"
#include "areatitle.h"
#include "text.h"
#include "guide.h"
#include "title.h"
#include "charsel.h"
#include "scene.h"
#include "favor.h"
#include "daylight.h"
#include "ui_sub.h"
#include "world.h"
#include "life.h"
#include "lootfeed.h"
#include "minigame.h"
#include "mysterybox.h"
#include "nametag.h"
#include "farm.h"
#include "quest.h"
#include "follower.h"
#include "node.h"
#include "quick.h"
#include "heat.h"
#include "death.h"
#include "market.h"
#include "shop.h"
#include "event.h"
#include "enchfx.h"
#include "offline.h"
#include "onramp.h"
#include "pet.h"
#include "companion.h"
#include "feel.h"
#include "hfx.h"
#include "mobbar.h"
#include "debug.h"
#include "gadget.h"
#include "prof.h"
#include "lootroom.h"
#include "aura.h"
#include "croft.h"
#include "gen/assets.h"
#include "music.h"
#include "patch.h"
#include "report.h"
#include "update.h"
#include "lid.h"
#include "log.h"
#include "romdelta.h"
#include "titles.h"
#include "catchup.h"

// Up at a gathering spot or farm plot with an NPC also in talk range: the nearer one takes it (the spot you stand on
// beats the NPC 40 px away; the NPC you stand at beats a spot behind you)
static bool NodeNearer(void)
{
    int n = Node_Near();
    if (n < 0)
        return false;
    int t = Npc_NearDx();
    return t < 0 || abs((int)gNodeSpots[n].x - (int)FX_INT(gPlayer.body.x)) < t;
}

#define MANUAL_KEYS (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN | KEY_A | KEY_B | KEY_X | KEY_Y | KEY_R)
#define UP_LATE_TICKS 10                // Up pressed in the air counts this long, as the hero lands

static void PlaceCamera(s32 px, s32 py)
{
    gCamera.x = clamp_s32(px - SCREEN_WIDTH / 2, 0, gLevel.pixelW - SCREEN_WIDTH);
    gCamera.y = clamp_s32(py - 36 - SCREEN_HEIGHT / 2, 0, gLevel.pixelH - SCREEN_HEIGHT);
}

static s32 sArriveFrom = -1;            // level we walked in from (portal), -1 = map default spawn

static bool sDungeonAsked;              // the entry window chose a difficulty: walk in

void Game_EnterDungeon(u32 levelId)
{
    sDungeonAsked = true;
    Game_EnterPortal(levelId);
    sDungeonAsked = false;
}

void Game_EnterPortal(u32 levelId)
{
    if (!Croft_CanEnter(levelId)) {                 // the Croft's grounds: the deed first (croft.c)
        Ui_Toast("Fenced off: no deed", TC_MUTED);
        return;
    }
    // a dungeon's door: the entry window (ui_dungeon.c) picks Normal or Hard first
    if (!sDungeonAsked && levelId < LEVEL_COUNT && gLevels[levelId].dungeon < DUNGEON_COUNT && gLevel.info &&
        gLevel.info->dungeon != gLevels[levelId].dungeon && Dungeon_HasHard(gLevels[levelId].dungeon)) {
        if (!UiDungeon_Up())
            UiDungeon_Ask(gLevels[levelId].dungeon, levelId);
        return;
    }
    sArriveFrom = gLevel.info - gLevels;
    gMapCause = "portal";
    Game_ChangeMap(levelId);
    Portal_Used();                      // the way back waits a moment
}

// the Endless Barrow out of lives: the hero wakes on its entrance map, at the barrow's door (not the map's
// own start point), the way it would have walked out
void Game_ChangeMapFrom(u32 levelId, u32 fromLevel)
{
    sArriveFrom = (s32)fromLevel;
    Game_ChangeMap(levelId);
}

const char *gMapCause = "start";
u16 gMapChanges;

void Game_ChangeMap(u32 levelId)
{
    Log("map %u -> %u (%s), heap free %lu KB", gLevel.info ? (unsigned)(gLevel.info - gLevels) : 0u, (unsigned)levelId,
        levelId < LEVEL_COUNT ? gLevels[levelId].name : "?", (unsigned long)Log_HeapFreeKb());
    gMapChanges++;
    const LevelInfo *from = gLevel.info;
    PROF_LOAD(PLOAD_START);                 // DEBUG_PROF: how long each step of a map change takes
    Sfx_Play(SND_PORTAL);                   // through a portal / any map change
    Npc_UnloadAll();                        // its palettes go back to the pool first
    Node_FreePals();                        // and the spots', the gadgets' and the red portal's: the new
    Gadget_FreePal();                       // map's species and bosses load before those are asked for again
    Portal_FreePal();
    Sign_Free();                            // the field signpost's palette
    Companion_OnMapChange();                // the pet's species goes first: it loads last, after the map's
    Sfx_SkillFree();                        // the skill sounds cast here leave RAM
    Music_OnMap(levelId);                   // the map's track (music.c crossfades to it); first: a song it
                                            // won't play gives its ~260 KB back before the map loads
    Level_Load(levelId);                    // terrain + this map's mob species only (marks its own steps)
    Tower_OnMapChange();                    // the chase's flags, before its people and monsters
    Boss_Preload();                         // its bosses next, while slots and palettes are free (beta B61)
    Gadget_OnMapChange();                   // doors close their gaps before the nav graph is built
    Dungeon_OnMapChange(from, gLevel.info); // dungeon floors: depth, floor toast
    AutoHunt_OnMapChange();                 // nav graph for this map
    PROF_LOAD(PLOAD_NAV);
    Npc_LoadMap(levelId);
    Node_OnMapChange();
    PROF_LOAD(PLOAD_NPC);
    s32 px = gLevel.hdr->playerX, py = gLevel.hdr->playerY;
    if (sArriveFrom >= 0)
        Portal_ArrivalFrom(levelId, (u32)sArriveFrom, &px, &py);
    sArriveFrom = -1;
    // a
    // floor's only way back is its exit door, and the hero arrived on it (from the entrance zone: the door you came
    // through; from the floor above: the floor's start, beside it), so a second Up left the dungeon. On a dungeon
    // floor the hero steps in off any door.
    if (gLevel.info && gLevel.info->dungeon != 0xFF)
        Portal_StepOff(&px, &py);
    Body *b = &gPlayer.body;
    b->x = FX_FROM(px);
    b->y = FX_FROM(py);
    b->vx = b->vy = 0;
    b->dropRowY = -1;
    b->rampDy = 0;
    gPlayer.state = PS_AIR;
    Mobs_Spawn();
    Hostile_OnMapChange();                  // a town out for you: its guards (before the strollers)
    Dps_OnMapChange();                      // Oakhaven Green: the training dummy
    MobBar_Clear();
    Pet_OnMapChange();                      // the Hunter's pet takes a mob slot
    Follower_OnMapChange();                 // a quest's follower arrives with you
    Mount_OnMapChange();                    // so does the mount you ride
    Folk_OnMapChange();                     // towns: people strolling about (after the mount: palettes)
    PROF_LOAD(PLOAD_MOBS);
    LootRoom_OnMapChange();                 // dungeon treasure rooms: the chest
    Boss_OnMapChange();                     // boss arenas count toward their boss per visit
    Skill_OnMapChange();
    Fx_Clear();
    WorldDrop_Clear();
    Hud_OnMapChange();
    AreaTitle_Show((int)levelId);           // the map's name across the top screen, then it fades
    World_OnArrive(levelId);                // world map fog + main story progress
    PlaceCamera(px, py);
    Hfx_MosaicIn();                         // the new map resolves out of big blocks
    Hfx_Haze(gLevel.info->theme == THEME_BADLANDS);   // heat shimmer on the far backdrop
    // Well over your level (a Lv 1 hero walked from Gullhaven into Lv 7-10 Frostwater
    // Beach and died in seconds): say so on arrival, last so no other toast covers it.
    const LevelInfo *in = gLevel.info;
    if (!in->town && in->mobLvMin && in->mobLvMin >= gPlayer.level + 4) {   // (areatitle.c flashes the range: same rule)
        char b[48];
        snprintf(b, sizeof b, "Danger: Lv %u-%u monsters here!", in->mobLvMin, in->mobLvMax);
        Ui_ToastFor(b, TC_RED, 300);
    }
    Save_RequestSoon();
    PROF_LOAD(PLOAD_REST);
}

#ifdef DEBUG_VBL
// test builds (./build.sh EXTRA_CFLAGS=-DDEBUG_VBL): the vblank work measured in scanlines past its start (192; vblank is
// 71 lines), the worst of each 5 s, and the bytes streamed; with the number of sprites shown and the dearest scanline
static u16 sVbl[4];
static u32 sVblBytes;
static void Vbl(int k)
{
    int v = REG_VCOUNT;
    u16 n = (u16)(v >= 192 ? v - 192 : v + 71);
    if (n > sVbl[k])
        sVbl[k] = n;
}
static void VblReport(void)
{
    static const u8 kW[3][4] = { { 8, 16, 32, 64 }, { 16, 32, 32, 64 }, { 8, 8, 16, 32 } };
    static const u8 kH[3][4] = { { 8, 16, 32, 64 }, { 8, 8, 16, 32 }, { 16, 32, 32, 64 } };
    static u16 cost[192];
    static u32 sWorst, sShown;
    u32 shown = 0;
    if (gStreamBytes > sVblBytes)
        sVblBytes = gStreamBytes;
    for (int i = 0; i < 192; i++)
        cost[i] = 0;
    for (int i = 0; i < 128; i++) {
        const SpriteEntry *e = &oamMain.oamMemory[i];
        if (!e->isRotateScale && e->isHidden)
            continue;
        shown++;
        int w = kW[e->shape][e->size], h = kH[e->shape][e->size];
        bool aff = e->isRotateScale, dbl = aff && e->isSizeDouble;
        if (dbl)
            w *= 2, h *= 2;
        for (int y = 0; y < h; y++) {
            int l = (e->y + y) & 255;
            if (l < 192)
                cost[l] += aff ? 10 + 2 * w : w;
        }
    }
    for (int i = 0; i < 192; i++)
        if (cost[i] > sWorst)
            sWorst = cost[i];
    if (shown > sShown)
        sShown = shown;
    static u16 sN;
    if (++sN < 300)
        return;
    sN = 0;
    Log("vbl: lines oam %u, stream %u, hud %u, all %u; %lu bytes; %lu sprites, line cost %lu", sVbl[0], sVbl[1], sVbl[2],
        sVbl[3], (unsigned long)sVblBytes, (unsigned long)sShown, (unsigned long)sWorst);
    sVbl[0] = sVbl[1] = sVbl[2] = sVbl[3] = 0;
    sVblBytes = sWorst = sShown = 0;
}
#else
#define Vbl(k) ((void)0)
#define VblReport() ((void)0)
#endif

// after character select: the hero's map, mail, offline progress, the HUD (once). Boot runs it, and so
// does the way back from the camp (Game_ToCamp).
static void EnterWorld(bool fresh, u32 first, bool once)
{
    Log("hero %s: %s Lv %u, map %u, heap free %lu KB, largest block %lu KB", fresh ? "created" : "loaded", gPlayer.name,
        (unsigned)gPlayer.level, (unsigned)Save_LoadedMapIndex(), (unsigned long)Log_HeapFreeKb(),
        (unsigned long)Log_HeapLargestKb());
    if (fresh && CharSel_Origin() >= 0) {    // an origin hero (charsel.c kOrigins): its opening quests
        Quest_SetFlag(CharSel_Origin() == CLASS_MOB ? QFLAG_ORIGIN_MOB : QFLAG_ORIGIN_HOMESTEADER);
        Quest_SetFlag(QFLAG_TUTORIAL_DONE);         // (no Emberfoot tutorial: the briefings still come)
        Quest_SetFlag(QFLAG_CLASSES_EXPLAINED);     // (it has its trade: trainers treat it as having seen Brann)
    }
    Mail_OnLoad();                  // the Maple Post's welcome letter, once per save
    if (fresh && Heirloom_StarterCopies())         // the account's heirlooms, in a new hero's bag
        Ui_Toast("Heirlooms in your bag", TC_GOLD);
    u32 home = gClasses[gPlayer.classId].startLevel;
    if (Save_LastStatus() == SAVE_OK && Save_LoadedMapIndex() != first && Save_LoadedMapIndex() < LEVEL_COUNT)
        Game_ChangeMap(Save_LoadedMapIndex());
    else if (fresh && home != first && home < LEVEL_COUNT)
        Game_ChangeMap(home);       // a new hero starts in their class's starting town
    else
        World_OnArrive(first);
    Music_OnMap(gLevel.info ? (u32)(gLevel.info - gLevels) : first);   // the first map's track (music.c)
    if (fresh)
        Save_RequestSoon();         // the slot exists from the first second
    Pet_OnMapChange();
    Follower_OnMapChange();
    Mount_OnMapChange();
    Folk_OnMapChange();
    Boss_OnMapChange();                     // boss arenas count toward their boss per visit
    if (once) {                     // (one-time sprite / buffer set-up: not again after the camp)
        Hud_Init();
        WorldDrop_Init();
        CroftDecor_Init();
        AreaTitle_Init();
        DmgNum_Init();
        MobBar_Init();
        Skill_BarsInit();
    }

    PlaceCamera(FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y));
    // offline progress: time away -> auto-hunt kills on this map + Free Market sales
    bool away = Save_LastStatus() == SAVE_OK && Offline_Run(Save_OfflineSeconds(), gAutoHunt.enabled, false);
    Ui_GoHome();                    // header shows the (possibly loaded) map + meso
    if (away) {
        Offline_ShowReport();
        Save_RequestSoon();
    }

}

// back to the camp (the character select) without a restart: a Hardcore hero's fall, or Camp on the Save
// page. The hero is saved, the world goes back to how boot left it before the first select (the start zone, the
// new-game state: save.c Save_KeepPristine), the select runs, and the chosen hero comes in as at boot.
static bool sToCamp;
void Game_ToCamp(void) { sToCamp = true; }

static void ToCamp(void)
{
    const u32 first = gClasses[CLASS_BEGINNER].startLevel;
    if (!Death_Active())
        Save_Write();
    for (int b = 0; b >= -16; b -= 2) {             // both screens down
        swiWaitForVBlank();
        setBrightness(3, b);
    }
    u8 tr = gUiTrStyle;                             // home at once: the select's loop never runs a page turn's
    gUiTrStyle = UI_TR_OFF;                         // build (Ui_Update), so the cover would hold the bottom screen dark
    Ui_GoHome();
    gUiTrStyle = tr;
    Quick_CraftStop();
    if (Npc_Talking())
        Npc_EndTalk();
    UiSure_Clear();
    Life_ClearBuffs();                              // a dish's buff and boss-prep wards aren't saved: the
    LootFeed_Clear();                               // next hero starts without the last one's (or their loot lines)
    MobBar_Clear();
    Heat_Clear();
    if (gAutoHunt.enabled)
        AutoHunt_Toggle();
    gMapCause = "camp";
    Game_ChangeMap(first);
    Player_Init(gLevel.hdr->playerX, gLevel.hdr->playerY);
    Save_ApplyPristine();
    Player_Init(gLevel.hdr->playerX, gLevel.hdr->playerY);
    Fx_Clear();
    WorldDrop_Clear();
    oamClear(&oamMain, 0, 128);
    oamUpdate(&oamMain);
    oamClear(&oamSub, 0, 128);                      // (the header's chips: home draws them again after)
    oamUpdate(&oamSub);
    Log("camp: back to the select, heap free %lu KB, largest block %lu KB", (unsigned long)Log_HeapFreeKb(),
        (unsigned long)Log_HeapLargestKb());
    EnterWorld(CharSel_Run(), first, false);
}

int main(int argc, char **argv)
{
    defaultExceptionHandler();      // a crash shows the registers instead of a frozen screen
    Watchdog_Init();                // a hang (no frames for WATCHDOG_SECS) shows the freeze screen (watchdog.h)
    Save_Init(argc, argv);          // mounts SD/FAT first
    Patch_Init(argc > 0 && argv ? argv[0] : NULL);   // the SD content patch, if any (patch.h): before any asset
    Log_Init(argc, argv);           // dannelshore/log.txt: the boot line (log.h)
    RomDelta_BootSwap();            // a ROM update built last run takes the ROM's name (romdelta.h): before NitroFS
    Lid_Init();                     // the lid is ours: save + radio off before sleeping (lid.h)
    Updater_Boot();                 // an update put off from inside the game runs here, with all the memory (updater.h)
    if (!Asset_Init())
        Asset_Fail("NitroFS init failed", NULL);
    Sfx_Init();                     // maxmod + nitro:/soundbank.bin (sfx.c)
    Title_Run();                    // intro + title; New Game backs the save up so the game starts fresh
    Log("title done, heap free %lu KB", (unsigned long)Log_HeapFreeKb());
    Gfx_Init();                     // one-time: graphics / UI are NOT re-init on Quit (a second init hangs)
    Hfx_Init();
    Fx_Init();
    BuffBar_Init();
    Ailment_Init();                             // the hero's ailment icons (ailment.c)
    Ui_Init();

    World_Reset();
    Life_Reset();
    Farm_Reset();
    Quest_Reset();
    Favor_Reset();
    Market_Reset();
    Shop_Init();
    const u32 first = gClasses[CLASS_BEGINNER].startLevel;  // new game: the Beginner's start zone
    Npc_Init();
    Companion_OnMapChange();
    Level_Load(first);
    Tower_OnMapChange();
    Gadget_OnMapChange();
    AutoHunt_OnMapChange();
    Npc_LoadMap(first);
    Node_OnMapChange();
    s32 px = gLevel.hdr->playerX, py = gLevel.hdr->playerY;
    Player_Init(px, py);
    Rng_Seed((u32)time(NULL) * 2654435761u ^ 0x9E3779B9);   // the clock seeds the first spawns and offline rolls
    Mobs_Spawn();
    Hostile_OnMapChange();
    Dps_OnMapChange();
    Log("world ready, heap free %lu KB, largest block %lu KB", (unsigned long)Log_HeapFreeKb(), (unsigned long)Log_HeapLargestKb());
    Save_KeepPristine();            // the new-game state, for heroes made after a trip to the camp
    EnterWorld(CharSel_Run(), first, true);   // character select: loads a slot, or creates a hero (class, name, look)

    u32 frame = 0;
    // Character select left both screens black. Fade in from inside the loop, after a few frames have run:
    // the map's scroll, the HUD, the sprites and the bottom screen's text only reach VRAM in the loop's
    // vblank work, so fading in before it showed a second of scrambled tiles over the old select screen.
    s8 fadeIn = -16;
    while (1) {
        Gfx_LineBudget();               // the frame just staged: no scanline past its sprites (gfx.c)
        Update_Tick();                  // Check for updates, when one runs (update.h): its network turn, the SD writes
        Update_WaitVBlank();            // (swiWaitForVBlank; once Wi-Fi has been used, the network runs meanwhile)
        Sfx_Tick();                     // sound repeat gaps count frames (sfx.c)
        Music_Tick();                   // the zone / boss / minigame track and its fades (music.c)
        PROF_FRAME();                   // DEBUG_PROF builds: frame profiler (prof.h); nothing otherwise
        Player_CombatClock();
        oamUpdate(&oamMain);
        Vbl(0);
        Gfx_StreamVblank();             // frames the sprites just pointed at (gfx.c streaming)
        Vbl(1);
        Player_UploadFrame();
        Hud_Update();
        Vbl(2);
        Ui_Vblank();
        bgUpdate();
        Hfx_Vblank();                   // per-scanline warps + mosaic (after the scroll is written)
        Daylight_VBlank();              // a staged day / night grade (daylight.c)
        Vbl(3);
        VblReport();
#ifdef DEBUG_CLOCK
        {                               // test builds: the DS clock starts at 23:59:30 the day before DEBUG_CLOCK (days)
            static time_t sFake = (time_t)DEBUG_CLOCK * 86400 - 30;
            extern time_t *punixTime;
            punixTime = &sFake;
            static u8 sF;
            if (++sF == 60) {
                sF = 0;
                sFake++;
            }
        }
#endif
        if (fadeIn < 0 && frame >= 3) {
            fadeIn = fadeIn + 2 > 0 ? 0 : fadeIn + 2;
            setBrightness(3, fadeIn);
        }
        PROF_MARK(PROF_VBLANK);
        if (sToCamp) {                  // back to the camp: the select, then the chosen hero
            sToCamp = false;
            ToCamp();
            frame = 0;
            fadeIn = -16;
            continue;
        }

        scanKeys();
        Lid_Check(true);
#ifdef DEBUG_WATCHDOG_TEST
        if ((keysHeld() & (KEY_L | KEY_R | KEY_Y)) == (KEY_L | KEY_R | KEY_Y)) {   // (test builds: a hang)
            Watchdog_Step("test: a hang on L+R+Y");
            for (volatile int spin = 1; spin;)
                ;
        }
#endif                // a closed lid: save, radio off, sleep (lid.h)
        u16 held = keysHeld(), down = keysDown(), up = keysUp();
        down = Report_Keys(held, down); // L + R + Start: the bug report's picture, before anything changes it (report.c)
        SubGfx_TapCursor(held);         // the glove where the stylus is (subgfx.c)
        // any button or the stylus (menus, minigames, dialogue too) means someone is playing: auto-hunt is
        // attended again (docs/DROPS.md: unattended auto-hunt finds fewer items). The lid is not input.
        AutoHunt_NoteInput(((held | down) & ~KEY_LID) != 0);
        Feel_Tick();
        if ((down & KEY_SELECT) && (held & (KEY_L | KEY_R)) == (KEY_L | KEY_R)) {
            Debug_Tick(down, held);         // L + R + SELECT: debug page (not the auto-hunt toggle)
            down &= ~KEY_SELECT;
        }
#ifdef MG_TOUR
        if ((down & KEY_START) && (held & (KEY_L | KEY_R)) == (KEY_L | KEY_R)) {
            extern void MgTour_Next(void);
            MgTour_Next();                  // L + R + START: the next minigame of the tour (minigame.c)
            down &= ~KEY_START;
        }
#endif
#ifdef UI_TOUR
        if ((down & KEY_START) && (held & (KEY_L | KEY_R)) == (KEY_L | KEY_R)) {
            UiTour_Next();                  // L + R + START: the next page of the UI tour (ui_sub.c)
            down &= ~KEY_START;
        }
#endif
        // Hitstop: the world holds still for a few frames on impact. Presses made meanwhile
        // are kept for the first frame that runs again.
        static u16 sHeldPress, sHeldUp;
        if (Feel_Frozen()) {
            PROF_MARK(PROF_INPUT);
            sHeldPress |= down;
            sHeldUp |= up;
            gUiNav = 0;                     // menu keys wait for the next running frame too
            Skill_UltContinue();            // the map ultimate's next few kills (skill.c UltChunk)
            Ui_Update(0, held, 0);          // presses go to the frame that runs next
            Camera_Apply();
            Mobs_Draw();
            Tower_Draw();
            if (gLevel.info && gLevel.info->town) {   // its NPCs 5-10 and townsfolk borrow monster sprites
                Npc_Draw();
                Folk_Draw();
            }
            Player_Draw();
            Aura_Draw();
            Death_Draw();
            Fx_Update();
            Fx_Draw();
            WorldDrop_Draw();
            AreaTitle_Update();
            DmgNum_Update();
            DmgNum_Draw();
            MobBar_Draw();
            NameTag_Draw();
            Boon_Draw();                    // Mobs_Draw cleared its sprites: the gods' icons blinked at every hit
            SpellFx_Draw();                 //  and four of a spell's pieces
            Gadget_Draw();
            LootRoom_Draw();
            AutoHunt_Tick();                // frozen frames are still play time (kills / hour, autosave)
            Save_Tick();
            PROF_MARK(PROF_FROZEN);
            frame++;
            continue;
        }
        down |= sHeldPress;
        up |= sHeldUp;
        sHeldPress = sHeldUp = 0;
        Skill_UltContinue();                // (a safety: its hits normally finish in hitstop frames)
        if (frame == 0)                     // stir in the frame timing; the clock seeded it at boot
            Rng_Seed(Rng_Next() ^ REG_VCOUNT ^ (held << 16) ^ 0xA5A5);

        // SELECT: a tap toggles auto-hunt (on release); held ~3/4 s it opens the debug page instead.
        static u8 sSelectHeld;
        if (held & KEY_SELECT) {
            if (sSelectHeld < 255 && ++sSelectHeld == 45)
                Debug_Tick(KEY_SELECT, KEY_L | KEY_R);
        } else {
            if ((up & KEY_SELECT) && sSelectHeld < 45 && !Death_Active())
                AutoHunt_TogglePlayer();
            sSelectHeld = 0;
        }
        // Menu mode: auto-hunt is playing, so A / B / D-pad drive the bottom screen
        // (B back, A open, D-pad move) instead of overriding auto. X / Y / R / L still fire; SELECT
        // hands control back. A next to an NPC (home screen) still talks; dialogue reads its own keys.
        gUiNav = 0;
        const UiPageDef *navPage = Ui_CurrentPage();
        // (a page that reads the D-pad itself gets it while its NPC's talk is still open too: the hair salon, opened
        // by talking to the stylist)
        bool talkPage = navPage && navPage->navKeys && !navPage->ownKeys;
        if ((gAutoHunt.enabled || (navPage && navPage->navKeys) || Mg_NavKeys()) && !Death_Active() && !Vision_Active() &&
            (!Npc_Talking() || talkPage)) {
            u16 nav = KEY_A | KEY_B | KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT;
            if (!Ui_CurrentPage() && Npc_Near() >= 0)
                nav &= ~KEY_UP;                 // Up talks (only Up)
            gUiNav = down & nav;
            down &= ~nav;
            held &= ~nav;
        }
        if (Guide_CardOpen()) {                 // a guide card takes A / B in manual play too (looked frozen)
            gUiNav |= down & (KEY_A | KEY_B);
            down &= ~(KEY_A | KEY_B);
            held &= ~(KEY_A | KEY_B);
        }
        if ((down & KEY_START) && !Death_Active() && !Npc_Talking() && !Offline_PageOpen())
            Pet_Toggle();                       // Hunter's pet: send out onto this floor / call back
        // a hot-bar slot (Y / X, R+A / R+Y / R+X) or L with a bound consumable (or the Auto potion: the best thing in the bag
        // for what's missing, HP first; L by default) use it instead of their skill.
        if (!Death_Active() && !Npc_Talking()) {
            for (int k = 0; k < HOTKEY_KEYS; k++)       // (A's first row: always its skill)
                if ((down & gHotkeyKeys[k]) && Hotkey_Slot(k, held) && Player_UseHotItem(Hotkey_Slot(k, held))) {
                    down &= ~gHotkeyKeys[k];
                    held &= ~gHotkeyKeys[k];
                }
            if ((down & KEY_L) && !Player_UseHotItem(HOTITEM_L))
                Ui_Toast("No potion on L", TC_MUTED);
            Player_SipDisarm();
        }
        Player_TickUse();
        MysteryBox_Update();                    // a box just opened: its reveal card (mysterybox.c)
        // auto-hunt keeps itself alive with food / HP potions at half HP, and (it used to
        // never drink mana) with MP potions / food when its MP can't pay for the skill it wants next. Both take
        // the smallest item that covers what's missing (Player_QuickUse) and share the use cooldown, HP first.
        // The incentive to play by hand now lives in the drop rolls (docs/DROPS.md "Manual-play incentive").
        // Settings can switch either off (gAutoUse), and auto-hunt leaves the last DROP_AUTO_MP_RESERVE MP items
        // in the bag for you (content/drops.json "play"); no reserve for HP (survival).
        // (beta B15) by hand too, at a third of max HP (a MapleStory pet's auto-HP): the same setting
        if (!gAutoHunt.enabled && !Death_Active() && !(gAutoUse & AUTOUSE_NO_HP) && gPlayer.hp > 0 &&
            gPlayer.hp * 3 < Player_MaxHp())
            Player_QuickUse(true);
        if (gAutoHunt.enabled && !Death_Active() &&
            !(!(gAutoUse & AUTOUSE_NO_HP) && gPlayer.hp * 2 < Player_MaxHp() && Player_QuickUse(true)) &&
            !(gAutoUse & AUTOUSE_NO_MP)) {
            s32 mpNeed = Skill_AutoMpNeed();
            if (mpNeed > 0 && mpNeed <= Player_MaxMp() &&       // or under 30 % (a summon never waits)
                (gPlayer.mp < mpNeed || gPlayer.mp * 10 < Player_MaxMp() * 3) &&
                Player_MpItemCount() > DROP_AUTO_MP_RESERVE)
                Player_AutoMp();
        }

        if (!Death_Active())                    // a cure for the hero's ailments (Settings; ailment.h)
            Player_AutoCure();

        PlayerInput in = { .held = held, .pressed = down, .cast = 0xFF };
        if (Mg_NavKeys())                       // at the claw machine the hero only watches (its A cast
            in.held = in.pressed = 0;           // Hearth: "Already in town")
        bool autoDrives = gAutoHunt.enabled && !(held & MANUAL_KEYS);
        if (autoDrives)
            AutoHunt_GetInput(&in);
        AutoHunt_SetDriving(autoDrives);
        PROF_MARK(PROF_INPUT);

#ifdef DEBUG_SLOWMO
        // test builds (./build.sh EXTRA_CFLAGS=-DDEBUG_SLOWMO): world runs at 1/4 speed
        // so emulator screenshots can catch short skill effects
        if (frame & 3) {
            Ui_Update(down, held, up);
            PROF_MARK(PROF_UI);
            frame++;
            continue;
        }
        static u16 sHeld;
        in.pressed = keysDown() | (held & ~sHeld);
        sHeld = held;
#endif
#ifdef DEBUG_CHOP
        // test builds (./build.sh EXTRA_CFLAGS=-DDEBUG_CHOP): Select opens the Chop minigame anywhere
        if (down & KEY_SELECT)
            Mg_StartGather(LIFE_LOGGING);
#endif
#ifdef DEBUG_MINE
        // test builds (./build.sh EXTRA_CFLAGS=-DDEBUG_MINE): Select opens the Mine minigame anywhere
        // (the ore is picked as usual: the zone's region + your mining level; none = "No ore you can work here")
        if (down & KEY_SELECT)
            Mg_StartGather(LIFE_MINING);
#endif
        // NPCs: Up in range starts a conversation; while talking the player stands still
        Npc_Update();
        Daylight_Update();                  // the world's colours follow the DS clock (daylight.c)
        Vision_Update(frame);                // Leira's mist: a quest talk with someone who isn't here
        Hfx_Dream(Vision_Active() || BossFight_Sways());   // ... and the world sways like a dream while she speaks (or it stares)
        if (Death_Active()) {
            in.held = in.pressed = 0;
            in.cast = 0xFF;
        } else if (Scene_Active() && !Npc_Talking() && !Vision_Active()) {
            Scene_Input(&in, autoDrives);       // a scene's scripted moves (or auto-hunt it lets hunt), else none
        } else if (Npc_Talking() || Vision_Active() || Scene_Active()) {
            in.held = in.pressed = 0;
            in.cast = 0xFF;
        }
        // Up pressed in the air (mid-hop, mid-knockback) counts as the hero lands: for a door,
        // someone to talk to, a lever or a chest. Spent once, and not just after a map change, so a door can't be taken
        // back through; not over a rope (Up climbs it), nor with auto-hunt on.
        static u8 sUpLate, sUpNot;
        static u16 sUpMap;
        static const UiPageDef *sUpPage;
        u16 late = 0;
        if (sUpNot)
            sUpNot--;
        if (gMapChanges != sUpMap)
            sUpNot = UP_LATE_TICKS * 2;
        if (sUpNot || navPage != sUpPage || gAutoHunt.enabled || gPlayer.state == PS_ROPE || Npc_Talking() ||
            Vision_Active() || Scene_Active() || Death_Active())
            sUpLate = 0;
        else if (down & KEY_UP)
            sUpLate = gPlayer.body.grounded || Player_RopeAhead() ? 0 : UP_LATE_TICKS;
        else if (sUpLate && gPlayer.body.grounded) {
            late = KEY_UP;
            sUpLate = 0;
        } else if (sUpLate)
            sUpLate--;
        sUpMap = gMapChanges;
        sUpPage = navPage;
        // A always attacks now; Up talks (below), or tap the "[Up] Talk to ..." chip
        if (!Npc_Talking() && !Death_Active() && !Vision_Active() && LootRoom_Tick(down | late)) {
            late = sUpLate = 0;
            down &= ~(KEY_UP | KEY_A);          // the treasure chest took the key (or we moved to its room)
            in.pressed &= ~(KEY_UP | KEY_A);
            in.held &= ~(KEY_UP | KEY_A);
        }
        if (!Npc_Talking() && !Death_Active() && !Vision_Active() && Gadget_Interact(down | late)) {
            late = sUpLate = 0;
            down &= ~KEY_UP;                    // Up pulled a lever / opened a chest: nothing else
            in.pressed &= ~KEY_UP;
            in.held &= ~KEY_UP;
        }
        // Up talks to the NPC in range too, when it isn't for something else here: a chest or
        // lever (above: they took the key), a portal, or a rope / ladder to climb
        if (((down | late) & KEY_UP) && Npc_Near() >= 0 && !Npc_Talking() && !Death_Active() && !Vision_Active() &&
            !Scene_Active() && gPlayer.body.grounded && !Portal_At() && !NodeNearer() &&
            (!Player_RopeAhead() || Npc_NearDx() <= 16)) {    // standing at the NPC: talk, rope or not
            Npc_StartTalk();
            late = sUpLate = 0;
            down &= ~KEY_UP;
            in.pressed &= ~KEY_UP;
            in.held &= ~KEY_UP;
        }
        // Up reads a signpost (sign.h)
        if ((down & KEY_UP) && !NodeNearer() && !Npc_Talking() && !Death_Active() && !Vision_Active() && !Scene_Active() &&
            !Portal_At() && !Player_RopeAhead() && !BossFight_Casting() &&
            !(navPage && (navPage->navKeys || navPage->ownKeys)) && Sign_Read()) {
            late = sUpLate = 0;
            down &= ~KEY_UP;
            in.pressed &= ~KEY_UP;
            in.held &= ~KEY_UP;
        }
        // Up at a gathering spot: the quick gather, when Up isn't for anyone or anything else here
        if ((down & KEY_UP) && (Npc_Near() < 0 || NodeNearer()) && !Npc_Talking() && !Death_Active() && !Vision_Active() &&
            !Scene_Active() && !gAutoHunt.enabled && gPlayer.body.grounded && !Portal_At() && !Player_RopeAhead() &&
            !(navPage && (navPage->navKeys || navPage->ownKeys)) && Quick_SkillHere() >= 0) {
            Quick_Start((u8)Quick_SkillHere());
            late = sUpLate = 0;
            down &= ~KEY_UP;
            in.pressed &= ~KEY_UP;
            in.held &= ~KEY_UP;
        }
        // Up at a farm plot: a press harvests what's ripe; holding on replants the best seed carried
        static u16 sFarmHold;
        static int sFarmSpot = -1;
        if ((down & KEY_UP) && (Npc_Near() < 0 || NodeNearer()) && !Npc_Talking() && !Death_Active() && !Vision_Active() &&
            !Scene_Active() && !gAutoHunt.enabled && gPlayer.body.grounded && !Portal_At() && !Player_RopeAhead() &&
            !(navPage && (navPage->navKeys || navPage->ownKeys)) && Farm_SpotHere() >= 0) {
            sFarmSpot = Farm_SpotHere();
            Quick_FarmHarvest(sFarmSpot);
            sFarmHold = 1;
            down &= ~KEY_UP;
            in.pressed &= ~KEY_UP;
            in.held &= ~KEY_UP;
        } else if (sFarmHold) {
            if ((held & KEY_UP) && Farm_SpotHere() == sFarmSpot) {
                if (++sFarmHold >= FARM_HOLD_FRAMES) {
                    Quick_FarmReplant(sFarmSpot);
                    sFarmHold = 0;
                }
            } else {
                sFarmHold = 0;
            }
        }
        Quick_Update();
        Heat_Tick();                            // heat.h: a Hard run's blasts, vents and quakes
        int portal = (Npc_Talking() || Death_Active() || Vision_Active()) ? -1 : Portal_Check(down | late);   // real key presses only (not auto-hunt)
        int walkedFrom = -1;
        if (portal < 0 && !Death_Active() && (portal = Festival_TakeEscort(&walkedFrom)) >= 0) {
            sArriveFrom = walkedFrom;           // Mischief Night: the watch walks you out of town,
            gMapCause = "watch";                // up to the road's gate (from a room too)
            Game_ChangeMap((u32)portal);
            frame++;
            continue;
        }
        if (portal >= 0) {
            Game_EnterPortal((u32)portal);
            PROF_MARK(PROF_NPC);            // (a map change: the load counts here)
            frame++;
            continue;
        }
        Ending_Tick();                          // the ending's window, once its last scene is over (ui_ending.c)
        if (Film_Pending()) {                   // a story film: saved, played, the map put back
            Film_RunPending();
            frame++;
            continue;
        }
        Scene_Tick();                           // a turned-in quest's cutscene, once its bubble closes
        PROF_MARK(PROF_NPC);
        AutoHunt_Tick();
        Dungeon_TestTick();                     // test mode only: entry=1 / vault=2
        Save_Tick();
        if (frame % 60 == 0)
            World_CheckStory((u32)(gLevel.info - gLevels));
        static u16 sMapSeen, sMapFor;           // the diary's sprite line, 2 s into each map
        if (gMapChanges != sMapSeen) {
            sMapSeen = gMapChanges;
            sMapFor = 120;
        }
        if (sMapFor && --sMapFor == 0)
            Gfx_LogSprites("sprites");
        if (frame % 600 == 0) {
            Daily_Check();                      // a new day (also right after boot)
            Quest_RepeatCheck();                // the board's daily / weekly notices come back
            static u32 sDay;                    // what the
            u32 day = (u32)time(NULL) / 86400u; // sprites look like just after midnight, for the diary
            if (sDay && day != sDay)
                Gfx_LogSprites("midnight");
            sDay = day;
        }
        // (perf) once a second each, a frame apart (30..38): stacked on one frame (with the autosave's
        // capture now and then) they made a hitch
        switch (frame % 60) {
        case 30: Market_Advance(true); break;   // Free Market sales while playing
        case 31: Events_Tick(); break;          // event start / end: stats + toast
        case 32: Mail_Tick(); break;            // letters from your other heroes arrive (mail.c post)
        default:
            if (frame % 60 < 33 || frame % 60 > 39 || Demo_Active())   // Brann's class demonstrations dress
                break;                          // the hero at Lv 10 / 30: no feats, titles, story quests or records
            switch (frame % 60) {               // from the borrowed level (demo.h)
            case 33: Quest_Tick(); break;
            case 34: Ach_Tick(); break;         // achievements reached -> toast
            case 35: Titles_Tick(); break;      // titles earned -> toast (titles.h)
            case 36: Legacy_Tick(); break;      // the account's feats (legacy.h)
            case 37: Save_AccountTick(false); break;   // the account's mounts and pets (save.c vault v8)
            case 38: Catchup_Tick(); break;     // ... this hero's Exalted towns -> the account's record (catchup.h)
            case 39: Onramp_Tick(); break;      // one new system a level for a new hero (onramp.h)
            }
        }
        if (gDaily.popup && !Ui_CurrentPage() && !Scene_Active() && !Npc_Talking() && !Death_Active()
            && !Offline_PageOpen() && frame > 30
            && Onramp_Told(ONRAMP_DAILY)) {         // a new hero: from Lv 5 (onramp.c)
            gDaily.popup = false;                   // (beta B11) a toast, not a page over the play
            char db[48];
            int dn = snprintf(db, sizeof db, "Daily: ");
            Daily_Text(db + dn, (int)sizeof db - dn);
            Ui_Toast(db, TC_GOLD);
            if (gDaily.gift) {                      // the lockpicking task brings its coffer
                snprintf(db, sizeof db, "+%u %s", gDaily.gift, gItems[Coffer_OfTier(1)].name);
                gDaily.gift = 0;
                Ui_Toast(db, TC_WHITE);
            }
        }   // story step unlocked by levelling up here
        PROF_MARK(PROF_TICK);
        Gadget_Update();                    // platforms move first: whoever stands on one rides along
        Player_Update(&in);
        Death_Update();
        PROF_MARK(PROF_PLAYER);
        Mobs_Update();
        Dps_Tick();                         // the damage meter's clock
        Boss_Update();
        Tower_Tick();
        BossFight_Update();                 // boss panel + interruptible Slams
        PROF_MARK(PROF_MOBS);
        Pet_Update();
        Follower_Update();
        Folk_Update();
        Companion_Update();                 // the companion pet (after the others: it takes what's left)
        PROF_MARK(PROF_PETS);
        Skill_Update();
        Life_BuffTick();                    // food / tonic buffs
        PROF_MARK(PROF_SKILL);
        Fx_Update();
        EnchFx_Update();
        Aura_Update();
        DmgNum_Update();
        MobBar_Update();
        PROF_MARK(PROF_FX);
        Ui_Update(down | gUiNav, held, up);
        PROF_MARK(PROF_UI);

        s32 camX = FX_INT(gPlayer.body.x), camY = Body_DrawFeet(&gPlayer.body);   // ramps: no 8 px jolts
        bool look = Scene_Camera(&camX, &camY);   // a cutscene may look at something else (a shiny on the strand)
        Camera_Follow(camX, camY, !look, gPlayer.body.grounded);   // the hero: no bounce on bumps and jumps
        Camera_Apply();
        PROF_MARK(PROF_CAMERA);
        Player_Draw();
        Aura_Draw();
        Death_Draw();
        PROF_MARK(PROF_DRAW_HERO);
        Mobs_Draw();
        Tower_Draw();
        PROF_MARK(PROF_DRAW_MOBS);
        Pet_Draw();
        Follower_Draw();                    // (after the pet: they share its sprite)
        Companion_Draw();                   // (its own sprite, OAM_COMPANION)
        Mount_Draw();
        Npc_Draw();
        Folk_Draw();
        PROF_MARK(PROF_DRAW_ACTORS);
        Portal_Draw();
        Sign_Draw();
        Gadget_Draw();
        LootRoom_Draw();
        Node_Draw();
        Skill_Draw();
        Fx_Draw();
        WorldDrop_Update();
        WorldDrop_Draw();
        CroftDecor_Draw();                      // the Croft House's displays
        AreaTitle_Update();
        EnchFx_Draw();
        DmgNum_Draw();
        MobBar_Draw();
        NameTag_Draw();                     // NPC / monster name plates (after the bars: towns borrow their sprites)
        BuffBar_Draw();
        Boon_Draw();
        SpellFx_Draw();
        PROF_MARK(PROF_DRAW_WORLD);
        frame++;
    }
}
