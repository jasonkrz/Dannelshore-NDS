#pragma once
// Test mode: an optional text file next to the save,
// <rom name>.test (e.g. sdroot/oak_story_integ.test, written by tools/make_test_save.py --test), turns on helpers for
// melonDS test runs. The player's own oak_story.nds has no such file, so none of this exists in normal play.
//   dungeon_auto=1   auto-hunt works on dungeon floors (normally "No auto-hunt in dungeons")
//   boss_kills=N     a boss that comes after kills comes after N instead (the delves' 22)
//   god=1            the hero takes no damage
//   hog=<KB> a story scene plays with only that much heap free (what no memory does to it)
//   boss_hp=<pct> a map's boss comes with that % of its HP (the Wyrmbinder Net's test)
//   ult_gap=1 as a map-wide ultimate is cast, the last living monster leaves: an empty slot behind the others
//   mg_win=1 a life minigame step ends at once with a perfect score (catches, crafts, harvests)
//   worldboss=1 the world boss of the zone you stand in is up now, clock or no clock (worldboss.c)
//   hard_open=1 every dungeon's Hard is open (dungeon.c Dungeon_ClearedNormal)
//   vault=1 the weekly chest holds a full set of rewards now, clock or no clock (vault.c);
//                    vault=2: the same, and its page opens (claim mode) a few seconds in
//   hard_here=1 a save loaded straight onto a dungeon floor starts a Hard run there (the clock, its boss;
//                    the monsters already standing keep Normal stats until they respawn)
//   entry=1 standing in a dungeon's entrance zone, its entry window opens a few seconds in
//   season=<key> that events.json event runs whatever the date (its seasonal notices are posted);
//                    season=none: no festival runs, whatever the date (the everyday townsfolk)
//   night=1 it is always night (Cal_Night: the Pantheon bell, night spawns)
//   music_fast=1 a field song rests after one loop, for 5 s (music.c; normally two loops, 45-90 s)
//   boss_mech=<k> a boss casts only data_types.h MECH_<k> (1 slam .. 14 scrub, 15 stagger, 16 erupt, 17 rhythm, 18 totem, 19 burrow; 20 = circle .. burrow in turn), the first 3 s in and every
//                    6 s after (bossfight.c): one mechanic's smoke test
//   shop=1 the zone's general store opens a few seconds in
//   scrolls=1 the Scrollkeeper's scroll case opens a few seconds in
//   scene=<n> gen/assets.h scene n (SCENE_*) plays a few seconds in (cutscene staging checks)
//   life=1 the Professions page opens a few seconds in (ui_life.c)
//   visitors=1 Maren and the Wandering Piper stand at every place they can be (npc.c)
//   croft=1 the Croft's Pet House opens a few seconds in (the Care pill, ui_croft.c)
//   lure=1 every 3 s the next trap's creature walks onto the map (room for a spawn, mob.c)
//   ail=<bits> the debuffs with these bits (debuff.h: 1 poison, 2 darkness ... 256 Sporesick ...) land 4 s in
//   day_add=<n> the daily stamp card counts n days on from the DS clock
//   nest=<s> an egg in the Pet House's nests hatches in that many seconds
//   enrage_s=<n> a boss with an enrage timer has n seconds instead (bossfight.c MechsOf)
//   endless_lives=<n> the endless dungeon's weekly lives left: n (99 = none)
//   run_cleared=<bits> loaded onto a dungeon floor: those floors (bit floor - 1) were cleared this run
//   boot=1 no intro, title or character
//                    select: the hero saved last loads straight into the world (charsel.c; the title song still
//                    plays until the slot loads, so the heap at load matches a normal start)
//   give=<key>:<n> that many of an item go in a few seconds in, through Inv_Add (as a pickup: a scroll
//                    satchel takes scrolls)
//   heirlooms=1 the account owns every heirloom, and the hero takes a new hero's copies
//   powers=1 every gear power known, 5,000 Ember Dust and pieces to work on; the Gear powers page opens a few
//                    seconds in. powers=2: the same pieces, nothing known. powers=3: every power tried once, in the log
//                    (gearpower_test.c). powers=4: as 1, pieces raised and with a power (worn, in the bag, in the vault), and the Armorer's page.
//                    powers=5: what the account and the hero hold of it, in the log
//   elements=1 weak and resisted damage, statuses, hold, slow and the elemental powers, in the log (elem_test.c)
//   film=<name> a story film (nitrofs film/<name>.flm) plays a few seconds in (film.c)
//   mg=<name> a minigame opens a few seconds in: a Journal Guide name, e.g. mg=stir, mg=punch king
#include <nds.h>

