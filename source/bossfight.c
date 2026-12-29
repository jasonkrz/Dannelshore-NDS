// Two-screen boss fights (WoW-style mechanics). While a boss (boss arenas, dungeon
// bosses) is up near you, the bottom screen shows a boss panel: name, HP, and its cast bar. Every
// 8-12 s the boss winds up a Slam: sparks gather over it on the top screen, and 2-4 numbered runes
// appear on the panel. Tap them in order before the cast bar fills: the Slam is interrupted and the
// boss is stunned. Miss it and the Slam hits for 3x its touch damage. "Hide" puts the panel away
// for this boss (the Slam still comes).
// while a cast winds up the panel can't be put
// away (and comes back if it was), no page opens over it, walking off doesn't end it, and portals, Hearth, return
// scrolls, talks and visions wait (BossFight_Casting). Dying and the lid work as ever; a cast always ends in 4.5 s.
// The panel (not the parchment; MapleStory icons for the mechanics): an arena wall backdrop
// (tools/ui_backdrops.py "boss") with MapleStory's boss HP bar (MobGage: the portrait box + gauge) and charge bar
// (KeyDownBar) baked in; the boss's own sprite in the portrait box; the Slam (Heaven's Hammer) / stunned (Coma)
// icons; the runes are Arcane Symbols (tools/boss_ui_art.py). Text on it is light-on-dark.
// a boss takes turns at its own list of casts (BossFightDef / WorldBossDef .mech, data_types.h MECH_*;
// tools/boss_mechanics_2026_12_09.py), one every 8-12 s; none listed = the Slam as before:
//   ground blows (circle / line / donut / cleave): the zone glows red on the floor for 1.6 s (areafx.c, the skills'
//     area drawing, locked so the hero's own effects wait), then hits everyone still in it; stepping out dodges
//   buster: a "!" over the hero and a cast bar; the blow lands on a hero within BUSTER_REACH px of it (75 % of max HP
//     at its level: Hard Shell's brace saves one from 70 %; never more than 95 %, so a full-HP hero lives); a stun breaks it
//   cast: a long cast bar; any skill hit on it or a stun interrupts it, else a blow wherever you stand
//   trace: a sigil on the bottom panel, traced through its checkpoints in order (generous: TRACE_TOL px, a lifted
//     stylus keeps its place, one checkpoint may be skipped) before the bar fills: interrupted and stunned. Under
//     auto-hunt (or a stylus that never comes) it lands at half strength: no trace, no reward, no wipe
//   gaze: its eye opens; facing it when the bar fills is a blow
// Each cast's name goes up in the top-screen banner, and its bar fills under the top screen's boss bar (hud.c). Its
// enrage timer (enrageS of fighting) shows on the panel; then it's enraged: harder blows, casts closer together.
#include "hardcore.h"
#include "bossfight.h"
#include "boon.h"
#include "spellfx.h"
#include "ailment.h"
#include "log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "areafx.h"
#include "areatitle.h"
#include "autohunt.h"
#include "combat.h"
#include "death.h"
#include "dmgnum.h"
#include "gfx.h"
#include "physics.h"
#include "daylight.h"
#include "feel.h"
#include "fixed.h"
#include "fx.h"
#include "hfx.h"
#include "level.h"
#include "minigame.h"
#include "mob.h"
#include "mobbar.h"
#include "offline.h"
#include "npc.h"
#include "player.h"
#include "scene.h"
#include "sfx.h"
#include "subgfx.h"
#include "testmode.h"
#include "text.h"
#include "ui_common.h"
#include "worldboss.h"
#include "gen/tables.h"
#include "gen/assets.h"

#define NEAR_PX    240                  // a boss this close (x) counts as "your fight"
static u8 sSinceClose = 30;
#define PREFETCH_PX 160                 // (wave 4F) and this much further: its panel's backdrop is read ahead
#define PANEL_Y    40
#define RUNE_R     16                   // the runes: 32 px Arcane Symbols
#define HIDE_X     196
#define HIDE_Y     172
#define HIDE_W     56
// = tools/ui_backdrops.py BOSS_*
#define SLOT_X     9                    // the portrait box's 64x64 slot (box at 4, 42)
#define SLOT_Y     48
#define GAUGE_X    84                   // the MobGage gauge's well (frame 80..252, y 60..80)
#define GAUGE_Y    64
#define GAUGE_W    163
#define GAUGE_H    12
#define CAST_X     118                  // the KeyDownBar's well (frame 116..252, y 98..110)
#define CAST_Y     100
#define CAST_W     132
#define CAST_H     8
#define ICON_X     80                   // the Slam / stunned icon, left of the cast bar
#define ICON_Y     84
#define LINE_X     (ICON_X + 36)        // the status line, over the cast bar
#define LINE_Y     85
#define INFO_Y     118                  // the boss's facts while it isn't casting: what it inflicts / leaves
#define TEXT_ROW0  5                    // tile rows under the header: light-on-dark text
enum { ICON_SLOT_MECH = 0, ICON_SLOT_RUNE0 = 1 };   // SubGfx tree-icon slots
enum { MODE_NONE = -1, MODE_IDLE, MODE_STUN, MODE_CAST, MODE_STAGGER };

static int sBoss = -1, sHidden = -1;
static u16 sNext, sCast, sCastLen, sTick;
static u16 sPower = 300;                // % of touch damage the cast hits for (a phase cast: more)
static const char *sCastName;           // NULL = "Slam"
static u8 sRunes, sHit;
static s16 sRx[4], sRy[4];
static s8 sBad = -1;                    // the rune tapped out of turn: it shakes, ringed red, sBadT frames more
static u8 sBadT;
static bool sOpen;
static bool sWant;                      // the Boss chip was tapped: open over whatever plain page is up
static const LevelInfo *sLevel;         // the map the fight is on

// mechanics
#define TELE_TICKS    96                // a ground blow's warning
#define BUSTER_TICKS  150
#define BIGCAST_TICKS 180
#define GAZE_TICKS    120
#define CIRCLE_R      84                // px round it
#define DONUT_R       60                // safe within this of it
#define LINE_HALF     30
#define BUSTER_REACH  120
#define ROOF_CRUSH    90                // Valderoth's, on the roof
#define ROOF_SPARE    42                // frames over the longest walk out of it: 0.4 s to see it, 0.3 s to spare
#define SPENT_TICKS   60                // after the blow: neither walks nor strikes nor hurts to touch
#define SPENT_ENRAGED 36
#define TRACE_TOL     18                // px from a checkpoint counts
#define REACT_TICKS   80                // (batch 2) the button's moment
#define TETHER_TICKS  180
#define TETHER_FAR    176               // px from it: snapped
#define DOOM_TICKS    300
#define LIGHT_HALF    30                // the doom's light, this either side of its middle
#define SIMON_SHOW    26                // frames each rune flashes
#define SCRUB_N       9
#define REACT_X       84                // the button
#define REACT_Y       128
#define REACT_W       88
#define REACT_H       36
#define TRACE_MAX     32
#define TRACE_X       60                // the sigil's box on the panel
#define TRACE_Y       118
#define TRACE_W       136
#define TRACE_H       62
static u8 sMech = MECH_SLAM, sRot;      // the cast under way; the next in its list
static s32 sZ0, sZ1, sZy, sZc;          // a ground blow's zone (world x), its floor and centre
static bool sBroke;                     // a skill hit the boss this cast (BossFight_OnSkillHit)
static u32 sFightT;                     // frames of this fight (the enrage timer)
static s16 sShownEnrage = -2;
// (Hard Shell "should get one usage per boss") a cheat-death save while a boss is engaged: the boss
// it was spent on (gMobs index; -1 none) and the skill's name. Cleared when that boss dies, on a map change, at death
// and revive; walking out of the boss's reach doesn't clear it.
static int sSaveMob = -1;
static int sLeftMob = -1;               // the boss that left a lingering affliction this fight (ailment.h)
static const char *sSaveName;
static s8 sShownSave;
static u8 sTx[TRACE_MAX], sTy[TRACE_MAX], sTn, sTk, sTkShown;   // the sigil's checkpoints (panel px), done so far
static u8 sSigil;
static u8 sSeq[5], sSeqN, sSeqK;        // (batch 2) simon: the order; tapped so far
static u8 sBx[SCRUB_N], sBy[SCRUB_N];   // scrub: the spatters (0 = rubbed off)
#define POLY_TICKS    170
#define POLY_HITS     4                 // skill hits that break it
#define POLY_SECS     6
#define SURGE_TICKS   110
enum { SURGE_FIREBALL, SURGE_LIGHTNING, SURGE_PLANT, SURGE_SWAP, SURGE_REGEN, SURGE_COUNT };
static const char *const kSurge[SURGE_COUNT] = { "Fireball", "Chain Lightning", "Potted Plant", "Dimension Door", "Regenerate" };
static s8 sSurge = -1;                  // the surge under way (its two blows run as a circle and a line)
static bool sSpelled;                   // spellfx.c draws this cast's blow
static u8 sBreakN;                      // skill hits on it this cast
static const char *const *sSpells;      // its own names (BossMechDef.spells), for the mechanics in sSpellFor
static const u8 *sSpellFor;
static s32 sLight;                      // doom: the light's middle (world x)
// (set 3) stagger, erupting floor, rhythm; a boss's theme (BTHEME_*: names and impacts)
// totem: 1-2 totems rise 72-128 px from it (2 from Lv 50); while one stands, the boss takes half damage.
// Broken in time: it's stunned. Not: it heals TOTEM_HEAL_PCT % of its max HP a totem left standing and strikes (both
// halved under auto-hunt, which goes for the totems first: autohunt.c PickTarget)
#define TOTEM_TICKS    480
#define TOTEM_NEAR     72
#define TOTEM_FAR      128
#define TOTEM_HEAL_PCT 8
#define TOTEM_MAX      2
static s8 sTotem[TOTEM_MAX] = { -1, -1 };   // their mob slots (-1 = none)
#define STAGGER_TICKS 300               // 5 s to land STAGGER_PCT % of its max HP
#define STAGGER_PCT   10
#define ERUPT_TICKS   132               // time to reach a ledge or jump
#define BEATS         6
#define BEAT_GAP      36                // frames between beats
#define BEAT_SPEED    2                 // px a frame along the lane
#define LANE_X0       16
#define LANE_X1       248
#define LANE_Y        150               // the lane's middle
#define RING_X        52                // where a beat is tapped
#define BEAT_WIN      12                // px either side of the ring counts
#define BEAT_START    24
static s32 sStagHp, sStagGoal;          // stagger: its HP at the start, the damage it takes to stagger
static s16 sStagShown = -1;
static u8 sBeat[BEATS];                 // rhythm: 0 coming, 1 hit, 2 missed
static u8 sTheme;
// burrow: it melts, its pool creeps after the hero, stops and glows, and it bursts up there. Under 60 % HP
// the ground gives BURROW_FEINTS strikes of root hands before it comes itself.
#define BURROW_SINK   50
#define BURROW_TRACK  76                // the pool on the move
#define BURROW_TRACK2 46                // ... and on to the next one
#define BURROW_LOCK   56                // it has stopped: the glow
#define BURROW_HALF   58                // px either side it takes (its own body)
#define BURROW_HAND   38                // ... and a strike of the hands
#define BURROW_FEINTS 2
#define BURROW_REACH  116               // px up from its floor: a ledge over it is no shelter
static u8 sFeints;                      // the strikes before it comes up itself
static s32 sPool;                       // the pool (world x)

static const u8 *MechsOf0(const Mob *m, u8 *sigil, u8 *phaseMech, u16 *enrage);
static const u8 *MechsOf(const Mob *m, u8 *sigil, u8 *phaseMech, u16 *enrage)
{
    const u8 *r = MechsOf0(m, sigil, phaseMech, enrage);
    if (gTest.on && gTest.enrageS && *enrage)           // test mode enrage_s=<n>
        *enrage = gTest.enrageS;
    return r;
}

static const u8 *MechsOf0(const Mob *m, u8 *sigil, u8 *phaseMech, u16 *enrage)
{
    *sigil = SIGIL_CIRCLE;
    *phaseMech = MECH_SLAM;
    *enrage = 0;
    sTheme = BTHEME_NONE;
    sSpells = NULL;
    if (m->world && m->world <= WORLD_BOSS_COUNT) {
        const WorldBossDef *w = &gWorldBosses[m->world - 1];
        sTheme = w->theme;
        *sigil = w->sigil;
        *enrage = (u16)(w->enrage10 * 10);
        return w->mech;
    }
    for (int i = 0; i < BOSS_MECH_COUNT; i++)
        if (gBossMechs[i].species == m->species) {
            const BossMechDef *d = &gBossMechs[i];
            sTheme = d->theme;
            sSpells = d->spells;
            sSpellFor = d->mech;
            *sigil = d->sigil;
            *phaseMech = d->phaseMech ? d->phaseMech : MECH_SLAM;
            *enrage = (u16)(d->enrage10 * 10);
            return d->mech;
        }
    return NULL;
}

static bool PanelMech(u8 k)
{
    return k == MECH_SLAM || k == MECH_TRACE || k == MECH_REACT || k == MECH_SIMON || k == MECH_SCRUB
        || k == MECH_STAGGER || k == MECH_RHYTHM;
}
static bool PanelDrawn(u8 k) { return k == MECH_REACT || k == MECH_SIMON || k == MECH_SCRUB || k == MECH_STAGGER || k == MECH_RHYTHM; }
static bool TouchCast(void) { return sCast && PanelMech(sMech); }

static void Pop(void)                   // put the panel away (it stays sOpen until the page turn covers it)
{
    if (sOpen && Ui_CurrentPage() == &gPageBoss)
        Ui_PopPage();
}

static void Draw(void);
static void DrawSigil(void);
static void DrawPanelMech(void);
static s8 sShownMode;

static bool Busy(void)                  // never push over these
{
    const UiPageDef *p = Ui_CurrentPage();
    if ((TouchCast() || sWant) && !Death_Active() && !Offline_PageOpen())   // a cast (the chip) comes over any plain menu page, pushed or not
        return p && p->ownKeys;         // (minigame, talk, death, a scene, the rune pad, the panel itself)
    return Ui_IsPushed() || p == &gPageMinigame || p == &gPageTalk || p == &gPageDeath || p == &gPageAway;
}

