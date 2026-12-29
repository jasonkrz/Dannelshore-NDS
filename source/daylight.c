// Day and night:
// the world's colours follow the DS clock. Level_Load writes the map's BG palettes (theme, backdrop,
// pond water, map art) and calls Daylight_OnMapLoad, which keeps a copy; the grade is applied to that copy: rose at
// dawn, plain by day, amber at dusk, a dark blue at night. Sprites keep their own colours, so the hero, monsters and
// NPCs stay readable at night, and so does the HUD (bank HUD_PAL, written once at boot: never graded, never copied).
// Interiors, dungeon floors and caves (a cave backdrop) are lamp-lit: no grade.
// Cost: a 512-byte palette copy in VBlank when the grade moves (about once a minute), nothing otherwise.
#include "daylight.h"
#include <string.h>
#include <time.h>

#include "calendar.h"
#include "quest.h"
#include "level.h"
#include "plague.h"
#include "scene.h"
#include "gen/assets.h"

// keys: minute of day; channel x mul/256 + add (0..31). Night = Cal_Night's window (calendar.h), so the dark lifts
// when the night bosses and night chatter stop, and falls when they start.
#define NIGHT_END   (CAL_NIGHT_END_H * 60)
#define NIGHT_START (CAL_NIGHT_START_H * 60)
typedef struct { u16 min; u16 mr, mg, mb; s8 ar, ag, ab; } Key;
#define NIGHT_GRADE 118, 132, 196, 0, 0, 2           // dark, blue
static const Key kKeys[] = {
    { 0,                 NIGHT_GRADE },
    { NIGHT_END,         NIGHT_GRADE },
    { NIGHT_END + 45,    244, 200, 196, 1, 0, 1 },   // dawn: rose (Cal_Dawn, 05:00-06:59: the dawn quests)
    { NIGHT_END + 100,   244, 200, 196, 1, 0, 1 },
    { NIGHT_END + 120,   256, 256, 256, 0, 0, 0 },   // day
    { NIGHT_START - 180, 256, 256, 256, 0, 0, 0 },
    { NIGHT_START - 75,  250, 188, 146, 1, 0, 0 },   // dusk: amber
    { NIGHT_START,       NIGHT_GRADE },
    { 1440,              NIGHT_GRADE },
};

static u16 sBase[256];          // the map's palettes as loaded (bank HUD_PAL unused)
static u16 sOut[256];           // the graded palettes, copied in at VBlank
static bool sHave, sLit, sDirty;
static u16 sMinute = 0xFFFF;    // the grade last staged (minute of day)
static u16 sTick;
static u8 sPlague;              // 0, or how deep this zone's rot is (plague.h): the grey grade
// the plague grade, by depth 1..4: how far toward grey (x/256), and the sickly cast left on it (green up, blue down)
static const u16 kPlagueGrey[5] = { 0, 150, 180, 205, 228 };

static u16 MinuteNow(void)
{
#ifdef DEBUG_GRADE                      // test builds: a minute of day a second, from this one (1430: over 00:00)
    static u16 sStep;
    return (u16)((DEBUG_GRADE + sStep++) % 1440);
#elif defined DEBUG_HOUR
    return (u16)(DEBUG_HOUR * 60);   // ./build.sh EXTRA_CFLAGS=-DDEBUG_HOUR=21: screenshots at a fixed hour
#else
    if (Quest_DawnGlassActive())
        return (u16)(NIGHT_END + 70);  // Uri's Dawn-Glass holds the dawn: rose
    time_t t = time(NULL);
    struct tm *tm = gmtime(&t);
    return tm ? (u16)(tm->tm_hour * 60 + tm->tm_min) : 720;
#endif
}

u16 gDayLamps;
// the HUD keeps its colours, and so does lamplight
static bool Graded(int i) { return i / 16 != HUD_PAL && !(gDayLamps >> (i / 16) & 1 && i % 16 >= 1 && i % 16 <= 4); }

static u16 sGloom;
static u8 sGloomRed;

