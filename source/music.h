// The zone soundtrack: which tracker module plays where, and the crossfades between them.
// Tracks: audio/music/*.xm from tools/music/zone_xm.py (the approved Sonic Pi drafts); the table:
// source/gen/music.c (assets_test/music/zones/music_map.json). The title + character select keep "Wisplight"
// (title.c); from the first map on, this picks the music.
#pragma once
#include <nds.h>

// soundbank MOD_* + 1, 0 = none (keep what's playing)
// (room to breathe) rest: after a few loops the song fades, a rest
// of quiet, then `alt` (its sister song, fields only) or the same song again. Rooms, dungeons, arenas: never.
enum { MUSIC_REST_NONE, MUSIC_REST_FIELD, MUSIC_REST_TOWN };
typedef struct { u16 zone, track, boss, alt; u8 rest; } MusicZone;   // a zone or room (by zone number); boss: its arena's
typedef struct { u16 track, boss; } MusicDungeon;           // [DUNGEON_COUNT] its floors, its bosses
typedef struct { u8 event; u16 zone, track; } MusicEvent;   // while gEvents[event] runs, `zone` plays `track`
typedef struct { u16 zone, quest, track; } MusicQuest;      // while gQuests[quest] is under way, `zone` plays `track`
extern const MusicZone gMusicZones[];
extern const u16 gMusicZoneCount;
extern const MusicDungeon gMusicDungeons[];
extern const MusicEvent gMusicEvents[];
extern const u16 gMusicEventCount;
extern const MusicQuest gMusicQuests[];
extern const u16 gMusicQuestCount;
extern const u16 gMusicBoss, gMusicDread, gMusicMinigame;
extern const u16 gMusicPlague[][2];   // a song -> its plagued variant (gen/music_plague.c)
extern const u16 gMusicPlagueCount;

void Music_OnMap(u32 level);    // the map's track (Game_ChangeMap, and the first map after the character select)
void Music_Tick(void);          // once a frame: a boss up -> its track; the event minigame screens; the fades; the rests
void Music_Duck(bool on);       // someone is talking: the music 4 dB down (the NPC voices, sfx.c)
bool Music_Resting(void);       // (debug) the field is in one of its quiet spells
bool Music_EvictHold(void);               //  for a load: the song stays out 20 s even under a boss
bool Music_BossSong(void);
void Music_RoomAgain(void);              // a fallen boss's art is out: the next song needn't wait
void Music_PageClosed(void);             // a page is gone: a song put out for its picture may come back now
void Music_FilmOver(void);              // a film is over and its memory free: the song after a second, not after 20
bool Music_Evict(void);         // low memory: the song unloaded, a quiet spell (false: none loaded)
// (cutscenes) a scene's own song, crossfaded in (MOD_* + 1); 0: the map's again
void Music_Scene(u16 track);
// an update downloads or installs: no song in RAM (the heap goes to the update) until released
void Music_Hold(bool on);
// (zone endings: maps.json "music_if", pack_assets) a town plays another tune once a story flag is set
typedef struct { u16 zone; u8 flag; u16 track; } MusicFlag;
extern const MusicFlag gMusicFlags[];
extern const u16 gMusicFlagCount;
