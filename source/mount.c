#include "mount.h"
#include "testmode.h"
#include <stdio.h>
#include <string.h>

#include "fixed.h"
#include "feel.h"
#include "fx.h"
#include "gfx.h"
#include "mob.h"
#include "grist.h"
#include "player.h"
#include "rep.h"
#include "save.h"
#include "skill.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

_Static_assert(MOUNT_COUNT <= 64 && MOUNT_COUNT <= MOUNT_SAVE_MAX + MOUNT_SAVE_MORE, "mounts: owned mask is 64 bits");

static u64 sOwned;              // bit per gMounts index (64)
static s8 sActive = -1;
#define MOUNT_COOLDOWN (60 * 60)    // frames a bolted mount needs before you can ride again
#define REMOUNT_FRAMES (60 * 3)     // quiet after a fight before you climb back on
static bool sOnFoot;                // off it to fight (no Mounted Combat), back on after REMOUNT_FRAMES
static u16 sFootTimer, sCooldown;
static s32 sMountHp = -1;           // -1 = full (its max follows your max HP)
static u8 sHealTick;
static bool sHere;              // its sprite is loaded on this map
static u8 sAnim = 0xFF, sStep;
static s32 sAcc;                    // the move cycle's clock, 256 per frame at the creature's own pace
static const s8 kHop[] = { -2, -4, -6, -7, -7, -6, -4, -2, 0, 1, 1, 0 };   // the rider's hop up, px
static u8 sHop;                     // frames of it left
#define REAR_FRAMES 18              // a hit while riding: flinch + rear (Mount_Draw)
static u8 sRear, sLastInvuln;
static s32 sTilt;                   // the creature's lean now, 1/8 degree, + = nose up
static u16 sBreath;                 // Mount_Bob's slow idle rock

int Mount_ForTown(int town)
{
    if (town < 0 || town >= REP_TOWN_COUNT)
        return -1;
    for (int m = 0; m < MOUNT_COUNT; m++)
        if (gMounts[m].town == gRepTowns[town].hash)
            return m;
    return -1;
}

static int TownOf(int m)
{
    for (int t = 0; t < REP_TOWN_COUNT; t++)
        if (gRepTowns[t].hash == gMounts[m].town)
            return t;
    return -1;
}

bool Mount_Owned(int m) { return m >= 0 && m < MOUNT_COUNT && ((sOwned >> m) & 1); }
int Mount_Active(void) { return sActive; }

bool Mount_CanBuy(int m)
{
    return m >= 0 && m < MOUNT_COUNT && !Mount_Owned(m) && Rep_Tier(TownOf(m)) >= gMounts[m].tier &&
           gPlayer.meso >= gMounts[m].price;
}

static void Load(void)
{
    sHere = sActive >= 0 && Mobs_LoadArt(gMounts[sActive].species);
    sAnim = 0xFF;
}

void Mount_Ride(int m)
{
    if (m >= 0 && !Mount_Owned(m))
        return;
    if (m >= 0 && m == sActive && sCooldown) {          // it bolted: it comes back by itself
        char c[56];
        snprintf(c, sizeof c, "Your %s is still calming down (%u s)", gMounts[m].name, Mount_CooldownSecs());
        Ui_Toast(c, TC_MUTED);
        return;
    }
    bool was = Mount_Riding();
    if (m != sActive) {                                 // another mount: rested, unhurt
        sMountHp = -1;
        sCooldown = 0;
        // the one you got off gives its sprite slot back (switching Grist mounts in a busy town ran out),
        // unless this map's monsters are the same creature, or it's a player form (always loaded)
        if (sActive >= 0 && sHere) {
            MobId old = gMounts[sActive].species;
            bool used = m >= 0 && gMounts[m].species == old;
            for (int i = 0; i < gMobCount && !used; i++)
                used = gMobs[i].species == old;
            used = used || Skill_IsFormSpecies(old);
            if (!used) {
                Gfx_Hide(OAM_MOUNT);
                Gfx_DropMob(old);
            }
        }
    }
    sOnFoot = false;
    sActive = (s8)m;
    Load();
    if (m < 0 && was)                               // stepping down: a puff where it stood
        Fx_Spawn(FX_DUST, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 6, true);
    if (m >= 0 && sHere)
        sHop = sizeof kHop;                         // swinging up into the saddle
    char b[48];
    if (m < 0)
        snprintf(b, sizeof b, "You walk on foot");
    else if (!sHere)
        snprintf(b, sizeof b, "No room for your %s here", gMounts[m].name);
    else
        snprintf(b, sizeof b, "Riding your %s", gMounts[m].name);
    Ui_Toast(b, m >= 0 && sHere ? TC_GREEN : TC_MUTED);
    if (m >= 0 && sHere)
        Fx_Spawn(FX_DUST, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 6, false);
    Save_RequestSoon();
}