bool BossFight_CanOpen(void)
{
    const UiPageDef *p = Ui_CurrentPage();
    return sBoss >= 0 && !sOpen && !Death_Active() && !Scene_Active() && !Npc_Talking() && !(p && p->ownKeys);
}

// Hide set sHidden for as long as this boss lived and nothing ever cleared it: there was no way back
void BossFight_Reopen(void)
{
    if (!BossFight_CanOpen())
        return;
    sHidden = -1;
    sWant = true;
}

bool BossFight_CastBy(int mob) { return sCast && sBoss == mob; }
u8 BossFight_CastMech(int mob) { return BossFight_CastBy(mob) ? sMech : MECH_NONE; }
bool BossFight_Casting(void) { return sCast && sBoss >= 0 && !Death_Active() && !Offline_PageOpen(); }

static void ClearInfo(void)            // the idle facts' lines (a cast's panel draws over this space)
{
    if (sOpen)                          // a cast starts with any page up: it cut a strip out of the scroll page
        Text_FillRect(8, INFO_Y - 1, 244, 2 * TEXT_LINE_H + 2, TC_CLEAR);
}

// the sign over a move: a thin one when the caster is the lesser of two bosses near you (a world or
// festival boss beside another; else one with under 3/4 of the other's max HP)
// a warning of 1.2 s or more: its banner goes again after 0.8 s, whoever casts; the pose under it and the bar say the rest
#define SIGN_BRIEF 72
static void SignBrief(void)
{
    if (SpellFx_On() || sCast >= SIGN_BRIEF)
        AreaTitle_Brief();
}

static void Sign(const Mob *m, const char *line, const char *sub)
{
    bool less = false;
    s32 px = FX_INT(gPlayer.body.x), mine = Mob_MaxHp(m);
    for (u32 i = 0; i < gMobCount && !less; i++) {
        const Mob *o = &gMobs[i];
        if (o == m || !o->boss || o->state >= MS_DIE || abs(FX_INT(o->body.x) - px) >= NEAR_PX)
            continue;
        bool roam = m->world || m->festBoss, oRoam = o->world || o->festBoss;
        less = roam != oRoam ? roam : (s64)mine * 4 < (s64)Mob_MaxHp(o) * 3;
    }
    if (less)
        AreaTitle_WarnSmall(line, sub);
    else {
        AreaTitle_Warn(line, sub);
        AreaTitle_ForCast();
    }
    SignBrief();
}

static void StartCast(const Mob *m, u8 runes)
{
    ClearInfo();
    sSurge = -1;
    sRunes = runes ? runes : (u8)(2 + (m->lv >= 15) + (m->lv >= 30));
    sHit = 0;
    // spread out inside the rune circle (BOSS_ALTAR): a column each, in a shuffled order (picked by tries,
    // two of four came up on top of each other now and then)
    u8 col[4] = { 0, 1, 2, 3 };
    for (int i = sRunes - 1; i > 0; i--) {
        int k = (int)Rng_Range((u32)i + 1);
        u8 t = col[i];
        col[i] = col[k];
        col[k] = t;
    }
    int step = 176 / (sRunes > 1 ? sRunes - 1 : 1);     // 58 px for four: the jitter leaves them 46 apart
    for (int i = 0; i < sRunes; i++) {
        int x = 40 + col[i] * step - 6 + (int)Rng_Range(13);
        sRx[i] = (s16)(x < 40 ? 40 : x > 216 ? 216 : x);
        sRy[i] = (s16)(134 + Rng_Range(19));
    }
    sCastLen = sCast = (u16)(150 + 30 * sRunes);
    Sfx_Play(SND_CAST);                                 // heard, with the eyes on the top screen ...
    sBad = -1;
    if (!sCastName)                                     // ... and read there (a phase cast has the phase's own banner)
        Sign(m, "Slam!", Mob_Name(m));
    if (sOpen)
        Draw();
}

// ------------------------------------------------------------------ mechanics

// the sigils, as polylines on a 0..100 grid (x across the box, y down it); traced from the first point
static const u8 kSigil0[] = { 50,0, 85,14, 100,50, 85,86, 50,100, 15,86, 0,50, 15,14, 50,0 };            // circle
static const u8 kSigil1[] = { 0,10, 25,90, 50,10, 75,90, 100,10 };                                     // zig-zag
static const u8 kSigil2[] = { 50,0, 80,100, 0,36, 100,36, 20,100, 50,0 };                               // star
static const u8 kSigil3[] = { 50,50, 72,8, 96,30, 96,70, 72,92, 50,50, 28,8, 4,30, 4,70, 28,92, 50,50 };  // loop
static const u8 kSigil4[] = { 0,100, 0,20, 25,62, 50,0, 75,62, 100,20, 100,100, 0,100 };               // crown
static const u8 kSigil5[] = { 0,50, 12,10, 25,50, 37,90, 50,50, 62,10, 75,50, 87,90, 100,50 };          // wave
static const u8 kSigil6[] = { 50,50, 62,40, 66,62, 44,72, 30,46, 50,22, 82,30, 92,64, 70,94, 28,92, 6,56, 18,12, 50,2 }; // spiral
static const u8 kSigil7[] = { 10,0, 90,0, 10,100, 90,100, 10,0 };                                       // hourglass
static const u8 *const kSigils[SIGIL_COUNT] = { kSigil0, kSigil1, kSigil2, kSigil3, kSigil4, kSigil5, kSigil6, kSigil7 };
static const u8 kSigilN[SIGIL_COUNT] = { sizeof kSigil0 / 2, sizeof kSigil1 / 2, sizeof kSigil2 / 2, sizeof kSigil3 / 2,
                                         sizeof kSigil4 / 2, sizeof kSigil5 / 2, sizeof kSigil6 / 2, sizeof kSigil7 / 2 };

static void BuildSigil(u8 sigil)        // its checkpoints on the panel: the corners, and one every ~22 px between
{
    const u8 *p = kSigils[sigil < SIGIL_COUNT ? sigil : 0];
    int n = kSigilN[sigil < SIGIL_COUNT ? sigil : 0];
    sTn = 0;
    for (int i = 0; i < n && sTn < TRACE_MAX; i++) {
        int x = TRACE_X + p[i * 2] * TRACE_W / 100, y = TRACE_Y + p[i * 2 + 1] * TRACE_H / 100;
        if (i > 0) {
            int px = sTx[sTn - 1], py = sTy[sTn - 1], dx = x - px, dy = y - py;
            int len = abs(dx) > abs(dy) ? abs(dx) + abs(dy) / 2 : abs(dy) + abs(dx) / 2;
            int steps = (len + 21) / 22;
            for (int k = 1; k < steps && sTn < TRACE_MAX - 1; k++) {
                sTx[sTn] = (u8)(px + dx * k / steps);
                sTy[sTn++] = (u8)(py + dy * k / steps);
            }
        }
        sTx[sTn] = (u8)x;
        sTy[sTn++] = (u8)y;
    }
    sTk = 0;
}

static const char *MechName(u8 k)
{
    static const char *const kName[MECH_COUNT] = { "Slam", "Slam", "Quake", "Pillar", "Ring of Fire", "Cleave",
                                                   "Crush", "Cataclysm", "Sigil", "Gaze", "Lunge", "Tether", "Doom",
                                                   "Runes", "Rot", "Rampage", "Eruption",
                                                   "War Drums", "Totems", "Underfoot", "Polymorph", "Wild Surge" };
    // Moander's avatar has its own words for all of it
    static const char *const kMoander[MECH_COUNT] = {
        "The Reaching", "The Reaching", "Crawling Rot", "Root and Bone", "Come Closer", "Arms of Moander", "Swallowed",
        "All Things End", "Unspoken Name", "Hollow Stare", "It Reaches", "Tangled", "Already Dead", "Old Voices",
        "Rot in the Eyes", "It Hungers", "The Ground Opens", "Heartbeat", "Grave Markers", "Beneath You", "Polymorph", "Wild Surge" };
    if (sSurge >= 0)
        return kSurge[sSurge];
    for (int i = 0; sSpells && i < BOSS_MECHS; i++)
        if (sSpellFor[i] == k && sSpells[i])
            return sSpells[i];
    if (sTheme == BTHEME_MOANDER && k < MECH_COUNT)
        return kMoander[k];
    // (set 3) a themed boss's ground blows: circle, line, donut, cleave, erupting floor
    static const char *const kThemed[BTHEME_COUNT][5] = {
        { NULL },
        { "Blight", "Spore Line", "Rot Ring", "Rot Wave", "Spore Burst" },
        { "Hailfall", "Icicle", "Frost Ring", "Glacier", "Ice Spikes" },
        { "Whirlpool", "Waterspout", "Undertow", "Tidal Wave", "Geyser" },
        { NULL },
        { "Rockfall", "Fissure", "Stone Ring", "Landslide", "Stone Spikes" },      // the council of Ankh
        { "Hammerfall", "Riven Ground", "Iron Ring", "Wide Swing", "Shatter" },
        { "Wild Bloom", "Bramble Line", "Briar Ring", "Petal Storm", "Thornburst" },
        { "Thunderfall", "Lightning", "Storm Ring", "Gale", "Skyfall" },
    };
    int t = k >= MECH_CIRCLE && k <= MECH_CLEAVE ? k - MECH_CIRCLE : k == MECH_ERUPT ? 4 : -1;
    if (t >= 0 && sTheme > BTHEME_NONE && sTheme < BTHEME_COUNT)
        return kThemed[sTheme][t];
    return k < MECH_COUNT ? kName[k] : "Slam";
}

static bool RoofCrush(const Mob *m) { return m->species == MOB_VALDEROTH_BOSS; }
static bool CrushOld(void) { return gTest.on && gTest.crushOld; }
static u16 sSpent;
static int sSpentMob = -1;
u16 BossFight_Planted(int mob)                          // frames till its crushing blow lands, 0: none on the way
{
    return sCast && sMech == MECH_BUSTER && mob >= 0 && sBoss == mob && !CrushOld() ? sCast : 0;
}
bool BossFight_Spent(int mob) { return sSpent && mob == sSpentMob; }
bool BossFight_NoSlow(void) { return BossFight_Planted(sBoss) != 0; }   // none lands on the hero while a crushing blow is on the way

// the ground it hits: out from where the boss called it, along the floor, up and down its ramps, to a wall, a ledge or its reach.
// The mark is drawn from this and the hit reads it
#define CRUSH_N (2 * BUSTER_REACH / AREA_MARK_STEP + 1)
static s16 sCrushY[CRUSH_N];
static int sCrushN;
static bool CrushFloor(s32 x, s32 *y)
{
    if (x < 0 || x >= gLevel.pixelW)
        return false;
    for (int k = 0; k <= 10; k++)
        for (int s = -1; s <= 1; s += 2)
            if (Body_FloorAt(x, *y + s * k) && Level_CollAt(x, *y + s * k - 1) != COLL_SOLID) {
                *y += s * k;
                return true;
            }
    return false;
}
static void CrushGround(s32 bx, s32 feet, s32 reach, s32 half)
{
    s32 y = feet, sx = bx, x1, yl;
    if (!CrushFloor(sx, &y)) {                          // his middle is past the end of a ledge: from the floor his feet are on
        bool on = false;
        for (int d = AREA_MARK_STEP; d <= half + AREA_MARK_STEP - 1 && !on; d += AREA_MARK_STEP)
            for (int s = -1; s <= 1 && !on; s += 2) {
                sx = bx + s * (d < half ? d : half - 2 + (s < 0));      // (the last: the outer foot itself, physics.c StepY)
                on = CrushFloor(sx, &y);
            }
        if (!on)                                        // on no floor of the map (a leap, a moving platform): the ground below
            for (sx = bx; y < gLevel.pixelH && !Body_FloorAt(bx, y); y++) { }
    }
    x1 = sZ0 = sx;
    for (yl = y; sZ0 - AREA_MARK_STEP >= bx - reach && CrushFloor(sZ0 - AREA_MARK_STEP, &yl); )
        sZ0 -= AREA_MARK_STEP;
    for (yl = y; x1 + AREA_MARK_STEP <= bx + reach && CrushFloor(x1 + AREA_MARK_STEP, &yl); )
        x1 += AREA_MARK_STEP;
    sZ1 = x1;
    int mid = (sx - sZ0) / AREA_MARK_STEP;
    sCrushN = (sZ1 - sZ0) / AREA_MARK_STEP + 1;
    yl = y;
    for (int i = mid; i >= 0; i--) {
        CrushFloor(sZ0 + i * AREA_MARK_STEP, &yl);
        sCrushY[i] = (s16)Ramp_DrawY(sZ0 + i * AREA_MARK_STEP, yl);
    }
    yl = y;
    for (int i = mid + 1; i < sCrushN; i++) {
        CrushFloor(sZ0 + i * AREA_MARK_STEP, &yl);
        sCrushY[i] = (s16)Ramp_DrawY(sZ0 + i * AREA_MARK_STEP, yl);
    }
}
static bool CrushHits(void)                             // on the marked ground, or jumping over it (no way out); not on a ledge above
{
    s32 x = FX_INT(gPlayer.body.x);
    if (x < sZ0 || x > sZ1)
        return false;
    s32 up = sCrushY[(x - sZ0) / AREA_MARK_STEP] - Body_DrawFeet(&gPlayer.body);
    return up >= -14 && up <= (gPlayer.body.grounded ? 14 : 110);
}

static u16 RoofCrushTicks(void)                         // across all of it at the hero's own pace (1.35 px a frame), a Slow counted
{
    int pct = 100 + gPlayer.stats.v[STAT_SPEED];
    pct = pct < 50 ? 50 : pct > 100 ? 100 : pct;
    return (u16)(ROOF_SPARE + 2 * ROOF_CRUSH * 10000 / (135 * pct));
}

