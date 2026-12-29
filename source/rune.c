#include "rune.h"
#include <math.h>
#include <stdio.h>

#include "fx.h"
#include "fixed.h"
#include "player.h"
#include "skill.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

#define PAD_X      76               // glyph box on the bottom screen (glyphs are 0-100, scaled 1.04)
#define PAD_Y      62
#define PAD_S      104
#define TIME_LIMIT 300              // frames to trace it (5 s)
#define MAX_PTS    192
#define N          32               // resampled points for matching
#define CAST_X     196
#define CAST_Y     172
#define CAST_W     56

// Glyph polylines in a 0-100 box, first point = where you start (= tools/pack_assets.py RUNE_GLYPHS order).
typedef struct { const char *name; u8 n; u8 pt[17][2]; } Glyph;
static const Glyph kGlyphs[] = {
    { "Bolt", 4, { {30, 0}, {72, 42}, {28, 58}, {70, 100} } },
    { "Vee", 3, { {5, 5}, {50, 95}, {95, 5} } },
    { "Circle", 17, { {50, 0}, {31, 4}, {15, 15}, {4, 31}, {0, 50}, {4, 69}, {15, 85}, {31, 96}, {50, 100},
                      {69, 96}, {85, 85}, {96, 69}, {100, 50}, {96, 31}, {85, 15}, {69, 4}, {50, 0} } },
    { "Triangle", 4, { {50, 5}, {95, 90}, {5, 90}, {50, 5} } },
    { "Wave", 9, { {0, 50}, {12, 25}, {25, 20}, {37, 35}, {50, 50}, {62, 65}, {75, 80}, {87, 75}, {100, 50} } },
    { "Hook", 5, { {30, 0}, {30, 70}, {45, 95}, {70, 95}, {80, 75} } },
};
#define GLYPH_COUNT (int)(sizeof kGlyphs / sizeof kGlyphs[0])

static u8 sSkill = 0xFF, sGlyph;
static s16 sPts[MAX_PTS * 2];
static int sN;
static u16 sTime;
static bool sDone, sDown;
static u8 sReady = 0xFF, sReadyBonus;      // finished, waiting for Player to cast it

// ------------------------------------------------------------------ matching ($1-style, no rotation)

typedef struct { float x, y; } V2;

static int Resample(const V2 *in, int n, V2 out[N])
{
    float len = 0;
    for (int i = 1; i < n; i++)
        len += hypotf(in[i].x - in[i - 1].x, in[i].y - in[i - 1].y);
    if (n < 2 || len < 1)
        return 0;
    float step = len / (N - 1), acc = 0;
    int k = 0;
    out[k++] = in[0];
    V2 prev = in[0];
    for (int i = 1; i < n && k < N; i++) {
        V2 cur = in[i];
        float d = hypotf(cur.x - prev.x, cur.y - prev.y);
        while (acc + d >= step && k < N) {
            float t = (step - acc) / d;
            V2 q = { prev.x + t * (cur.x - prev.x), prev.y + t * (cur.y - prev.y) };
            out[k++] = q;
            d -= step - acc;
            prev = q;
            acc = 0;
        }
        acc += d;
        prev = cur;
    }
    while (k < N)
        out[k++] = in[n - 1];
    return N;
}

static void Normalize(V2 p[N])                  // centroid at 0, longer side = 100 (keeps the aspect)
{
    float x0 = p[0].x, x1 = p[0].x, y0 = p[0].y, y1 = p[0].y, cx = 0, cy = 0;
    for (int i = 0; i < N; i++) {
        if (p[i].x < x0) x0 = p[i].x;
        if (p[i].x > x1) x1 = p[i].x;
        if (p[i].y < y0) y0 = p[i].y;
        if (p[i].y > y1) y1 = p[i].y;
        cx += p[i].x;
        cy += p[i].y;
    }
    float side = fmaxf(x1 - x0, y1 - y0);
    if (side < 1)
        side = 1;
    cx /= N;
    cy /= N;
    for (int i = 0; i < N; i++) {
        p[i].x = (p[i].x - cx) * 100 / side;
        p[i].y = (p[i].y - cy) * 100 / side;
    }
}

int Rune_Score(const s16 *pts, int n, u8 glyph)
{
    if (glyph >= GLYPH_COUNT || n < 6)
        return 0;
    static V2 in[MAX_PTS];
    V2 a[N], b[N];
    for (int i = 0; i < n && i < MAX_PTS; i++)
        in[i] = (V2){ pts[i * 2], pts[i * 2 + 1] };
    if (!Resample(in, n < MAX_PTS ? n : MAX_PTS, a))
        return 0;
    const Glyph *g = &kGlyphs[glyph];
    V2 t[17];
    for (int i = 0; i < g->n; i++)
        t[i] = (V2){ g->pt[i][0], g->pt[i][1] };
    Resample(t, g->n, b);
    Normalize(a);
    Normalize(b);
    float fwd = 0, back = 0;                    // either direction counts
    for (int i = 0; i < N; i++) {
        fwd += hypotf(a[i].x - b[i].x, a[i].y - b[i].y);
        back += hypotf(a[N - 1 - i].x - b[i].x, a[N - 1 - i].y - b[i].y);
    }
    float d = fminf(fwd, back) / N;             // mean distance, in a 100 box
    int score = (int)((38 - d) * 100 / 28);     // d <= 10: perfect, d >= 38: nothing
    return score < 0 ? 0 : score > 100 ? 100 : score;
}

// ------------------------------------------------------------------ the pad