bool Mount_Buy(int m)
{
    if (!Mount_CanBuy(m))
        return false;
    gPlayer.meso -= gMounts[m].price;
    sOwned |= 1ull << m;
    Ui_HeaderDirty();
    Mount_Ride(m);
    return true;
}

void Mount_Grant(int m)
{
    if (m < 0 || m >= MOUNT_COUNT)
        return;
    sOwned |= 1ull << m;
    Ui_HeaderDirty();
    Mount_Ride(m);
}

bool Mount_Riding(void)
{
    return sActive >= 0 && sHere && !sOnFoot && !sCooldown && Skill_FormSpecies() == MOB_NONE &&
           gPlayer.state != PS_ROPE;
}

// ---- a mount that can be hurt, and fighting from it
s32 Mount_MaxHp(void)
{
#ifdef DEBUG_MOUNT_FRAIL
    return sActive >= 0 ? 1 : 0;                        // ./build.sh EXTRA_CFLAGS=-DDEBUG_MOUNT_FRAIL: one hit bolts it
#else
    return sActive >= 0 ? Player_MaxHp() * gMounts[sActive].hpPct / 100 : 0;
#endif
}
s32 Mount_Hp(void) { return sMountHp < 0 ? Mount_MaxHp() : sMountHp; }
u16 Mount_CooldownSecs(void) { return (u16)((sCooldown + 59) / 60); }

static void Bolt(void)
{
    char b[64];
    snprintf(b, sizeof b, "Your %s bolts! Back in %d s", gMounts[sActive].name, MOUNT_COOLDOWN / 60);
    Ui_Toast(b, TC_RED);
    Fx_Spawn(FX_DUST, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 6, gPlayer.facing < 0);
    sCooldown = MOUNT_COOLDOWN;
    sMountHp = 0;
    sOnFoot = false;
}

s32 Mount_TakeHit(s32 dmg)
{
    if (!Mount_Riding() || dmg <= 0)
        return dmg;
    s32 take = dmg * gMounts[sActive].guard / 100;     // its share of the blow (rarer mounts take more of it)
    sMountHp = Mount_Hp() - take;
    if (sMountHp <= 0)
        Bolt();
    return dmg - take;
}

void Mount_OnAttack(void)
{
    if (sActive < 0 || !sHere || sCooldown || gGristRank[GU_MOUNTED_COMBAT])
        return;
    if (!sOnFoot) {                                     // swing down to fight; climb back on once it's quiet
        sOnFoot = true;
        Fx_Spawn(FX_DUST, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 6, gPlayer.facing < 0);
    }
    sFootTimer = REMOUNT_FRAMES;
}

// every frame (from Mount_Draw): the cooldown, healing, and climbing back on after a fight
static void Tick(void)
{
    if (gTest.mountCycle) {                             // test mode: every mount in turn (seat checks)
        static u16 sCycle;
        if (++sCycle >= gTest.mountCycle * 60) {
            sCycle = 0;
            int m = sActive < 0 ? 0 : (sActive + 1) % MOUNT_COUNT;
            sOwned |= 1ull << m;
            Mount_Ride(m);
        }
    }
    if (sActive < 0)
        return;
    if (sCooldown && --sCooldown == 0) {
        char b[48];
        snprintf(b, sizeof b, "Your %s is back", gMounts[sActive].name);
        Ui_Toast(b, TC_GREEN);
        if (sHere)
            sHop = sizeof kHop;
    }
    if (++sHealTick >= 60) {                            // a share of its health back every second, more at rest
        sHealTick = 0;
        s32 mx = Mount_MaxHp(), hp = Mount_Hp();
        if (hp < mx)
            sMountHp = hp + mx * (Mount_Riding() ? 1 : 4) / 100 + 1 > mx ? mx : hp + mx * (Mount_Riding() ? 1 : 4) / 100 + 1;
    }
    if (sOnFoot && sFootTimer && --sFootTimer == 0) {
        if (gPlayer.state == PS_GROUND && sHere && !sCooldown) {
            sOnFoot = false;                            // back in the saddle
            sHop = sizeof kHop;
            Fx_Spawn(FX_DUST, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 6, gPlayer.facing < 0);
        } else {
            sFootTimer = 30;                            // mid-air / on a rope: try again in a moment
        }
    }
}