// every other boss's, on a hero already slowed when it is called: as long as the shorter open way out of it takes
// them, at most CRUSH_LONGEST; 0: no walk to time
#define CRUSH_LONGEST 300
static bool CrushOpen(int d)                            // past that end of it there is ground, or a drop: not a wall
{
    s32 x = d < 0 ? sZ0 : sZ1, y = sCrushY[d < 0 ? 0 : sCrushN - 1];
    for (int i = 0; i < 3; i++) {
        x += d * AREA_MARK_STEP;
        if (x < 8 || x >= gLevel.pixelW - 8)
            return false;
        if (CrushFloor(x, &y))
            continue;
        return Level_CollAt(x, y - 12) != COLL_SOLID && Level_CollAt(x, y - 28) != COLL_SOLID;
    }
    return true;
}
static u16 CrushSlowTicks(void)
{
    if (!Ailment_Has(AIL_SLOW) || !CrushHits())
        return 0;
    s32 px = FX_INT(gPlayer.body.x), l = px - sZ0, r = sZ1 - px;
    bool lo = CrushOpen(-1), ro = CrushOpen(1);
    if (!lo && !ro)
        return 0;
    s32 way = (lo && (!ro || l <= r) ? l : r) + 2, pct = 100 + gPlayer.stats.v[STAT_SPEED];
    s32 t = ROOF_SPARE + way * 10000 / (135 * (pct < 50 ? 50 : pct));
    return (u16)(t > CRUSH_LONGEST ? CRUSH_LONGEST : t);
}

static u16 MechTicks(u8 k)
{
    switch (k) {
    case MECH_BUSTER: return BUSTER_TICKS;
    case MECH_CAST:   return BIGCAST_TICKS;
    case MECH_GAZE:   return GAZE_TICKS;
    case MECH_POLY:   return POLY_TICKS;
    case MECH_SURGE:  return SURGE_TICKS;
    case MECH_TRACE:  return (u16)(240 + 6 * sTn);
    case MECH_REACT:  return REACT_TICKS;
    case MECH_TETHER: return TETHER_TICKS;
    case MECH_DOOM:   return DOOM_TICKS;
    case MECH_SIMON:  return (u16)(SIMON_SHOW * sSeqN + 150 + 30 * sSeqN);
    case MECH_SCRUB:  return 270;
    case MECH_STAGGER: return STAGGER_TICKS;
    case MECH_ERUPT:  return ERUPT_TICKS;
    case MECH_TOTEM:  return TOTEM_TICKS;
    case MECH_BURROW: return (u16)(BURROW_SINK + BURROW_TRACK + BURROW_LOCK + sFeints * (BURROW_TRACK2 + BURROW_LOCK));
    case MECH_RHYTHM: return (u16)(BEAT_START + (BEATS - 1) * BEAT_GAP + (LANE_X1 - RING_X + BEAT_WIN) / BEAT_SPEED + 6);
    default:          return TELE_TICKS;
    }
}

// a blow of pct % of the hero's max HP at the boss's level: less from a boss below the hero, a little more above;
// the early bosses (under Lv 30) a fifth less; enraged x1.25. Never over 95 %: a full-HP hero always lives through one
static s32 MechDamage(const Mob *m, int pct)
{
    int lv = Mob_StatsAt(m->species, m->lv, m->boss)->level;
    int f = 100 + 5 * (lv - (int)gPlayer.level);
    f = f < 40 ? 40 : f > 120 ? 120 : f;
    if (lv < 30)
        f = f * 80 / 100;
    s64 d = (s64)Player_MaxHp() * pct * f / 10000;
    if (!Mob_BossPassSkips(m))
        d = d * Mob_BossDmgPct(lv) / 100 * Mob_BossOwnDmgPct(m->species) / 100;   // the boss pass
                                                        // (mob.c kBossDmgPct) and a gentle boss's own %
    if (m->enraged)
        d = d * 125 / 100;
    s64 cap = (s64)Player_MaxHp() * 95 / 100;
    return (s32)(d > cap ? cap : d < 1 ? 1 : d);
}

static int MechPct(u8 k)
{
    switch (k) {
    case MECH_BUSTER: return 75;
    case MECH_CAST:   return 50;
    case MECH_TRACE:  return 60;
    case MECH_GAZE:   return 35;
    case MECH_REACT:  return 40;
    case MECH_TETHER: return 45;
    case MECH_DOOM:   return 70;
    case MECH_SIMON:  return 55;
    case MECH_SCRUB:  return 40;
    case MECH_STAGGER: return 45;
    case MECH_ERUPT:  return 45;
    case MECH_RHYTHM: return 50;
    case MECH_TOTEM:  return 40;
    case MECH_BURROW: return 62;
    default:          return 38;
    }
}

static void Land(const Mob *m, s32 dmg, const char *cast)   // the blow, and what came of it (the Slam's toasts)
{
    s32 px = FX_INT(gPlayer.body.x), hpWas = gPlayer.hp;
    // a telegraphed blow comes through the blink after an ordinary hit (player.c INVULN_TICKS 90: in a crowd it missed
    // every time); a revive's grace (120) and Hard Shell's save (180) still stand
    if (Death_Active() || gPlayer.hp <= 0)
        return;                                         // (not on the gravestone: B9)
    if (gPlayer.invuln && gPlayer.invuln <= 90)
        gPlayer.invuln = 0;
    bool braced = gPlayer.invuln > 120;                 // Hard Shell's save (INVULN_TICKS * 2) is still on
    bool missed = !braced && Player_Untouchable();      // talking, a scene, a revive's grace, test god mode
    gLastHitBy = m->species;
    Player_TakeHit(dmg, FX_INT(m->body.x));
    braced = braced || (gPlayer.hp > 0 && gPlayer.invuln == 180 && gPlayer.hp < hpWas);   // this blow set it off
    bool hit = gPlayer.hp < hpWas || Death_Active();
    if (gTest.on)
        Log("test: blow %s, %ld meant, %ld taken%s", cast, (long)dmg, (long)(hpWas - gPlayer.hp), missed ? " (untouchable)" : "");
    if (hit)
        Ailment_FromBoss(m->species, sMech);            // the cast's ailment (ailment.h, boss_fight inflict)
    if (hit && sLeftMob < 0 && Affliction_FromBoss(m->species, sMech))
        sLeftMob = sBoss;                               // its lingering affliction: once a fight
    char t[64];
    Fx_Spawn(hit ? FX_BOOM : FX_DUST, px, Body_DrawFeet(&gPlayer.body) - gPlayer.body.h / 2, false);
    // a plural cast (Totems, Runes, War Drums, Ice Spikes) takes a plural verb
    size_t n = strlen(cast);
    bool many = n >= 2 && cast[n - 1] == 's' && cast[n - 2] != 's';
    if (braced)
        snprintf(t, sizeof t, "%s's %s: Braced", Mob_Name(m), cast);
    else if (many)
        snprintf(t, sizeof t, hit ? "%s's %s hit you!" : missed ? "%s's %s miss you" : "%s's %s are absorbed",
                 Mob_Name(m), cast);
    else
        snprintf(t, sizeof t, hit ? "%s's %s hits you!" : missed ? "%s's %s misses you" : "%s's %s is absorbed",
                 Mob_Name(m), cast);
    Ui_Toast(t, hit && !braced ? TC_RED : TC_MUTED);
    if (!hit)
        Feel_Shake(2, 12);
}

// The doom light's spot: floor at the hero's height with open air above it (no wall, no pit), searched
// outward from dist px away on side s, then on the other side; the hero's own spot if the arena has neither.
static s32 LightSpot(s32 px, s32 feet, int s, s32 dist)
{
    for (int pass = 0; pass < 2; pass++, s = -s)
        for (s32 d = dist; d <= dist + 96; d += 8) {
            s32 x = px + s * d;
            if (x < 16 || x > gLevel.pixelW - 16)
                break;
            if (Level_IsFloor(Level_CollAt(x, feet + 2)) && Level_CollAt(x, feet - 6) != COLL_SOLID
                && Level_CollAt(x, feet - 20) != COLL_SOLID)
                return x;
        }
    return px;
}

static void DrawStagger(void);
static void DrawLane(void);

// (set 3, fork M's icon review) the cast bar's icon: one per mechanic family, a themed boss's ground blows its own
static u16 MechIcon(u8 k)
{
    static const u16 kFloor[BTHEME_COUNT] = { UI_ICON_BOSS_FLOOR, UI_ICON_BOSS_FLOOR_ROT, UI_ICON_BOSS_FLOOR_ICE,
                                              UI_ICON_BOSS_FLOOR_TIDAL, UI_ICON_BOSS_FLOOR_ROT, UI_ICON_BOSS_FLOOR, UI_ICON_BOSS_FLOOR,
                                              UI_ICON_BOSS_FLOOR, UI_ICON_BOSS_FLOOR };
    switch (k) {
    case MECH_CIRCLE: case MECH_LINE: case MECH_DONUT: case MECH_CLEAVE: case MECH_ERUPT: case MECH_BURROW:
        return kFloor[sTheme < BTHEME_COUNT ? sTheme : 0];
    case MECH_BUSTER:  return UI_ICON_BOSS_CRUSH;
    case MECH_CAST: case MECH_POLY: case MECH_SURGE: return UI_ICON_BOSS_CAST;
    case MECH_STAGGER: return UI_ICON_BOSS_STAGGER;
    case MECH_GAZE:    return UI_ICON_BOSS_GAZE;
    case MECH_REACT:   return UI_ICON_BOSS_REACT;
    case MECH_TETHER:  return UI_ICON_BOSS_TETHER;
    case MECH_DOOM:    return UI_ICON_BOSS_DOOM;
    case MECH_SCRUB:   return UI_ICON_BOSS_FLOOR_ROT;
    case MECH_TRACE:   return UI_ICON_BOSS_RUNE1;
    case MECH_SIMON:   return UI_ICON_BOSS_RUNE2;
    case MECH_RHYTHM:  return UI_ICON_BOSS_RUNE3;
    case MECH_TOTEM:   return UI_ICON_BOSS_TOTEM;
    default:           return UI_ICON_BOSS_SLAM;
    }
}
static u8 sDreadFlash;                  // frames the dark lets go (DreadTick)
static u8 sBeatFlash;                   // rhythm: frames left of the ring's green flash

static bool TotemUp(int k)
{
    int i = sTotem[k];
    return i >= 0 && (u32)i < gMobCount && gMobs[i].totem && gMobs[i].state < MS_DIE;
}

static int TotemsUp(void)
{
    int n = 0;
    for (int k = 0; k < TOTEM_MAX; k++)
        n += TotemUp(k);
    return n;
}

static void TotemsGone(void)            // the cast is over: any still standing crumble
{
    for (int k = 0; k < TOTEM_MAX; k++) {
        if (TotemUp(k))
            Mobs_Dismiss(sTotem[k]);
        sTotem[k] = -1;
    }
}

// floor at the boss's feet d px out on side s (no wall, nothing over it); 0 = none from TOTEM_NEAR to TOTEM_FAR
static s32 TotemSpot(s32 bx, s32 feet, int s, s32 avoid)
{
    for (s32 d = TOTEM_NEAR; d <= TOTEM_FAR; d += 8) {
        s32 x = bx + s * d;
        if (x < 16 || x > gLevel.pixelW - 16)
            break;
        if (avoid && abs(x - avoid) < 40)
            continue;
        if (Body_FloorAt(x, feet) && Level_CollAt(x, feet - 6) != COLL_SOLID && Level_CollAt(x, feet - 30) != COLL_SOLID)
            return x;
    }
    return 0;
}

static bool PlantTotems(const Mob *m)   // the far side from the hero first; true = one or two rose
{
    TotemsGone();
    s32 bx = FX_INT(m->body.x), feet = FX_INT(m->body.y), px = FX_INT(gPlayer.body.x);
    int want = Mob_StatsAt(m->species, m->lv, m->boss)->level >= 50 ? 2 : 1, n = 0;
    int s = px < bx ? 1 : -1;
    s32 at[TOTEM_MAX] = { 0, 0 };
    for (int pass = 0; pass < 4 && n < want; pass++) {
        int side = (pass & 1) ? -s : s;
        s32 x = TotemSpot(bx, feet, side, n ? at[0] : 0);
        if (!x)
            continue;
        int slot = Mobs_SpawnTotem(m, (s16)x, (s16)feet);
        if (slot < 0)
            break;
        at[n] = x;
        sTotem[n++] = (s8)slot;
    }
    return n > 0;
}

bool BossFight_Warded(int mob)
{
    return mob == sBoss && sCast && sMech == MECH_TOTEM && TotemsUp() > 0;
}