typedef struct {
    bool on;            // a .test file was read
    bool dungeonAuto;
    u8 bossKills;       // 0 = the map's own count
    u8 vmove, vaultFail, cut, fill;   // save.c: vmove=<1 store, 2 take, 3 buy slots, 4 store all, 5 wardrobe, 6 craft> 4 s in; fill=1 fills the card first; vault_fail=<1 the
                        // vault's write, 2 no memory, 3 the hero's write, 4 the vault's, once>; cut=<1-7> the power goes at that step
    bool castAll;       // cast_all=1: auto-hunt casts every learned skill once first (skill.c)
    bool ultGap;        // ult_gap=1: a map ultimate finds the last monster slots empty (skill.c)
    u16 hog;            // hog=<KB>: a story scene plays with only that much heap free (0 = as it is)
    u8 bossHp;          // boss_hp=<pct>: a map's boss comes with that % of its HP (0 = full; net tests)
    bool god;
    u8 powers;          // powers=<n>: gear powers (gearpower_test.c)
    bool elements;      // elements=1: elem_test.c
    bool mgWin;
    bool worldBoss;
    bool hardOpen;
    u8 vault;
    bool entry;
    bool hardHere;
    bool night;         // night=1: it is always night (calendar.c Cal_Night)
    bool festMobs;      // every respawn is the running festival's monster
    bool crushOld;      // crush_old=1: the bosses' crushing blow as it was before that day (bossfight.c)
    u8 bossMech;        // boss_mech=<k>: MECH_* only, often (bossfight.c)
    bool life;          // life=1: the Professions page opens a few seconds in
    bool visitors;      // visitors=1: every travelling / rare NPC is here (npc.c Visiting)
    s16 page;           // page=<n>: a page opens a few seconds in: 1 Evolve, 2 pet care, 10+ a pet tamer, 60+ wild pets, 100+ a dungeon's door
    bool shop;          // shop=1: the zone's general store opens a few seconds in (price checks)
    bool scrolls;       // scrolls=1: the Scrollkeeper's scroll case opens a few seconds in
    u8 scenePlus1;      // scene=<n>: that scene plays a few seconds in (0 = none)
    bool croft;         // croft=1: the Croft Ledger opens on its Pets tab a few seconds in (Care)
    bool lure;          // lure=1: a snare's creature every 3 s
    u32 ail;            // ail=<bits>: these debuffs (debuff.h numbers) land 4 s in
    s16 dayAdd;         // day_add=<n>: the daily card is n days on (quest.c Today)
    u8 nest;            // nest=<s>: eggs hatch in s seconds (0 = their own time)
    u8 soundStress;     // sound_stress=<n>: n sounds start every frame (the sound-stops bug)
    bool musicFast;     // music_fast=1: the music's rests come quickly (music.c)
    char season[24];    // an events.json key, "" = none
    char mg[16];        // a gMgGuide name, "" = none
    char film[16];      // film=<name>: that story film (film/<name>.flm) plays a few seconds in
    u16 enrageS;        // enrage_s=<n>: a boss with an enrage timer enrages after n s (bossfight.c)
    u8 endlessLives;    // endless_lives=<n>: the endless dungeon's lives left this week (99 = none left)
    u16 runCleared;     // run_cleared=<bits>: a save loaded onto a dungeon floor counts those floors (bit floor - 1)
                        // as cleared earlier this run (dungeon.c: a fall revives at floor 1, cleared floors stay empty)
    bool boot;          // boot=1: straight into the world (title.c, charsel.c)
    u8 mountCycle;      // mount_cycle=<s>: ride every mount in turn, one each <s> seconds (seat checks)
    char give[48];      // give=<item key>:<n>: that many go in through Inv_Add a few seconds in
    bool news;          // news=1: a new class, then a rise in standing (folk.c Folk_News)
    bool heirlooms;     // heirlooms=1: the account owns every heirloom; the hero takes new-hero copies
    s16 spawnY;         // spawn_y=<px>: ... on the floor nearest this height
    s16 spawnX;         // spawn_x=<px>: the hero starts there on the loaded map (0 = the map's spawn)
} TestMode;

extern TestMode gTest;

void TestMode_Load(const char *savePath);   // <path minus .sav>.test, if it exists (Save_Init)
