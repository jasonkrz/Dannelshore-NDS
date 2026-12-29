// Performance's "Busk". The same song, a different
// game for each instrument,
// each in its own voice (make_mg_sfx.py):
//   Guitar - Lanes (Guitar Hero): notes fall down a three-lane highway (low pitches left, high right) to the strike bar;
//       tap a lane as its note lands, hold a long one until its tail runs out.
//   Toy Drum - Circles (osu!): numbered hit circles pop up across the stage, an approach ring closing on each: tap it as
//       the ring meets it; a dotted line shows the next.
//   Violin - Bow (osu!'s sliders): every note a stroke: tap its head, then keep the stylus on the ball as it runs the
//       track (down-bow, up-bow by turns; its length the note's).
//   Pan Flute - Breath (SingStar's pitch line): notes scroll in as bars at their pitch's height; hold the stylus to set
//       the breath's height and keep it on each bar as it passes the line.
// Every hit plays its pitch, so a clean run plays the tune. The instrument (the catalog's icon) sways to the beat, jumps
// on a hit, shakes on a miss; quavers float off it in the lane's colour. Every 10 in a row someone tosses a coin to the
// tips; the tips pour in at the end. In a town the crowd gathers on the top screen (folk.c gFolkCrowd).
// Twists: Encore (the last quarter faster), Echo (lane notes fade halfway down; the circles' rings vanish before closing).
#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "sfx.h"
#include "gen/mg_sfx.h"
#include "fixed.h"
#include "life.h"
#include "minigame.h"
#include "subgfx.h"
#include "text.h"
#include "gen/assets.h"
#include "gen/songs.h"
#include "inventory.h"
#include "save.h"
#include "ui_common.h"
#include "music.h"

int gMgSong;                        // kSongs index (the session sets it)
extern u8 gFolkCrowd, gFolkCrowdT;  // folk.c: townsfolk gather while it's kept up

// songs learned from sheet music (bit = kSongs index; the first is always known). Saved: save.h songsKnown
u32 gSongsKnown = 1;                // (u32 from the band songs: past 16; the save keeps 24, save.h songsKnownX)
void Perform_Reset(void) { gSongsKnown = 1; }
bool Perform_SongKnown(int i) { return i == 0 || ((gSongsKnown >> i) & 1); }
u16 Perform_SongSheet(int i) { return kSongSheet[i]; }

int Perform_SheetSong(u16 item)
{
    for (int i = 1; item != ITEM_NONE && i < SONG_COUNT; i++)
        if (kSongSheet[i] == item)
            return i;
    return -1;
}

bool Perform_LearnSheet(u16 item)                   // used from the bag: teaches its song, spent
{
    char b[48];
    int i = Perform_SheetSong(item);
    if (i < 0 || !Inv_Count(item))   // (a sheet: spent from the bag)
        return false;
    if (Perform_SongKnown(i)) {
        Ui_Toast("Already known", TC_MUTED);
        return false;
    }
    gSongsKnown |= 1u << i;
    Inv_Take(item, 1);
    snprintf(b, sizeof b, "Learned: %s", kSongs[i].name);
    Ui_Toast(b, TC_GOLD);
    Sfx_Play(SND_QUEST_DONE);
    Save_RequestSoon();
    return true;
}

int Perform_SongCount(void) { return SONG_COUNT; }
const char *Perform_SongName(int i) { return kSongs[i].name; }
int Perform_SongLv(int i) { return kSongs[i].lv; }
u16 Perform_SongBuff(int i) { return kSongs[i].buff; }
int Perform_SongBpm(int i) { return kSongs[i].bpm; }
int Perform_SongNotes(int i) { return kSongs[i].count; }
int Perform_SongBand(int i) { return kSongs[i].vocal ? 2 : kSongs[i].groove ? 1 : 0; }

enum { BKV_PLAIN, BKV_ENCORE, BKV_ECHO };
// the instrument sets the style and the voice; the song is the same
enum { ST_STRUM, ST_BREATH, ST_BEAT, ST_BOW, ST_COUNT };
static const char *const kStyleName[ST_COUNT] = { "Strum", "Breath", "Beat", "Bow" };
static int sStyle, sVoice, sTrans;

static int StyleOf(u16 inst)
{
    return inst == ITEM_PAN_FLUTE ? ST_BREATH : inst == ITEM_TOY_DRUM ? ST_BEAT : inst == ITEM_VIOLIN ? ST_BOW : ST_STRUM;
}
static int InstSprite(u16 inst) { return inst == ITEM_LARKS_LYRE ? 4 : StyleOf(inst); }   // (perform_art busk_inst4: the harp)

const char *Perform_StyleName(u16 inst) { return kStyleName[StyleOf(inst)]; }
enum { NM_LANE, NM_CIRCLE, NM_SLIDER, NM_PITCH };   // a note's mode (one per instrument)
enum { NS_WAIT, NS_HIT, NS_HOLD, NS_MISS, NS_DROP };

#define LANES 3
#define LX(l) (112 + (l) * 40)      // the lanes' middles
#define LANE_HW 19
#define TOPY 74                     // lane notes appear here (inside the highway)
#define HY 136                      // the hit line (the pads), inside the scene
#define PAD_R 11
#define JUDGE_Y 158                 // Perfect / Good / Miss under each pad (the navy strip under the scene)
#define FIELD_X0 70
#define FIELD_X1 218
#define FIELD_Y0 62
#define STAGE_X0 84                 // where the solo's circles may sit
#define STAGE_X1 204
#define STAGE_Y0 82
#define STAGE_Y1 140
#define CIRC_R 10
#define APPROACH sAppr              // frames an approach ring takes to close (by the song: BuskBegin)
static int sAppr = 40;
#define LEAD 120                    // frames before the first note lands
#define PT_NOW_X 96                 // Breath: the line notes are played at, the field to its right
#define PT_X0 72
#define PT_X1 216
#define PT_Y0 78
#define PT_Y1 146
#define PT_SPEED 520                // px a frame the notes scroll in, x256
#define IX 44                       // the instrument
#define IY 106
#define TIPS_X 237                  // the tips: in the score panel (the coins fly to it)
#define TIPS_Y 130
#define OAM_QUAVER MG_OAM_FIRST     // 1..5: quavers floating off the instrument (matrices 2..6)
#define QUAVERS 5
#define OAM_INST (MG_OAM_FIRST + 5) // the instrument (the catalog's icon, perform_art.py busk_inst*; matrix 7)
#define MX_INST 7
#define OAM_COIN (MG_OAM_FIRST + 6)
#define OAM_TIPCOIN (MG_OAM_FIRST + 7)
#define HW_TOP 64                   // (the dark ink starts here, BuskBegin: above it the panel ink would read cream)
#define HW_X0 (LX(0) - 20)          // the highway (Lanes): a dark road, lane by lane, beat lines rolling down it
#define HW_X1 (LX(2) + 20)
#define OAM_NOTE MG_OAM_X_FIRST     // the falling lane notes (32)
#define NOTE_SPR 32
#define MAX_NOTES 192
#define END_T 70