static void StartMech(Mob *m, u8 k)
{
    ClearInfo();
    if (k == MECH_TOTEM && !PlantTotems(m))
        k = MECH_CAST;                                  // no floor beside it (or no room): the long cast instead
    sSurge = -1;
    if (k == MECH_SURGE) {
        sSurge = (s8)Rng_Range(SURGE_COUNT);
        if (sSurge == SURGE_FIREBALL)
            k = MECH_CIRCLE;
        else if (sSurge == SURGE_LIGHTNING)
            k = MECH_LINE;
    }
    if (k == MECH_POLY)
        Mobs_LoadArt(MOB_FEST_WOOLLY_SHEEP);            // now, not on the frame it lands
    sMech = k;
    sBroke = false;
    sBreakN = 0;
    sSpelled = false;
    s32 bx = FX_INT(m->body.x), px = FX_INT(gPlayer.body.x);
    sZc = bx;
    sZy = Body_DrawFeet(&m->body);
    if (!m->body.grounded)                              // begun in the middle of a leap: the warning hung in the
        for (s32 y = sZy; y < sZy + 240 && y < gLevel.pixelH; y++)      // air at its feet, not on the ground under it
            if (Body_FloorAt(bx, y)) {
                sZy = y;
                break;
            }
    int side = px < bx ? -1 : 1;                        // the side of it the hero is on
    switch (k) {
    case MECH_CIRCLE: sZ0 = bx - CIRCLE_R; sZ1 = bx + CIRCLE_R; break;
    case MECH_LINE:   sZ0 = px - LINE_HALF; sZ1 = px + LINE_HALF; sZy = Body_DrawFeet(&gPlayer.body); break;
    case MECH_DONUT:                                    // all but close in: drawn on the hero's side
        sZ0 = side < 0 ? bx - DONUT_R - 256 : bx + DONUT_R;
        sZ1 = side < 0 ? bx - DONUT_R : bx + DONUT_R + 256;
        break;
    case MECH_CLEAVE:
        sZ0 = side < 0 ? bx - 320 : bx;
        sZ1 = side < 0 ? bx : bx + 320;
        break;
    case MECH_TRACE:
        BuildSigil(sSigil);
        sTkShown = 0xFF;
        break;
    case MECH_SIMON: {                                  // 3-5 runes in a shuffled order (the Slam's rune places)
        StartCast(m, (u8)(3 + (Mob_StatsAt(m->species, m->lv, m->boss)->level >= 66)));   // (the panel has 4 rune places)
        sSeqN = sRunes > 4 ? 4 : sRunes;
        for (int i = 0; i < sSeqN; i++)
            sSeq[i] = (u8)i;
        for (int i = sSeqN - 1; i > 0; i--) {
            int r = (int)Rng_Range((u32)i + 1);
            u8 t = sSeq[i];
            sSeq[i] = sSeq[r];
            sSeq[r] = t;
        }
        sSeqK = 0;
        break;
    }
    case MECH_SCRUB:
        for (int i = 0; i < SCRUB_N; i++) {
            sBx[i] = (u8)(28 + (i % 5) * 46 + Rng_Range(14));
            sBy[i] = (u8)(120 + (i / 5) * 32 + Rng_Range(14));
        }
        break;
    case MECH_DOOM: {                                   // the light: away from the hero, on the floor
        int s2 = px < gLevel.pixelW / 2 ? 1 : -1;     // toward the middle first, then the other way
        sZy = Body_DrawFeet(&gPlayer.body);
        sLight = LightSpot(px, sZy, s2, 110 + (s32)Rng_Range(40));
        break;
    }
    case MECH_STAGGER:
        sStagHp = m->hp;
        sStagGoal = (s32)((s64)Mob_MaxHp(m) * STAGGER_PCT / 100);
        if (sStagGoal < 1)
            sStagGoal = 1;
        sStagShown = -1;
        break;
    case MECH_ERUPT:                                    // its floor round the hero (at its feet: a ledge is clear)
        sZ0 = px - 160;
        sZ1 = px + 160;
        break;
    case MECH_BURROW:
        sFeints = (s64)m->hp * 100 < (s64)Mob_MaxHp(m) * 60 ? BURROW_FEINTS : 0;
        sPool = bx;
        Mobs_Sink((int)(m - gMobs));
        break;
    case MECH_RHYTHM:
        memset(sBeat, 0, sizeof sBeat);
        sBeatFlash = 0;
        break;
    default: break;
    }
    sCastLen = sCast = MechTicks(k);
    if (m->enraged && k != MECH_TRACE && k != MECH_BURROW)
        sCastLen = sCast = (u16)(sCast * 4 / 5);
    if (k == MECH_BUSTER && !CrushOld()) {
        if (RoofCrush(m))
            sCastLen = sCast = RoofCrushTicks();        // (enraged too)
        CrushGround(bx, m->body.grounded ? FX_INT(m->body.y) : sZy, RoofCrush(m) ? ROOF_CRUSH : BUSTER_REACH, m->body.halfW);
        u16 slow = RoofCrush(m) ? 0 : CrushSlowTicks();
        if (slow > sCast)
            sCastLen = sCast = slow;
        AreaFx_Mark(sCrushY, sCrushN, sZ0, sCast);
        m->dir = side < 0 ? -1 : 1;                     // he turns to them now, and not again
    }
    if (k >= MECH_CIRCLE && k <= MECH_CLEAVE)
        AreaFx_PlayLocked(AREAFX_RISE_RED, sZ0, sZ1, sZy, side < 0, sCast);
    if (k == MECH_DOOM)
        AreaFx_PlayLocked(AREAFX_RISE_GOLD, sLight - LIGHT_HALF, sLight + LIGHT_HALF, sZy, false, sCast);
    if (k == MECH_ERUPT)
        AreaFx_PlayLocked(AREAFX_RISE_RED, sZ0, sZ1, sZy, false, sCast);
    if (m->atkCd < sCast + 30)
        m->atkCd = (u16)(sCast + 30);                   // it doesn't lunge as well
    Sfx_Play(SND_CAST);
    if (k == MECH_TRACE && sTheme == BTHEME_MOANDER)
        AreaTitle_Warn(MechName(k), "Trace!");
    else if (k != MECH_BURROW)                          // (that one says so once it has melted away: BurrowTick)
        Sign(m, k == MECH_TRACE ? "Trace!" : MechName(k), sSurge >= 0 ? "Wild Magic Surge" : Mob_Name(m));
    SignBrief();
    sBad = -1;
    sShownMode = MODE_NONE;
    if (sOpen)
        Draw();
}

static bool InZone(s32 x) { return x >= sZ0 && x <= sZ1; }

static void Broke(Mob *m, u16 stun, const char *what);
// a cast no stun breaks: a story boss sees it through (mob.c LoreStun)
bool BossFight_Unshaken(void) { return sCast && sMech != MECH_BUSTER && sMech != MECH_CAST && sMech != MECH_POLY; }

static void Interrupted(Mob *m, u16 stun) { Broke(m, stun, "Interrupted!"); }

static void Broke(Mob *m, u16 stun, const char *what)   // the cast is off, the boss stunned; what = the result line
{
    sCast = 0;
    m->stun = stun;
    Mob_Steady(m, stun);
    s32 bx = FX_INT(m->body.x), by = Body_DrawFeet(&m->body);
    Fx_Spawn(FX_STARS, bx, by - m->body.h, false);
    for (int k = -1; k <= 1; k += 2)
        Fx_Spawn(FX_HIT, bx + k * 12, by - m->body.h / 2, k < 0);
    Mob_Stagger((int)(m - gMobs));
    Feel_Shake(3, 16);
    Hfx_Ripple(5, 24);
    Sfx_PlayPitch(SND_CHEST, 1500);
    Ui_Toast(what, TC_GREEN);
    sNext = (u16)(gTest.bossMech ? 360 : 480 + Rng_Range(240));
    AreaFx_Unlock();
    if (sOpen)
        Draw();
}

// the mechanic's wind-up, every frame; true = it's still under way
static bool BurrowTick(Mob *m);
static void Strike(Mob *m, bool itself);

static void MechTick(Mob *m)
{
    if (sMech == MECH_BURROW && BurrowTick(m))
        return;
    s32 bx = FX_INT(m->body.x), feet = Body_DrawFeet(&m->body), px = FX_INT(gPlayer.body.x);
    s32 head = Body_DrawFeet(&gPlayer.body) - gPlayer.body.h - 10;
    SpellFx_During(sMech, sSurge, sCast, sCastLen);
    if (sCast == SPELL_LEAD)
        sSpelled = SpellFx_Cast(sMech, sSurge, sZ0, sZ1, sZy);
    switch (sMech) {
    case MECH_BUSTER:
        if ((sCast % 20) == 0)
            Fx_Spawn(FX_TAUNT, px, head, false);        // the marker over the hero
        if (m->stun) { Interrupted(m, 90); return; }
        break;
    case MECH_CAST:
        if ((sCast & 15) == 0)
            Fx_Spawn(FX_AURA_GOLD, bx, feet - m->body.h / 2, false);
        if (sBroke || m->stun) { Interrupted(m, 120); return; }
        break;
    case MECH_POLY:                                     // the hero prickles; it glows
        if ((sCast & 15) == 0) {
            Fx_Spawn(FX_AURA_GOLD, bx, feet - m->body.h / 2, false);
            Fx_Spawn(FX_SPARKLE, px + ((sCast >> 4) & 1 ? 10 : -10), head + 14, false);
        }
        if (sBreakN >= POLY_HITS || m->stun) { Interrupted(m, 150); return; }
        break;
    case MECH_SURGE:
        if ((sCast & 7) == 0)
            Fx_Spawn(FX_SPARKLE, bx + (s32)Rng_Range(60) - 30, feet - (s32)Rng_Range((u32)m->body.h), false);
        break;
    case MECH_GAZE:
        if ((sCast % 24) == 0)
            Fx_Spawn(FX_BLIND, bx, feet - m->body.h - 6, false);
        break;
    case MECH_TETHER:                                   // the line: sparks along it
        if ((sCast & 7) == 0)
            for (int k = 1; k <= 3; k++)
                Fx_Spawn(FX_SPARKLE, bx + (px - bx) * k / 4, feet - m->body.h / 2 + (head + 10 - feet + m->body.h / 2) * k / 4,
                         false);
        if (abs(px - bx) > TETHER_FAR) {
            Fx_Spawn(FX_HIT, (px + bx) / 2, head + 10, false);
            Ui_Toast("Snapped", TC_GREEN);
            Sfx_PlayPitch(SND_CHEST, 1500);
            sCast = 0;
            AreaFx_Unlock();
            sNext = (u16)(gTest.bossMech ? 360 : 480 + Rng_Range(240));
            if (sOpen)
                Draw();
            return;
        }
        break;
    case MECH_DOOM:
        if ((sCast % 30) == 0)
            Fx_Spawn(FX_POISON, px, head, false);
        if (abs(px - sLight) <= LIGHT_HALF + 4) {
            Fx_Spawn(FX_SPARKLE, px, head + 10, false);
            Ui_Toast("Cleansed", TC_GREEN);
            Sfx_PlayPitch(SND_CHEST, 1500);
            sCast = 0;
            AreaFx_Unlock();
            sNext = (u16)(gTest.bossMech ? 360 : 480 + Rng_Range(240));
            if (sOpen)
                Draw();
            return;
        }
        break;
    case MECH_STAGGER: {                                // its rampage builds: hit it hard enough to stagger it
        s32 dealt = sStagHp - m->hp;
        if (dealt >= sStagGoal) {
            if (sOpen)
                Text_FillRect(8, 112, 248, 78, TC_CLEAR);
            Broke(m, 180, "Staggered!");
            return;
        }
        if (sOpen)
            DrawStagger();
        break;
    }
    case MECH_ERUPT:
        if ((sCast % 24) == 0)
            Fx_Spawn(FX_DUST, px, feet - 4, false);     // the ground under the hero shakes loose
        if (sCast == 40)
            Feel_Shake(1, 40);
        break;
    case MECH_TOTEM: {                                  // the totems feed it: a tether of sparks, a glow on each beat
        int up = TotemsUp();
        if (!up) {
            for (int k = 0; k < TOTEM_MAX; k++)
                sTotem[k] = -1;
            Broke(m, 120, "Totems broken");
            return;
        }
        s32 mid = feet - m->body.h / 2;
        for (int k = 0; k < TOTEM_MAX; k++) {
            if (!TotemUp(k))
                continue;
            const Mob *t = &gMobs[sTotem[k]];
            s32 tx = FX_INT(t->body.x), ty = Body_DrawFeet(&t->body) - t->body.h + 6;
            if ((sCast & 7) == ((k * 4) & 7)) {
                int j = 1 + (int)((sCast >> 3) % 3);   // one spark a beat, walking from the totem to the boss
                Fx_Spawn(FX_SPARKLE, tx + (bx - tx) * j / 4, ty + (mid - ty) * j / 4, false);
            }
            if ((sCast % 40) == (u16)(k * 20))
                Fx_Spawn(FX_AURA_GOLD, tx, ty + 8, false);
        }
        if ((sCast % 40) == 10)
            Fx_Spawn(FX_AURA_GOLD, bx, mid, false);
        if (sCast == 60)
            Feel_Shake(1, 40);
        break;
    }
    case MECH_RHYTHM: {                                 // beats slide down the lane; one passing the ring is missed
        int e = (int)(sCastLen - sCast);
        for (int k = 0; k < BEATS; k++) {
            int sp = BEAT_START + k * BEAT_GAP;
            if (e == sp)
                Sfx_PlayPitch(SND_CURSOR, 700);
            if (!sBeat[k] && e >= sp && LANE_X1 - (e - sp) * BEAT_SPEED < RING_X - BEAT_WIN) {
                sBeat[k] = 2;
                Sfx_PlayPitch(SND_MENU_CLOSE, 520);
            }
        }
        if (sBeatFlash)
            sBeatFlash--;
        if (sOpen)
            DrawLane();
        break;
    }
    case MECH_SIMON:                                    // the show: one rune lit at a time
        if (sOpen && sCast > sCastLen - SIMON_SHOW * sSeqN && (sCastLen - sCast) % SIMON_SHOW == 0)
            Draw();
        else if (sOpen && sCast == sCastLen - SIMON_SHOW * sSeqN)
            Draw();
        break;
    default:
        break;
    }
    if (--sCast)
        return;
    bool dead = Death_Active() || gPlayer.hp <= 0;
    const char *name = MechName(sMech);
    Mob_Blow((int)(m - gMobs), sMech);
    // impacts: circle, line, donut, cleave, erupting floor; a themed boss's own (set 3)
    static const u8 kBlow[BTHEME_COUNT][5] = {
        { AREAFX_QUAKE, AREAFX_STORM, AREAFX_FIRE, AREAFX_ARC_DARK, AREAFX_QUAKE },
        { AREAFX_MIASMA, AREAFX_BREATH_ROT, AREAFX_ARC_ROT, AREAFX_ARC_ROT, AREAFX_MIASMA },
        { AREAFX_ARC_FROST, AREAFX_LANCE_BOLT, AREAFX_ARC_FROST, AREAFX_ARC_FROST, AREAFX_ARC_FROST },
        { AREAFX_WHIRL, AREAFX_STORM, AREAFX_WHIRL, AREAFX_WHIRL, AREAFX_WHIRL },
        { AREAFX_MIASMA, AREAFX_HANDS, AREAFX_ROOTS, AREAFX_HANDS, AREAFX_HANDS },
        { AREAFX_QUAKE, AREAFX_QUAKE, AREAFX_QUAKE, AREAFX_QUAKE, AREAFX_QUAKE },
        { AREAFX_ROAR_STEEL, AREAFX_BLADES, AREAFX_ROAR_STEEL, AREAFX_ARC, AREAFX_QUAKE },
        { AREAFX_RISE_GREEN, AREAFX_ROOTS, AREAFX_RISE_GREEN, AREAFX_ARC_HARVEST, AREAFX_ROOTS },
        { AREAFX_STORM, AREAFX_LANCE_BOLT, AREAFX_ARC_STORM, AREAFX_WHIRL, AREAFX_STORM },
    };
    u8 th = sTheme < BTHEME_COUNT ? sTheme : BTHEME_NONE;
    if (sMech >= MECH_CIRCLE && sMech <= MECH_CLEAVE) {
        if (!sSpelled)
            AreaFx_PlayLocked(sSurge == SURGE_FIREBALL ? AREAFX_FIRE : sSurge == SURGE_LIGHTNING ? AREAFX_LANCE_BOLT : kBlow[th][sMech - MECH_CIRCLE], sZ0, sZ1, sZy, px < sZc, 24);
        Feel_Shake(3, 16);
        bool in = sMech == MECH_DONUT ? abs(px - sZc) > DONUT_R : InZone(px);
        if (!dead && in)
            Land(m, MechDamage(m, MechPct(sMech)), name);
    } else if (sMech == MECH_POLY) {
        Hfx_Ripple(5, 30);
        if (!dead && !Player_Untouchable()) {
            Ailment_Give(AIL_SLOW, POLY_SECS);          // no weapon, no skills as a sheep (player.c TryCast)
            if (!Skill_Polymorph(MOB_FEST_WOOLLY_SHEEP, POLY_SECS * 60 * 3 / 2))
                Ailment_Give(AIL_SEAL, POLY_SECS);      // (no room for its art on this map)
            else
                Ui_Toast("You're a sheep!", TC_RED);
            SpellFx_Poof(px, Body_DrawFeet(&gPlayer.body));
        }
    } else if (sMech == MECH_SURGE) {
        Hfx_Ripple(5, 30);
        if (sSurge == SURGE_PLANT) {                    // the caster's own: it stands there in leaf
            Broke(m, 200, "It's a potted plant");
            SpellFx_Plant(200);
        } else if (sSurge == SURGE_SWAP && !dead) {
            SpellFx_Poof(px, Body_DrawFeet(&gPlayer.body));
            SpellFx_Poof(bx, feet);
            s32 hx = gPlayer.body.x, hy = gPlayer.body.y, half = FX_FROM(m->body.halfW);
            Player_Drag(FX_INT(m->body.y));             // off a rope too: they climbed on in the air
            gPlayer.body.x = m->body.x;
            m->body.x = hx < half ? half : hx > FX_FROM(gLevel.pixelW) - half ? FX_FROM(gLevel.pixelW) - half : hx;
            m->body.y = hy;
            m->body.vx = m->body.vy = gPlayer.body.vx = gPlayer.body.vy = 0;
        } else if (sSurge == SURGE_REGEN && !dead) {    // on the wrong one of them
            s32 h = Player_MaxHp() / 4, room = Player_MaxHp() - gPlayer.hp;
            gPlayer.hp += h < room ? h : room;
            Fx_Spawn(FX_AURA_GOLD, px, head + 16, false);
            Ui_Toast("You're healed", TC_GREEN);
        }
    } else if (sMech == MECH_BUSTER) {
        if (!sSpelled)
            Fx_Spawn(FX_BOOM, px, head + 16, false);
        if (!CrushOld()) {                              // hit or miss, he is open now
            sSpent = m->enraged ? SPENT_ENRAGED : SPENT_TICKS;
            sSpentMob = (int)(m - gMobs);
            Feel_Shake(4, 18);
            AreaFx_MarkLanded();
        }
        if (!dead && (CrushOld() ? abs(px - bx) <= BUSTER_REACH : CrushHits()))
            Land(m, MechDamage(m, MechPct(sMech)), name);
    } else if (sMech == MECH_CAST) {
        Hfx_Ripple(8, 40);
        Feel_Shake(4, 24);
        if (!dead)
            Land(m, MechDamage(m, MechPct(sMech)), name);
    } else if (sMech == MECH_GAZE) {
        bool facing = (gPlayer.facing > 0) == (bx > px);
        if (!dead && facing)
            Land(m, MechDamage(m, MechPct(sMech)), name);
    } else if (sMech == MECH_TETHER || sMech == MECH_DOOM) {
        Hfx_Ripple(6, 30);
        if (!dead)
            Land(m, MechDamage(m, MechPct(sMech)), name);
    } else if (sMech == MECH_REACT || sMech == MECH_SIMON || sMech == MECH_SCRUB) {   // the panel's: half under auto-hunt
        Feel_Shake(3, 16);
        if (!dead)
            Land(m, MechDamage(m, MechPct(sMech) / (gAutoHunt.enabled ? 2 : 1)), name);
    } else if (sMech == MECH_STAGGER) {                 // not staggered: it rampages (half under auto-hunt)
        Hfx_Ripple(6, 30);
        Feel_Shake(4, 24);
        if (!dead)
            Land(m, MechDamage(m, MechPct(sMech) / (gAutoHunt.enabled ? 2 : 1)), name);
    } else if (sMech == MECH_ERUPT) {                   // the floor at its feet bursts: a ledge or a jump clears it
        if (!sSpelled)
            AreaFx_PlayLocked(kBlow[th][4], sZ0, sZ1, sZy, false, 24);
        Feel_Shake(4, 20);
        bool clear = !gPlayer.body.grounded || Body_DrawFeet(&gPlayer.body) < sZy - 10 || !InZone(px);
        if (!dead && !clear)
            Land(m, MechDamage(m, MechPct(sMech) / (gAutoHunt.enabled ? 2 : 1)), name);
        else if (!dead)
            Ui_Toast("Cleared", TC_GREEN);
    } else if (sMech == MECH_BURROW) {                  // it comes up itself
        Strike(m, true);
    } else if (sMech == MECH_RHYTHM) {                  // each missed beat a sixth of the blow (half under auto-hunt)
        int miss = 0;
        for (int k = 0; k < BEATS; k++)
            miss += sBeat[k] != 1;
        if (!miss) {
            if (sOpen)
                Text_FillRect(8, 112, 248, 78, TC_CLEAR);
            Broke(m, 120, "In time");
            return;
        }
        Feel_Shake(3, 16);
        if (!dead)
            Land(m, MechDamage(m, MechPct(sMech) * miss / BEATS / (gAutoHunt.enabled ? 2 : 1)), name);
    } else if (sMech == MECH_TOTEM) {                   // left standing: it drinks from them and strikes (half under auto-hunt)
        int up = TotemsUp(), half = gAutoHunt.enabled ? 2 : 1;
        s32 full = Mob_MaxHp(m), heal = (s32)((s64)full * TOTEM_HEAL_PCT * up / 100 / half);
        if (heal > full - m->hp)
            heal = full - m->hp;
        if (heal > 0) {
            m->hp += heal;
            DmgNum_Spawn(bx, feet - m->body.h - 8, heal, DMG_HEAL);
            MobBar_OnHit(sBoss);
        }
        Fx_Spawn(FX_AURA_GOLD, bx, feet - m->body.h / 2, false);
        Hfx_Ripple(6, 30);
        Feel_Shake(3, 16);
        TotemsGone();
        if (!dead)
            Land(m, MechDamage(m, MechPct(sMech) / half), name);
    } else if (sMech == MECH_TRACE) {                   // not traced: the sigil goes off (half under auto-hunt)
        Hfx_Ripple(8, 40);
        Feel_Shake(4, 24);
        if (!dead)
            Land(m, MechDamage(m, MechPct(sMech) / (gAutoHunt.enabled ? 2 : 1)), name);
    }
    sNext = (u16)(480 + Rng_Range(240));
    if (m->enraged)
        sNext = (u16)(sNext * 3 / 5);
    if (gTest.bossMech)
        sNext = 360;
    if (sOpen)
        Draw();
}

