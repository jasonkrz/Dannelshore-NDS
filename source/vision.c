// Visions (STORY.md section 2: Leira's visits). An NPC marked "vision" in
// content/npcs.json is never placed on a map: when an active quest needs a talk
// with it (or its turn-in) and the quest's other goals are done, the top screen
// fills with white mist, then the speech bubble opens with no name over it.
// When the talk page closes the mist lifts.
//
// PLACEHOLDER: to be replaced by cutscenes for the long, important
// dialogue exchanges (docs/ROADMAP.md "Todo: cutscenes"). Keep the words in quests.json.
#include "vision.h"

#include "bossfight.h"
#include "death.h"
#include "folk.h"
#include "npc.h"
#include "offline.h"
#include "quest.h"
#include "scene.h"
#include "gen/assets.h"

// (cutscenes) a quest with a "vision_scene" plays it first (Leira steps out of the mist in someone's face,
// scene.c); that scene ends with its mist and actor held (mist_hold) and the talk opens straight into it.
enum { V_IDLE, V_IN, V_TALK, V_OUT, V_SCENE };

#define MIST_MAX   12           // BLDY (of 16) while she speaks
#define FADE_STEP  3            // frames per BLDY step

static u8 sState, sLevel, sTimer;
static s16 sNpc = -1;

static void SetMist(int level) { Scene_Mist(level); }   // (one mist for scenes and visions: scene.c keeps the blend)
static s16 sSceneFor = -1;          // the quest whose vision scene has played (once per visit)

// a vision NPC with a quest that wants it now (talk goal ready, or its turn-in)
static int Waiting(void)
{
    for (int n = 0; n < NPC_COUNT; n++) {
        if (!gNpcs[n].vision)
            continue;
        u8 mode;
        if (Quest_ForNpc(n, &mode) >= 0 && (mode == QNPC_TALK || mode == QNPC_TURNIN))
            return n;
    }
    return -1;
}

// (inbox 10) her lines met the quest's last goal, and the same quest is hers to finish: she goes on in the same
// mist. It lifted, she vanished, and a second later it came back without her to ask the question.
static s16 sTalkQ = -1;             // the quest she is giving her lines for (a talk goal), -1 = none
static void Talk(void)
{
    u8 mode;
    int q = Quest_ForNpc(sNpc, &mode);
    sTalkQ = (s16)(mode == QNPC_TALK ? q : -1);
    sState = V_TALK;
    Npc_StartVision(sNpc);
}
static bool GoesOn(void)
{
    u8 mode;
    return sTalkQ >= 0 && !Scene_Active() && !Death_Active() && Quest_ForNpc(sNpc, &mode) == sTalkQ && mode == QNPC_TURNIN;
}

void Vision_Update(u32 frame)
{
    switch (sState) {
    case V_IDLE:
        if (frame % 30 != 15 || Npc_Talking() || Death_Active() || Offline_PageOpen() ||
            BossFight_Casting())
            return;
        sNpc = (s16)Waiting();
        if (sNpc < 0)
            return;
        {
            u8 mode;
            int q = Quest_ForNpc(sNpc, &mode);
            if (q >= 0 && q != sSceneFor && gQuests[q].visionScene != 0xFF) {
                sSceneFor = (s16)q;
                Scene_Queue(gQuests[q].visionScene);
                sState = V_SCENE;
                return;
            }
        }
        sState = V_IN;
        sLevel = 0;
        sTimer = 0;
        return;
    case V_SCENE:                           // its scene first; then straight into the talk, in its mist
        if (Scene_Active())
            return;
        sLevel = MIST_MAX;
        SetMist(sLevel);
        Talk();
        return;
    case V_IN:
        if (++sTimer < FADE_STEP)
            return;
        sTimer = 0;
        SetMist(++sLevel);
        if (sLevel >= MIST_MAX) {
            Folk_Leave();                   // in the mist
            Talk();
        }
        return;
    case V_TALK:                            // the mist breathes while she speaks
        if (!Npc_Talking()) {
            if (GoesOn()) {
                Talk();
                return;
            }
            sState = V_OUT;
            sTimer = 0;
            return;
        }
        if ((frame & 15) == 0)
            SetMist(MIST_MAX - 1 + (int)((frame >> 4) % 3));
        return;
    case V_OUT:
        if (Scene_MistHeld())
            Scene_MistRelease();            // her actor goes with the talk
        if (Scene_Active()) {               // the turn-in's own scene takes the mist from here
            sState = V_IDLE;
            return;
        }
        if (++sTimer < FADE_STEP)
            return;
        sTimer = 0;
        if (sLevel > MIST_MAX)
            sLevel = MIST_MAX;
        SetMist(--sLevel);
        if (sLevel == 0)
            sState = V_IDLE;
        return;
    }
}

bool Vision_Active(void) { return sState != V_IDLE; }