static const SongDef *sSong;
static u8 sState[MAX_NOTES], sPts[MAX_NOTES], sMode[MAX_NOTES], sNum[MAX_NOTES];
static s16 sCx[MAX_NOTES], sCy[MAX_NOTES], sEx[MAX_NOTES], sEy[MAX_NOTES];
static int sN, sNext, sT, sF, sWin, sCombo, sBest, sJudged, sEnd, sEndT, sTips, sCoinT, sCoinX, sCoinY;
static int sPadT[LANES], sPadBad[LANES], sJudgeT[LANES], sBounce, sWobble, sHoldLane[LANES];
static const char *sJudge[LANES];
static u8 sJudgeCol[LANES];
// points: a hit
// 50 (Perfect) / 30 (Good), a sustain and a held breath or bow a tick at a time, all times the streak's multiplier
// (x2 at 10 in a row, x3 at 20, x4 at 30). The result card's score stays the accuracy (0-100).
static u32 sPoints;
static int Mult(void) { return 1 + (sCombo >= 30 ? 3 : sCombo / 10); }
static int sBeatNext;               // the backing's next eighth (the zone's music rests while a song plays)
static int sEncoreAt;               // the song's 16th the Encore starts at (beyond the end: none)
static u16 sInst;                   // the instrument's item
static int sSlide = -1;             // the slider being ridden
static int sSlideOff;                // frames in a row the stylus has been off the slider's ball
static int sBurstX = -1, sBurstY, sBurstT;       // a hit circle bursting
static int sCJx, sCJy, sCJt;                     // the solo's Perfect / Good / Miss, by the circle
static const char *sCJ;
static u8 sCJCol;
static int sModeShown = -1;         // the section announced last (Solo / Finale)
static const char *sLabel;          // ... shown at the top of the field a moment (the style; Solo; Finale)
static int sLabelT;
static u16 sOn[MAX_NOTES], sTot[MAX_NOTES];      // Breath: frames on a note's pitch, of its frames
static s32 sBreathY;                // ... the breath cursor's height (x256)
static int sVoiceT, sOnNote = -1;   // ... the next re-sound of a held note, the note being sounded
typedef struct { int x, y, t, lane; } Quaver;
static Quaver sQ[QUAVERS];
static int sQNext;

// semitones from C5 -> the pluck's rate (1024 = C5)
static u16 Rate(int semi)
{
    static const u16 k[12] = { 1024, 1085, 1149, 1218, 1290, 1367, 1448, 1534, 1625, 1722, 1825, 1933 };
    int o = 0;
    while (semi < 0) { semi += 12; o--; }
    while (semi >= 12) { semi -= 12; o++; }
    u32 r = k[semi];
    return (u16)(o >= 0 ? r << o : r >> -o);
}

// a note's lane follows the tune's contour, as a Guitar Hero chart does: up a step right, down a step left,
// the same note the same lane (by pitch alone most of a song sat in the middle lane). Set by ChartNotes.
static u8 sLaneOf[192];
static int Lane(int i) { return sLaneOf[i]; }

// a 16th of the song -> the frame its note lands (Encore: the rest a quarter faster)
static int FrameOf(int t16)
{
    int k = 900 * 256 / sSong->bpm;                                  // frames a 16th, x256
    if (t16 <= sEncoreAt)
        return LEAD + t16 * k / 256;
    return LEAD + sEncoreAt * k / 256 + (t16 - sEncoreAt) * k * 4 / 5 / 256;
}

static const SongNote *Note(int i) { return &kSongNotes[sSong->first + i]; }
static bool IsLong(int i) { return Note(i)->len >= 8; }
static int EndOf(int i) { return FrameOf(Note(i)->t + Note(i)->len - 2); }

static u8 LaneInk(int l) { static const u8 k[LANES] = { TC_RED, TC_GOLD, TC_BLUE }; return k[l]; }
static u8 NoteInk(int i) { return LaneInk(Lane(i)); }

// ---- the map: which mode each note plays in, and where a circle sits

// the backing: the chords go C F G C a bar each; the bass plays the root on the bar's first beat and the fifth on its
// third (a waltz: the root only), a brush on the off-beats
// (later) a groove for each kind
// of song: the old tunes keep the folk bass and brush; a sung song brings the band, its chords bar by bar
enum { GR_FOLK, GR_BALLAD, GR_PUNK, GR_POP, GR_INDIE, GR_CLAP, GR_STOMP, GR_DUEL, GR_COUNT };
typedef struct { u8 kick, snare, clap, hat, bass, keys, arp; } Groove;   // bit = the eighth of a 4/4 bar it plays on
static const Groove kGroove[GR_COUNT] = {
    [GR_BALLAD] = { 0x01, 0x00, 0x00, 0x00, 0x11, 0x00, 0xFF },   // fingerpicked: an arpeggio on every eighth
    [GR_PUNK]   = { 0x31, 0x44, 0x00, 0xFF, 0xFF, 0x11, 0x00 },   // driving eighths, the chord on 1 and 3
    [GR_POP]    = { 0x11, 0x44, 0x00, 0xFF, 0x51, 0x29, 0x00 },   // a strum on 1, the and-of-2, the and-of-3
    [GR_INDIE]  = { 0x29, 0x44, 0x00, 0xFF, 0xFF, 0x11, 0x00 },
    [GR_CLAP]   = { 0x11, 0x00, 0x44, 0xAA, 0x55, 0xAA, 0x00 },   // handclaps, a walking bass, chords off the beat
    [GR_STOMP]  = { 0x11, 0x00, 0x44, 0x00, 0x01, 0x01, 0x00 },   // stomp, clap, stomp, clap
    [GR_DUEL]   = { 0x55, 0x44, 0x00, 0xFF, 0xFF, 0x00, 0xFF },   // four on the floor, the arpeggio racing
};