// the ground gives way at the pool: root hands, or the thing itself, arms first
static void Strike(Mob *m, bool itself)
{
    s32 half = itself ? BURROW_HALF : BURROW_HAND;
    if (itself) {
        Mobs_RiseAt((int)(m - gMobs), sPool);
        sPool = FX_INT(m->body.x);
        Hfx_Ripple(10, 48);
    }
    AreaFx_PlayLocked(AREAFX_HANDS, sPool - half, sPool + half, sZy, false, 24);
    Feel_Shake(itself ? 7 : 4, itself ? 40 : 18);
    Sfx_PlayPitch(SND_CAST, itself ? 420 : 640);
    sDreadFlash = itself ? 10 : 5;
    s32 px = FX_INT(gPlayer.body.x), up = sZy - Body_DrawFeet(&gPlayer.body);
    if (Death_Active() || gPlayer.hp <= 0 || abs(px - sPool) > half || up < -8 || up > (itself ? BURROW_REACH : 64))
        return;
    s32 was = gPlayer.hp;
    Land(m, MechDamage(m, itself ? MechPct(MECH_BURROW) : MechPct(MECH_BURROW) / 2) / (gAutoHunt.enabled ? 2 : 1), MechName(MECH_BURROW));
    if (gPlayer.hp < was && gPlayer.hp > 0) {           // thrown up out of the way of it
        gPlayer.body.vy = -FX(5.5);
        gPlayer.body.grounded = false;
    }
}

static bool BurrowTick(Mob *m)          // true = the cast goes on
{
    int i = (int)(m - gMobs), e = (int)(sCastLen - sCast) - BURROW_SINK, k = 0;
    s32 px = FX_INT(gPlayer.body.x);
    Mobs_KeepUnder(i);
    if (--sCast == 0) {
        sCast = 1;                                      // (MechTick's own count lands it)
        return false;
    }
    if (e < 0)
        return true;
    if (e == 0)
        Sign(m, MechName(MECH_BURROW), Mob_Name(m));
    int track = BURROW_TRACK;
    while (e >= track + BURROW_LOCK && k < sFeints) {
        e -= track + BURROW_LOCK;
        track = BURROW_TRACK2;
        k++;
        if (e == 0)
            Strike(m, false);
    }
    if (e < track) {
        s32 d = px - sPool;
        sPool += d > 3 ? 3 : d < -3 ? -3 : d;
        if ((e % 5) == 0)                               // the ground working loose over it
            Fx_Spawn(FX_DUST, sPool + (s32)Rng_Range(29) - 14, sZy - 5, e & 1);
        if ((e % 18) == 0)
            Feel_Shake(1, 10);
    } else {
        s32 half = k < sFeints ? BURROW_HAND : BURROW_HALF;
        if (e == track) {
            sPool = Mobs_RoomNear(i, sPool);
            AreaFx_PlayLocked(AREAFX_RISE_RED, sPool - half, sPool + half, sZy, false, BURROW_LOCK - 1);
            Sfx_PlayPitch(SND_CURSOR, 420);
        }
        if ((e % 4) == 0)
            Fx_Spawn(FX_DUST, sPool + (s32)Rng_Range((u32)half * 2) - half, sZy - 5, e & 1);
        if (e == track + BURROW_LOCK - 30)
            Feel_Shake(2, 30);
    }
    return true;
}

// ------------------------------------------------------------------ dread
// While Moander's avatar is up the zone darkens (daylight.c gloom), further with each stage; near the end it beats red.
// Its stare, its doom and its burrowing take the rest of the light, and the ground sways. It lifts when the thing is dead.
static u16 sDread;
static bool sDreadSway;
static s8 sShownMarks = -1;             // the panel's "Mark of Moander n/n"

static void DreadTick(void)
{
    int goal = 0, red = 0;
    bool sway = false;
    if (sBoss >= 0 && (u32)sBoss < gMobCount && gMobs[sBoss].boss && gMobs[sBoss].state < MS_DIE && sTheme == BTHEME_MOANDER &&
        !Scene_Active()) {
        const Mob *m = &gMobs[sBoss];
        int pct = (int)((s64)m->hp * 100 / Mob_MaxHp(m));
        goal = pct > 60 ? 70 : pct > 25 ? 110 : 140;
        if (sCast && (sMech == MECH_GAZE || sMech == MECH_DOOM || sMech == MECH_BURROW)) {
            goal += 50;
            sway = sMech != MECH_BURROW;
        }
        if (pct <= 25) {                                // a heartbeat: two knocks, then nothing
            u32 t = sTick % 84;
            red = t < 10 ? 5 : t >= 18 && t < 28 ? 4 : 1;
        }
    }
    int lit = Boon_Light();                             // raised (boon.h): a god's light, or the dark closing over you
    if (lit) {
        sDread = lit > 0 ? 0 : 230;
        goal = sDread;
        red = lit > 0 ? 0 : 6;
    }
    if (sDreadFlash) {                                  // the ground bursts: the light is back for an instant
        sDreadFlash--;
        sDread = 0;
    } else if (sDread < goal)
        sDread = (u16)(sDread + 5 > goal ? goal : sDread + 5);
    else if (sDread > goal)
        sDread = (u16)(sDread < goal + 3 ? goal : sDread - 3);
    if ((sTick & 3) == 0 || sDreadFlash)
        Daylight_SetGloom(sDread, (u8)red);
    sDreadSway = sway;                                  // (main.c shows it; it undid this one the next frame)
}
bool BossFight_Sways(void) { return sDreadSway; }

void BossFight_OnSkillHit(int mob)
{
    if (mob == sBoss && sCast && sMech == MECH_CAST)
        sBroke = true;
    if (mob == sBoss && sCast && sMech == MECH_POLY && sBreakN < 255)
        sBreakN++;
}

bool BossFight_CastBar(u16 *done, u16 *len)
{
    if (!sCast || sBoss < 0 || Death_Active())
        return false;
    *done = (u16)(sCastLen - sCast);
    *len = sCastLen;
    return true;
}

static void Enrage(Mob *m, u16 enrageS)
{
    if (!enrageS || m->enraged || sFightT < (u32)enrageS * 60)
        return;
    m->enraged = true;
    AreaTitle_Warn(Mob_Name(m), "Enraged");
    Feel_Shake(4, 30);
    Fx_Spawn(FX_AURA_GOLD, FX_INT(m->body.x), Body_DrawFeet(&m->body) - m->body.h / 2, false);
}

// the last fights' bosses can't be shot at from across the arena: past FAR_PX of its flank it casts sooner, and every
// other cast is it coming up from under the hero
#define FAR_PX 80
static bool sWasBurrow;
static bool HeroFar(const Mob *m)
{
    return Boon_On() && !Mob_Gone(m) && abs(FX_INT(gPlayer.body.x) - FX_INT(m->body.x)) > m->body.halfW + FAR_PX;
}

