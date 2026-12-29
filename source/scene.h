#pragma once
#include <nds.h>

// Cutscenes (placeholder runner, content/scenes.json). Quest_TurnIn queues a quest's scene; Scene_Tick (once a
// frame) starts it after the talk page closes. Scene_Active: the hero takes no input.
void Scene_Queue(int scene);         // two may wait: a zone's ending plays after the quest's own scene
void Scene_Tick(void);
void Scene_DipTick(void);                // each frame: back up from a scene's closing dip to black
bool Scene_Alone(void);                 // a story scene: the field's own monsters aren't drawn (mob.c)
int Scene_HudOff(void);                 // 0: the HUD as usual, 1: a cutscene, no HUD at all, 2: only the minimap off
bool Scene_Active(void);
bool Scene_Uses(int npc);                   // the running scene moves, shows or points at this NPC (npc.c Npc_StageRoom)
// the camera's target while a scene looks at a monster (SC_CAMERA); false = follow the hero
bool Scene_Camera(s32 *x, s32 *y);
// The hero's input while a scene runs (main.c): the scene's scripted act (walk / jump / swing), auto-hunt's own while
// a scene lets it hunt (autoDrives: `in` already holds it), else nothing.
struct PlayerInputDef;
void Scene_Input(void *in, bool autoDrives);
// the white mist (0..16), shared with vision.c so a scene can hand its mist to Leira's talk
void Scene_Mist(int level);
bool Scene_BarsSky(u16 c);          // letterbox up: keep c as the sky to restore (the bars stay black); false if no bars
bool Scene_MistHeld(void);           // the last scene ended with its mist (and actors) left for a vision
void Scene_MistRelease(void);        // the vision is done with them: actors off
extern const u16 gSceneSongs[];      // SC_MUSIC: MOD_* + 1 (source/gen/scene_music.c)