static void Backing(void)
{
    int lastT = Note(sN - 1)->t + Note(sN - 1)->len;
    int per = sSong->beats * 2;                             // eighths a bar
    while (sBeatNext * 2 <= lastT && FrameOf(sBeatNext * 2) <= sT) {
        int bar = sBeatNext / per, e = sBeatNext % per, beat = e >> 1;
        int root = sSong->chord[bar & 3], third = (sSong->minor >> (bar & 3)) & 1 ? 3 : 4;
        sBeatNext++;
        if (sSong->groove == GR_FOLK) {                     // the old tunes: a bass on 1 and 3, a brush between
            if (e & 1)
                continue;
            if (beat == 0)
                Sfx_MgPitch(MGS_BASS, Rate(root));
            else if (beat == 2 && sSong->beats == 4)
                Sfx_MgPitch(MGS_BASS, Rate(root + 7));
            else
                Sfx_MgPitch(MGS_BRUSH, (u16)(1024 + (beat & 1) * 96));
            continue;
        }
        const Groove *g = &kGroove[sSong->groove < GR_COUNT ? sSong->groove : GR_POP];
        u8 bit = (u8)(1u << (e & 7));
        if (g->kick & bit)
            Sfx_MgPitch(MGS_KICK, 1024);
        if (g->snare & bit)
            Sfx_MgPitch(MGS_SNARE, 1024);
        if (g->clap & bit)
            Sfx_MgPitch(MGS_CLAP, (u16)(1000 + (bar & 1) * 48));
        if (g->hat & bit)
            Sfx_MgPitch(MGS_BRUSH, (u16)((e & 1) ? 1180 : 1300));
        if (g->bass & bit) {                                // root; the clap's walk: root, third, fifth, sixth
            static const s8 kWalk[4] = { 0, 0, 7, 9 };
            int step = sSong->groove == GR_CLAP ? (beat == 1 ? third : kWalk[beat & 3]) :
                       sSong->groove == GR_DUEL ? (e & 1) * 12 : 0;
            Sfx_MgPitch(MGS_BASS, Rate(root + step));
        }
        if (g->keys & bit) {                                // the chord, under the tune (root position, around C4)
            int r = root > 2 ? root - 12 : root;
            Sfx_MgPitch(MGS_KEYS, Rate(r));
            Sfx_MgPitch(MGS_KEYS, Rate(r + third));
            Sfx_MgPitch(MGS_KEYS, Rate(r + 7));
        }
        if (g->arp & bit) {                                 // root, fifth, octave, third ... up and back
            static const s8 kArp[8] = { 0, 7, 12, 16, 12, 7, 0, 7 };
            int t = kArp[e & 7];
            t = t == 16 ? 12 + third : t;
            Sfx_MgPitch(MGS_KEYS, Rate((root > 2 ? root - 12 : root) + t));
        }
    }
}

static void ChartNotes(void)
{
    // Guitar: Lanes; Toy Drum: Circles; Violin: Bow (every note a
    // stroke along a track, its length by the note's); Pan Flute: Breath (keep the breath on each note's pitch)
    int num = 0;
    int px = -100, py = -100;
    for (int i = 0, l = 1; i < sN; i++) {                          // the lanes, by the contour
        if (i) {
            int d = Note(i)->pitch - Note(i - 1)->pitch;
            l = clamp_s32(l + (d > 0 ? 1 : d < 0 ? -1 : 0), 0, LANES - 1);
            if (d && l == sLaneOf[i - 1])                           // (at an edge: a big leap still moves)
                l = l == 0 ? 1 : l == LANES - 1 ? LANES - 2 : l;
        }
        sLaneOf[i] = (u8)l;
    }
    for (int i = 0; i < sN; i++) {
        const SongNote *n = Note(i);
        if (sStyle == ST_STRUM) {
            sMode[i] = NM_LANE;
            continue;
        }
        if (sStyle == ST_BREATH) {
            sMode[i] = NM_PITCH;
            continue;
        }
        sMode[i] = sStyle == ST_BEAT ? NM_CIRCLE : NM_SLIDER;
        // a circle sits by its pitch across the stage, its height weaving; never on top of the last one
        int x = STAGE_X0 + (n->pitch + 5) * (STAGE_X1 - STAGE_X0) / 17;
        int y = STAGE_Y0 + ((i * 23 + (n->pitch + 5) * 7) % (STAGE_Y1 - STAGE_Y0));
        if (abs_s32(x - px) < 2 * CIRC_R + 4 && abs_s32(y - py) < 2 * CIRC_R + 4)
            y = py > (STAGE_Y0 + STAGE_Y1) / 2 ? py - 3 * CIRC_R : py + 3 * CIRC_R;
        sCx[i] = (s16)clamp_s32(x, STAGE_X0, STAGE_X1);
        sCy[i] = (s16)clamp_s32(y, STAGE_Y0, STAGE_Y1);
        sNum[i] = (u8)(num % 99 + 1);                               // (numbered on through the song, 1..99 again)
        num++;
        if (sMode[i] == NM_SLIDER) {                                // a bow stroke: down-bow, up-bow, by turns
            int len = clamp_s32(n->len * 5, 22, 60);
            int dir = (num & 1) ? 1 : -1;
            if (sCx[i] + dir * len > STAGE_X1 || sCx[i] + dir * len < STAGE_X0)
                dir = -dir;
            sEx[i] = (s16)clamp_s32(sCx[i] + dir * len, STAGE_X0, STAGE_X1);
            sEy[i] = (s16)clamp_s32(sCy[i] + ((num & 2) ? 10 : -10), STAGE_Y0, STAGE_Y1);
        }
        px = sCx[i];
        py = sCy[i];
    }
}

// the lanes show while a lane note is near (or one is held)
static bool LanesNear(void)
{
    for (int l = 0; l < LANES; l++)
        if (sHoldLane[l] >= 0)
            return true;
    for (int i = sNext; i < sN; i++) {
        int f = FrameOf(Note(i)->t);
        if (f - sT > sF + 20)
            break;
        if (sMode[i] == NM_LANE && sState[i] == NS_WAIT)
            return true;
    }
    return false;
}

static void AddQuaver(int lane)
{
    Quaver *q = &sQ[sQNext];
    sQNext = (sQNext + 1) % QUAVERS;
    q->x = IX + 6 + (int)Rng_Range(9) - 4;
    q->y = IY - 14;
    q->t = 40;
    q->lane = lane;
}

static void Coin(void)
{
    if (sCoinT)
        return;
    sCoinT = 30;
    sCoinX = FIELD_X0 + (int)Rng_Range(FIELD_X1 - FIELD_X0);
    sCoinY = 64;
    sTips++;
}