static void NextCast(Mob *m)            // its list in turn (the Slam alone if it has none)
{
    u8 sig, pm;
    u16 en;
    const u8 *ms = MechsOf(m, &sig, &pm, &en);
    sSigil = sig;
    int n = 0;
    while (ms && n < BOSS_MECHS && ms[n] != MECH_NONE)
        n++;
    sPower = 300;
    sCastName = NULL;
    if (gTest.bossMech) {                               // (test mode) one mechanic only (MECH_COUNT: each in turn)
        u8 tk = gTest.bossMech < MECH_COUNT ? gTest.bossMech : (u8)(MECH_CIRCLE + sRot++ % (MECH_COUNT - MECH_CIRCLE));
        if (tk == MECH_SLAM) {
            sMech = MECH_SLAM;
            StartCast(m, 0);
        }
        else
            StartMech(m, tk);
        return;
    }
    if (!n) {
        sMech = MECH_SLAM;
        StartCast(m, 0);
        return;
    }
    bool dig = false;
    for (int i = 0; i < n; i++)
        dig |= ms[i] == MECH_BURROW;
    dig = dig && !sWasBurrow && HeroFar(m);
    u8 k = dig ? MECH_BURROW : ms[sRot++ % n];
    sWasBurrow = k == MECH_BURROW;
    if (gTest.on)
        Log("test: cast %u, hero %ld px off, %ld up", k, (long)(FX_INT(gPlayer.body.x) - FX_INT(m->body.x)),
            (long)(Body_DrawFeet(&m->body) - Body_DrawFeet(&gPlayer.body)));
    if (k == MECH_SLAM) {
        sMech = MECH_SLAM;
        StartCast(m, 0);
    } else {
        StartMech(m, k);
    }
}

// (test runs only) one log line as a boss fight starts and one as it ends: its length, the HP the hero lost
// and the times they fell (tools/boss_pass_2026_12_10.py compares them with balance_sim)
static int sTfBoss = -1;
static const void *sTfLevel;
static u32 sTfStart, sTfTaken;
static s32 sTfHp;
static u16 sTfDeaths;
static bool sTfDown;

static void TestFight(void)
{
    if (sTfBoss < 0)
        return;
    const Mob *m = (u32)sTfBoss < gMobCount ? &gMobs[sTfBoss] : NULL;
    bool over = sTfLevel != gLevel.info || !m || !m->boss || m->state >= MS_DIE;
    if (gPlayer.hp < sTfHp)
        sTfTaken += (u32)(sTfHp - gPlayer.hp);
    sTfHp = gPlayer.hp;
    if (!over && (sTick - sTfStart) % 600 == 0)        // every 10 s: how it goes
        Log("test: %lu s, boss HP %ld%%, hero HP %ld of %ld, lost %lu", (unsigned long)((sTick - sTfStart) / 60),
            (long)((s64)m->hp * 100 / Mob_MaxHp(m)), (long)gPlayer.hp, (long)Player_MaxHp(), (unsigned long)sTfTaken);
    if (Death_Active() && !sTfDown)
        sTfDeaths++;
    sTfDown = Death_Active();
    if (over) {
        Log("test: boss fight over (%s) after %lu s: hero lost %lu HP, max HP %ld, fell %u times",
            sTfLevel != gLevel.info ? "left the map" : "boss down", (unsigned long)((sTick - sTfStart) / 60),
            (unsigned long)sTfTaken, (long)Player_MaxHp(), sTfDeaths);
        sTfBoss = -1;
    }
}

// ------------------------------------------------------------------ no way out.
// Off the ground (a platform or a rope, not a jump) for ESC_WAIT frames, it speaks; ESC_GRAB later vines
// take the hero, wherever they went meanwhile unless that's back down, and pull them to its feet's level: ESC_DMG % of max HP.
#define ESC_UP    24                    // px over the ground it stands on that count as off it
#define ESC_WAIT  75
#define ESC_GRACE 300                   // frames into the fight before it minds (the way in is a platform)
#define ESC_GRAB  55
#define ESC_SPEED 5                     // px a frame
#define ESC_DMG   25
static u16 sEsc;                        // frames off the ground; past ESC_WAIT the vines are coming
static bool sPull;

static void EscapeTick(void)
{
    if (!Boon_On() || sTheme != BTHEME_MOANDER || sBoss < 0 || (u32)sBoss >= gMobCount || !gMobs[sBoss].boss ||
        gMobs[sBoss].state >= MS_DIE || sLevel != gLevel.info || Death_Active() || Npc_Talking() || Scene_Active()) {
        sEsc = 0;
        sPull = false;
        return;
    }
    const Mob *m = &gMobs[sBoss];
    s32 px = FX_INT(gPlayer.body.x), floor = FX_INT(m->body.y), up = floor - FX_INT(gPlayer.body.y);
    if (sPull) {
        if (up > ESC_SPEED) {
            Player_Drag(floor - up + ESC_SPEED);
            if ((sTick & 3) == 0)
                Fx_Spawn(FX_VINES, px, floor - up + ESC_SPEED - 8, sTick & 4);
            return;
        }
        Player_Drag(floor);
        sPull = false;
        sEsc = 0;
        Feel_Shake(4, 24);
        Land(m, Player_MaxHp() * ESC_DMG / 100, "Vines");
        if (gTest.on)
            Log("test: dragged down, HP %ld", (long)gPlayer.hp);
        return;
    }
    if (up <= ESC_UP || sFightT < ESC_GRACE) {
        sEsc = 0;
        return;
    }
    if (!sEsc && !gPlayer.body.grounded && gPlayer.state != PS_ROPE)
        return;                                         // (a jump)
    if (++sEsc == ESC_WAIT) {
        AreaTitle_Warn("Do not run..", "Face the inevitable");
        Sfx_PlayPitch(SND_CAST, 380);
        Feel_Shake(1, ESC_GRAB);
    } else if (sEsc > ESC_WAIT && sEsc < ESC_WAIT + ESC_GRAB) {
        if ((sEsc & 7) == 0)                            // they climb to where the hero is
            Fx_Spawn(FX_VINES, px + (sEsc & 8 ? 10 : -10), floor - up * (sEsc - ESC_WAIT) / ESC_GRAB - 8, sEsc & 8);
    } else if (sEsc >= ESC_WAIT + ESC_GRAB) {
        sPull = true;
        if (!sCast)
            AreaFx_Play(AREAFX_ROOTS, px - 36, px + 36, floor, false, 1, false);
        Sfx_PlayPitch(SND_HURT, 500);
    }
}

void BossFight_Update(void)
{
    sTick++;
    if (sSpent && (--sSpent == 0 || sLevel != gLevel.info))
        sSpent = 0;
    Boon_Update(sLevel == gLevel.info ? sBoss : -1);
    SpellFx_Boss(sLevel == gLevel.info ? sBoss : -1);
    DreadTick();
    EscapeTick();
    if (gTest.on)
        TestFight();
    if (sTotem[0] >= 0 || sTotem[1] >= 0) {           // a totem cast that ended any other way: they go
        if (sLevel != gLevel.info)
            sTotem[0] = sTotem[1] = -1;                 // (another map: those slots are its monsters now)
        else if (!sCast || sMech != MECH_TOTEM || Death_Active())
            TotemsGone();
    }
    int b = -1;
    s32 px = FX_INT(gPlayer.body.x);
    if (sLevel != gLevel.info) {                        // another map (a revive): that fight is over
        sLevel = gLevel.info;
        sBoss = -1;
        sCast = 0;
        sFightT = 0;
        sSaveMob = -1;
        sLeftMob = -1;
    }
    if (Scene_Active()) {                               // a cutscene (it waits for pushed pages, and nothing hits you)
        Pop();
        if (sCast)
            AreaFx_Unlock();
        sCast = 0;
        return;
    }
    if (sSaveMob >= 0 && ((u32)sSaveMob >= gMobCount || !gMobs[sSaveMob].boss || gMobs[sSaveMob].state >= MS_DIE
                          || Death_Active()))
        sSaveMob = -1;                                  // that fight is over (the boss is down, or the hero is)
    if (sLeftMob >= 0 && ((u32)sLeftMob >= gMobCount || !gMobs[sLeftMob].boss || gMobs[sLeftMob].state >= MS_DIE
                          || Death_Active()))
        sLeftMob = -1;
    bool soon = false;
    for (u32 i = 0; i < gMobCount; i++) {
        const Mob *m = &gMobs[i];
        if (!m->boss || m->state >= MS_DIE)
            continue;
        if (m->world && m->world <= WORLD_BOSS_COUNT && gPlayer.level < WB_QUIET_LV && m->hp >= Mob_MaxHp(m))
            continue;                                   // a new hero's world boss: no fight until they hit it
        int dx = abs(FX_INT(m->body.x) - px);
        soon |= dx < NEAR_PX + PREFETCH_PX;
        if (dx < NEAR_PX && (b < 0 || (int)i == sBoss))
            b = (int)i;                                 // two bosses: the one under way stays the fight's
    }
    // (perf, wave 4F) the panel's backdrop is read ahead, a few KB a frame, while a boss is near and the
    // panel isn't up (ui_sub.c Ui_BackdropPrefetch): its open no longer reads the card
    // ... and while it's up, the home page's (the panel's close goes back to it); a few frames after a close, nothing
    // is touched (the home page takes its backdrop when it draws)
    if (sOpen)
        sSinceClose = 0;
    else if (sSinceClose < 30)
        sSinceClose++;
    if (sOpen || sSinceClose >= 30 || !Ui_BackdropPrefetched("home"))
        Ui_BackdropPrefetch(sOpen ? "home" : soon ? "boss" : NULL);
    if (sCast && sBoss >= 0 && (u32)sBoss < gMobCount && gMobs[sBoss].boss && gMobs[sBoss].state < MS_DIE)
        b = sBoss;                                      // mid-cast: running out of reach doesn't end it
    if (b < 0) {
        Pop();
        if (sCast)
            AreaFx_Unlock();
        sBoss = -1;
        sCast = 0;
        sWant = false;
        sFightT = 0;
        return;
    }
    if (Death_Active())
        sFightT = 0;                                    // a fresh try: the enrage timer starts over
    if (Death_Active() && sCast) {                      // the hero is down: it isn't cast at the gravestone
        AreaFx_Unlock();
        sCast = 0;
        sNext = (u16)(480 + Rng_Range(240));
        if (sOpen)
            Draw();
    }
    Mob *m = &gMobs[b];
    if (gTest.on && sTfBoss != b) {                     // test runs: the fight's first line
        sTfBoss = b;
        sTfLevel = gLevel.info;
        sTfStart = sTick;
        sTfTaken = 0;
        sTfHp = gPlayer.hp;
        sTfDeaths = 0;
        sTfDown = false;
        Log("test: boss fight %s Lv %u, HP %ld; hero Lv %u, max HP %ld", Mob_Name(m),
            (unsigned)Mob_StatsAt(m->species, m->lv, m->boss)->level, (long)Mob_MaxHp(m), (unsigned)gPlayer.level,
            (long)Player_MaxHp());
    }
    if (b != sBoss) {
        sBoss = b;
        sHidden = -1;
        if (sCast)
            AreaFx_Unlock();
        sCast = 0;
        sFightT = 0;
        sRot = (u8)Rng_Range(BOSS_MECHS);
        {                                               // its totems' art now, not mid-fight
            u8 sg, pm;
            u16 en;
            const u8 *ms = MechsOf(m, &sg, &pm, &en);
            bool tot = gTest.bossMech == MECH_TOTEM || gTest.bossMech == MECH_COUNT;
            for (int k = 0; ms && k < BOSS_MECHS && !tot; k++)
                tot = ms[k] == MECH_TOTEM;
            if (tot)
                Gfx_AddMob(MOB_BOSS_TOTEM);
        }
        sNext = gTest.bossMech ? 180 : (u16)(240 + Rng_Range(240));
        if (sOpen)
            Draw();                                     // another boss: its name and portrait
    }
    {
        u8 sig, pm;
        u16 en;
        MechsOf(m, &sig, &pm, &en);
        if (!Death_Active() && !Npc_Talking())
            sFightT++;
        Enrage(m, en);
    }
    if (!sOpen && (sHidden != b || TouchCast()) && !Busy())
        Ui_PushPage(&gPageBoss);
    else if (sOpen && sHidden == b && !sCast && !m->stun)   // it was hidden: the cast is over, away again
        Pop();
    if (sCast && Npc_Talking()) {                       // a talk already open: nothing can hit you, so it waits
    } else if (sCast && !PanelMech(sMech)) {
        MechTick(m);
    } else if (sCast && sMech != MECH_SLAM) {
        if ((sCast & 15) == 0)
            Fx_Spawn(FX_AURA_GOLD, FX_INT(m->body.x), Body_DrawFeet(&m->body) - m->body.h / 2, false);
        if (m->stun)
            Interrupted(m, 150);
        else
            MechTick(m);
    } else if (sCast) {
        if (sCast == SPELL_LEAD)
            SpellFx_Cast(MECH_SLAM, -1, 0, 0, 0);
        // the wind-up (one gold glow on its body until then): the glow spreads along the ground at its feet,
        // one wider each third, and it trembles with a "!" over it at the end. At most 5 of the 11 effect sprites.
        s32 bx = FX_INT(m->body.x), feet = Body_DrawFeet(&m->body);
        int wide = (sCastLen - sCast) * 3 / sCastLen;
        if ((sCast & 15) == 0)
            for (int k = -wide; k <= wide; k++)
                Fx_Spawn(FX_AURA_GOLD, bx + k * 26, feet - 12, false);
        if (sCast == 40) {
            Fx_Spawn(FX_TAUNT, bx, feet - m->body.h - 8, false);
            Feel_Shake(1, 40);
        }
        if (--sCast == 0) {
            // (beta B9) only a hit that lands says so: not on a dead hero ("Rexton's Slam hits you!" kept
            // repeating over the gravestone) nor through the blink after a hit
            //  and one that doesn't says what became of it
            // through Land: the blink after an ordinary hit no longer turns it into "misses you"
            sMech = MECH_SLAM;
            Mob_Blow(b, MECH_SLAM);
            Land(m, BossFight_SlamDamage(b), sCastName ? sCastName : "Slam");
            sNext = (u16)(480 + Rng_Range(240));
            if (sOpen)
                Draw();
        }
    } else if (Boon_On() && !Death_Active() && !Npc_Talking() && !Mob_Gone(m) && m->state < MS_DIE) {
        // its casts come on time whatever it is swinging at (a Necromancer's dead kept it busy: one cast in
        // four minutes) and whatever holds it; one already in a blow has 40 frames to finish it
        int step = HeroFar(m) ? 3 : 1;
        if (Boon_On())                                  // the last two bosses cast sooner the less is left of them
            step += step * (1 + Boon_Stage()) / 2;
        sNext = sNext > step ? sNext - step : 0;
        if (sNext == 0 && !m->stun) {
            static u8 late;
            if (m->state == MS_IDLE || m->state == MS_WALK || ++late >= 40) {
                late = 0;
                Mob_BreakOff(m);
                NextCast(m);
            }
        }
    } else if (!m->stun && !Death_Active() && !Npc_Talking() && (m->state == MS_IDLE || m->state == MS_WALK)) {
        if (--sNext == 0)
            NextCast(m);
        else if (sNext == KING_STEP + 2)
            Mob_StepBack(b);                            // (the King alone: he gives ground, then casts)
    }
}