static void Stage(u16 minute)
{
    int k = 0;
    while (k + 2 < (int)(sizeof kKeys / sizeof *kKeys) && kKeys[k + 1].min <= minute)
        k++;
    const Key *a = &kKeys[k], *b = &kKeys[k + 1];
    s32 f = b->min > a->min ? (s32)(minute - a->min) * 256 / (b->min - a->min) : 0;   // 0..256 from a to b
    f = f < 0 ? 0 : f > 256 ? 256 : f;
#define LERP(x) ((s32)a->x + (((s32)b->x - (s32)a->x) * f >> 8))
    s32 mr = LERP(mr), mg = LERP(mg), mb = LERP(mb), ar = LERP(ar), ag = LERP(ag), ab = LERP(ab);
#undef LERP
    for (int i = 0; i < 256; i++) {
        u16 c = sBase[i];
        if (!Graded(i))
            continue;
        s32 r = (c & 31) * mr / 256 + ar, g = ((c >> 5) & 31) * mg / 256 + ag, bl = ((c >> 10) & 31) * mb / 256 + ab;
        if (sPlague) {                  // a plagued zone: drained toward grey, a sour green-yellow left
            s32 pa = kPlagueGrey[sPlague], lum = (r * 5 + g * 9 + bl * 2) >> 4;
            r = (r + ((lum - r) * pa >> 8)) * 29 >> 5;
            g = (g + ((lum - g) * pa >> 8)) * 31 >> 5;
            bl = (bl + ((lum - bl) * pa >> 8)) * 24 >> 5;
        }
        if (sGloom) {                   // a dread: most of the light out of it, the green last
            r = (r * (256 - (sGloom * 200 >> 8)) >> 8) + sGloomRed;
            g = g * (256 - (sGloom * 166 >> 8)) >> 8;
            bl = bl * (256 - (sGloom * 190 >> 8)) >> 8;
        }
        r = r < 0 ? 0 : r > 31 ? 31 : r;
        g = g < 0 ? 0 : g > 31 ? 31 : g;
        bl = bl < 0 ? 0 : bl > 31 ? 31 : bl;
        sOut[i] = (u16)(r | g << 5 | bl << 10 | (c & 0x8000));
    }
    sMinute = minute;
    sDirty = true;
}

void Daylight_OnMapLoad(void)
{
    for (int i = 0; i < 256; i++)                       // the palettes Level_Load just wrote, ungraded
        if (Graded(i))
            sBase[i] = BG_PALETTE[i];
    const LevelInfo *L = gLevel.info;
    sLit = !L || L->kind == ZKIND_INTERIOR || L->dungeon != 0xFF || (L->backdrop && (strstr(L->backdrop, "cave") || strstr(L->backdrop, "tower_")));
    sHave = true;
    sGloom = sGloomRed = 0;
    sPlague = L ? (u8)Plague_ZoneLevel((int)(L - gLevels)) : 0;
    sMinute = 0xFFFF;
    sDirty = false;
    if (!sLit) {
        Stage(MinuteNow());
        Daylight_VBlank();                              // straight away: the map is still behind the fade
    }
}

void Daylight_SetGloom(u16 level, u8 red)
{
    if (level == sGloom && (red == sGloomRed || !level))
        return;
    sGloom = level;
    sGloomRed = red;
    if (sHave && !sLit)
        Stage(MinuteNow());
}

void Daylight_Update(void)
{
    if (!sHave || sLit || ++sTick < 60)                 // once a second: has the grade moved a minute on?
        return;
    sTick = 0;
    u16 m = MinuteNow();
    if (m != sMinute)
        Stage(m);
}

void Daylight_VBlank(void)
{
    if (!sDirty)
        return;
    for (int i = 0; i < 256; i++)
        if (Graded(i) && !(i == 0 && Scene_BarsSky(sOut[0])))   // the cutscene bars stay black
            BG_PALETTE[i] = sOut[i];
    sDirty = false;
}