static void Judge(int i, int pts, bool miss)
{
    const char *what = miss ? (sState[i] == NS_DROP ? "Dropped" : "Miss") : pts >= 100 ? "Perfect" : "Good";
    u8 col = miss ? TC_RED : pts >= 100 ? TC_GOLD : TC_GREEN;
    if (sMode[i] == NM_LANE) {
        int l = Lane(i);
        sJudge[l] = what;
        sJudgeCol[l] = col;
        sJudgeT[l] = 22;
    } else {
        sCJ = what;
        sCJCol = col;
        sCJt = 22;
        sCJx = sMode[i] == NM_PITCH ? PT_NOW_X + 24 : sCx[i];
        sCJy = sMode[i] == NM_PITCH ? PT_Y0 + 2 : sCy[i] + CIRC_R + 3;
    }
}

static void Hit(int i, int pts)
{
    const SongNote *n = Note(i);
    int lane = Lane(i);
    sPts[i] = (u8)pts;
    bool hold = (sMode[i] == NM_LANE && IsLong(i)) || sMode[i] == NM_SLIDER;
    sState[i] = hold ? NS_HOLD : NS_HIT;
    if (sMode[i] == NM_LANE && hold)
        sHoldLane[lane] = i;
    else if (sMode[i] == NM_SLIDER)
        sSlide = i, sSlideOff = 0;
    else
        sJudged++;
    sCombo++;
    if (sCombo > sBest)
        sBest = sCombo;
    sPoints += (u32)(pts >= 100 ? 50 : 30) * Mult();
    Sfx_MgPitch(sVoice, Rate(sTrans + n->pitch));
    sBounce = 8;
    AddQuaver(lane);
    Judge(i, pts, false);
    if (sMode[i] == NM_LANE) {
        sPadT[lane] = 10;
        sPadBad[lane] = 0;
        if (pts >= 100)
            Mg_Sparkle(LX(lane), HY - PAD_R - 4, 2, TC_GOLD);
    } else {                                                         // the circle bursts outward
        sBurstX = sCx[i];
        sBurstY = sCy[i];
        sBurstT = 10;
        Mg_Chips(sCx[i], sCy[i], pts >= 100 ? 4 : 2, true, (const u8[4]){ NoteInk(i), TC_WHITE, NoteInk(i), TC_GOLD });
    }
    if (sCombo % 10 == 0)                                           // the crowd: a coin into the satchel
        Coin();
}

static void Miss(int i, int state)
{
    sState[i] = (u8)state;
    if (state == NS_MISS)
        sPts[i] = 0;
    sJudged++;
    sCombo = 0;
    sWobble = 12;
    // the instrument plays it wrong: a semitone off and detuned
    Sfx_MgPitch(sVoice, (u16)(Rate(sTrans + Note(i)->pitch + ((i & 1) ? 1 : -1)) * 106 / 100));
    Judge(i, 0, true);
    if (sMode[i] == NM_LANE) {
        int lane = Lane(i);
        sPadT[lane] = 10;
        sPadBad[lane] = 1;
    }
}

// ---- Breath (the pan flute): notes scroll in from the right as bars at their pitch's height; hold the stylus to set the
// breath's height and keep it on each bar while it passes the line. On the bar the note sounds (and again as it's held),
// sparks fly off it and the cursor takes the lane's colour; a note is judged as it ends: the share of it you stayed on

static void Disc(int cx, int cy, int r, u8 col);
static void DrawLaneNotes(void);

static int PitchY(int p) { return PT_Y1 - 6 - (p + 5) * (PT_Y1 - PT_Y0 - 12) / 17; }
static int NoteEndF(int i) { return FrameOf(Note(i)->t + Note(i)->len); }

static void BreathUpdate(const UiTouch *t)
{
    if (t->held && t->y >= MG_AREA_Y) {                             // the breath follows the stylus, snappily
        s32 want = clamp_s32(t->y, PT_Y0 + 4, PT_Y1 - 4) << 8;
        sBreathY += (want - sBreathY) / 2;
    } else if (sBreathY < (PT_Y1 << 8))
        sBreathY += 256;                                            // let go: it sinks
    int cy = sBreathY >> 8, tol = 4 + 3 * sWin / 100;
    int on = -1;
    for (int i = sNext; i < sN; i++) {
        int f = FrameOf(Note(i)->t);
        if (f > sT)
            break;
        if (sState[i] != NS_WAIT)
            continue;
        if (sT < NoteEndF(i)) {
            sTot[i]++;
            if (t->held && abs_s32(cy - PitchY(Note(i)->pitch)) <= tol) {
                sOn[i]++;
                on = i;
                if ((sT & 3) == 0)
                    sPoints += (u32)2 * Mult();                    // the breath scores while it's on the note
            }
        } else {                                                    // its end: judged by the share held on it
            int pts = sTot[i] ? sOn[i] * 100 / sTot[i] : 0;
            if (pts >= 40) {
                sPts[i] = (u8)(pts >= 90 ? 100 : pts);
                sState[i] = NS_HIT;
                sJudged++;
                sPoints += (u32)(pts >= 90 ? 50 : 30) * Mult();
                sCombo++;
                if (sCombo > sBest)
                    sBest = sCombo;
                AddQuaver(Lane(i));
                Judge(i, sPts[i], false);
                if (sCombo % 10 == 0)
                    Coin();
            } else {
                sPts[i] = (u8)pts;
                Miss(i, NS_MISS);
            }
        }
    }
    if (on >= 0 && (on != sOnNote || sT >= sVoiceT)) {             // on the note: it sounds, and again as it's held
        Sfx_MgPitch(sVoice, Rate(sTrans + Note(on)->pitch));
        sVoiceT = sT + 30;
        sBounce = 5;
    }
    if (on >= 0 && (sT & 3) == 0)
        Mg_Chips(PT_NOW_X, cy, 1, true, (const u8[4]){ NoteInk(on), TC_WHITE, NoteInk(on), TC_GOLD });
    sOnNote = on;
}