s32 Mount_Seat(void) { return Mount_Riding() ? gMounts[sActive].seat : 0; }
s32 Mount_SeatX(void)                               // the art faces left: its tail is to the right unless flipped
{
    return Mount_Riding() ? (gPlayer.facing > 0 ? -gMounts[sActive].seatX : gMounts[sActive].seatX) : 0;
}
u8 Mount_Speed(void) { return Mount_Riding() ? gMounts[sActive].speed : 0; }
// the rider's rock with the stride: down a pixel on every other frame of the mount's move cycle, a
// slow 1 px breath while it stands, nothing in the air
s32 Mount_Bob(void)
{
    if (!Mount_Riding())
        return 0;
    if (sHop)                                       // mounting: up, then down into the saddle
        return kHop[sizeof kHop - sHop];
    if (gPlayer.state == PS_AIR)
        return 0;
    if (sAnim == ANIM_MOVE)
        return (sStep & 1) ? 1 : 0;
    return ((sBreath >> 5) & 1) ? 1 : 0;
}

void Mount_OnMapChange(void)
{
    Load();                                         // mob slots are per map: load its sprite again
}

// The rider sits in front of the creature (player.c Player_RiderInFront). The creature then draws in a free summon
// sprite (73..78: behind the rider, but still behind the skill effects, projectiles and quest marks too:
// the first version swapped the rider into OAM_MOUNT, in front of all of those). All six summons out: the old swap,
// the rider in OAM_MOUNT and the creature in OAM_PLAYER. Its frames always stream through OAM_MOUNT's cell.
int Mount_CreatureOam(void)
{
    return Mount_Riding() && Player_RiderInFront() ? Skill_FreeSummonOam() : -1;
}

void Mount_Draw(void)
{
    Tick();                                         // cooldown / healing / back on after a fight: even off it
    static int sLastOam = OAM_MOUNT;
    int behind = Mount_CreatureOam();
    int oam = !Player_RiderInFront() ? OAM_MOUNT : behind >= 0 ? behind : OAM_PLAYER;
    if (oam != sLastOam) {                          // the sprite it leaves: the rider or a summon takes it back
        if (sLastOam != OAM_PLAYER)
            Gfx_Hide(sLastOam);
        sLastOam = oam;
    }
    if (!Mount_Riding()) {
        Gfx_Hide(OAM_MOUNT);                        // (the player draws itself in OAM_PLAYER again)
        return;
    }
    sBreath++;
    if (sHop)
        sHop--;
    MobId sp = gMounts[sActive].species;
    const MobGfx *g = Gfx_Mob(sp);
    const Player *p = &gPlayer;
    // hit while riding: the creature flinches (its own hit frame) and rears for a moment
    if (p->invuln > sLastInvuln + 40)               // a real hit's i-frames (90), not a dodge's (30)
        sRear = REAR_FRAMES;
    sLastInvuln = p->invuln;
    if (sRear)
        sRear--;
    u8 want = p->state == PS_AIR ? ANIM_JUMP : p->body.vx != 0 ? ANIM_MOVE : ANIM_STAND;
    if (sRear > REAR_FRAMES / 2 && g->hdr.anims[ANIM_HIT].count)
        want = ANIM_HIT;
    if (!g->hdr.anims[want].count)
        want = want == ANIM_JUMP ? ANIM_STAND : ANIM_STAND;
    const AnimRange *r = &g->hdr.anims[want];
    if (!r->count) {
        Gfx_Hide(oam);
        return;
    }
    if (want != sAnim) {
        sAnim = want;
        sStep = 0;
        sAcc = 0;
    }
    // the stride keeps pace with the ground: the move cycle runs at the ratio of how fast you're going to
    // how fast the creature walks on its own (Speed+, Mount Spd, Stag's Stride: no more skating), 0.5x..2.5x
    s32 rate = 256;
    if (want == ANIM_MOVE && gMobStats[sp].speed > 0) {
        rate = (s32)(abs_s32(p->body.vx) * 256 / gMobStats[sp].speed);
        rate = rate < 128 ? 128 : rate > 640 ? 640 : rate;
    }
    sAcc += rate;
    if (sAcc >= (s32)g->delay[r->first + sStep] * 256) {
        sAcc = 0;
        if (++sStep >= r->count)
            sStep = 0;
    }
    u8 frame = g->seq[r->first + sStep];
    bool flip = p->facing > 0;                      // source art faces left, like the player's
    s32 ox = flip ? g->hdr.w - g->hdr.originX : g->hdr.originX;
    s32 sx, sy;
    bool vis = Gfx_ToScreen(FX_INT(p->body.x) - ox, Body_DrawFeet(&p->body) - g->hdr.originY, g->hdr.w, g->hdr.h, &sx, &sy);
    bool blink = p->invuln && (p->invuln & 4);
    // the lean (1/8 degree, + = nose up): into a gallop by how fast it's going, nose up on the way up a
    // jump and down on the way down, rearing when hit; eased toward the target so it never snaps
    s32 aim = 0;
    if (sRear)
        aim = 80 * sRear / REAR_FRAMES + 16;                    // up to ~12 deg, settling
    else if (p->state == PS_AIR)
        aim = clamp_s32(-p->body.vy * 64 / FX_ONE, -48, 56);    // rising: up to 7 deg, falling: down to 6
    else if (want == ANIM_MOVE)
        aim = -clamp_s32(rate * 24 / 256, 12, 40);              // 1.5..5 deg into the stride
    s32 d = aim - sTilt;
    sTilt += d > 10 ? 10 : d < -10 ? -10 : d;
    // the art faces left: nose up is clockwise facing left, anticlockwise facing right
    Feel_OamRotated(oam, FEEL_AFFINE_MOUNT, sx, sy, SPRITE_PRIO_WORLD, Gfx_MobPal(sp), g->size, SpriteColorFormat_16Color,
                    Gfx_MobFrameIf(OAM_MOUNT, sp, frame, vis && !blink), (u8)g->hdr.w, (u8)g->hdr.h, flip, !vis || blink,
                    flip ? -sTilt : sTilt);
}

