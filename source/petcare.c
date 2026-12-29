// Animal Training's state: see petcare.h. The scene is ui_petcare.c.
#include "petcare.h"
#include <string.h>
#include <time.h>

#include "life.h"
#include "player.h"
#include "save.h"
#include "gen/assets.h"
#include "gen/tables.h"

_Static_assert(sizeof(PetCareSave) == 648, "PetCareSave is v82's layout");

static PetCareSave P;

const char *const gTrickName[TRICK_COUNT] = { "Sit", "Jump", "Spin", "Roll Over", "Play Dead", "Dance" };
const u8 gTrickSkillLv[TRICK_COUNT] = { 1, 5, 12, 20, 30, 40 };
const char *const gPersName[PERS_COUNT] = { "Playful", "Shy", "Lazy", "Proud", "Greedy", "Gentle" };

#define SETUP 0x8000

static bool Ok(int id) { return id >= 0 && id < COMPANION_COUNT; }

// a pet's first care: a fair mood to start from
static void Setup(int id)
{
    if (P.tricks[id] & SETUP)
        return;
    P.tricks[id] = SETUP;
    P.mood[id] = 160;
    P.bond[id] = 0;
    P.need[id] = (6 << 4) | 8;
}

// fixed per pet (its key's hash), so the same pet always acts the same way
int PetCare_Personality(int id) { return Ok(id) ? (int)((gCompanions[id].hash >> 7) % PERS_COUNT) : 0; }

u8 PetCare_Mood(int id) { if (!Ok(id)) return 0; Setup(id); return P.mood[id]; }
u8 PetCare_Bond(int id) { if (!Ok(id)) return 0; Setup(id); return P.bond[id]; }
u8 PetCare_Clean(int id) { if (!Ok(id)) return 0; Setup(id); return P.need[id] >> 4; }
u8 PetCare_Full(int id) { if (!Ok(id)) return 0; Setup(id); return P.need[id] & 15; }

int PetCare_Trick(int id, int trick)
{
    return Ok(id) && trick >= 0 && trick < TRICK_COUNT ? (P.tricks[id] >> (2 * trick)) & 3 : 0;
}

void PetCare_SetTrick(int id, int trick, int lv)
{
    if (!Ok(id) || trick < 0 || trick >= TRICK_COUNT)
        return;
    Setup(id);
    if (lv > 3) lv = 3;
    P.tricks[id] = (u16)((P.tricks[id] & ~(3u << (2 * trick))) | ((u32)lv << (2 * trick)));
}

static u8 Clamp(int v, int lo, int hi) { return (u8)(v < lo ? lo : v > hi ? hi : v); }

void PetCare_AddMood(int id, int d) { if (Ok(id)) { Setup(id); P.mood[id] = Clamp(P.mood[id] + d, 0, CARE_MOOD_MAX); } }
void PetCare_AddBond(int id, int d) { if (Ok(id)) { Setup(id); P.bond[id] = Clamp(P.bond[id] + d, 0, 255); } }

void PetCare_AddClean(int id, int d)
{
    if (!Ok(id)) return;
    Setup(id);
    P.need[id] = (u8)((Clamp((P.need[id] >> 4) + d, 0, CARE_NEED_MAX) << 4) | (P.need[id] & 15));
}

void PetCare_AddFull(int id, int d)
{
    if (!Ok(id)) return;
    Setup(id);
    P.need[id] = (u8)((P.need[id] & 0xF0) | Clamp((P.need[id] & 15) + d, 0, CARE_NEED_MAX));
}

// Every 10 real minutes: each pet you have that has been cared for loses a point of mood (not under the floor);
// every 30 min a point of fullness, every hour a point of cleanliness, every 12 h a point of bond. Levels and tricks
// never drift. A clock set back just restarts the count.
#define TICK_S 600
void PetCare_Drift(void)
{
    u32 now = (u32)time(NULL);
    if (!P.careAt || now < P.careAt) {
        P.careAt = now;
        return;
    }
    u32 n = (now - P.careAt) / TICK_S;
    if (!n)
        return;
    P.careAt += n * TICK_S;
    if (n > 72 * 14)                                // two weeks: everything is at its floor long before
        n = 72 * 14;
    bool crook = Life_ToolKnob(LIFE_TRAINING, LTK_LEGEND) == LEG_CROOK;   // (fork CE) the Old Shepherd's Crook
    for (u32 k = 0; k < n; k++) {
        P.tick = (u8)((P.tick + 1) % 72);
        for (int id = 0; id < COMPANION_COUNT; id++) {
            if (!(P.tricks[id] & SETUP))
                continue;
            if (P.mood[id] > CARE_MOOD_FLOOR && !crook)
                P.mood[id]--;
            if (P.tick % 3 == 0 && (P.need[id] & 15))
                P.need[id]--;
            if (P.tick % 6 == 0 && (P.need[id] >> 4))
                P.need[id] -= 16;
            if (P.tick == 0 && P.bond[id])
                P.bond[id]--;
        }
    }
}

// Care EXP grows with the skill (a higher trainer gets more from the same session): x1 at 1 .. x3.5 at 50
bool PetCare_SkillExp(u32 exp)
{
    u32 lv = gLife.level[LIFE_TRAINING];
    exp = exp * (u32)Life_ToolKnob(LIFE_TRAINING, LTK_CARE) / 100;    // the brush
    return Life_AddExp(LIFE_TRAINING, exp * (20 + lv) / 20);
}

// 2 at Animal Training 1, one more every 6 levels, 10 from 49
int Companion_LevelCap(void)
{
    int c = 1 + (gLife.level[LIFE_TRAINING] + 5) / 6;
    return c > COMP_LEVEL_MAX ? COMP_LEVEL_MAX : c < 2 ? 2 : c;
}

void PetCare_Capture(PetCareSave *s) { *s = P; }

void PetCare_Apply(const PetCareSave *s)
{
    P = *s;
    PetCare_Drift();
}

void PetCare_Reset(void) { memset(&P, 0, sizeof P); }