static int GX(int gx) { return PAD_X + gx * PAD_S / 100; }
static int GY(int gy) { return PAD_Y + gy * PAD_S / 100; }

static void DrawTimer(void)
{
    Text_FillRect(8, CAST_Y + 4, 180, 8, TC_CHIP_EDGE);
    Text_FillRect(9, CAST_Y + 5, 178, 6, TC_CHIP_OFF);
    int w = 178 * sTime / TIME_LIMIT;
    if (w > 0)
        Text_FillRect(9, CAST_Y + 5, w, 6, sTime < TIME_LIMIT / 4 ? TC_RED : TC_GOLD);
}

static void Draw(void)
{
    char b[48];
    Text_FillRect(0, 44, 256, 148, TC_CLEAR);
    const SkillData *s = Skill_Def(sSkill);
    snprintf(b, sizeof b, "Trace the %s rune: %s", kGlyphs[sGlyph].name, s ? s->name : "");
    Text_DrawCentered(128, 46, b, TC_GOLD);
    const Glyph *g = &kGlyphs[sGlyph];             // the faint guide, start ring on its first point
    for (int i = 1; i < g->n; i++) {
        int x0 = GX(g->pt[i - 1][0]), y0 = GY(g->pt[i - 1][1]), x1 = GX(g->pt[i][0]), y1 = GY(g->pt[i][1]);
        for (int o = -2; o <= 2; o++) {
            Text_Line(x0 + o, y0, x1 + o, y1, TC_CHIP_OFF);
            Text_Line(x0, y0 + o, x1, y1 + o, TC_CHIP_OFF);
        }
    }
    Text_Ring(GX(g->pt[0][0]), GY(g->pt[0][1]), 6, TC_GREEN);
    Text_Ring(GX(g->pt[0][0]), GY(g->pt[0][1]), 5, TC_GREEN);
    Text_Pill(CAST_X, CAST_Y, CAST_W, 16, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(CAST_X + CAST_W / 2, CAST_Y + 2, "Cast", TC_WHITE);
    DrawTimer();
}

static void Finish(int score)
{
    sDone = true;
    sReady = sSkill;
    sReadyBonus = (u8)score;
    char b[48];
    if (score >= 90)
        snprintf(b, sizeof b, "Perfect rune! +%d%% power", score);
    else if (score > 0)
        snprintf(b, sizeof b, "Rune %d%%: +%d%% power", score, score);
    else
        snprintf(b, sizeof b, "The rune fizzles: a plain cast");
    Ui_Toast(b, score >= 90 ? TC_LEGEND : score > 0 ? TC_GOLD : TC_MUTED);
    if (score > 0)
        Fx_Spawn(score >= 90 ? FX_AURA_GOLD : FX_SPARKLE, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 14, false);
    Ui_PopPage();
}

static void Open(void)
{
    Ui_PagePanel();
    sN = 0;
    sTime = TIME_LIMIT;
    sDone = sDown = false;
    Draw();
}

static void Close(void)
{
    if (!sDone) {                                   // left some other way: cast it plain
        sReady = sSkill;
        sReadyBonus = 0;
    }
}

static void Update(const UiTouch *t)
{
    if (sDone)
        return;
    if (sTime)
        sTime--;
    if ((sTime & 3) == 0)
        DrawTimer();
    if (!sTime) {
        Finish(sN >= 6 ? Rune_Score(sPts, sN, sGlyph) / 2 : 0);    // ran out mid-trace: half credit
        return;
    }
    if (t->down && !sDown && Ui_In(t->x, t->y, CAST_X, CAST_Y - 2, CAST_W, 20)) {
        Finish(0);
        return;
    }
    if (t->held && t->y >= 44 && t->y < CAST_Y - 4) {
        if (!sDown) {                               // a new stroke starts over
            sDown = true;
            if (sN)
                Draw();
            sN = 0;
        }
        int x = t->x, y = t->y;
        if (sN == 0 || abs(x - sPts[sN * 2 - 2]) + abs(y - sPts[sN * 2 - 1]) >= 3) {
            if (sN && sN < MAX_PTS) {
                Text_Line(sPts[sN * 2 - 2], sPts[sN * 2 - 1], x, y, TC_RED);
                Text_Line(sPts[sN * 2 - 2] + 1, sPts[sN * 2 - 1], x + 1, y, TC_RED);
                Text_Line(sPts[sN * 2 - 2], sPts[sN * 2 - 1] + 1, x, y + 1, TC_RED);
            }
            if (sN < MAX_PTS) {
                sPts[sN * 2] = (s16)x;
                sPts[sN * 2 + 1] = (s16)y;
                sN++;
            }
        }
    } else if (sDown && !t->held) {                 // lifted: judge it
        sDown = false;
        if (sN >= 6)
            Finish(Rune_Score(sPts, sN, sGlyph));
    }
}

static const UiPageDef gPageRune = { Open, Update, Close, NULL, true };

bool Rune_Begin(u8 skillIdx)
{
    const SkillData *s = Skill_Def(skillIdx);
    if (!s || !s->rune || s->rune > GLYPH_COUNT || Ui_IsPushed())
        return false;
    sSkill = skillIdx;
    sGlyph = s->rune - 1;
    sReady = 0xFF;
    Ui_PushPage(&gPageRune);
    return true;
}

bool Rune_TakeCast(u8 *skillIdx, u8 *bonusPct)
{
    if (sReady == 0xFF || Ui_CurrentPage() == &gPageRune)
        return false;
    *skillIdx = sReady;
    *bonusPct = sReadyBonus;
    sReady = 0xFF;
    return true;
}
