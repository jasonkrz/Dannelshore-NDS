// The zone soundtrack (music.h). One module in RAM at a time (sfx.c Sound_MusicPlay / Sound_MusicStop): a change
// fades the old one out, loads the new one and fades it in. The music level (Save & Options) scales every fade;
// at Off nothing is loaded at all.
// (room to breathe) a field song plays twice, fades, rests 45-90 s of
// quiet (its module unloaded: the heap gets it back), then its sister song (MusicZone.alt) takes a turn; a town's
// plays three times and rests 15-25 s, then its sister song too. Rooms, dungeons and arenas never rest; a boss cuts a rest short and is never
// cut itself. A loop is counted when the module's order position goes back (mmGetPosition).
#include "music.h"
#include <maxmod9.h>
#include "event.h"
#include "gen/assets.h"
#include "gen/tables.h"
#include "level.h"
#include "minigame.h"
#include "mob.h"
#include "plague.h"
#include "quest.h"
#include "sfx.h"
#include "log.h"
#include "testmode.h"
#include "ui_common.h"

#define FADE_OUT 40                     // frames
#define FADE_IN 30

static u16 sMapTrack, sMapBoss;         // this map's (MOD_* + 1)
static u16 sMapAlt;                     // its sister song (MOD_* + 1, 0 = none)
static u8 sMapRest;                     // MUSIC_REST_*
static bool sUseAlt;                    // the sister song's turn
static u32 sRestLeft;                   // frames of quiet still to come (0 = not resting)
static u16 sNoRoom;                     // frames a song put out for memory stays out, whatever wants one: a
                                        // boss cut the quiet spell short, so its song was read in and put out again and again
static u8 sLoops;                       // loops heard of the song playing now
static u32 sPos, sHeard;                // its last order position; frames it has played
static u8 sDuck = 16, sDuckTo = 16;     // the talk duck, x/16
static u32 sVolNum = 1, sVolDen = 1;    // the fade's share, kept so the duck can be applied on top
static u16 sPlaying;                    // the module loaded now (MOD_* + 1, 0 = none)
static u16 sSceneTrack;                 // a scene's own song (MOD_* + 1, 0 = the map's)
static u8 sOut, sIn;                    // fade progress (frames); sOut > 0: fading out towards the next track
static bool sHold;                      // an update holds the heap: nothing loaded

void Music_OnMap(u32 level)
{
    if (level >= LEVEL_COUNT)
        return;
    const LevelInfo *li = &gLevels[level];
    u16 track = 0, boss = 0, alt = 0;
    u8 rest = MUSIC_REST_NONE;
    if (li->dungeon != 0xFF && li->dungeon < DUNGEON_COUNT) {
        track = gMusicDungeons[li->dungeon].track;
        boss = gMusicDungeons[li->dungeon].boss;
    } else {
        for (int i = 0; i < gMusicZoneCount; i++)
            if (gMusicZones[i].zone == li->zone) {
                track = gMusicZones[i].track;
                boss = gMusicZones[i].boss;
                alt = gMusicZones[i].alt;
                rest = gMusicZones[i].rest;
                break;
            }
    }
    for (int i = 0; i < gMusicFlagCount; i++)       // (zone endings) the town's tune after what you did
        if (gMusicFlags[i].zone == li->zone && Quest_Flag(gMusicFlags[i].flag))
            track = gMusicFlags[i].track;
    if (Plague_ZoneLevel((int)level) > 0)          // a plagued zone: its songs' plagued variants
        for (int i = 0; i < gMusicPlagueCount; i++) {
            if (gMusicPlague[i][0] == track)
                track = gMusicPlague[i][1];
            if (alt && gMusicPlague[i][0] == alt)
                alt = gMusicPlague[i][1];
        }
    u16 zoneTrack = track;
    for (int i = 0; i < gMusicEventCount; i++)      // a running event's music in its town (the fair, the bake-off)
        if (gMusicEvents[i].zone == li->zone && Event_Active(gMusicEvents[i].event))
            track = gMusicEvents[i].track;
    for (int i = 0; i < gMusicQuestCount; i++)      // the Pantheon's night shift: its vigil
        if (gMusicQuests[i].zone == li->zone && gQuest.state[gMusicQuests[i].quest] == QS_ACTIVE)
            track = gMusicQuests[i].track;
    if (track && track != sMapTrack) {              // another song's place: its own turn, from the start
        sNoRoom = 0;
        sUseAlt = false;
        sRestLeft = 0;
        sLoops = 0;
    }
    if (track) {                                    // an event's or a quest's song (not the zone's own) doesn't rest
        bool own = track == zoneTrack;
        sMapRest = own ? rest : MUSIC_REST_NONE;
        sMapAlt = own ? alt : 0;
    } else {                                        // a room with no song of its own: the town's carries on, no rest
        sMapRest = MUSIC_REST_NONE;
        sMapAlt = 0;
    }
    if (sMapRest == MUSIC_REST_NONE)
        sRestLeft = 0;
    sMapTrack = track ? track : sMapTrack;          // no entry: what was playing carries on
    sMapBoss = boss ? boss : gMusicBoss;
    // Game_ChangeMap asks before the map loads: a
    // song this map won't play goes now, not after. The new map used to load beside it (Peridot's song held ~260 KB:
    // 65 KB free, the largest block 32 KB, and the Market's map wanted 61 KB in one piece)
    if (sPlaying && sPlaying != sMapTrack && sPlaying != sMapAlt && !sSceneTrack) {
        Sound_MusicStop();
        sPlaying = 0;
        sOut = sIn = 0;
        Log("music released for the map, heap free %lu KB, largest block %lu KB", (unsigned long)Log_HeapFreeKb(),
            (unsigned long)Log_HeapLargestKb());
    }
}