static void DrawBreath(void)
{
    Text_FillRect(PT_X0, PT_Y0 - 4, PT_X1 - PT_X0, PT_Y1 - PT_Y0 + 8, TC_CHIP_OFF);
    for (int k = 0; k < 5; k++)                                     // the staff
        Text_FillRect(PT_X0 + 2, PT_Y0 + 4 + k * (PT_Y1 - PT_Y0 - 8) / 4, PT_X1 - PT_X0 - 4, 1, TC_CHIP_EDGE);
    for (int i = sNext; i < sN; i++) {
        int f = FrameOf(Note(i)->t), e = NoteEndF(i);
        int x0 = PT_NOW_X + (f - sT) * PT_SPEED / 256, x1 = PT_NOW_X + (e - sT) * PT_SPEED / 256 - 2;
        if (x0 > PT_X1)
            break;
        if (sState[i] == NS_HIT || sState[i] == NS_MISS || x1 < PT_X0)
            continue;
        x0 = clamp_s32(x0, PT_X0 + 2, PT_X1 - 2);
        x1 = clamp_s32(x1, PT_X0 + 2, PT_X1 - 2);
        int y = PitchY(Note(i)->pitch);
        if (x1 > x0) {
            Text_FillRect(x0, y - 3, x1 - x0, 7, TC_WHITE);
            Text_FillRect(x0 + 1, y - 2, x1 - x0 - 2 > 0 ? x1 - x0 - 2 : 1, 5, NoteInk(i));
            if (i == sOnNote)
                Text_FillRect(x0 + 1, y - 1, x1 - x0 - 2 > 0 ? x1 - x0 - 2 : 1, 2, TC_WHITE);
        }
    }
    Text_FillRect(PT_NOW_X, PT_Y0 - 2, 1, PT_Y1 - PT_Y0 + 4, TC_WHITE);   // the line they're played at
    int cy = sBreathY >> 8;
    Disc(PT_NOW_X, cy, 6, TC_WHITE);
    Disc(PT_NOW_X, cy, 4, sOnNote >= 0 ? NoteInk(sOnNote) : TC_MUTED);
}

// ---- drawing

static void Disc(int cx, int cy, int r, u8 col)
{
    for (int dy = -r; dy <= r; dy++) {
        int w = 0;
        while ((w + 1) * (w + 1) + dy * dy <= r * r)
            w++;
        Text_FillRect(cx - w, cy + dy, 2 * w + 1, 1, col);
    }
}

static void DottedLine(int x0, int y0, int x1, int y1, u8 col)
{
    int n = (abs_s32(x1 - x0) + abs_s32(y1 - y0)) / 5;
    for (int k = 2; k < n - 1; k++)
        Text_FillRect(x0 + (x1 - x0) * k / n, y0 + (y1 - y0) * k / n, 2, 2, col);
}

static void DrawCircleNote(int i)
{
    int f = FrameOf(Note(i)->t), d = f - sT;
    u8 ink = NoteInk(i);
    if (sMode[i] == NM_SLIDER) {                                    // the track under it, then the ball when ridden
        int x0 = sCx[i], y0 = sCy[i], x1 = sEx[i], y1 = sEy[i];
        for (int w = -5; w <= 5; w += 5)
            Text_Line(x0, y0 + w, x1, y1 + w, w ? TC_CHIP_EDGE : ink);
        Disc(x1, y1, 5, TC_CHIP_EDGE);
        if (sState[i] == NS_HOLD) {
            int e = EndOf(i), span = e - f;
            int k = span > 0 ? clamp_s32((sT - f) * 256 / span, 0, 256) : 256;
            int bx = x0 + (x1 - x0) * k / 256, by = y0 + (y1 - y0) * k / 256;
            Disc(bx, by, 7, TC_WHITE);
            Disc(bx, by, 5, ink);
            Text_Ring(bx, by, 14, TC_WHITE);                         // the follow circle: keep the stylus in it
            return;
        }
    }
    if (sState[i] != NS_WAIT)
        return;
    Disc(sCx[i], sCy[i], CIRC_R, TC_WHITE);
    Disc(sCx[i], sCy[i], CIRC_R - 2, ink);
    char b[4];
    snprintf(b, sizeof b, "%u", sNum[i]);
    Text_DrawCentered(sCx[i] + 1, sCy[i] - 5, b, TC_WHITE);
    // the approach ring closes on it (Echo: it stops showing in the last third)
    if (d > 0 && d <= APPROACH) {
        int r = CIRC_R + 2 + d * 22 / APPROACH;
        r = r > sCy[i] - HW_TOP - 2 ? sCy[i] - HW_TOP - 2 : r;     // (kept inside the dark field: above it is never cleared)
        Text_Ring(sCx[i], sCy[i], r, ink);
    }
}

static void DrawField(void)
{
    Text_FillRect(FIELD_X0, FIELD_Y0, FIELD_X1 - FIELD_X0, JUDGE_Y + 12 - FIELD_Y0, TC_CLEAR);
    if (sStyle == ST_BREATH)
        DrawBreath();
    if (LanesNear()) {
        // the highway: a dark road from the top of the field to under the pads, three lanes split by rails, a beat line
        // rolling down it with the tempo (a bar's line brighter), the strike bar across the pads
        Text_FillRect(HW_X0, HW_TOP, HW_X1 - HW_X0, HY + PAD_R + 4 - HW_TOP, TC_CHIP_OFF);
        Text_FillRect(HW_X0, HW_TOP, 2, HY + PAD_R + 4 - HW_TOP, TC_CHIP_EDGE);
        Text_FillRect(HW_X1 - 2, HW_TOP, 2, HY + PAD_R + 4 - HW_TOP, TC_CHIP_EDGE);
        for (int l = 1; l < LANES; l++)
            Text_FillRect(LX(l) - 20, HW_TOP, 1, HY + PAD_R + 4 - HW_TOP, TC_CHIP_EDGE);
        int beat16 = 4, k = 900 * 256 / sSong->bpm;                 // frames a 16th, x256
        int t16 = ((sT - LEAD) * 256 / (k ? k : 1));
        for (int b = t16 / beat16 - 1; b <= t16 / beat16 + 16; b++) {
            if (b < 0)
                continue;
            int d = FrameOf(b * beat16) - sT;
            if (d < -6 || d > sF)
                continue;
            int y = HY - d * (HY - TOPY) / sF;
            if (y < HW_TOP || y > HY + PAD_R)
                continue;
            bool bar = b % sSong->beats == 0;
            Text_FillRect(HW_X0 + 2, y, HW_X1 - HW_X0 - 4, bar ? 2 : 1, bar ? TC_MUTED : TC_CHIP_EDGE);
        }
        Text_FillRect(HW_X0 + 2, HY - 1, HW_X1 - HW_X0 - 4, 3, TC_WHITE);        // the strike bar
        for (int l = 0; l < LANES; l++) {
            u8 ink = sPadT[l] ? (sPadBad[l] ? TC_RED : TC_WHITE) : LaneInk(l);
            if (sPadT[l] > 2)
                Disc(LX(l), HY, PAD_R - 1, sPadBad[l] ? TC_RED : LaneInk(l));   // struck: the pad lights up
            Text_Ring(LX(l), HY, PAD_R, ink);
            Text_Ring(LX(l), HY, PAD_R + 1, TC_CHIP_EDGE);
        }
        for (int i = sNext; i < sN; i++) {                          // the tails of long lane notes
            int f = FrameOf(Note(i)->t);
            if (f - sT > sF)
                break;
            if (sMode[i] != NM_LANE || !IsLong(i) || (sState[i] != NS_WAIT && sState[i] != NS_HOLD))
                continue;
            int l = Lane(i);
            int yh = sState[i] == NS_HOLD ? HY : HY - (f - sT) * (HY - TOPY) / sF;
            int ye = HY - (EndOf(i) - sT) * (HY - TOPY) / sF;
            if (ye < TOPY) ye = TOPY;
            if (yh > HY) yh = HY;
            if (ye < yh) {                                          // a sustain: a bright rail up the lane
                Text_FillRect(LX(l) - 3, ye, 7, yh - ye, LaneInk(l));
                Text_FillRect(LX(l) - 1, ye, 3, yh - ye, TC_WHITE);
            }
        }
        DrawLaneNotes();
    }
    for (int l = 0; l < LANES; l++)
        if (sJudgeT[l])
            Text_DrawCentered(LX(l), JUDGE_Y, sJudge[l], sJudgeCol[l]);
    // the solo: circles, the latest drawn first so the next one sits on top; a dotted line on to the one after
    int last = -1;
    for (int i = sNext; i < sN; i++) {
        if (FrameOf(Note(i)->t) - sT > APPROACH + 6)
            break;
        if (sMode[i] == NM_CIRCLE || sMode[i] == NM_SLIDER)
            last = i;
    }
    for (int i = last; i >= sNext && i >= 0; i--) {
        if (sMode[i] != NM_CIRCLE && sMode[i] != NM_SLIDER)
            continue;
        if (sState[i] != NS_WAIT && !(sMode[i] == NM_SLIDER && sState[i] == NS_HOLD))
            continue;
        if (i + 1 <= last && sState[i] == NS_WAIT && (sMode[i + 1] == NM_CIRCLE || sMode[i + 1] == NM_SLIDER))
            DottedLine(sCx[i], sCy[i], sCx[i + 1], sCy[i + 1], TC_CHIP_EDGE);
        DrawCircleNote(i);
    }
    if (sBurstT > 0) {                                              // a hit circle bursts
        Text_Ring(sBurstX, sBurstY, CIRC_R + (10 - sBurstT) * 2, TC_WHITE);
        sBurstT--;
    }
    if (sCJt) {
        sCJt--;
        Text_DrawCentered(sCJx, sCJy, sCJ, sCJCol);
    }
    if (sLabelT > 0 && sLabel) {                                    // the section's name, a moment, at the top
        sLabelT--;
        Text_FillRect(FIELD_X0 + 30, HW_TOP, FIELD_X1 - FIELD_X0 - 60, 11, TC_CHIP_OFF);
        Text_DrawCentered((FIELD_X0 + FIELD_X1) / 2, HW_TOP, sLabel, TC_GOLD);
    }
}

