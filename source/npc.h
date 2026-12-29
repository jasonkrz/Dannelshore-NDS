// NPCs: non-hostile characters placed per map (content/maps.json "npcs",
// content/npcs.json). Walk up to one and a talk cue bobs over its head on the
// top screen while the bottom header shows an "A Talk" chip; A (or tapping the
// chip) opens the speech bubble page on the bottom screen.
#pragma once
#include <nds.h>
#include "gen/assets.h"

void Npc_Init(void);                 // cue bubble gfx (once)
void Npc_LoadMap(u32 levelId);       // drop the old map's NPCs, load this map's
void Npc_UnloadAll(void);            // map change: give back palettes before the next map loads
void Npc_Update(void);               // animation + who is in talking range
void Npc_Draw(void);

int  Npc_Near(void);                 // index of the NPC in range on this map, -1 if none
int  Npc_NearDx(void);               // px from the hero to that NPC (-1: none)
int  Npc_Shown(void);                // NPCs standing on this map now (nametag.c)
const NpcPlace *Npc_ShownPlace(int i);   // ... the i-th one's placement (npc, feet x / y)
// the gNpcLines an NPC would say now, reactive ones (what you did: a flag, a quest, your class) first
int  Npc_LinesNow(const NpcData *n, u16 *out, int max, int *reactive);
int  Npc_Keeper(int opens);          // whose page of that kind is open (NpcOpens): who was talked to, -1 nobody keeps one
const NpcData *Npc_NearData(void);   // NULL if none

void Npc_StartTalk(void);            // talk to the NPC in range (opens the bubble page)
void Npc_StartVision(int npc);       // talk to an NPC who isn't on the map (npcs.json vision: Leira's mist, vision.c)
void Npc_EndTalk(void);              // called by the bubble page when it closes
bool Npc_SayOnce(const char *line);  // the NPC in range says this one line (Mischief Night's eggs)
bool Npc_SayObject(const char *name, const char *text);   // a thing that is no NPC (a signpost) says this
extern const char *gTalkOnce;        // ... the line, while its bubble is up (ui_talk.c)
bool Npc_Talking(void);
bool Npc_Prop(int i);                // a prop a scene moves (npcs.json opens 'prop')
int  Npc_Count(void);               // NPCs on this map
bool Npc_HereNamed(const char *name); // someone of that name stands on this map (a scene's companion stays put)
bool Npc_StandsNear(s32 x, s32 r);    // an NPC stands within r px of x
u16 *Npc_CueGfx(void);             // the "..." talk-bubble sprite (townsfolk chatter too)
void Npc_Pos(int i, s32 *x, s32 *y);   // feet, px
void Npc_ArtBox(int i, s32 *l, s32 *t, s32 *r, s32 *b);   // world px box of what is drawn (frame 0; r, b exclusive-ish)
// the world map's Lead: an arrow over the
// portal that starts the way to this level, map after map until you're there (-1: off; a shut gate on every
// way: as far as the gate). False: no way there.
bool Npc_LeadTo(int level);
int  Npc_Lead(void);                // the level it leads to, -1 none
int  Npc_PortalIcons(int k);        // how many marks stand over this map's k-th portal (0..2: the lead's over the pin)
int  Npc_LeadHop(void);             // this map's portal the lead / the tracked quest's way starts with, -1 none (hud.c)
int  Npc_TrackHop(void);
bool Npc_Tracked(int i);            // the tracked quest wants this NPC now
bool Npc_StoryPlace(const NpcPlace *pl);     // the story has them there now (flags and quests only)
bool Npc_PlaceShown(const NpcPlace *p);   // that place's NPC stands there now (story flags, a boss up, an event)
int  Npc_Mark(int i);               // quest mark over it: -1 none, 0 "!" (quest for you), 1 "?" (turn in)
const NpcData *Npc_TalkData(void);   // NPC being talked to (NULL if none)
// Story NPCs gated by a flag (maps.json npcs "if" / "unless": the old priest who becomes Leira): call after
// flags change; this map's NPCs are re-placed once no one is talking. Npc_Refresh: right now (a scene, after a fade).
void Npc_FlagsChanged(void);
void Npc_Refresh(void);
bool Npc_ExtraMarksInUse(void);   // a town using quest marks 3-8 (OAM 112-117)
// a festival's garland is up over this map's bulletin board (it keeps OAM_GADGET_LAST)
bool Npc_DecorOn(void);
// a scene's pacing NPC (scene.c SC_PACE): walks range px either side of their place and back; range 0 walks
// them home (Npc_PaceBusy until there). Npc_PlaceDx: how far that place's NPC stands off it now (its name tag follows).
void Npc_Pace(int npc, int range);
bool Npc_PaceBusy(void);
void Npc_PaceStop(void);
void Npc_PaceHome(void);            // a scene's end: the pacer walks home (Npc_PaceStop: at once)
s32  Npc_PlaceDx(const NpcPlace *p);

// (cutscenes) a scene's staging (scene.c): NPCs walk off their place by dx px (Npc_StageBusy until
// there), face left / right / the hero (0), hide for the scene; an emote ('!', '?', '.' = "...") pops over one
// (index, -1 = the hero) for a while; up to NPC_ACTOR_MAX scene-only actors wearing any NPC's look (Npc_ActorLook
// swaps it). Npc_ActorsOff ends it all: the map's NPCs home again.
#define NPC_ACTOR_MAX 2
int  Npc_StageIndex(int npc);       // sNpc index of that NPC standing here (-1: not here)
bool Npc_Scenery(int i);         // a thing in the picture (npcs.json "scenery")
int  Npc_ActorIndex(int slot);
void Npc_StageWalk(int i, int dx);
bool Npc_StageBusy(void);
void Npc_StageFace(int i, int dir);
void Npc_StageHide(int i, bool hide);
void Npc_StageStep(int i, int px);       // towards the hero, stopping short; < 0: backing away, facing them
// plays that person's gesture g (0 / 1; npcs.json's cast, tools/npc_cast.py) once, then they stand again.
// -> frames until its pose is reached (0: they have none)
int  Npc_StageGesture(int i, int g);
void Npc_StageLeave(int i, int px);      // turned round, px further from the hero
void Npc_StageSettle(void);
bool Npc_StageHidden(int i);
void Npc_StageRun(int i, int on);    // 1 half as fast again, 2 twice as fast from here on
void Npc_StageAway(int i, int dir, s32 hx);   // out of the picture the hero will be in at hx
void Npc_StageBack(int i, int dir);  // and home again from that side
void Npc_StageExit(int i, int dir);      // walks off past the screen's edge and is hidden there (dir 0: away from the hero)
void Npc_StageEnter(int i);              // starts past the edge, walks to where it stands
bool Npc_RefreshSeen(void);              // a refresh would make someone in sight come or go
void Npc_StagePose(int i, int a);        // SC_POSE: the file's steps first | count << 6 | loop << 12; 0: stands again
void Npc_StageClimb(int i, int px);      // up a ladder, hand over hand (< 0: down)
void Npc_StageFall(int i, int side, int px);   // side -1 / 1: topples over on its foot; else px down, turning
void Npc_StageHome(int i);               // shown again: walks back to its place
bool Npc_StagePos(int i, s32 *x, s32 *y);
void Npc_Emote(int i, char ch, int frames);
bool Npc_StageRoom(void);                   // a sprite palette free for whoever a scene brings on; false = none to be had
int  Npc_ActorOn(int slot, int look, s32 x, s32 y);
int  Npc_ActorLook(int slot, int look);
void Npc_ActorsOff(void);