// a quest taken or handed in inside its room (Hale gives Keep the Lamps in the Pantheon): look again
static void QuestCheck(void)
{
    static u8 sT;
    if (++sT < 30 || !gLevel.info)
        return;
    sT = 0;
    for (int i = 0; i < gMusicQuestCount; i++)
        if (gMusicQuests[i].zone == gLevel.info->zone) {
            Music_OnMap((u32)(gLevel.info - gLevels));
            return;
        }
}

static bool BossUp(void)
{
    for (int i = 0; i < gMobCount; i++)
        if (gMobs[i].boss && gMobs[i].state < MS_DIE)
            return true;
    return false;
}

static u32 RestRand(u32 n)                       // (its own: the game's Rng stays as it was)
{
    static u32 s = 0x9E3779B9u;
    s = s * 1664525u + 1013904223u;
    return (s >> 16) % n;
}

static void Volume(u32 num, u32 den)
{
    sVolNum = num;
    sVolDen = den ? den : 1;
    mmSetModuleVolume((mm_word)(Sound_MusicVolume() * num / sVolDen * sDuck / 16));
}

void Music_Duck(bool on) { sDuckTo = on ? 10 : 16; }       // 10/16: about 4 dB down
bool Music_Resting(void) { return sRestLeft > 0; }

// a loaded module is the heap's one big tenant (~260-290 KB of ~370): an allocation that found no room gets it back.
// The song stops and a quiet spell follows (the rests' own path: it comes back after it, or at the next map's song).
static bool sPutOut;                                // ... for a load, and not back yet
static u32 sFailKb;                                 // heap free when a song didn't fit (0 = it wasn't that)
bool Music_EvictHold(void)
{
    bool boss = sPlaying && sPlaying == sMapBoss && BossUp();
    if (!Music_Evict())
        return false;
    sNoRoom = boss ? 60 * 5 : 60 * 20;              // a fight isn't left silent for long
    sFailKb = 0;
    sPutOut = true;
    return true;
}

void Music_RoomAgain(void) { sNoRoom = 0; sFailKb = 0; }
bool Music_BossSong(void) { return sPlaying && sPlaying == sMapBoss; }

void Music_PageClosed(void)
{
    if (!sPutOut)
        return;
    sPutOut = false;
    sNoRoom = 30;                                   // (half a second: a page that follows puts it out again before it sounds)
    sRestLeft = 0;
}

bool Music_Evict(void)
{
    if (!sPlaying)
        return false;
    Sound_MusicStop();
    sPlaying = 0;
    sOut = sIn = 0;
    sRestLeft = 60 * 20;
    Log("music evicted for memory, heap free %lu KB, largest block %lu KB", (unsigned long)Log_HeapFreeKb(),
        (unsigned long)Log_HeapLargestKb());
    return true;
}

// film.c only. A song put out for memory (Music_EvictHold) still waits its 20 s: that is sNoRoom
void Music_FilmOver(void)
{
    if (sRestLeft > 60)
        sRestLeft = 60;
}

// the next quiet spell's length (frames), and the loops before it
static u32 RestFrames(void)
{
    if (gTest.musicFast)
        return 5 * 60;
    return sMapRest == MUSIC_REST_TOWN ? (15 + RestRand(11)) * 60 : (45 + RestRand(46)) * 60;
}
static u8 LoopsBeforeRest(void) { return gTest.musicFast ? 1 : sMapRest == MUSIC_REST_TOWN ? 3 : 2; }

void Music_Hold(bool on)
{
    sHold = on;
    if (on && sPlaying) {                           // at once: the update wants the block now
        Sound_MusicStop();
        sPlaying = 0;
        sOut = sIn = 0;
    }
}