// a Slam is at most SLAM_CAP_PCT % of max HP: at 3x a touch it one-shot the casters (a Lv 90 Necromancer
// took 60 % of max HP a touch), so Hemomancer died 5.75 times a Manon attempt. It still takes three quarters.
#define SLAM_CAP_PCT 75
s32 BossFight_SlamDamage(int mob)
{
    const Mob *m = &gMobs[mob];
    const MobStats *st = Mob_StatsAt(m->species, m->lv, m->boss);
    s32 d = Combat_MobTouch(st, &gPlayer.stats, gPlayer.level, gClasses[gPlayer.classId].armorRefPct) * sPower / 100;
    d = Mob_BossPassUndo(m, d);                         // world bosses keep their blows
    s32 cap = (s32)((s64)Player_MaxHp() * SLAM_CAP_PCT / 100);
    return d > cap ? cap : d;
}

void BossFight_PhaseCast(int mob, u16 power, const char *name)
{
    if (mob < 0 || (u32)mob >= gMobCount)
        return;
    if (mob != sBoss) {                                 // (BossFight_Update keeps it: the same boss, near you)
        sBoss = mob;
        sHidden = -1;
    }
    sPower = power;
    sCastName = name;
    if (sCast)
        AreaFx_Unlock();
    Mob_StepBack(mob);
    u8 sig, pm;
    u16 en;
    MechsOf(&gMobs[mob], &sig, &pm, &en);
    if (pm == MECH_TRACE) {                             // a story boss's signature: its own sigil
        sSigil = sig;
        StartMech(&gMobs[mob], MECH_TRACE);
        AreaTitle_Warn(name ? name : "Trace!", Mob_Name(&gMobs[mob]));
        AreaTitle_ForCast();
        SignBrief();
        return;
    }
    sMech = MECH_SLAM;
    StartCast(&gMobs[mob], 4);
    sShownMode = MODE_NONE;                             // the status line names the cast
}

// ------------------------------------------------------------------ the panel

static s16 sShownHp = -1, sShownCast = -1;             // what the bars last showed (Draw() resets them)
static s8 sShownMode = MODE_NONE;                       // (declared above: BossFight_PhaseCast resets it)

static void DrawBars(void)
{
    if (sBoss < 0)
        return;
    const Mob *m = &gMobs[sBoss];
    s32 max = Mob_MaxHp(m);                             // (a shiny boss has 4x: the species' own max read full)
    int hp = (int)((s64)m->hp * 100 / (max > 0 ? max : 1));
    hp = hp > 100 ? 100 : hp < 1 ? m->hp > 0 : hp;      // (alive: never 0 %)
    int cast = sCast ? (sCastLen - sCast) * CAST_W / sCastLen : 0;
    int mode = sCast ? MODE_CAST : m->stun ? MODE_STUN : Mob_Staggered(m) ? MODE_STAGGER : MODE_IDLE;
    // every 4 frames this repainted ~20k canvas pixels whether or not anything moved: only on a change now
    if (hp != sShownHp) {                               // HP: MapleStory's red gauge with its lit top line, the % on it
        sShownHp = (s16)hp;
        char b[8];
        int w = GAUGE_W * hp / 100;
        Text_FillRect(GAUGE_X, GAUGE_Y, GAUGE_W, GAUGE_H, TC_CLEAR);
        if (w > 0) {
            Text_FillRect(GAUGE_X, GAUGE_Y, w, GAUGE_H, TC_RED);
            Text_FillRect(GAUGE_X, GAUGE_Y + 1, w, 1, TC_LEGEND);
        }
        snprintf(b, sizeof b, "%d%%", hp);
        Text_DrawCentered(GAUGE_X + GAUGE_W / 2, GAUGE_Y, b, TC_WHITE);
    }
    if (cast != sShownCast) {                           // the Slam's cast bar (KeyDownBar) fills
        sShownCast = (s16)cast;
        Text_FillRect(CAST_X, CAST_Y, CAST_W, CAST_H, TC_CLEAR);
        if (cast > 0) {
            Text_FillRect(CAST_X, CAST_Y, cast, CAST_H, TC_LEGEND);
            Text_FillRect(CAST_X, CAST_Y + 1, cast, 1, TC_GOLD);
        }
    }
    if (mode != sShownMode) {                           // idle / stunned / casting: the icon and the lines
        sShownMode = (s8)mode;
        Text_FillRect(LINE_X, LINE_Y - 1, 256 - LINE_X, 13, TC_CLEAR);
        Text_FillRect(8, HIDE_Y, HIDE_X - 12, 18, TC_CLEAR);
        if (mode == MODE_IDLE) {
            ClearInfo();                        // (boss prep) its facts: "Inflicts: Darkness, Seal"
            char fi[48], fl[48];                        // / "Leaves: Sporesick" (the casts' panels use this space)
            bool hi = Ailment_BossInflicts(m->species, fi, sizeof fi), hl = Ailment_BossLeaves(m->species, fl, sizeof fl);
            if (hi || hl) {                             // on a dark strip: the arena's sigil art is busy
                int tw = hi ? Text_Width(fi) : 0, lw = hl ? Text_Width(fl) : 0;
                if (lw > tw)
                    tw = lw;
                tw = tw + 8 > 244 ? 244 : tw + 8;
                Text_Pill(8, INFO_Y - 1, tw, (hi + hl) * TEXT_LINE_H + 2, TC_SHADOW, TC_CHIP_EDGE);
            }
            int fy = INFO_Y;
            if (hi) {
                Text_DrawFit(12, fy, 236, fi, TC_MUTED);
                fy += TEXT_LINE_H;
            }
            if (hl)
                Text_DrawFit(12, fy, 236, fl, TC_MUTED);
        }
        static const char *const kLine[] = { "Slam", "Stunned!", "Slam!", "Staggered!" };   // (beta B41: facts only)
        static const u8 kCol[] = { TC_MUTED, TC_GREEN, TC_LEGEND, TC_GOLD };
        char named[40];
        snprintf(named, sizeof named, "%s!", sCastName ? sCastName : sMech == MECH_TRACE ? "Trace" : MechName(sMech));
        u8 sig, pm;
        u16 en;
        const u8 *ms = MechsOf(m, &sig, &pm, &en);
        if (mode != MODE_IDLE || !ms || ms[0] == MECH_NONE)     // a boss with a list: no idle name
            Text_DrawFit(LINE_X, LINE_Y, 194 - LINE_X, mode == MODE_CAST ? named : kLine[mode], kCol[mode]);   // (cut by the timer)
        if (mode == MODE_CAST && sMech == MECH_SLAM)
        {
            snprintf(named, sizeof named, "Runes %u/%u", sHit, sRunes);
            Text_Draw(12, HIDE_Y + 3, named, TC_GOLD);
        }
        sShownEnrage = -2;
        sShownSave = 0;                                 // (the line above cleared that corner)
        sShownMarks = -1;
        static const u8 kTone[] = { TREE_TONE_DIM, TREE_TONE_NORMAL, TREE_TONE_GLOW };
        SubGfx_TreeIconPx(ICON_SLOT_MECH, mode == MODE_STUN || mode == MODE_STAGGER ? UI_ICON_BOSS_STUN : mode == MODE_CAST ? MechIcon(sMech)
                          : UI_ICON_BOSS_SLAM, ICON_X, ICON_Y,
                          kTone[mode], 2, 32, true);
        if (sCast && sMech == MECH_TRACE)
            DrawSigil();                                // (the line above took the sigil's foot with it)
        if (sCast && PanelDrawn(sMech))
            DrawPanelMech();
    }
    {                                                   // the enrage timer: "Enrage 4:12", then "Enraged"
        u8 sig, pm;
        u16 en;
        MechsOf(m, &sig, &pm, &en);
        s32 left = en ? (s32)en - (s32)(sFightT / 60) : -1;
        s16 key = !en ? -1 : m->enraged ? 0x7FFF : (s16)(left < 0 ? 0 : left);
        if (key != sShownEnrage) {
            sShownEnrage = key;
            Text_FillRect(196, LINE_Y - 1, 58, 13, TC_CLEAR);
            char b[16];
            if (m->enraged)
                Text_DrawRight(250, LINE_Y, "Enraged", TC_RED);
            else if (en) {
                snprintf(b, sizeof b, "%ld:%02ld", (long)(key / 60), (long)(key % 60));
                Text_DrawRight(250, LINE_Y, b, key < 30 ? TC_RED : TC_MUTED);
            }
        }
    }
    s8 marks = mode != MODE_CAST ? (s8)Boon_Marks(NULL) : 0;      // "Mark of Moander 2/3", over the save's line
    if (marks != (sShownMarks < 0 ? 0 : sShownMarks)) {
        Text_FillRect(8, HIDE_Y, HIDE_X - 12, 18, TC_CLEAR);
        sShownSave = 0;
        if (marks) {
            char b[40];
            u8 lim;
            Boon_Marks(&lim);
            snprintf(b, sizeof b, "Mark of Moander %d/%u", marks, lim);
            Text_Draw(12, HIDE_Y + 3, b, TC_EPIC);
        }
    }
    sShownMarks = marks;
    s8 spent = sSaveMob >= 0 && mode != MODE_CAST && !marks;     // (a cast's sigil / runes / "Runes n/n" use that corner)
    if (spent != sShownSave) {                          // Hard Shell spent on this boss: "Iron Hide: Used"
        if (sShownSave == 1)
            Text_FillRect(8, HIDE_Y, HIDE_X - 12, 18, TC_CLEAR);
        sShownSave = spent;
        if (spent) {
            char b[40];
            snprintf(b, sizeof b, "%s: Used", sSaveName ? sSaveName : "Hard Shell");
            Text_Draw(12, HIDE_Y + 3, b, TC_MUTED);
        }
    }
}

static void DrawSigil(void)             // the path dim, the traced part gold, a ring on the next checkpoint
{
    Text_FillRect(TRACE_X - 12, TRACE_Y - 12, TRACE_W + 24, TRACE_H + 24, TC_CLEAR);
    for (int i = 1; i < sTn; i++) {
        u8 c = i < sTk ? TC_GOLD : TC_WHITE;         // (two px thick, a shadow under: it reads over the rune circle)
        Text_Line(sTx[i - 1], sTy[i - 1] + 2, sTx[i], sTy[i] + 2, TC_SHADOW);
        Text_Line(sTx[i - 1], sTy[i - 1], sTx[i], sTy[i], c);
        Text_Line(sTx[i - 1], sTy[i - 1] + 1, sTx[i], sTy[i] + 1, i < sTk ? TC_LEGEND : c);
    }
    for (int i = 0; i < sTn; i++)
        if (i >= sTk)
            Text_FillRect(sTx[i] - 1, sTy[i] - 1, 3, 3, i == 0 ? TC_LEGEND : TC_WHITE);
    if (sTk < sTn) {
        Text_Ring(sTx[sTk], sTy[sTk], 7, TC_LEGEND);
        Text_Ring(sTx[sTk], sTy[sTk], 6, TC_GOLD);
    }
    sTkShown = sTk;
}

static void DrawRune(int i, int shake)                  // shake: px off its place (a wrong tap), 0 = standing
{
    char b[8];
    bool done = i < sHit, next = i == sHit, bad = i == sBad;
    int x = sRx[i] + shake, y = sRy[i];
    SubGfx_TreeIconPx((u8)(ICON_SLOT_RUNE0 + i), (u16)(UI_ICON_BOSS_RUNE1 + i), x - RUNE_R, y - RUNE_R,
                      done ? TREE_TONE_DIM : next || bad ? TREE_TONE_GLOW : TREE_TONE_NORMAL, 2, 32, true);
    if (next || bad) {                                  // the one to tap now: a gold ring around it; a wrong one: red
        Text_Ring(x, y, RUNE_R + 3, bad ? TC_RED : TC_LEGEND);
        Text_Ring(x, y, RUNE_R + 2, bad ? TC_RED : TC_GOLD);
    }
    snprintf(b, sizeof b, "%d", i + 1);
    Text_DrawCentered(x, y - 6, b, done ? TC_MUTED : bad ? TC_RED : TC_WHITE);
}

static void ShakeBad(void)                              // a rune tapped out of turn: side to side, then still
{
    if (sBad < 0 || !sCast)
        return;
    static const s8 kOff[6] = { 3, -3, 2, -2, 1, 0 };
    if (sBadT && (--sBadT % 3) != 0)
        return;
    int i = sBad, off = sBadT ? kOff[5 - (sBadT / 3 < 5 ? sBadT / 3 : 5)] : 0;
    Text_FillRect(sRx[i] - RUNE_R - 7, sRy[i] - RUNE_R - 4, 2 * RUNE_R + 15, 2 * RUNE_R + 9, TC_CLEAR);
    if (!sBadT)
        sBad = -1;
    DrawRune(i, off);
}

