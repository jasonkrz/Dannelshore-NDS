// Mounts (roadmap item 6): a creature you ride, bought from a town once your standing there
// is high enough (content/mounts.json: mob, town, tier, price, speed, seat). Riding adds Speed and is drawn as
// the creature's own sprite with the rider lifted onto its back in MapleStory's sit pose, in front of the
// creature so a leg hangs down its flank (player.c Player_RiderInFront; standing poses keep it over the legs). No riding in a shape-shift form or on ropes. Needs a free mob slot on the map (like the
// Hunter's pet); if there isn't one you walk there. Owned mounts + the one you ride are saved (v23).
#pragma once
#include <nds.h>
#include "data_types.h"

#define MOUNT_SAVE_MAX 16
#define MOUNT_SAVE_MORE 48     // (v70) owned mounts past the 16th: up to 64 in all

typedef struct {
    const char *name;
    u32 hash;               // save key (mounts.json key)
    MobId species;             // MobSpecies
    u32 town;               // FNV-1a of the town's zone key (gRepTowns hash)
    u8 tier;                // RepTier needed to buy it
    u32 price;              // meso
    u8 speed;               // Speed+ while riding
    u8 seat;                // px from the creature's feet up to where the rider sits
    u8 guard;               // % of each hit it takes for you while you ride (rarer = stronger)
    u8 hpPct;               // its health, % of your max HP; at 0 it bolts (MOUNT_COOLDOWN)
    s8 seatX;               // px the rider sits toward its tail (mounts.json "seat_x"): a chibi
                            // creature's back is behind its big head, not over its feet
    u16 grist;              // a Grist mount (the Free Market's Wonder / Seasonal stalls): its price; 0 = a town's
    u32 deed;               // ... its deed item's hash (the icon that stands for it), 0 = none
} MountDef;

int Mount_ForTown(int town);        // gMounts index sold by that gRepTowns town, -1 = none
bool Mount_Owned(int m);
int Mount_Active(void);             // -1 = walking
bool Mount_CanBuy(int m);           // tier reached, not owned, enough meso
bool Mount_Buy(int m);              // pays, owns it, rides it
void Mount_Grant(int m);            // owns it (paid elsewhere: a Grist stall), rides it
void Mount_Ride(int m);             // -1 = get off
bool Mount_Riding(void);            // on its back right now (drawn, Speed counts)
s32 Mount_Seat(void);               // px the rider is lifted (0 = not riding)
s32 Mount_SeatX(void);              // the rider's x offset now (facing taken in): + = right
u8 Mount_Speed(void);               // Speed+ right now (0 unless riding)
int Mount_CreatureOam(void);         // seated rider: the free summon sprite the creature draws in, -1 = none (swap fallback)
s32 Mount_Bob(void);                // px the rider dips with the mount's stride / breath (0 unless riding)
s32 Mount_TakeHit(s32 dmg);         // riding: the mount takes its guard share (may bolt), returns what's left for you
void Mount_OnAttack(void);          // an attack / skill: without Mounted Combat (Grist) you get down to fight
s32 Mount_MaxHp(void);              // the active mount's health (its hp % of your max HP)
s32 Mount_Hp(void);
u16 Mount_CooldownSecs(void);       // a bolted mount: seconds until you can ride again (0 = ready)

void Mount_OnMapChange(void);
void Mount_Draw(void);

void Mount_Capture(u32 owned[MOUNT_SAVE_MAX], u32 *active);
void Mount_Apply(const u32 owned[MOUNT_SAVE_MAX], u32 active);
void Mount_CaptureMore(u32 more[MOUNT_SAVE_MORE]);                 // v70: the owned past the first 16
// the account's mounts (save.c vault v8): every hero rides any mount one of them owns
#define MOUNT_ACCOUNT_MAX (MOUNT_SAVE_MAX + MOUNT_SAVE_MORE)
void Mount_AccountCapture(u32 out[MOUNT_ACCOUNT_MAX]);
void Mount_AccountMerge(const u32 in[MOUNT_ACCOUNT_MAX]);  // owns them too (adds, never takes away)
void Mount_ApplyMore(const u32 more[MOUNT_SAVE_MORE], u32 active); // after Mount_Apply