void Music_Tick(void)
{
    if (!gMusicLevel || sHold) {                             // Off: nothing loaded
        if (sPlaying) {
            Sound_MusicStop();
            sPlaying = 0;
        }
        sOut = sIn = 0;
        return;
    }
    QuestCheck();
    if (sDuck != sDuckTo) {                         // the talk duck eases in and out (a step every other frame)
        static u8 sDk;
        if (++sDk & 1) {
            sDuck += sDuck < sDuckTo ? 1 : -1;
            if (sPlaying)
                Volume(sVolNum, sVolDen);
        }
    }
    if (sNoRoom && sFailKb && !(sNoRoom & 15) && Log_HeapFreeKb() >= sFailKb + 16u)
        sNoRoom = 1;                                // (there is more room now than when it didn't fit)
    if (sNoRoom) {
        if (!--sNoRoom)
            sFailKb = 0;
        return;
    }
    if (Sound_MusicFailed()) {                      // no memory for it: quiet, and another try in a while
        sPlaying = 0;
        sOut = sIn = 0;
        sNoRoom = 60 * 20;
        sFailKb = Log_HeapFreeKb();
        return;
    }
    bool mg = Mg_EventGame(), boss = !mg && BossUp();
    if (mg || boss)
        sRestLeft = 0;                              // a boss (or the event's game) cuts a rest short
    u16 base = sUseAlt && sMapAlt ? sMapAlt : sMapTrack;
    if (sSceneTrack)
        sRestLeft = 0;                              // (a scene's song never rests)
    u16 want = mg ? gMusicMinigame : sSceneTrack ? sSceneTrack : boss ? sMapBoss : sRestLeft ? 0 : base;
    if (sRestLeft) {                                // the quiet: fade out, unload, count down
        if (sPlaying && sOut < FADE_OUT) {
            sOut++;
            Volume(FADE_OUT - sOut, FADE_OUT);
            return;
        }
        if (sPlaying) {
            Sound_MusicStop();
            sPlaying = 0;
            sOut = 0;
            Log("music rests %lu s, heap free %lu KB", (unsigned long)(sRestLeft / 60), (unsigned long)Log_HeapFreeKb());
        }
        if (--sRestLeft == 0 && sMapAlt)
            sUseAlt = !sUseAlt;                     // the sister song's turn (and back again next time)
        return;
    }
    if (!want)
        return;
    if (sPlaying && Sound_MusicPending()) {         // still being read in (sfx.c Sound_MusicQueue): nothing heard yet
        if (want == sPlaying)
            return;
        sOut = FADE_OUT;                            // (another song wanted meanwhile: no fade to do)
    }
    if (want == sPlaying) {                         // a playing song's row moves several times a second
        static u32 sAt;
        static u16 sStill;
        u32 at = mmActive() ? 0x10000u | mmGetPosition() << 8 | mmGetPositionRow() : 0;
        sStill = at == sAt ? sStill + 1 : 0;
        sAt = at;
        if (sStill > 60 * 8) {
            sStill = 0;
            Sound_Repair();
        }
    }
    if (want == sPlaying && !sOut && !sIn && !mg && !boss && sMapRest != MUSIC_REST_NONE) {
        u32 pos = mmGetPosition();                  // a loop: the order position went back
        if (pos < sPos)
            sLoops++;
        sPos = pos;
        if (++sHeard > 4 * 60 * 60)                 // (a one-pattern module never goes back: four minutes is a lot)
            sLoops = 0xFF;
        if (sLoops >= LoopsBeforeRest()) {
            sLoops = 0;
            sHeard = 0;
            sRestLeft = RestFrames();
            return;
        }
    }
    if (want != sPlaying) {
        if (sPlaying && sOut < FADE_OUT) {          // the old one fades out first
            sOut++;
            Volume(FADE_OUT - sOut, FADE_OUT);
            return;
        }
        Sound_MusicQueue(want - 1);                 // (stops and unloads the old module; starts once read in)
        if (sMapRest != MUSIC_REST_NONE && want == base)
            Log("music %u%s, heap free %lu KB", want - 1, sUseAlt && sMapAlt ? " (sister song)" : "",
                (unsigned long)Log_HeapFreeKb());
        sPlaying = want;
        sPutOut = false;
        sLoops = 0;
        sPos = 0;
        sHeard = 0;
        sOut = 0;
        sIn = 1;
        Volume(0, 1);
        return;
    }
    if (sOut) {                                     // it came back to the track that was fading: back up
        sOut--;
        Volume(FADE_OUT - sOut, FADE_OUT);
        return;
    }
    if (sIn) {
        Volume(sIn, FADE_IN);
        sIn = sIn >= FADE_IN ? 0 : sIn + 1;
    }
}

void Music_Scene(u16 track) { sSceneTrack = track; }