// a lane note is a
// disc in its lane's colour, a white rim and a glint, like its pad
static void DrawLaneNotes(void)
{
    for (int i = sNext; i < sN; i++) {
        int f = FrameOf(Note(i)->t);
        if (f - sT > sF)
            break;
        if (sMode[i] != NM_LANE || (sState[i] != NS_WAIT && sState[i] != NS_HOLD))
            continue;
        int l = Lane(i);
        int y = sState[i] == NS_HOLD ? HY : HY - (f - sT) * (HY - TOPY) / sF;
        if (gMgVariant == BKV_ECHO && sState[i] == NS_WAIT && y > TOPY + (HY - TOPY) * 11 / 20)
            continue;                                                // Echo: gone halfway down
        if (y < HW_TOP + 9)
            continue;                                                // (until it's wholly on the road)
        Disc(LX(l), y, 9, TC_WHITE);
        Disc(LX(l), y, 7, LaneInk(l));
        Text_FillRect(LX(l) - 3, y - 4, 2, 2, TC_WHITE);
    }
}

static void DrawProps(void)
{
    // the instrument sways to the beat, jumps on a hit, shakes on a miss, whirls with the spinner
    int beat = 3600 * 256 / sSong->bpm;                              // frames a beat, x256
    int ph = (int)(((s32)(sT - LEAD) * 256 * 360 / beat) % 360);
    int deg = (int)((sinLerp(degreesToAngle(ph)) * 6) >> 12);
    if (sWobble)
        deg += (sWobble & 2) ? 8 : -8;
    int sc = 256 + sBounce * 5;
    SubGfx_UiSpin(OAM_INST, (u8)(UISPR_BUSK_INST0 + InstSprite(sInst)), IX, IY - sBounce, MX_INST, deg, sc, 1, true);
    for (int i = 0; i < QUAVERS; i++) {
        Quaver *q = &sQ[i];
        if (q->t <= 0) {
            SubGfx_UiSpin((u8)(OAM_QUAVER + i), UISPR_BUSK_QUAVER0, 0, 0, (u8)(2 + i), 0, 0, 0, false);
            continue;
        }
        q->t--;
        q->y--;
        int sx = (int)((sinLerp(degreesToAngle(q->t * 12)) * 4) >> 12);
        SubGfx_UiSpin((u8)(OAM_QUAVER + i), (u8)(UISPR_BUSK_QUAVER0 + q->lane), q->x + sx, q->y, (u8)(2 + i), sx * 4,
                      q->t > 10 ? 256 : 96 + q->t * 16, 0, true);
    }
    if (sCoinT) {                                                    // a coin arcs into the satchel
        int f = 30 - sCoinT;
        int tx = TIPS_X, ty = TIPS_Y + 6;
        int x = sCoinX + (tx - sCoinX) * f / 30, y = sCoinY + (ty - sCoinY) * f / 30 - (f * (30 - f)) / 8;
        SubGfx_UiEx(OAM_COIN, UISPR_COIN, x - 4, y - 4, 0, false, true);
        if (--sCoinT == 0) {
            Sfx_Play(SND_MESO);
            SubGfx_UiEx(OAM_COIN, UISPR_COIN, 0, 0, 0, false, false);
        }
    }
}