void Mount_Capture(u32 owned[MOUNT_SAVE_MAX], u32 *active)
{
    memset(owned, 0, sizeof(u32) * MOUNT_SAVE_MAX);
    for (int m = 0, k = 0; m < MOUNT_COUNT && k < MOUNT_SAVE_MAX; m++)
        if (Mount_Owned(m))
            owned[k++] = gMounts[m].hash;
    *active = sActive >= 0 ? gMounts[sActive].hash : 0;
}

void Mount_Apply(const u32 owned[MOUNT_SAVE_MAX], u32 active)
{
    sOwned = 0;
    sActive = -1;
    for (int m = 0; m < MOUNT_COUNT; m++) {
        for (int k = 0; k < MOUNT_SAVE_MAX; k++)
            if (owned[k] && owned[k] == gMounts[m].hash)
                sOwned |= 1ull << m;
        if (active && active == gMounts[m].hash && Mount_Owned(m))
            sActive = (s8)m;
    }
}

void Mount_CaptureMore(u32 more[MOUNT_SAVE_MORE])
{
    memset(more, 0, sizeof(u32) * MOUNT_SAVE_MORE);
    for (int m = 0, k = 0; m < MOUNT_COUNT && k < MOUNT_SAVE_MAX + MOUNT_SAVE_MORE; m++)
        if (Mount_Owned(m)) {
            if (k >= MOUNT_SAVE_MAX)
                more[k - MOUNT_SAVE_MAX] = gMounts[m].hash;
            k++;
        }
}

void Mount_ApplyMore(const u32 more[MOUNT_SAVE_MORE], u32 active)
{
    for (int m = 0; m < MOUNT_COUNT; m++) {
        for (int k = 0; k < MOUNT_SAVE_MORE; k++)
            if (more[k] && more[k] == gMounts[m].hash)
                sOwned |= 1ull << m;
        if (sActive < 0 && active && active == gMounts[m].hash && Mount_Owned(m))
            sActive = (s8)m;
    }
}

void Mount_AccountCapture(u32 out[MOUNT_ACCOUNT_MAX])
{
    memset(out, 0, sizeof(u32) * MOUNT_ACCOUNT_MAX);
    for (int m = 0, k = 0; m < MOUNT_COUNT && k < MOUNT_ACCOUNT_MAX; m++)
        if (Mount_Owned(m))
            out[k++] = gMounts[m].hash;
}

void Mount_AccountMerge(const u32 in[MOUNT_ACCOUNT_MAX])
{
    for (int m = 0; m < MOUNT_COUNT; m++)
        for (int k = 0; k < MOUNT_ACCOUNT_MAX && in[k]; k++)
            if (in[k] == gMounts[m].hash)
                sOwned |= 1ull << m;
}
