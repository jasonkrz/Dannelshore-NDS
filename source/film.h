#pragma once
#include <nds.h>
// The story films: nitrofs film/<name>.flm (tools/pack_films.py), full screen on top, lines below.
bool Film_PlayFile(const char *path, u32 skip); // Film_Play's body: any FLM in nitrofs, and the keys that skip it (the title's intro)
bool FilmLoop_Open(const char *path);   // the title's loop (title/loop.flm), a frame at a time, round and round, no sound
u32 FilmLoop_Fps(void);
bool FilmLoop_Next(const u8 *front, u8 *back, u16 *pal);    // the next frame into `back` (a VRAM half) from `front`; true: pal changed
void FilmLoop_Close(void);
bool Film_Play(const char *name);       // blocking; false = no such film (nothing changed). Leaves the top screen black
void Film_Request(const char *name);    // play it at the main loop's next safe point (Film_RunPending)
bool Film_Pending(void);
void Film_RunPending(void);             // save, play, put the map back as it was (main loop, where maps change)
typedef struct { s32 x, y; u32 level; } WorldAt;
WorldAt Film_LeaveWorld(void);          // save, then the map and its bosses' art out of memory ...
void Film_BackToWorld(WorldAt at);      // ... and back, as it was (main loop only)
bool Film_Unlocked(int i);              // gFilms[i] (content/films.json): the Story tab lists it to watch again