static void DrawStatus(void)
{
    char b[16];
    Text_FillRect(218, HW_TOP, 38, TIPS_Y + 22 - HW_TOP, TC_CLEAR);
    Text_SetSmall(true);                                            // the score, like Guitar Hero's
    Text_DrawCentered(237, HW_TOP + 2, "Score", TC_MUTED);
    Text_SetSmall(false);
    snprintf(b, sizeof b, "%lu", (unsigned long)sPoints);
    Text_SetSmall(Text_Width(b) > 36);
    Text_DrawCentered(237, HW_TOP + 11, b, TC_WHITE);
    Text_SetSmall(false);
    int m = Mult();                                                 // the multiplier, brighter as it climbs
    snprintf(b, sizeof b, "x%d", m);
    Text_DrawCentered(237, HW_TOP + 26, b, m >= 4 ? TC_LEGEND : m == 3 ? TC_GOLD : m == 2 ? TC_GREEN : TC_MUTED);
    if (sCombo >= 2) {
        snprintf(b, sizeof b, "%d", sCombo);
        Text_SetSmall(true);
        Text_DrawCentered(237, HW_TOP + 42, b, TC_WHITE);
        Text_DrawCentered(237, HW_TOP + 50, "streak", TC_MUTED);
        Text_SetSmall(false);
    }
    Text_SetSmall(true);                                            // the tips, under the streak
    Text_DrawCentered(TIPS_X, TIPS_Y, "Tips", TC_MUTED);
    Text_SetSmall(false);
    snprintf(b, sizeof b, "%d", sTips);
    Text_DrawCentered(TIPS_X, TIPS_Y + 9, b, TC_GOLD);
}

// ---- the game

static void BuskBegin(void)
{
    sSong = &kSongs[gMgSong >= 0 && gMgSong < SONG_COUNT ? gMgSong : 0];
    sN = sSong->count < MAX_NOTES ? sSong->count : MAX_NOTES;
    int last = Note(sN - 1)->t;
    sEncoreAt = gMgVariant == BKV_ENCORE ? last * 3 / 4 : 0x7FFF;
    memset(sState, 0, sizeof sState);
    memset(sPts, 0, sizeof sPts);
    memset(sQ, 0, sizeof sQ);
    memset(sPadT, 0, sizeof sPadT);
    memset(sJudgeT, 0, sizeof sJudgeT);
    for (int l = 0; l < LANES; l++)
        sHoldLane[l] = -1;
    Life_ToolReady(LIFE_PERFORMANCE);                              // (none picked: the best in the bag is picked)
    sInst = Life_ToolOn(LIFE_PERFORMANCE);
    sStyle = StyleOf(sInst);
    static const u8 kVoice[ST_COUNT] = { MGS_PLUCK, MGS_FLUTE, MGS_HANDDRUM, MGS_BOW };
    static const s8 kTrans[ST_COUNT] = { 0, 0, 0, 0 };   // (the drum's skin sits an octave under the others itself)
    sVoice = kVoice[sStyle];
    Sfx_MgVoice(sVoice);                                            // (the voices aren't in a session's load)
    Music_Hold(true);                                               // the zone's song rests: the backing plays instead
    sBeatNext = 0;
    sTrans = kTrans[sStyle] + (sInst == ITEM_LARKS_LYRE ? 12 : 0);   // (the harp: the pluck an octave up)
    ChartNotes();
    int pace = clamp_s32(Life_ToolKnob(LIFE_PERFORMANCE, LTK_PACE), 50, 200);
    sWin = clamp_s32(Life_ToolKnob(LIFE_PERFORMANCE, LTK_WINDOW), 50, 200);
    sF = (48 - sSong->lv / 2) * pace / 100;
    sAppr = (44 - sSong->lv / 2) * pace / 100;                       // (the drum: higher songs, quicker rings) // frames a note falls: about a second
                                                                       // (higher songs: quicker)
    sT = sNext = sCombo = sBest = sJudged = sEnd = sEndT = sTips = sCoinT = sBounce = sWobble = sQNext = 0;
    sSlide = sBurstX = sModeShown = -1;
    sPoints = 0;
    sBurstT = sCJt = 0;
    memset(sOn, 0, sizeof sOn);
    memset(sTot, 0, sizeof sTot);
    sBreathY = PT_Y1 << 8;
    sVoiceT = 0;
    sLabel = NULL;
    sLabelT = 0;
    Text_SetRectDark(40 / 8, HW_TOP / 8, 32 - 40 / 8, 24 - HW_TOP / 8, true);   // (no status chip in Busk: from y 64)
    // (a sheared drum-coloured wedge over the stage, not reproduced) a clean slate for the
    // sprites Busk shares: the drag sprite (a cell's icon on matrix 0) and every game slot hidden, its matrices set plain
    SubGfx_DragEx(0, 0, 0, 256, 0, false);
    for (int o2 = MG_OAM_FIRST; o2 <= MG_OAM_LAST; o2++)
        SubGfx_UiEx((u8)o2, UISPR_COIN, 0, 0, 1, false, false);
    for (int o2 = MG_OAM_X_FIRST; o2 <= MG_OAM_X_LAST; o2++)
        SubGfx_UiEx((u8)o2, UISPR_COIN, 0, 0, 1, false, false);
    for (int m = 2; m <= MX_INST; m++)
        oamRotateScale(&oamSub, m, 0, 1 << 8, 1 << 8);
    Mg_ChipsReset(0, 255, 190);
    DrawField();
    DrawProps();
    DrawStatus();
}