static void Draw(void)
{
    char b[48];
    Text_FillRect(0, PANEL_Y, 256, 192 - PANEL_Y, TC_CLEAR);
    for (int i = 0; i < SCRUB_N; i++)                   // (the runes', the spores' slots)
        SubGfx_TreeIconPx((u8)(ICON_SLOT_RUNE0 + i), 0, 0, 0, 0, 2, 32, false);
    if (sBoss < 0) {
        SubGfx_TreeIconPx(ICON_SLOT_MECH, 0, 0, 0, 0, 2, 32, false);
        SubGfx_Specimen(0, 0, 0, false, false);
        return;
    }
    const Mob *m = &gMobs[sBoss];
    SubGfx_SpecimenOnDark(true);                        // (the card is dark: a dark boss gets a light edge)
    SubGfx_Specimen(m->species, SLOT_X, SLOT_Y, false, true);
    SubGfx_SpecimenOnDark(false);
    snprintf(b, sizeof b, "Lv %u", Mob_StatsAt(m->species, m->lv, m->boss)->level);
    int lw = Text_Width(b);
    Text_DrawRight(250, PANEL_Y + 6, b, TC_GOLD);
    Text_DrawEllipsis(82, PANEL_Y + 6, 250 - 82 - lw - 6, Mob_Name(m), TC_WHITE);
    if (sCast && sMech == MECH_SLAM)
        for (int i = 0; i < sRunes; i++)
            DrawRune(i, 0);
    if (sCast && sMech == MECH_TRACE)
        DrawSigil();
    if (sCast && PanelDrawn(sMech))
        DrawPanelMech();
    if (!sCast) {
        Text_Pill(HIDE_X, HIDE_Y, HIDE_W, 16, TC_CHIP_OFF, TC_CHIP_EDGE);
        Text_DrawCentered(HIDE_X + HIDE_W / 2, HIDE_Y + 2, "Hide", TC_WHITE);
    }
    sShownHp = -1;
    sShownCast = -1;
    sShownMode = MODE_NONE;
    DrawBars();
}

static void Open(void)
{
    sOpen = true;
    sWant = false;
    Ui_PagePanel();
    Ui_Backdrop("boss");                                // no art: the parchment stays (and its dark ink)
    Text_SetRowsDark(TEXT_ROW0, 24, Ui_BackdropOn());
    SubGfx_Acquire();                                   // the portrait: the boss's own sprite
    Draw();
}

static void Close(void)
{
    sOpen = false;
    SubGfx_TreeIconsFree();
    SubGfx_Release();
    Text_SetRowsDark(TEXT_ROW0, 24, false);
}

static void DrawPanelMech(void)        // (batch 2) the react button, the simon runes, the rot
{
    if (sMech == MECH_STAGGER) {                        // (set 3) its own draw, only what changed
        sStagShown = -1;
        DrawStagger();
        return;
    }
    Text_FillRect(8, 112, 248, 78, TC_CLEAR);
    if (sMech == MECH_RHYTHM) {
        DrawLane();
        return;
    }
    if (sMech == MECH_REACT) {
        Text_PillBevel(REACT_X, REACT_Y, REACT_W, REACT_H, TC_RED, TC_CHIP_EDGE, TC_LEGEND, TC_SHADOW, TC_SHADOW);
        Text_DrawCentered(REACT_X + REACT_W / 2, REACT_Y + REACT_H / 2 - 6, "Counter", TC_WHITE);
    } else if (sMech == MECH_SIMON) {
        int shown = (int)(sCastLen - sCast) / SIMON_SHOW;
        bool show = shown < sSeqN;
        for (int i = 0; i < sSeqN; i++) {
            bool lit = show ? sSeq[shown] == i : false;
            bool done = false;
            for (int k = 0; k < sSeqK; k++)
                done |= sSeq[k] == i;
            SubGfx_TreeIconPx((u8)(ICON_SLOT_RUNE0 + (i < 4 ? i : 3)), (u16)(UI_ICON_BOSS_RUNE1 + (i & 3)),
                              sRx[i] - RUNE_R, sRy[i] - RUNE_R, lit ? TREE_TONE_GLOW : done ? TREE_TONE_DIM : TREE_TONE_NORMAL,
                              2, 32, true);
            if (lit) {
                Text_Ring(sRx[i], sRy[i], RUNE_R + 3, TC_LEGEND);
                Text_Ring(sRx[i], sRy[i], RUNE_R + 2, TC_GOLD);
            }
        }
    } else if (sMech == MECH_SCRUB) {
        for (int i = 0; i < SCRUB_N; i++)              // (set 3) the Rot Spore in plague purple, not a box
            SubGfx_TreeIconPx((u8)(ICON_SLOT_RUNE0 + i), UI_ICON_BOSS_SPORE, sBx[i] - 12, sBy[i] - 12, TREE_TONE_NORMAL,
                              2, 24, sBx[i] != 0);
    }
}

// (set 3) the stagger gauge: what it has taken of what staggers it
static void DrawStagger(void)
{
    s32 dealt = sStagHp - gMobs[sBoss].hp;
    s16 w = (s16)(dealt <= 0 ? 0 : dealt >= sStagGoal ? 172 : dealt * 172 / sStagGoal);
    if (w == sStagShown)
        return;
    if (sStagShown < 0) {
        Text_FillRect(8, 112, 248, 78, TC_CLEAR);
        Text_DrawCentered(128, 124, "Stagger", TC_WHITE);
        Text_PillBevel(38, 140, 180, 18, TC_CELL, TC_CHIP_EDGE, TC_MUTED, TC_SHADOW, TC_SHADOW);
    }
    sStagShown = w;
    Text_FillRect(42, 144, 172, 10, TC_SHADOW);
    if (w) {
        Text_FillRect(42, 144, w, 10, TC_LEGEND);
        Text_FillRect(42, 145, w, 2, TC_GOLD);
    }
}

// (set 3) the rhythm lane: the beats coming in from the right, the ring where they're tapped
static void DrawLane(void)
{
    int e = (int)(sCastLen - sCast);
    // a dark strip across the panel (it reads over the summoning circle), the track down its middle, the ring
    Text_PillBevel(LANE_X0 - 6, LANE_Y - 17, LANE_X1 - LANE_X0 + 14, 34, TC_SHADOW, TC_CHIP_EDGE, TC_MUTED, TC_SHADOW,
                   TC_SHADOW);
    Text_FillRect(RING_X, LANE_Y - 1, LANE_X1 - RING_X, 2, TC_CHIP_OFF);
    u8 ring = sBeatFlash ? TC_GREEN : TC_GOLD;
    for (int r = BEAT_WIN - 1; r <= BEAT_WIN + 2; r++)
        Text_Ring(RING_X, LANE_Y, r, r == BEAT_WIN + 2 ? TC_SHADOW : ring);
    for (int k = 0; k < BEATS; k++) {
        int sp = BEAT_START + k * BEAT_GAP;
        if (sBeat[k] || e < sp)
            continue;
        int x = LANE_X1 - (e - sp) * BEAT_SPEED;
        if (x < LANE_X0 + 8)
            continue;
        Text_Pill(x - 8, LANE_Y - 8, 16, 16, TC_RED, TC_LEGEND);    // a drum head: red skin, gold rim, a shine
        Text_FillRect(x - 4, LANE_Y - 5, 4, 2, TC_WHITE);
    }
}

static bool PanelTouch(const UiTouch *t)   // (batch 2) true = it took the touch
{
    Mob *m = &gMobs[sBoss];
    if (sMech == MECH_STAGGER)
        return false;                                   // (nothing to tap: the taps go on to the page)
    if (sMech == MECH_RHYTHM) {                         // the beat in the ring; a tap with none there loses the next
        if (!t->down || !Ui_In(t->x, t->y, 0, LANE_Y - 44, 256, 88))
            return true;
        int e = (int)(sCastLen - sCast), best = -1, bd = BEAT_WIN + 1, next = -1;
        for (int k = 0; k < BEATS; k++) {
            int sp = BEAT_START + k * BEAT_GAP;
            if (sBeat[k] || e < sp)
                continue;
            int d = abs(LANE_X1 - (e - sp) * BEAT_SPEED - RING_X);
            if (d < bd) { bd = d; best = k; }
            if (next < 0)
                next = k;
        }
        if (best >= 0) {
            sBeat[best] = 1;
            sBeatFlash = 8;
            Sfx_PlayPitch(SND_CONFIRM, (u16)(1000 + 60 * best));
        } else {
            if (next >= 0)
                sBeat[next] = 2;
            Sfx_PlayPitch(SND_MENU_CLOSE, 520);
        }
        return true;
    }
    if (sMech == MECH_REACT) {
        if (t->down && Ui_In(t->x, t->y, REACT_X - 6, REACT_Y - 6, REACT_W + 12, REACT_H + 12)) {
            Text_FillRect(8, 112, 248, 78, TC_CLEAR);
            Interrupted(m, 120);
        }
        return true;
    }
    if (sMech == MECH_SIMON) {
        if (!t->down || (int)(sCastLen - sCast) < SIMON_SHOW * sSeqN || sSeqK >= sSeqN)
            return true;                                // (taps during the show don't count)
        for (int i = 0; i < sSeqN; i++) {
            int dx = t->x - sRx[i], dy = t->y - sRy[i];
            if (dx * dx + dy * dy > (RUNE_R + 6) * (RUNE_R + 6))
                continue;
            if (i == sSeq[sSeqK]) {
                sSeqK++;
                Sfx_PlayPitch(SND_CURSOR, (u16)(900 + 160 * sSeqK));
                if (sSeqK >= sSeqN) {
                    Text_FillRect(8, 112, 248, 78, TC_CLEAR);
                    Interrupted(m, 120);
                } else {
                    DrawPanelMech();
                }
            } else {
                Sfx_PlayPitch(SND_MENU_CLOSE, 620);
            }
            break;
        }
        return true;
    }
    if (sMech == MECH_SCRUB) {
        if (!t->down && !t->held)
            return true;
        int left = 0;
        bool rubbed = false;
        for (int i = 0; i < SCRUB_N; i++) {
            if (!sBx[i])
                continue;
            int dx = t->x - sBx[i], dy = t->y - sBy[i];
            if (dx * dx + dy * dy <= 16 * 16) {
                SubGfx_TreeIconPx((u8)(ICON_SLOT_RUNE0 + i), 0, 0, 0, 0, 2, 24, false);
                sBx[i] = 0;
                rubbed = true;
            } else {
                left++;
            }
        }
        if (rubbed)
            Sfx_PlayPitch(SND_CURSOR, (u16)(1500 - 90 * left));
        if (rubbed && !left) {
            sCast = 0;
            Ui_Toast("Cleansed", TC_GREEN);
            sNext = (u16)(gTest.bossMech ? 360 : 480 + Rng_Range(240));
            Draw();
        }
        return true;
    }
    return false;
}

static bool Near(int k, int x, int y)
{
    int dx = x - sTx[k], dy = y - sTy[k];
    return dx * dx + dy * dy <= TRACE_TOL * TRACE_TOL;
}

static void TraceTouch(const UiTouch *t)    // the stylus through the checkpoints in order (one may be skipped)
{
    if (sTk >= sTn)
        return;
    bool moved = false;
    for (int guard = 0; guard < 4 && sTk < sTn; guard++) {
        if (Near(sTk, t->x, t->y))
            sTk++;
        else if (sTk > 0 && sTk + 1 < sTn && Near(sTk + 1, t->x, t->y))
            sTk += 2;
        else
            break;
        moved = true;
    }
    if (!moved)
        return;
    Sfx_PlayPitch(SND_CURSOR, (u16)(900 + 1200 * sTk / sTn));
    if (sTk < sTn) {
        if (sTk - sTkShown >= 1)
            DrawSigil();
        return;
    }
    DrawSigil();
    Interrupted(&gMobs[sBoss], 150);
}

static void Update(const UiTouch *t)
{
    if ((sTick & 3) == 0)
        DrawBars();
    ShakeBad();
    if (sCast && sMech == MECH_TRACE && sBoss >= 0 && (t->down || t->held)) {
        TraceTouch(t);
        return;
    }
    if (sCast && sBoss >= 0 && PanelTouch(t))
        return;
    if (!t->down)
        return;
    if (!sCast && Ui_In(t->x, t->y, HIDE_X, HIDE_Y - 2, HIDE_W, 20)) {
        sHidden = sBoss;
        Pop();
        return;
    }
    if (sCast && sMech == MECH_TRACE && sBoss >= 0) {
        TraceTouch(t);
        return;
    }
    if (!sCast || sMech != MECH_SLAM || sBoss < 0 || sHit >= sRunes)
        return;
    int dx = t->x - sRx[sHit], dy = t->y - sRy[sHit];
    if (dx * dx + dy * dy > (RUNE_R + 6) * (RUNE_R + 6)) {
        for (int i = sHit + 1; i < sRunes; i++) {       // another rune, not its turn: it says so. The
            dx = t->x - sRx[i];                         // sequence stands as it was
            dy = t->y - sRy[i];
            if (dx * dx + dy * dy <= (RUNE_R + 2) * (RUNE_R + 2) && sBad < 0) {
                sBad = (s8)i;
                sBadT = 18;
                Sfx_PlayPitch(SND_MENU_CLOSE, 620);     // (the page's tap tick: this takes its voice)
                break;
            }
        }
        return;
    }
    sHit++;
    sBad = -1;
    Sfx_PlayPitch(SND_CURSOR, (u16)(900 + 160 * sHit)); // each a step up
    if (sHit < sRunes) {
        Draw();
        return;
    }
    Mob *m = &gMobs[sBoss];                             // every rune: interrupted
    sCast = 0;
    m->stun = 120;
    s32 bx = FX_INT(m->body.x), by = Body_DrawFeet(&m->body);
    Fx_Spawn(FX_STARS, bx, by - m->body.h, false);
    for (int k = -1; k <= 1; k += 2)                    // its own sound, and the boss rocks back
        Fx_Spawn(FX_HIT, bx + k * 12, by - m->body.h / 2, k < 0);
    Mob_Stagger(sBoss);
    Feel_Shake(3, 16);
    Hfx_Ripple(5, 24);
    Sfx_PlayPitch(SND_CHEST, 1500);
    Ui_Toast("Interrupted!", TC_GREEN);
    sNext = (u16)(480 + Rng_Range(240));
    Draw();
}

int BossFight_Current(void) { return sBoss; }

bool BossFight_SaveSpent(void) { return sBoss >= 0 && sSaveMob >= 0; }

void BossFight_SaveUsed(const char *skill)
{
    if (sBoss < 0)
        return;
    sSaveMob = sBoss;
    sSaveName = skill;
}

const UiPageDef gPageBoss = { Open, Update, Close, NULL, true };