static int BuskUpdate(const UiTouch *t)
{
    sT++;
    Mg_ChipsUndraw();                               // (the field is redrawn every frame; the flecks go on last)
    gFolkCrowd = (u8)(sT > LEAD ? 1 + sCombo / 8 + sTips / 3 : 0);   // a crowd that grows with the streak (towns)
    if (sInst == ITEM_LARKS_LYRE)
        gFolkCrowd *= 2;                                            // (the Lark's Lyre: they sing along)
    gFolkCrowdT = 20;
    for (int l = 0; l < LANES; l++) {
        if (sPadT[l]) sPadT[l]--;
        if (sJudgeT[l]) sJudgeT[l]--;
    }
    if (sBounce) sBounce--;
    if (sWobble) sWobble--;
    int good = 9 * sWin / 100, perfect = 4 * sWin / 100;

    if (!sEnd) {
        if (sT >= LEAD - 60)
            Backing();
        if (sT == 20) {
            sLabel = kStyleName[sStyle];                            // the instrument's game
            sLabelT = 80;
        }
        if (sStyle == ST_BREATH)
            BreathUpdate(t);
        if (t->down && t->y >= MG_AREA_Y) {
            int lane = -1;
            for (int l = 0; l < LANES; l++)
                if (t->x >= LX(l) - LANE_HW && t->x <= LX(l) + LANE_HW && t->y >= TOPY)
                    lane = l;
            int best = -1, bd = good + 1;
            // a circle under the stylus comes first (the solo plays where the lanes were)
            for (int i = sNext; i < sN; i++) {
                int d = FrameOf(Note(i)->t) - sT;
                if (d > good)
                    break;
                if (sState[i] != NS_WAIT || (sMode[i] != NM_CIRCLE && sMode[i] != NM_SLIDER))
                    continue;
                if (abs_s32(t->x - sCx[i]) <= CIRC_R + 5 && abs_s32(t->y - sCy[i]) <= CIRC_R + 5 && abs_s32(d) < bd) {
                    bd = abs_s32(d);
                    best = i;
                }
            }
            if (best < 0)                                            // else a lane tap: that lane's nearest note
                for (int i = sNext; lane >= 0 && i < sN; i++) {
                    int d = FrameOf(Note(i)->t) - sT;
                    if (d > good)
                        break;
                    if (sState[i] != NS_WAIT || sMode[i] != NM_LANE || Lane(i) != lane)
                        continue;
                    if (abs_s32(d) < bd) {
                        bd = abs_s32(d);
                        best = i;
                    }
                }
            if (best >= 0)
                Hit(best, bd <= perfect ? 100 : 70);
            else if (lane >= 0 && LanesNear()) {
                sPadT[lane] = 6;                                     // an empty pad just lights
                sPadBad[lane] = 0;
            }
        }
        // a long lane note: held to its end, or dropped
        for (int l = 0; l < LANES; l++) {
            int i = sHoldLane[l];
            if (i < 0)
                continue;
            bool on = t->held && t->x >= LX(l) - LANE_HW - 6 && t->x <= LX(l) + LANE_HW + 6;
            if (sT >= EndOf(i)) {
                sState[i] = NS_HIT;
                sJudged++;
                sHoldLane[l] = -1;
                Mg_Sparkle(LX(l), HY - PAD_R - 4, 3, TC_GOLD);
                Sfx_MgPitch(sVoice, Rate(sTrans + Note(i)->pitch + 12));   // the note rings out an octave up
            } else if (!on) {                                       // let go: the sustain just ends (the hit stands)
                sState[i] = NS_HIT;
                sJudged++;
                sHoldLane[l] = -1;
            } else {
                if ((sT & 3) == 0)
                    sPoints += (u32)2 * Mult();                    // the sustain scores while it's held
                if ((sT & 7) == 0) {
                    Mg_Chips(LX(l), HY - 6, 1, true, (const u8[4]){ LaneInk(l), TC_WHITE, LaneInk(l), TC_GOLD });
                    sBounce = sBounce < 3 ? 3 : sBounce;
                }
            }
        }
        // the slider being ridden: the stylus stays on the ball to the end
        if (sSlide >= 0) {
            int i = sSlide, f = FrameOf(Note(i)->t), e = EndOf(i), span = e - f;
            int k = span > 0 ? clamp_s32((sT - f) * 256 / span, 0, 256) : 256;
            int bx = sCx[i] + (sEx[i] - sCx[i]) * k / 256, by = sCy[i] + (sEy[i] - sCy[i]) * k / 256;
            bool on = t->held && abs_s32(t->x - bx) <= 16 && abs_s32(t->y - by) <= 16;
            if (sT >= e) {
                sState[i] = NS_HIT;
                sJudged++;
                sSlide = -1;
                sBurstX = sEx[i];
                sBurstY = sEy[i];
                sBurstT = 10;
                Sfx_MgPitch(sVoice, Rate(sTrans + Note(i)->pitch + 12));
                Coin();
            } else if (!on && sT - f > 4 && ++sSlideOff >= 6) {   // 6 frames off in a row, not one:
                sSlideOff = 0;                                    // the touch screen drops a sample under a light stylus
                sPts[i] = sPts[i] / 2;
                sSlide = -1;
                Miss(i, NS_DROP);
            } else if (!on) {
                ;                                                 // (a frame or few off the ball: no points, no drop)
            } else {
                sSlideOff = 0;
                if ((sT & 3) == 0)
                    sPoints += (u32)2 * Mult();                    // the bow scores while it's on the ball
                if ((sT & 7) == 0)
                    Mg_Chips(bx, by, 1, true, (const u8[4]){ NoteInk(i), TC_WHITE, NoteInk(i), TC_GOLD });
            }
        }
        // missed: past the window (Breath judges its notes as they end)
        for (int i = sNext; i < sN; i++) {
            int d = FrameOf(Note(i)->t) - sT;
            if (d >= -good)
                break;
            if (sState[i] == NS_WAIT && sMode[i] != NM_PITCH)
                Miss(i, NS_MISS);
        }
        while (sNext < sN && (sState[sNext] == NS_HIT || sState[sNext] == NS_DROP ||
                              (sState[sNext] == NS_MISS && sT - FrameOf(Note(sNext)->t) > 30)))
            sNext++;
        if (sJudged >= sN) {
            sEnd = 1;
            sEndT = END_T;
        }
    } else {                                                         // the tips pour in, then the score
        int f = END_T - sEndT;
        int sum = 0;
        for (int i = 0; i < sN; i++)
            sum += sPts[i];
        int score = sum / sN;
        if (f % 6 == 0 && f / 6 < score / 10)
            Coin();
        if (f == END_T - 20)
            Sfx_Mg(score >= 60 ? MGS_PRIZE : MGS_GOOD);
        if (--sEndT <= 0) {
            Music_Hold(false);                                      // the zone's song comes back
            SubGfx_UiSpin(OAM_INST, UISPR_BUSK_INST0, 0, 0, MX_INST, 0, 0, 1, false);
            SubGfx_UiEx(OAM_TIPCOIN, UISPR_COIN, 0, 0, 1, false, false);
            for (int i = 0; i < QUAVERS; i++)
                SubGfx_UiSpin((u8)(OAM_QUAVER + i), UISPR_BUSK_QUAVER0, 0, 0, (u8)(2 + i), 0, 0, 0, false);
            SubGfx_UiEx(OAM_COIN, UISPR_COIN, 0, 0, 0, false, false);
            Text_FillRect(FIELD_X0, FIELD_Y0, FIELD_X1 - FIELD_X0, JUDGE_Y + 12 - FIELD_Y0, TC_CLEAR);
            return score;
        }
    }
    DrawField();
    Mg_ChipsTick();                                 // (after the field is drawn: the flecks sit on top of it)
    DrawProps();
    if ((sT & 3) == 0)
        DrawStatus();
    return -1;
}

static const char *const kBuskV[] = { "", "Encore", "Echo" };
static const char *const kBuskH[] = { "", "The last part of the song plays faster.",
                                      "Lane notes fade out halfway down, and the solo's rings vanish before they close." };
const MgGame gMgBusk = { "Busk", "Each instrument plays its own game. Guitar: tap each lane as its note reaches the bar, and hold long notes. Toy Drum: tap each numbered circle as its ring closes. Violin: tap a stroke's head, then keep the stylus on the ball to the end. Pan Flute: hold the stylus at a note's height as it passes the line. Each note you hit plays its part of the tune.",
                         BuskBegin, BuskUpdate, 3, kBuskV, kBuskH };
