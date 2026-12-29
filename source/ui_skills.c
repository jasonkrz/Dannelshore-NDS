// Skills page: the skill web (talent.h
// ).
// One map of every class's skills and talents (gWebNodes) over a night sky (Ui_SkyOn, a slower parallax layer):
// drag with the stylus to pan, tap a node for its card (ui_tree.h): what it does, its rank, why it's locked, Learn.
// Skills are 16 px icons (levelled with SP), talents too (talent points), capstones 24 px, small stat nodes are
// stars; lines join neighbours, gold once both ends are yours. Other classes' slices are there to look at; Moander's
// core in the middle isn't on the map at all until it reveals itself (its story flag + 7 talent points). A/Y/X in the bar bind the selected skill (the R pill: the row used while R is held). Your start node's
// card resets the talent points (for meso). D-pad: hop to the nearest node that way, A opens the card / learns.
// Class information lives in the Journal (Guide), not here.
// God's Favor (favor.h): once the Pantheon's night shift is done, a "Gods" pill (top right) turns the page
// into a 7 x 3 grid: a column per god, its three blessings from the top down. A blessing stays "?" until the one
// above it is learned; Moander's column is "???" until any of his favor is earned.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "evolve.h"
#include "favor.h"
#include "grist.h"
#include "player.h"
#include "quest.h"
#include "save.h"
#include "skill.h"
#include "borrow.h"
#include "boon.h"
#include "talent.h"
#include "log.h"
#include "testmode.h"
#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "ui_tree.h"
#include "gen/assets.h"

#define STRIP_Y0  40        // the strip over the map: points, zoom, Gods
#define CAN_Y0    57        // the canvas (screen y)
#define CAN_Y1    167
#define VIEW_CX   128       // screen point the camera looks at
#define VIEW_CY   110
#define WORLD_R   920       // camera stays within this of the centre (720 before the Lv 40 / 70 skill rows; 820 before subclass skills; 880 before the filler rows 3 / 5 / 6)
#define HEAD_Y    43
#define BAR_Y     173
#define KEY_W     38
#define ROW_X     4         // the R pill: which hot-bar row the key pills edit (presets)
#define ROW_W     22
#define KEYS_X    (ROW_X + ROW_W + 2)
#define SHOP_X    144       // Tinkerer: the Workshop
#define SHOP_W    54
#define BACK_X    200
#define BACK_W    52
#define ICON_SM   16
#define ICON_KS   24
#define SLOTS     (TREE_ICON_SLOTS - 4)     // then the key bar's three, then the card's icon
#define BAR_SLOT  SLOTS                     // the key pills' skill icons
#define DRAG_PX   5

static s16 sCamX, sCamY;
// Zoom: x/256.
// each step shows one kind of thing: the
// constellations with their names and how full they are; the nodes; their icons and ranks; bigger icons with names.
// Icons only where the closest nodes (24 px apart, most 30+) clear each other. The - / + pills are in the strip (L / R
// stay the world's: potion, skill).
static const u16 kZoom[] = { 72, 128, 208, 320 };
enum { Z_SKY, Z_NODES, Z_ICONS, Z_CLOSE, ZOOMS };
static u8 sZoom = Z_NODES;
#define ZOUT_X    150
#define ZIN_X     188
#define Z_W       14
// what a node is to this hero, worked out once per redraw (not while panning: Web_Why is ~a string format each)
enum { ST_HID = 1, ST_HAVE = 2, ST_LEARN = 4, ST_MINE = 8, ST_OTHER = 16, ST_HUB = 32, ST_PATH = 64, ST_GEAR = 128 };
#define BOXES 72                                     // what names keep clear of: nodes, rank plates, other names
typedef struct {
    u8 st[WEB_NODE_COUNT];
    u16 prev[WEB_NODE_COUNT], q[WEB_NODE_COUNT];     // Refresh's way back to the start
    struct { s16 x, y; u8 w, h; } box[BOXES];
} WebView;
static WebView *sV;                                  // while the page is open
static inline bool Near(u16 n) { return (sV->st[n] & (ST_MINE | ST_OTHER)) == ST_MINE; }   // yours, its subclass open
static u16 sSel = WEB_NONE;
static bool sCard;
static bool sPress, sDrag;
static int sPressX, sPressY;
static s16 sCam0X, sCam0Y;
static bool sDirty;
#define SURE_RESET 1                        // UiSure: the start card's Reset was tapped once
// Learn held down (the stylus on it, or A): ranks keep going in, as the Hero page's AP rows do
enum { HOLD_OFF, HOLD_TOUCH, HOLD_KEY };
static u8 sHold, sHoldT;
static u16 sSlotNode[SLOTS];                // which node each icon sprite shows (WEB_NONE = free)
static bool sGods;                          // the God's Favor view instead of the web
static s8 sGod = -1;                        // its selection: god (column), blessing (row)
static u8 sGt;
#define GODS_PILL_X 206
#define GODS_PILL_W 46
#define GODS_PILL_Y (HEAD_Y - 2)
#define GOD_W       36                      // column width (7 x 36 = 252)
#define GOD_X0      2
#define GOD_ROW0    87                      // first blessing's centre y
#define GOD_ROW_DY  27

// ------------------------------------------------------------------ text helpers (the skill card)

static const char *KindTag(const SkillData *s)
{
    static const char *const k[] = { "ATK", "PASSIVE", "BUFF", "SUMMON", "UTILITY" };
    return k[s->kind];
}

// "Damage 180% x2, 3 targets" style one-liner for a level (lv >= 1).
static void Effect(char *b, size_t n, const SkillData *s, u8 lv)
{
    switch (s->kind) {
    case SK_ATTACK: {
        s32 d = Skill_At(s, &s->damagePct, lv), t = Skill_At(s, &s->targets, lv);
        if (d && s->evaPct) {                       // with the hero's AVOID / crit share in it
            s32 eva = gPlayer.stats.v[STAT_EVA];
            d += (eva > 0 ? eva : 0) * s->evaPct / 100;
        }
        if (d && s->critPct)
            d += clamp_s32(gPlayer.stats.v[STAT_CRIT_RATE], 0, 100) * s->critPct / 100;
        char hx[6] = "";
        if (s->hits > 1)
            snprintf(hx, sizeof hx, " x%u", s->hits);
        if (s->shape == SHAPE_MAP)                  // the ultimates
            snprintf(b, n, "%ld%%%s, the whole map", (long)d, hx);
        else if (d && s->status != STATUS_NONE) {
            static const char *const nm[] = { "", "stun", "blind", "poison", "taunt", "expose", "bleed", "burn", "chill", "shock", "spores", "hold", "slow" };   // = StatusKind
            u8 el = Skill_Element(s);               // the same burn or poison under another name
            const char *what = s->status == STATUS_BURN && el == ELEM_HOLY ? "sear" : s->status == STATUS_POISON && el == ELEM_NECROTIC ? "blight" :
                               s->status == STATUS_SLOW && el == ELEM_COLD ? "chill" : nm[s->status];
            s32 ch = Skill_At(s, &s->statusChance, lv), ds = Skill_At(s, &s->statusDs, lv);
            char chs[16] = "";
            if (ch < 100)
                snprintf(chs, sizeof chs, "%ld%% ", (long)ch);
            snprintf(b, n, "%ld%%%s, %s%s %ld.%lds", (long)d, hx, chs, what, (long)ds / 10, (long)ds % 10);
        }
        else if (d)
            snprintf(b, n, "%ld%%%s, %ld target%s", (long)d, hx, (long)t, t > 1 ? "s" : "");
        else
            snprintf(b, n, "%s %ld foes %ld.%lds", s->status == STATUS_TAUNT ? "Pulls" : s->status == STATUS_HOLD ? "Holds" : s->status == STATUS_SLOW ? "Slows" : s->status == STATUS_STUN ? "Stuns" : "Blinds", (long)t,
                     (long)Skill_At(s, &s->statusDs, lv) / 10, (long)Skill_At(s, &s->statusDs, lv) % 10);
        break;
    }
    case SK_SUMMON:
        if (s->summon == SUMMON_ZONE) {             // a ground zone: a hit every so often
            s32 ev = Skill_At(s, &s->everyDs, lv);
            snprintf(b, n, "%ld%% every %ld.%lds, %lds", (long)Skill_At(s, &s->damagePct, lv), (long)ev / 10,
                     (long)ev % 10, (long)Skill_At(s, &s->durationDs, lv) / 10);
            break;
        }
        snprintf(b, n, "%ldx %ld%% for %lds", (long)Skill_At(s, &s->count, lv), (long)Skill_At(s, &s->damagePct, lv),
                 (long)Skill_At(s, &s->durationDs, lv) / 10);
        break;
    case SK_HEARTH:
        snprintf(b, n, "Kneel %lds, go to town", (long)Skill_At(s, &s->channelDs, lv) / 10);
        break;
    default: {                                  // passive / buff: first stat (+ duration)
        size_t o = 0;
        b[0] = 0;
        if (s->kind == SK_BUFF)
            o += snprintf(b, n, "%lds ", (long)Skill_At(s, &s->durationDs, lv) / 10);
        if (Skill_At(s, &s->guardPct, lv)) {        // damage-reduction buffs lead with it
            snprintf(b + o, n - o, "-%ld%% dmg taken%s", (long)Skill_At(s, &s->guardPct, lv),
                     s->modCount || s->shieldPct.hi ? " ..." : "");
        } else if (s->dodgeCombo) {                              // Shadow Feint
            snprintf(b + o, n - o, "+%u combo a dodge%s", s->dodgeCombo, s->modCount ? " ..." : "");
        } else if (Skill_At(s, &s->critHealPct, lv)) {          // Bloodthirst
            snprintf(b + o, n - o, "+%ld%% HP a crit%s", (long)Skill_At(s, &s->critHealPct, lv),
                     s->modCount ? " ..." : "");
        } else if (Skill_At(s, &s->airJumpPct, lv)) {           // the double jump
            s32 burn = Skill_At(s, &s->scrapBurnPct, lv);
            o += snprintf(b + o, n - o, "2nd jump %ld%%", (long)Skill_At(s, &s->airJumpPct, lv));
            if (burn)
                snprintf(b + o, n - o, ", scrap %ld%%", (long)burn);
        } else if (s->modCount) {
            const SkillMod *m = &s->mods[0];
            snprintf(b + o, n - o, "%s +%ld%s%s", gStatLabel[m->stat],
                     (long)(m->life ? Skill_LifeVal(m) : Skill_Val(&(LvScale){ m->lo, m->hi }, lv, s->maxLevel)),
                     Stat_IsPct(m->stat) ? "%" : "",
                     s->modCount > 1 ? " ..." : "");
        } else if (Skill_At(s, &s->shieldPct, lv)) {
            snprintf(b + o, n - o, "+%ld%% HP shield", (long)Skill_At(s, &s->shieldPct, lv));
        } else if (s->unlock == UNLOCK_CROFT) {
            snprintf(b + o, n - o, "Unlocks the Croft");
        } else if (Skill_At(s, &s->killHealPct, lv)) {          // Soul Harvest
            s32 kh = Skill_At(s, &s->killHealPct, lv), km = (kh * KILL_MP_PCT + 5) / 10;    // (its MP in tenths)
            snprintf(b + o, n - o, "+%ld%% HP, %ld.%ld%% MP a kill", (long)kh, (long)(km / 10), (long)(km % 10));
        } else if (s->empowers != 0xFFFF) {                     // an enhanced version: "Life Tap +40%, ..."
            s32 st = Skill_At(s, &s->empowerSteal, lv);
            char ex[24] = "";
            if (st)
                snprintf(ex, sizeof ex, ", +%ld%% life", (long)st);
            else if (s->empowerTargets)
                snprintf(ex, sizeof ex, ", +%u foes", s->empowerTargets);
            snprintf(b + o, n - o, "%s +%ld%%%s", gSkills[s->empowers].name, (long)Skill_At(s, &s->empowerDmg, lv), ex);
        } else if (s->flags & SKF_CORPSE) {                      // Corpse Explosion
            snprintf(b + o, n - o, "%ld%% to %ld near a kill", (long)Skill_At(s, &s->damagePct, lv),
                     (long)Skill_At(s, &s->targets, lv));
        }
        break;
    }
    }
}

static u8 sRow;                                     // 0: A Y X, 1: R+A R+Y R+X

// ------------------------------------------------------------------ the map

static int ScrX(u16 n) { return (gWebNodes[n].x - sCamX) * kZoom[sZoom] / 256 + VIEW_CX; }
static int ScrY(u16 n) { return (gWebNodes[n].y - sCamY) * kZoom[sZoom] / 256 + VIEW_CY; }
// Moander's core stays off the map until it reveals itself:
// not drawn, not linked, not tappable.
// Grist skills too until bought.
static bool Hidden(u16 n) { return Web_Veiled(n) || Web_Unbought(n); }
// a subclass's first node shows the subclass's icon
static bool IconNode(u16 n)
{
    return sZoom >= Z_ICONS && (Web_IsHub(n) || (gWebNodes[n].kind != WEB_STAT && gWebNodes[n].kind != WEB_START));
}
static bool Big(u16 n) { return gWebNodes[n].kind == WEB_KEYSTONE || Web_IsHub(n); }
static int IconPx(u16 n) { return (sZoom == Z_CLOSE ? 24 : ICON_SM) + (Big(n) ? 8 : 0); }

static bool Learnable(u16 n)
{
    char b[40];
    return Web_Mine(n) && Web_Why(n, b, sizeof b) == NULL;
}

// Cohen-Sutherland, then Text_Line: lines stay on the canvas (off it they'd run over the bar)
#define CLIP_Y0 CAN_Y0
static int Code(int x, int y) { return (x < 0) | (x > 255) << 1 | (y < CLIP_Y0) << 2 | (y > CAN_Y1) << 3; }
static void ClipLineP(int x0, int y0, int x1, int y1, u8 c, int period)   // period: 0 solid, else dotted
{
    int a = Code(x0, y0), b = Code(x1, y1);
    for (int guard = 0; guard < 8; guard++) {
        if (!(a | b)) {
            if (period)
                Text_LineDotted(x0, y0, x1, y1, c, period);
            else
                Text_Line(x0, y0, x1, y1, c);
            return;
        }
        if (a & b)
            return;
        int o = a ? a : b, x = 0, y = 0;
        if (o & 8)      { x = x0 + (x1 - x0) * (CAN_Y1 - y0) / (y1 - y0); y = CAN_Y1; }
        else if (o & 4) { x = x0 + (x1 - x0) * (CLIP_Y0 - y0) / (y1 - y0); y = CLIP_Y0; }
        else if (o & 2) { y = y0 + (y1 - y0) * (255 - x0) / (x1 - x0); x = 255; }
        else            { y = y0 + (y1 - y0) * (0 - x0) / (x1 - x0); x = 0; }
        if (o == a) { x0 = x; y0 = y; a = Code(x0, y0); }
        else        { x1 = x; y1 = y; b = Code(x1, y1); }
    }
}

static void ClipLine(int x0, int y0, int x1, int y1, u8 c) { ClipLineP(x0, y0, x1, y1, c, 0); }

// every node's state, and the way from your start to the selected one (ST_PATH)
static void Refresh(void)
{
    u8 *st = sV->st;
    for (u16 n = 0; n < WEB_NODE_COUNT; n++) {
        if (Hidden(n)) {
            st[n] = ST_HID;
            continue;
        }
        u8 si = gWebNodes[n].kind == WEB_SKILL ? Web_SkillIndex(n) : 0xFF;
        st[n] = (u8)((Web_Have(n) ? ST_HAVE : 0) | (Learnable(n) ? ST_LEARN : 0) | (Web_Mine(n) ? ST_MINE : 0) |
                     (Web_OtherSpec(n) ? ST_OTHER : 0) | (Web_IsHub(n) ? ST_HUB : 0) |
                     (si != 0xFF && Skill_Granted(si) ? ST_GEAR : 0));   // worn gear grants it
    }
    u16 from = Web_Start();
    if (sSel == WEB_NONE || from == WEB_NONE || !(st[sSel] & ST_MINE) || sSel == from)
        return;
    for (u16 n = 0; n < WEB_NODE_COUNT; n++)
        sV->prev[n] = WEB_NONE;
    int a = 0, b = 0;
    sV->q[b++] = from;
    sV->prev[from] = from;
    while (a < b && sV->prev[sSel] == WEB_NONE) {
        u16 n = sV->q[a++];
        const WebNode *w = &gWebNodes[n];
        for (int k = 0; k < w->linkCount; k++) {
            u16 m = gWebLinks[w->linkFirst + k];
            if (sV->prev[m] != WEB_NONE || !(st[m] & ST_MINE))
                continue;
            sV->prev[m] = n;
            sV->q[b++] = m;
        }
    }
    if (sV->prev[sSel] != WEB_NONE)
        for (u16 n = sSel; ; n = sV->prev[n]) {
            st[n] |= ST_PATH;
            if (n == from)
                break;
        }
}

static u8 sBoxes;
static void Taken(int x, int y, int w, int h)
{
    if (sBoxes < BOXES)
        sV->box[sBoxes++] = (typeof(sV->box[0])){ (s16)x, (s16)y, (u8)w, (u8)h };
}

static bool PlaceName(int cx, int y, const char *s, u8 c)   // small font, only where it's free; false = not drawn
{
    Text_SetSmall(true);
    int w = Text_Width(s), h = TEXT_SMALL_LINE_H, x = cx - w / 2;
    bool ok = x >= 2 && x + w <= 253 && y > CAN_Y0 && y + h <= CAN_Y1 && sBoxes < BOXES;
    for (int i = 0; ok && i < sBoxes; i++)
        ok = x - 1 >= sV->box[i].x + sV->box[i].w || sV->box[i].x >= x + w + 1 || y >= sV->box[i].y + sV->box[i].h || sV->box[i].y >= y + h;
    if (ok) {
        Text_FillRect(x - 1, y, w + 2, h, TC_CLEAR);        // (the lines stop short of it)
        Text_Draw(x, y, s, c);
        Taken(x - 2, y - 1, w + 4, h + 1);
    }
    Text_SetSmall(false);
    return ok;
}

static int WX(int x) { return (x - sCamX) * kZoom[sZoom] / 256 + VIEW_CX; }
static int WY(int y) { return (y - sCamY) * kZoom[sZoom] / 256 + VIEW_CY; }

static bool FigMine(const WebFig *g)
{
    if (g->node == WEB_NONE)
        return gPlayer.classId == CLASS_BEGINNER;
    return gWebNodes[g->node].cls == gPlayer.classId && !(sV->st[g->node] & ST_OTHER);
}

// the constellations
// (tools/skill_constellations.py, gWebFigs): each region's figure. Zoomed all
// the way out they are the page: solid, gold once you're in them. Closer in, a faint dotted trace behind the nodes, and
// only your own class's.
static void DrawFigures(void)
{
    int z = kZoom[sZoom];
    int hw = 128 * 256 / z + 4;
    int vx0 = sCamX - hw, vx1 = sCamX + hw;
    int vy0 = sCamY + (CLIP_Y0 - VIEW_CY) * 256 / z - 4, vy1 = sCamY + (CAN_Y1 - VIEW_CY) * 256 / z + 4;
    for (int f = 0; f < WEB_FIG_COUNT; f++) {
        const WebFig *g = &gWebFigs[f];
        if (g->x1 < vx0 || g->x0 > vx1 || g->y1 < vy0 || g->y0 > vy1)
            continue;
        if (g->node != WEB_NONE && (sV->st[g->node] & ST_HID))
            continue;
        bool mine = FigMine(g);
        if (!mine && sZoom > Z_NODES)
            continue;
        bool in = mine && (g->node == WEB_NONE || (sV->st[g->node] & ST_HAVE));
        u8 c = sZoom > Z_SKY ? TEXT_SKY_FAINT : in ? TC_GOLD : mine ? TEXT_SKY_MID : TEXT_SKY_FAINT;
        const s16 *pt = &gWebFigPts[2 * g->first];
        int px = 0, py = 0;
        bool pen = false;
        for (int i = 0; i < g->count; i++, pt += 2) {
            if (pt[0] == WEB_FIG_BREAK) {
                pen = false;
                continue;
            }
            int x = WX(pt[0]), y = WY(pt[1]);
            if (pen)
                ClipLineP(px, py, x, y, c, sZoom > Z_SKY ? 3 : 0);
            px = x;
            py = y;
            pen = true;
        }
    }
}

static void DrawLinks(void)                         // quiet blues; dull gold between two you have, green to one you can take
{
    const u8 *st = sV->st;
    for (u16 n = 0; n < WEB_NODE_COUNT; n++) {
        if (st[n] & ST_HID)
            continue;
        const WebNode *w = &gWebNodes[n];
        int ax = ScrX(n), ay = ScrY(n);
        for (int k = 0; k < w->linkCount; k++) {
            u16 m = gWebLinks[w->linkFirst + k];
            if (m < n || (st[m] & ST_HID))
                continue;                           // each line once
            int bx = ScrX(m), by = ScrY(m);
            if ((ax < 0 && bx < 0) || (ax > 255 && bx > 255) || (ay < CLIP_Y0 && by < CLIP_Y0) || (ay > CAN_Y1 && by > CAN_Y1))
                continue;
            u8 c = st[n] & st[m] & ST_HAVE ? TC_LEGEND
                 : (st[n] & ST_HAVE && st[m] & ST_LEARN) || (st[m] & ST_HAVE && st[n] & ST_LEARN) ? TC_CHIP_ON
                 : Near(n) && Near(m) ? TEXT_SKY_MID : TEXT_SKY_FAINT;
            ClipLine(ax, ay, bx, by, c);
        }
    }
}

static void DrawPath(void)                          // the selected node's way back to your start
{
    if (sSel == WEB_NONE || !(sV->st[sSel] & ST_PATH))
        return;
    for (u16 n = sSel; sV->prev[n] != n; n = sV->prev[n]) {
        u16 m = sV->prev[n];
        ClipLine(ScrX(n), ScrY(n), ScrX(m), ScrY(m), TC_WHITE);
    }
}

static void Dot(int cx, int cy, int r, u8 c)        // a filled disc
{
    for (int dy = -r; dy <= r; dy++) {
        int dx = 0;
        while ((dx + 1) * (dx + 1) + dy * dy <= r * r + r)
            dx++;
        Text_FillRect(cx - dx, cy + dy, 2 * dx + 1, 1, c);
    }
}

static void DrawNodes(void)                         // every node that isn't an icon at this zoom
{
    for (u16 n = 0; n < WEB_NODE_COUNT; n++) {
        u8 st = sV->st[n];
        if ((st & ST_HID) || IconNode(n))
            continue;
        int x = ScrX(n), y = ScrY(n);
        if (x < -9 || x > 264 || y < STRIP_Y0 + 10 || y > CAN_Y1 + 9)
            continue;                               // (what reaches past the canvas goes under the strip / the bar)
        bool have = st & ST_HAVE;
        int kind = gWebNodes[n].kind;
        if (sZoom == Z_SKY) {
            if (kind == WEB_START) {
                Dot(x, y, 4, TC_CELL);
                Text_Ring(x, y, 3, have ? TC_GOLD : TC_MUTED);
                Text_FillRect(x - 1, y - 1, 3, 3, have ? TC_GOLD : TC_MUTED);
            } else if (st & (ST_HAVE | ST_LEARN)) {
                Text_FillRect(x - 1, y - 1, 3, 3, have ? TC_GOLD : TC_GREEN);
            } else if (Near(n)) {
                Text_FillRect(x, y, 2, 2, TC_MUTED);
            }
            if (n == sSel)
                Text_Ring(x, y, 5, TC_WHITE);
            continue;
        }
        if (kind == WEB_START) {
            Dot(x, y, 8, TC_SHADOW);
            Dot(x, y, 7, have ? TC_LEGEND : TC_CHIP_EDGE);
            Dot(x, y, 5, TC_CELL);
            Dot(x, y, 3, have ? TC_GOLD : TC_MUTED);
            if (n == sSel)
                Text_Ring(x, y, 9, TC_WHITE);
            Taken(x - 9, y - 9, 19, 19);
            continue;
        }
        int r = (st & ST_HUB) || kind == WEB_KEYSTONE ? 5 : kind == WEB_STAT ? 3 : 4;
        if (sZoom > Z_NODES)
            r++;
        if (!have && !(st & ST_LEARN) && !Near(n)) {        // out of reach: a small far star
            r = 2;
            Dot(x, y, r, st & ST_MINE ? TEXT_SKY_MID : TEXT_SKY_FAINT);
        } else {
            Dot(x, y, r + 1, TC_SHADOW);
            Dot(x, y, r, have ? TC_LEGEND : st & ST_LEARN ? TC_GREEN : TC_MUTED);
            Dot(x, y, r - 1, have ? TC_GOLD : st & ST_LEARN ? TC_CHIP_ON : TC_CELL);
            if (have)
                Text_FillRect(x - 1, y - 2, 2, 1, TC_WHITE);        // a glint
            else if (st & ST_LEARN)
                Text_FillRect(x, y, 1, 1, TC_GREEN);
        }
        if (n == sSel)
            Text_Ring(x, y, r + 2, TC_WHITE);
        Taken(x - r - 1, y - r - 1, 2 * r + 3, 2 * r + 3);
    }
}

// An icon may hang over the canvas's edge: the strip and the bar are drawn over it (text layer over the sprites)
static bool InView(u16 n)
{
    if (sV->st[n] & ST_HID)
        return false;
    int p = IconPx(n), x = ScrX(n) - p / 2, y = ScrY(n) - p / 2;
    return x > -p && x < 256 && y >= STRIP_Y0 + 2 && y + p > CAN_Y0 && y <= CAN_Y1 && y + p <= 192;
}

static void PlaceIcons(void)
{
    for (int s = 0; s < SLOTS; s++)                 // free slots whose node left the view
        if (sSlotNode[s] != WEB_NONE && !(IconNode(sSlotNode[s]) && InView(sSlotNode[s]))) {
            SubGfx_TreeIconPx((u8)s, 0, 0, 0, 0, 2, ICON_SM, false);
            sSlotNode[s] = WEB_NONE;
        }
    for (u16 n = 0; n < WEB_NODE_COUNT; n++) {
        if (!IconNode(n) || !InView(n))
            continue;
        int s = -1;
        for (int k = 0; k < SLOTS && s < 0; k++)
            if (sSlotNode[k] == n)
                s = k;
        for (int k = 0; k < SLOTS && s < 0; k++)
            if (sSlotNode[k] == WEB_NONE)
                s = k;
        if (s < 0)
            break;                                  // more icons than sprites: the rest wait until you pan
        sSlotNode[s] = n;
        int p = IconPx(n);
        u8 st = sV->st[n], tone = st & (ST_GEAR | ST_HAVE | ST_LEARN) ? TREE_TONE_NORMAL
                                : st & ST_OTHER ? TREE_TONE_DARK        // (another subclass's)
                                : st & ST_MINE ? TREE_TONE_LOCK : TREE_TONE_DIM;
        SubGfx_TreeIconPx((u8)s, Web_Icon(n), ScrX(n) - p / 2, ScrY(n) - p / 2, tone, 2, (u8)p, true);
    }
}

static void Box(int x, int y, int w, int h, u8 c)
{
    Text_Line(x, y, x + w - 1, y, c);
    Text_Line(x, y + h - 1, x + w - 1, y + h - 1, c);
    Text_Line(x, y, x, y + h - 1, c);
    Text_Line(x + w - 1, y, x + w - 1, y + h - 1, c);
}

static void DrawFrames(void)
{
    char b[12];
    for (int pass = 0; pass < 2; pass++)            // the frames, then every rank (a close neighbour's frame stays under)
        for (int s = 0; s < SLOTS; s++) {
            u16 n = sSlotNode[s];
            if (n == WEB_NONE)
                continue;
            u8 st = sV->st[n];
            int p = IconPx(n), x = ScrX(n) - p / 2, y = ScrY(n) - p / 2;
            if (!pass) {
                Text_FillRect(x, y, p, p, TC_CLEAR);        // no line crosses an icon
                Box(x - 2, y - 2, p + 4, p + 4, TC_SHADOW);
                Box(x - 1, y - 1, p + 2, p + 2, n == sSel ? TC_WHITE : st & ST_HAVE ? TC_GOLD
                    : st & (ST_LEARN | ST_GEAR) ? TC_GREEN : Near(n) ? TC_CHIP_EDGE : TC_CHIP_OFF);
                Taken(x - 2, y - 2, p + 4, p + 4);
                continue;
            }
            if (!(st & (ST_HAVE | ST_LEARN)) || Web_MaxRank(n) < 2)
                continue;
            unsigned r = Web_Rank(n), max = Web_MaxRank(n);
            if (sZoom == Z_CLOSE)
                snprintf(b, sizeof b, "%u/%u", r, max);
            else if (r)
                snprintf(b, sizeof b, "%u", r);
            else
                continue;
            Text_SetSmall(true);
            int w = Text_Width(b) + 2, bx = x + p + 1 - w, by = y + p - 5;
            Text_FillRect(bx - 1, by - 1, w + 2, 8, TC_SHADOW);
            Text_Draw(bx, by, b, r >= max ? TC_GOLD : TC_GREEN);
            Text_SetSmall(false);
            Taken(bx - 1, by - 1, w + 2, 8);
        }
}

static void DrawNames(void)
{
    char b[16];
    u8 kind = gPlayer.classId == CLASS_BEGINNER ? 0xFF : WEB_START;
    if (sZoom == Z_CLOSE)                           // each icon's name, under it or over it
        for (int pass = 0; pass < 2; pass++)        // (the selected and learned ones first)
            for (int s = 0; s < SLOTS; s++) {
                u16 n = sSlotNode[s];
                if (n == WEB_NONE || !(Near(n) || (sV->st[n] & ST_GEAR)))
                    continue;
                u8 st = sV->st[n];
                if ((n == sSel || (st & (ST_HAVE | ST_LEARN))) != !pass)
                    continue;
                u8 c = n == sSel ? TC_WHITE : st & ST_HAVE ? TC_GOLD : st & ST_LEARN ? TC_GREEN : TC_MUTED;
                int p = IconPx(n), x = ScrX(n), y = ScrY(n);
                if (!PlaceName(x, y + p / 2 + 4, Web_Name(n), c))
                    PlaceName(x, y - p / 2 - 10, Web_Name(n), c);
            }
    if (sZoom > Z_SKY)
        for (u16 n = 0; kind != 0xFF && n < WEB_NODE_COUNT; n++) {     // whose web: the class by its start
            const WebNode *w = &gWebNodes[n];
            if (w->kind != kind || !w->name)
                continue;
            u8 c = sV->st[n] & ST_HAVE ? TC_GOLD : TC_MUTED;
            if (!PlaceName(ScrX(n), ScrY(n) + 11, w->name, c))
                PlaceName(ScrX(n), ScrY(n) - 17, w->name, c);
        }
    if (sZoom > Z_NODES)
        return;
    for (int pass = 0; pass < 2; pass++)            // the constellations' names, yours first
        for (int f = 0; f < WEB_FIG_COUNT; f++) {
            const WebFig *g = &gWebFigs[f];
            const WebNode *w = g->node != WEB_NONE ? &gWebNodes[g->node] : NULL;
            const char *name = g->name ? g->name : w ? w->name : "Beginner";
            u8 cls = w ? w->cls : CLASS_BEGINNER;
            if (!name || (w && (sV->st[g->node] & ST_HID)) || (g->kind == WEB_FIG_BASE && sZoom > Z_SKY))
                continue;
            bool mine = FigMine(g), own = cls == gPlayer.classId;
            if (mine != !pass || (!own && g->kind != WEB_FIG_BASE && g->kind != WEB_FIG_BEG))
                continue;                           // (another class: its name alone)
            int x = WX(g->lx), y = WY(g->ly);
            bool two = own && sZoom == Z_SKY;       // (your own: the count under it)
            int at[6], n0 = 0, t;
            if (sZoom == Z_SKY) {                   // clear of the figure's lines: under it, or over it
                at[n0++] = WY(g->y1) + 4;
                at[n0++] = WY(g->y0) - (two ? 19 : 11);
            }
            at[n0++] = y - 4, at[n0++] = y - 13, at[n0++] = y + 5, at[n0++] = y + 14;
            for (t = 0; t < n0; t++)
                if ((!two || at[t] + 8 + TEXT_SMALL_LINE_H <= CAN_Y1) && PlaceName(x, at[t], name, mine ? TC_GOLD : TC_MUTED))
                    break;
            if (t == n0 || !two)
                continue;
            int have = 0, all = 0;                  // how much of it is yours
            for (u16 n = 0; n < WEB_NODE_COUNT; n++)
                if (gWebNodes[n].cls == cls && gWebNodes[n].kind != WEB_START && gWebNodes[n].kind != WEB_GRIST &&
                    gWebNodes[n].spec == (g->kind == WEB_FIG_SUB || g->kind == WEB_FIG_CORE ? w->spec : 0xFF)) {
                    all++;
                    have += (sV->st[n] & ST_HAVE) != 0;
                }
            snprintf(b, sizeof b, "%d/%d", have, all);
            PlaceName(x, at[t] + 8, b, have ? TC_WHITE : TC_MUTED);
        }
}

// ------------------------------------------------------------------ the card

static int CardX(void) { return Tree_CardX(ScrX(sSel)); }

static void StatLine(int x, int y, const StatMod *m, u8 c)
{
    char b[32];
    snprintf(b, sizeof b, "%s%d %s%s", m->value > 0 ? "+" : "", m->value, gStatLabel[m->stat], Stat_IsPct(m->stat) ? "%" : "");
    Text_DrawFit(x, y, CARD_W - 12, b, c);
}

// a Beginner looking at a skill of another class it could borrow (borrow.h)
static bool Borrowing(u16 n)
{
    return n != WEB_NONE && gWebNodes[n].kind == WEB_SKILL && gPlayer.classId == CLASS_BEGINNER && !Web_Mine(n) &&
           Borrow_SlotFor(gWebNodes[n].ref) >= 0;
}

// the card's Auto switch: a learned skill auto-hunt can use (skill.h Skill_AutoOn)
#define AUTO_W 42
static u8 AutoSkill(void)               // its class skill index, 0xFF = no switch
{
    if (sSel == WEB_NONE || gWebNodes[sSel].kind != WEB_SKILL)
        return 0xFF;
    u8 si = Web_SkillIndex(sSel);
    const SkillData *s = si != 0xFF ? Skill_Def(si) : NULL;
    return s && s->autoUse && s->kind != SK_PASSIVE && Skill_EffLv(si) ? si : 0xFF;
}
static int AutoX(int cardX) { return cardX + CARD_W - AUTO_W - 4; }
#define AUTO_Y (CARD_Y + 4 + TEXT_LINE_H)
static bool InAuto(int px, int py) { return AutoSkill() != 0xFF && Ui_In(px, py, AutoX(CardX()) - 2, AUTO_Y - 2, AUTO_W + 6, 18); }

static void DrawCard(void)
{
    char b[48], why[40];
    const WebNode *w = &gWebNodes[sSel];
    int x = CardX(), tx = x + 6 + TREE_PX + 4, tw = CARD_W - (tx - x) - 4, bx = x + 6, bw = CARD_W - 12;
    bool veil = Web_Veiled(sSel), star = w->kind == WEB_START || (w->kind == WEB_STAT && !Web_IsHub(sSel));
    int y = Tree_Card(x, star ? 0 : Web_Icon(sSel), veil ? TREE_TONE_DARK : TREE_TONE_NORMAL);
    if (star) {                                     // no icon: a star where it would be
        Tree_CardHide();
        int cx = x + 5 + TREE_PX / 2, cy = y + TREE_PX / 2;
        Text_Ring(cx, cy, w->kind == WEB_START ? 8 : 5, veil ? TC_CHIP_EDGE : TC_GOLD);
        Text_FillRect(cx - 2, cy - 2, 5, 5, veil ? TC_CHIP_EDGE : TC_GOLD);
    }
    const char *no = Web_Why(sSel, why, sizeof why);
    Text_DrawFit(tx, y, tw, Web_Name(sSel), veil ? TC_MUTED : w->veil != 0xFF ? TC_EPIC : TC_WHITE);
    if (veil) {
        y += TREE_PX + 4;
        y += TEXT_LINE_H * Text_DrawWrappedN(bx, y, bw, "A hidden node.", TC_GOLD, 3);
        if (!Quest_Flag(w->veil))
            Text_DrawWrappedN(bx, y + 2, bw, "Your story hasn't reached it yet.", TC_RED, 2);
        if (Talent_Points())
            snprintf(b, sizeof b, "Talent points %u/%u", Talent_Points() < TALENT_REVEAL_POINTS ? Talent_Points() : TALENT_REVEAL_POINTS,
                     TALENT_REVEAL_POINTS);
        else                                        // no talent points before Lv 20: no count either
            snprintf(b, sizeof b, "From Lv %u", TALENT_FIRST_LEVEL);
        Tree_CardButton(x, b, Talent_Points() >= TALENT_REVEAL_POINTS ? TC_GREEN : TC_RED, false);
        return;
    }
    if (w->kind == WEB_START) {
        Text_DrawFit(tx, y + TEXT_LINE_H, tw, w->cls == gPlayer.classId ? "Your start" : "Another class", TC_MUTED);
        y += TREE_PX + 4;
        if (w->cls != gPlayer.classId)
            return;                                 // (whose is whose: the web's tip)
        snprintf(b, sizeof b, "Skill points: %u", Skill_SpFree());   // SP: skills; talent: the rest
        Text_Draw(bx, y, b, Skill_SpFree() ? TC_GREEN : TC_MUTED);
        if (Talent_Points()) {                      // none shown before Lv 20
            snprintf(b, sizeof b, "Talent: %u of %u", Talent_Left(), Talent_Points());
            Text_Draw(bx, y + TEXT_LINE_H, b, Talent_Left() ? TC_GREEN : TC_MUTED);
        }
        if (Talent_RespecCost()) {
            char cost[16];
            Ui_FormatThousands(cost, sizeof cost, Talent_RespecCost());
            snprintf(b, sizeof b, "Reset: \x80%s", cost);
            bool sure = UiSure_On(SURE_RESET);
            Tree_CardButton(x, sure ? "Sure?" : b, sure || Talent_RespecCost() > gPlayer.meso ? TC_RED : TC_GREEN, true);
        }
        return;
    }
    if (w->kind == WEB_SKILL) {
        u8 lv = Web_Rank(sSel), si = Web_SkillIndex(sSel);
        const SkillData *s = si != 0xFF && Skill_Def(si) ? Skill_Def(si) : &gSkills[w->ref];   // (a borrowed technique)
        // worn gear's "+N": "Lv 3/5 (+2)"; (beta 16c B3) a skill gear grants: "Lv 0/5 (+1)"
        u8 gb = si != 0xFF && (lv || Skill_Granted(si)) ? Skill_EffLv(si) - lv : 0;
        if (gb)
            snprintf(b, sizeof b, "Lv %u/%u (+%u)", lv, s->maxLevel, gb);
        else if (!Borrow_Origin(w->ref, b, sizeof b))   // a borrowed technique: "Barbarian Lv 5"
            snprintf(b, sizeof b, "Lv %u/%u", lv, s->maxLevel);
        u8 as = AutoSkill();
        Text_DrawFit(tx, y + TEXT_LINE_H, as != 0xFF ? AutoX(x) - tx - 2 : tw, b, lv >= s->maxLevel ? TC_GOLD : lv || gb ? TC_GREEN : TC_MUTED);
        if (as != 0xFF) {                           // "Auto" and its box: gold and filled = auto-hunt uses it
            bool on = Skill_AutoOn(as);
            int ax = AutoX(x), ay = y + TEXT_LINE_H;
            Text_Draw(ax + AUTO_W - 13 - Text_Width("Auto"), ay, "Auto", on ? TC_GOLD : TC_MUTED);
            Text_FillRect(ax + AUTO_W - 10, ay + 2, 10, 10, on ? TC_GOLD : TC_MUTED);
            Text_FillRect(ax + AUTO_W - 9, ay + 3, 8, 8, TC_SHADOW);
            if (on)
                Text_FillRect(ax + AUTO_W - 7, ay + 5, 4, 4, TC_GOLD);
        }
        y += TREE_PX + 4;
        u8 ev = lv + gb;                                // the level its effects use (skill.c LV)
        int foot = CARD_Y + CARD_H - CARD_BTN_H - 4;    // the footer's top: stats in the small font
        size_t o = snprintf(b, sizeof b, "%s", KindTag(s));
        s32 mp = Skill_At(s, &s->mp, ev ? ev : 1), cd = Skill_At(s, &s->cooldownDs, ev ? ev : 1);
        if (mp && (Talent_SpecRules() & SPEC_LIFE_COSTS))  // Hollowed Husk / Hemomancer: paid in HP
            o += snprintf(b + o, sizeof b - o, " \x81 %ld HP", (long)mp * SKILL_LIFE_COST_X);
        else if (mp && gClasses[gPlayer.classId].usesMp) o += snprintf(b + o, sizeof b - o, " \x81 %ld MP", (long)mp);
        if (cd) snprintf(b + o, sizeof b - o, " \x81 %ld.%lds", (long)cd / 10, (long)cd % 10);
        bool next = lv && lv < s->maxLevel;
        int statH = (next ? 3 : 2) * TEXT_SMALL_LINE_H + 2;
        int room = (foot - y - statH) / TEXT_LINE_H;
        int maxl = room < 1 ? 1 : room > 6 ? 6 : room;
        const char *rest = Text_WrapSkip(s->desc, bw, maxl);
        if (rest && *rest) {                        // (beta B16) too long for the big font: all of it, small
            Text_SetSmall(true);
            int sroom = (foot - y - statH) / TEXT_SMALL_LINE_H;
            y += Text_DrawWrappedN(bx, y, bw, s->desc, TC_GOLD, sroom < 1 ? 1 : sroom) * TEXT_SMALL_LINE_H + 2;
        } else {
            y += Text_DrawWrappedN(bx, y, bw, s->desc, TC_GOLD, maxl) * TEXT_LINE_H + 2;
        }
        Text_SetSmall(true);
        u8 el = Skill_Element(s);                   // its element, at the line's end
        int ew = 0;
        if (el) {
            const char *en = Ui_ElemName(el);
            ew = UI_ELEM_PX + 1;
            if (Text_Width(b) + ew + 6 + Text_Width(en) <= bw) {
                ew += Text_Width(en) + 2;
                Text_Draw(bx + bw - ew + UI_ELEM_PX + 3, y, en, TC_WHITE);
            }
            Ui_ElemIcon(bx + bw - ew, y - 2, el, false);
            ew += 2;
        }
        Text_DrawFit(bx, y, bw - ew, b, TC_MUTED);
        y += TEXT_SMALL_LINE_H;
        char line[56];
        Effect(b, sizeof b, s, ev ? ev : 1);
        snprintf(line, sizeof line, "%s %s", ev ? "Now" : "Lv 1", b);
        if (Text_Width(line) > bw && y + 2 * TEXT_SMALL_LINE_H <= foot - (next ? TEXT_SMALL_LINE_H : 0))
            y += TEXT_SMALL_LINE_H * (Text_DrawWrappedN(bx, y, bw, line, lv ? TC_GREEN : TC_MUTED, 2) - 1);   // (B16)
        else
            Text_DrawFit(bx, y, bw, line, lv ? TC_GREEN : TC_MUTED);
        if (next) {
            Effect(b, sizeof b, s, ev + 1);
            snprintf(line, sizeof line, "Next %s", b);
            Text_DrawFit(bx, y + TEXT_SMALL_LINE_H, bw, line, TC_BLUE);
        }
        Text_SetSmall(false);
    } else if (w->kind == WEB_GRIST) {              // a Grist skill (grist.c): what it does, now and next
        const GristUpgrade *g = &gGristUpgrades[w->ref];
        u8 r = Web_Rank(sSel);
        snprintf(b, sizeof b, "Rank %u/%u", r, g->maxRank);
        Text_Draw(tx, y + TEXT_LINE_H, b, r >= g->maxRank ? TC_GOLD : TC_GREEN);
        y += TREE_PX + 4;
        int foot = CARD_Y + CARD_H - CARD_BTN_H - 4;
        int room = (foot - y - 2 * TEXT_SMALL_LINE_H - 2) / TEXT_LINE_H;
        y += TEXT_LINE_H * Text_DrawWrappedN(bx, y, bw, g->desc, TC_GOLD, room < 1 ? 1 : room > 4 ? 4 : room) + 2;
        char e[32], line[48];
        Text_SetSmall(true);
        Grist_EffectText(w->ref, r, e, sizeof e);
        snprintf(line, sizeof line, "Now %s", e);
        Text_DrawFit(bx, y, bw, line, TC_GREEN);
        if (r < g->maxRank) {
            Grist_EffectText(w->ref, r + 1, e, sizeof e);
            snprintf(line, sizeof line, "Next %s (Bouffon)", e);
            Text_DrawFit(bx, y + TEXT_SMALL_LINE_H, bw, line, TC_BLUE);
        }
        Text_SetSmall(false);
    } else {
        u8 r = Web_Rank(sSel);
        snprintf(b, sizeof b, "Rank %u/%u", r, w->maxRank);
        Text_Draw(tx, y + TEXT_LINE_H, b, r >= w->maxRank ? TC_GOLD : r ? TC_GREEN : TC_MUTED);
        y += TREE_PX + 4;
        int foot = CARD_Y + CARD_H - CARD_BTN_H - 4;
        if (Web_IsHub(sSel)) {                      // a subclass: its weapons and style, then its start
            const SpecDef *sp = &gSpecs[w->spec];
            Text_SetSmall(true);
            int lines = Text_DrawWrappedN(bx, y, bw, sp->style ? sp->style : sp->desc, TC_GOLD, 6);
            y += lines * TEXT_SMALL_LINE_H + 2;
            if (y + TEXT_SMALL_LINE_H <= foot)
                StatLine(bx, y, &w->mod, TC_GREEN);
            Text_SetSmall(false);
        } else if (w->ref == 0xFFFF) {              // a stat node
            if (w->spec != 0xFF && strcmp(gSpecs[w->spec].name, Web_Name(sSel))) {
                Text_DrawFit(bx, y, bw, gSpecs[w->spec].name, TC_GOLD);
                y += TEXT_LINE_H;
            }
            Text_SetSmall(true);                    // (beta B18) per rank, and what the ranks give now
            if (w->maxRank > 1) {
                Text_Draw(bx, y + 2, "Each rank:", TC_BLUE);
                StatLine(bx + Text_Width("Each rank:") + 4, y + 2, &w->mod, TC_GREEN);
                if (r) {
                    StatMod now = w->mod;
                    now.value = (s16)(w->mod.value * r);
                    Text_Draw(bx, y + 2 + TEXT_SMALL_LINE_H, "Now:", TC_BLUE);
                    StatLine(bx + Text_Width("Now:") + 4, y + 2 + TEXT_SMALL_LINE_H, &now, TC_GREEN);
                }
            } else {
                StatLine(bx, y + 2, &w->mod, TC_GREEN);
            }
            Text_SetSmall(false);
        } else {
            const TalentDef *t = &gTalents[w->ref];
            int need = 1 + t->modCount + t->badCount + (t->drain ? 1 : 0);   // (a capstone: its bigger icon says so)
            int room = (foot - y - need * TEXT_SMALL_LINE_H - 2) / TEXT_LINE_H;
            y += TEXT_LINE_H * Text_DrawWrappedN(bx, y, bw, t->desc, TC_GOLD, room < 1 ? 1 : room > 5 ? 5 : room) + 2;
            Text_SetSmall(true);                    // the stats: the small font
            if (y + TEXT_SMALL_LINE_H <= foot) {
                Text_Draw(bx, y, t->maxRank > 1 ? "Each rank:" : "Gives:", TC_BLUE);
                y += TEXT_SMALL_LINE_H;
            }
            for (int k = 0; k < t->modCount && y + TEXT_SMALL_LINE_H <= foot; k++, y += TEXT_SMALL_LINE_H)
                StatLine(bx, y, &t->mods[k], TC_GREEN);
            for (int k = 0; k < t->badCount && y + TEXT_SMALL_LINE_H <= foot; k++, y += TEXT_SMALL_LINE_H)
                StatLine(bx, y, &t->bad[k], TC_RED);
            if (t->drain && y + TEXT_SMALL_LINE_H <= foot) {
                snprintf(b, sizeof b, "Bleeds %u.%u%% HP / 2 s", t->drain / 10, t->drain % 10);
                Text_DrawFit(bx, y, bw, b, TC_RED);
            }
            Text_SetSmall(false);
        }
    }
    if (Borrowing(sSel)) {                          // a Beginner on another class's skill: Borrow
        const char *bno = Borrow_Why(w->ref, why, sizeof why);
        u32 cost = Borrow_SwapCost((u8)Borrow_SlotFor(w->ref));
        if (!bno && cost)
            snprintf(b, sizeof b, "Swap in: %lu meso", (unsigned long)cost);
        Tree_CardButton(x, bno ? bno : cost ? b : "Borrow", bno ? (!strcmp(bno, "Borrowed") ? TC_GOLD : TC_RED) : TC_GREEN,
                        !bno);
    } else if (!no)
        Tree_CardButton(x, Web_Rank(sSel) ? "Learn +1" : "Learn", TC_GREEN, true);
    else
        Tree_CardButton(x, no, !strcmp(no, "Mastered") || w->kind == WEB_GRIST ? TC_GOLD :
                        !strncmp(no, "Granted", 7) ? TC_GREEN : TC_RED, false);   // (beta 16c B3: not red)
}

// ------------------------------------------------------------------ God's Favor (favor.h)

static int GodCx(int g) { return GOD_X0 + g * GOD_W + GOD_W / 2; }
static int GodCy(int t) { return GOD_ROW0 + t * GOD_ROW_DY; }

static void Strip(void)                             // the page's title strip, over the map's top edge
{
    Text_FillRect(0, STRIP_Y0, 256, CAN_Y0 - 1 - STRIP_Y0, TC_CELL);
    Text_Line(0, CAN_Y0 - 1, 255, CAN_Y0 - 1, TC_CHIP_EDGE);
}

static void GodsDraw(void)
{
    char b[24];
    for (int s = 0; s < SLOTS; s++)
        SubGfx_TreeIconPx((u8)s, 0, 0, 0, 0, 2, ICON_SM, false);
    Strip();
    Text_Draw(6, HEAD_Y, "God's Favor", TC_GOLD);
    for (int g = 0; g < GOD_COUNT; g++) {
        int cx = GodCx(g);
        bool shown = Favor_GodShown((u8)g);
        Text_SetSmall(true);                        // names on two heights: neighbours' long names don't touch
        Text_DrawCentered(cx, (g & 1) ? 66 : 59, shown ? gGods[g].name : "???", shown ? TC_WHITE : TC_MUTED);
        if (shown) {                                // favor free / earned, under the column
            snprintf(b, sizeof b, "%u/%u", Favor_Free((u8)g), Favor_Earned((u8)g));
            Text_DrawCentered(cx, GodCy(GOD_TIERS - 1) + ICON_KS / 2 + 3, b, Favor_Free((u8)g) ? TC_GREEN : TC_MUTED);
        }
        Text_SetSmall(false);
        for (int t = 0; t < GOD_TIERS; t++) {
            int cy = GodCy(t), x = cx - ICON_KS / 2, y = cy - ICON_KS / 2;
            if (t)                                  // the thread down the column
                Text_Line(cx, GodCy(t - 1) + ICON_KS / 2 + 1, cx, y - 2, t <= Favor_Tier((u8)g) ? TC_GOLD : TC_CHIP_EDGE);
            bool sel = sGod == g && sGt == t;
            if (!Favor_TierShown((u8)g, (u8)t)) {   // not yet: a dark socket with a "?"
                Text_Ring(cx, cy, 9, sel ? TC_GOLD : TC_CHIP_EDGE);
                Text_DrawCentered(cx, cy - 5, "?", sel ? TC_GOLD : TC_MUTED);
                continue;
            }
            bool have = t < Favor_Tier((u8)g);
            char why[24];
            bool can = !have && !Favor_Why((u8)g, (u8)t, why, sizeof why);
            SubGfx_TreeIconPx((u8)(g * GOD_TIERS + t), gGods[g].tier[t].icon, x, y,
                              have || can ? TREE_TONE_NORMAL : TREE_TONE_DIM, 2, ICON_KS, true);
            u8 c = sel ? TC_GOLD : have ? TC_LEGEND : can ? TC_GREEN : 0;
            if (c) {
                Text_Line(x - 1, y - 1, x + ICON_KS, y - 1, c);
                Text_Line(x - 1, y + ICON_KS, x + ICON_KS, y + ICON_KS, c);
                Text_Line(x - 1, y - 1, x - 1, y + ICON_KS, c);
                Text_Line(x + ICON_KS, y - 1, x + ICON_KS, y + ICON_KS, c);
            }
        }
    }
}

static int GodCardX(void) { return Tree_CardX(GodCx(sGod)); }

static void GodsCard(void)
{
    char b[48], why[24];
    const GodDef *gd = &gGods[sGod];
    const BlessingDef *bl = &gd->tier[sGt];
    bool shown = Favor_TierShown((u8)sGod, sGt), godShown = Favor_GodShown((u8)sGod);
    int x = GodCardX(), tx = x + 6 + TREE_PX + 4, tw = CARD_W - (tx - x) - 4, bx = x + 6, bw = CARD_W - 12;
    int y = Tree_Card(x, shown ? bl->icon : 0, shown ? TREE_TONE_NORMAL : TREE_TONE_DARK);
    if (!shown)
        Tree_CardHide();
    Text_DrawFit(tx, y, tw, shown ? bl->name : "???", shown ? TC_WHITE : TC_MUTED);
    snprintf(b, sizeof b, "%s %s", godShown ? gd->name : "???", sGt == 0 ? "I" : sGt == 1 ? "II" : "III");
    Text_DrawFit(tx, y + TEXT_LINE_H, tw, b, TC_EPIC);
    y += TREE_PX + 4;
    if (!godShown) {
        Text_DrawWrappedN(bx, y, bw, "Not yet revealed.", TC_GOLD, 4);
        return;
    }
    if (!shown) {
        Text_DrawWrappedN(bx, y, bw, gd->domain, TC_GOLD, 2);
        Text_DrawWrappedN(bx, y + TEXT_LINE_H * 2 + 2, bw, "Learn the blessing above to see this one.", TC_MUTED, 3);
        return;
    }
    int foot = CARD_Y + CARD_H - CARD_BTN_H - 4;
    int need = 2 + bl->modCount + bl->badCount + (bl->drain ? 1 : 0);
    int room = (foot - y - need * TEXT_SMALL_LINE_H - 2) / TEXT_LINE_H;
    y += TEXT_LINE_H * Text_DrawWrappedN(bx, y, bw, bl->desc, TC_GOLD, room < 1 ? 1 : room > 4 ? 4 : room) + 2;
    Text_SetSmall(true);
    snprintf(b, sizeof b, "Costs %u favor (%u free)", bl->cost, Favor_Free((u8)sGod));
    Text_DrawFit(bx, y, bw, b, TC_BLUE);
    y += TEXT_SMALL_LINE_H;
    char boon[32];
    if (Boon_Text((u8)sGod, sGt, boon, sizeof boon) && y + (1 + bl->modCount) * TEXT_SMALL_LINE_H <= foot) {
        snprintf(b, sizeof b, "Final battle: %s", boon);
        Text_DrawFit(bx, y, bw, b, TC_GOLD);
        y += TEXT_SMALL_LINE_H;
    }
    for (int k = 0; k < bl->modCount && y + TEXT_SMALL_LINE_H <= foot; k++, y += TEXT_SMALL_LINE_H)
        StatLine(bx, y, &bl->mods[k], TC_GREEN);
    for (int k = 0; k < bl->badCount && y + TEXT_SMALL_LINE_H <= foot; k++, y += TEXT_SMALL_LINE_H)
        StatLine(bx, y, &bl->bad[k], TC_RED);
    if (bl->drain && y + TEXT_SMALL_LINE_H <= foot) {
        snprintf(b, sizeof b, "Bleeds %u.%u%% HP / 2 s", bl->drain / 10, bl->drain % 10);
        Text_DrawFit(bx, y, bw, b, TC_RED);
    }
    Text_SetSmall(false);
    const char *no = Favor_Why((u8)sGod, sGt, why, sizeof why);
    if (!no)
        Tree_CardButton(x, "Learn", TC_GREEN, true);
    else
        Tree_CardButton(x, no, !strcmp(no, "Learned") ? TC_GOLD : TC_RED, false);
}

static bool GodsAt(int px, int py, s8 *g, u8 *t)
{
    for (int gg = 0; gg < GOD_COUNT; gg++)
        for (int tt = 0; tt < GOD_TIERS; tt++)
            if (abs(px - GodCx(gg)) <= 14 && abs(py - GodCy(tt)) <= 14) {
                *g = (s8)gg;
                *t = (u8)tt;
                return true;
            }
    return false;
}

static void ZoomPills(void)
{
    Text_Pill(ZOUT_X, GODS_PILL_Y, Z_W, 14, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(ZOUT_X + Z_W / 2, GODS_PILL_Y + 1, "-", sZoom > 0 ? TC_WHITE : TC_MUTED);
    Text_Pill(ZIN_X, GODS_PILL_Y, Z_W, 14, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(ZIN_X + Z_W / 2, GODS_PILL_Y + 1, "+", sZoom < ZOOMS - 1 ? TC_WHITE : TC_MUTED);
    for (int k = 0; k < ZOOMS; k++)                 // which step
        Text_FillRect(ZOUT_X + Z_W + 3 + k * 5, GODS_PILL_Y + 5, 3, 4, k == sZoom ? TC_GOLD : TC_CHIP_EDGE);
}

static void SetZoom(int z)                          // round the view's centre (or the selected node)
{
    if (z < 0 || z >= ZOOMS || z == sZoom)
        return;
    sZoom = (u8)z;
    sCard = false;
    UiSure_Clear();
    for (int s = 0; s < SLOTS; s++) {               // icons come and go with the zoom: start the sprites over
        SubGfx_TreeIconPx((u8)s, 0, 0, 0, 0, 2, ICON_SM, false);
        sSlotNode[s] = WEB_NONE;
    }
    if (sSel != WEB_NONE) {
        sCamX = gWebNodes[sSel].x;
        sCamY = gWebNodes[sSel].y;
    }
    sDirty = true;
}

static void GodsPill(void)                          // the web <-> gods switch, top right
{
    if (!Favor_Revealed())
        return;
    Text_Pill(GODS_PILL_X, GODS_PILL_Y, GODS_PILL_W, 14, sGods ? TC_CHIP_ON : TC_CHIP_OFF, TC_GOLD);
    Text_DrawCentered(GODS_PILL_X + GODS_PILL_W / 2, GODS_PILL_Y + 1, sGods ? "Skills" : "Gods", TC_GOLD);
}

// ------------------------------------------------------------------ page

static void Draw(void)
{
    char b[48];
    Text_FillRect(0, STRIP_Y0, 256, 192 - STRIP_Y0, TC_CLEAR);
    Tree_CardHide();
    if (sGods) {
        GodsDraw();
        goto bar;
    }
    if (!sDrag)
        Refresh();
    sBoxes = 0;
    DrawFigures();
    if (sZoom > Z_SKY)
        DrawLinks();
    DrawPath();
    DrawNodes();
    PlaceIcons();
    DrawFrames();
    DrawNames();
    Strip();
    snprintf(b, sizeof b, "SP %u", Skill_SpFree());
    int x = Text_Draw(6, HEAD_Y, b, Skill_SpFree() ? TC_GREEN : TC_MUTED);
    if (Talent_Points()) {                          // no talent count before Lv 20
        snprintf(b, sizeof b, "Talent %u/%u", Talent_Left(), Talent_Points());
        Text_Draw(x + 10, HEAD_Y, b, Talent_Left() ? TC_GREEN : TC_MUTED);
    }
    ZoomPills();
bar:
    GodsPill();
    // the bar: hotkeys, (Workshop), back
    Text_FillRect(0, CAN_Y1 + 1, 256, 191 - CAN_Y1, PC_WOOD);           // a shelf of wood (rows 21-23 in its colours)
    for (int k = 0; k < 30; k++)                                        // its grain: long thin streaks
        Text_FillRect((k * 97 + k * k * 13) % 250, CAN_Y1 + 4 + k * 7 % 20, 9 + k * 11 % 34, 1, k % 3 ? TC_MUTED : PC_DARK);
    Text_FillRect(0, CAN_Y1 + 1, 256, 1, TC_GOLD);
    Text_FillRect(0, CAN_Y1 + 2, 256, 1, PC_DARK);
    u8 selSkill = sSel != WEB_NONE ? Web_SkillIndex(sSel) : 0xFF;
    {                                               // the R pill: a gold dot when the other row holds the selection
        bool other = false;
        for (int j = 0; j < HOTKEY_ROW; j++)
            other |= selSkill != 0xFF && gPlayer.hotkey[(sRow ? 0 : HOTKEY_ROW) + j] == selSkill;
        Part_Button(ROW_X, BAR_Y, ROW_W, sRow ? "R+" : "R", sRow, other || sRow ? TC_GOLD : 0);
    }
    for (int j = 0; j < HOTKEY_ROW; j++) {
        int k = sRow * HOTKEY_ROW + j;
        bool on = selSkill != 0xFF && gPlayer.hotkey[k] == selSkill;
        int x = KEYS_X + j * KEY_W;
        u8 h = gPlayer.hotkey[k];
        const SkillData *sd = h != HOTKEY_BASIC && h != HOTKEY_EMPTY ? Skill_Def(h) : NULL;
        Part_Plate(x, BAR_Y - 1, KEY_W - 2, 18, on ? PC_BRASS : PC_DARK, on ? TC_GOLD : PC_BRASS);
        static const char kKey[HOTKEY_ROW][2] = { "A", "Y", "X" };
        Text_Draw(x + 4, BAR_Y + 2, kKey[j], on ? TC_WHITE : TC_GOLD);
        if (sd)                                     // the skill's icon on its key
            SubGfx_TreeIconPx((u8)(BAR_SLOT + j), sd->icon, x + 14, BAR_Y, TREE_TONE_NORMAL, 0, ICON_SM, true);
        else if (h == HOTKEY_BASIC)                 // the basic attack: a sword icon, not "Atk"
            SubGfx_TreeIconPx((u8)(BAR_SLOT + j), UI_ICON_QUEST_CLASS, x + 14, BAR_Y, TREE_TONE_NORMAL, 0, ICON_SM, true);
        else {
            SubGfx_TreeIconPx((u8)(BAR_SLOT + j), 0, 0, 0, 0, 0, ICON_SM, false);
            Text_Draw(x + 14, BAR_Y + 2, h == HOTKEY_BASIC ? "Atk" : "-", h == HOTKEY_EMPTY ? PC_FOLD : TC_WHITE);
        }
    }
    if (gPlayer.classId == CLASS_TINKERER || gPlayer.classId == EVOLVE_CLASS) {   // turrets' scrap upgrades
        bool ev = gPlayer.classId == EVOLVE_CLASS;  // (ui_workshop.c) / the Mob class's evolution (ui_evolve.c)
        Part_Button(SHOP_X, BAR_Y, SHOP_W, ev ? "Evolve" : "Workshop", true, ev && Evolve_PathOpen() ? TC_GREEN : 0);
    }
    Part_Button(BACK_X, BAR_Y, BACK_W, "Back", true, TC_RED);
    if (sGods && sCard && sGod >= 0)
        GodsCard();
    else if (!sGods && sCard && sSel != WEB_NONE)
        DrawCard();
    Ui_SkyScroll(sCamX / 3, sCamY / 3);
    sDirty = false;
}

static void Clamp(void)
{
    if (sCamX < -WORLD_R) sCamX = -WORLD_R;
    if (sCamX > WORLD_R) sCamX = WORLD_R;
    if (sCamY < -WORLD_R) sCamY = -WORLD_R;
    if (sCamY > WORLD_R) sCamY = WORLD_R;
}

static void Focus(u16 n)                            // keep n on screen, away from the edges
{
    int x = ScrX(n), y = ScrY(n), z = kZoom[sZoom];
    if (x < 40) sCamX -= (s16)((40 - x) * 256 / z);
    if (x > 216) sCamX += (s16)((x - 216) * 256 / z);
    if (y < CAN_Y0 + 24) sCamY -= (s16)((CAN_Y0 + 24 - y) * 256 / z);
    if (y > CAN_Y1 - 22) sCamY += (s16)((y - (CAN_Y1 - 22)) * 256 / z);
    Clamp();
}

static void SwitchView(bool gods)
{
    sGods = gods && Favor_Revealed();
    sCard = false;
    UiSure_Clear();
    for (int s = 0; s < SLOTS; s++) {               // the icon sprites belong to the other view now
        SubGfx_TreeIconPx((u8)s, 0, 0, 0, 0, 2, ICON_SM, false);
        sSlotNode[s] = WEB_NONE;
    }
    sDirty = true;
}

static void GodsNav(u16 nav)
{
    if (sGod < 0 && (nav & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN | KEY_A))) {
        sGod = 0;
        sGt = 0;
    } else if (nav & KEY_LEFT)  sGod = (s8)((sGod + GOD_COUNT - 1) % GOD_COUNT);
    else if (nav & KEY_RIGHT)   sGod = (s8)((sGod + 1) % GOD_COUNT);
    else if (nav & KEY_UP)      sGt = (u8)(sGt ? sGt - 1 : 0);
    else if (nav & KEY_DOWN)    sGt = (u8)(sGt + 1 < GOD_TIERS ? sGt + 1 : sGt);
    else if (nav & KEY_A) {
        if (sCard)
            Favor_Learn((u8)sGod);
        sCard = true;
    }
    sDirty = true;
}

// the view on the most
// nodes a point can go into now, near enough for their icons; false = none, nothing moved
static bool ViewBuyable(void)
{
    int best = 0;
    for (u16 n = 0; n < WEB_NODE_COUNT; n++) {
        if (!(sV->st[n] & ST_LEARN))
            continue;
        int c = 0, x0 = gWebNodes[n].x, x1 = x0, y0 = gWebNodes[n].y, y1 = y0;
        for (u16 m = 0; m < WEB_NODE_COUNT; m++) {
            int x = gWebNodes[m].x, y = gWebNodes[m].y;
            if (!(sV->st[m] & ST_LEARN) || abs(x - gWebNodes[n].x) > 115 || abs(y - gWebNodes[n].y) > 45)
                continue;
            c += gWebNodes[m].kind == WEB_SKILL && !(sV->st[m] & ST_HUB) ? 3 : 1;   // (a skill before the subclasses' first nodes)
            x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
        }
        if (c > best) {
            best = c;
            sCamX = (s16)((x0 + x1) / 2);
            sCamY = (s16)((y0 + y1) / 2);
        }
    }
    if (!best)
        return false;
    sZoom = Z_ICONS;
    Clamp();
    return true;
}

static bool BuyableInView(void)                     // ... or there is nothing to buy
{
    bool any = false;
    for (u16 n = 0; n < WEB_NODE_COUNT; n++)
        if (sV->st[n] & ST_LEARN) {
            if (InView(n) && ScrX(n) >= 8 && ScrX(n) <= 248)
                return true;
            any = true;
        }
    return !any;
}

static void Open(void)
{
    Ui_ClearPanelRows(5, 24);
    sV = malloc(sizeof *sV);
    if (!sV) {                                      // no room for the page: any tap leaves
        Ui_Toast("Not enough memory", TC_RED);
        return;
    }
    Ui_SkyOn();
    Text_SetSkyLook();
    Text_SetPostRows(21, 24);
    for (int s = 0; s < SLOTS; s++)
        sSlotNode[s] = WEB_NONE;
    u16 st = Web_Start();
    if (sSel >= WEB_NODE_COUNT || (sSel != WEB_NONE && Hidden(sSel)))
        sSel = WEB_NONE;
    sCard = false;
    UiSure_Clear();
    sGods = sGods && Favor_Revealed();
    sPress = sDrag = false;
    sHold = HOLD_OFF;
    static u16 sCamFor = WEB_NONE - 1;              // whose start the view was opened from
    if (sCamFor == st) {                            // again: where you left it, the last node in sight
        if (sSel != WEB_NONE)
            Focus(sSel);
        Refresh();
        if (!BuyableInView()) {                     // points to spend, and nothing here takes them
            sSel = WEB_NONE;
            ViewBuyable();
        }
        Draw();
        return;
    }
    sCamFor = st;                                   // the first time (another class's hero, a class change)
    sSel = WEB_NONE;
    if (st != WEB_NONE) {                           // look out from your start toward your branches
        sCamX = (s16)(gWebNodes[st].x * 15 / 16);   // a little inward: the class's figure and its branches'
        sCamY = (s16)(gWebNodes[st].y * 15 / 16);   // first nodes are both on screen
    } else {                                        // the Beginner's grid at the heart, clear of the header row
        sCamX = 0;                                  // (beta B09: Pity drew over "Talent 0/0")
        sCamY = 0;
    }
    Refresh();
    ViewBuyable();
    Draw();
    if (gTest.on)
        Log("test: skills page open (%u bytes), heap free %lu KB, largest block %lu KB", (unsigned)sizeof *sV,
            (unsigned long)Log_HeapFreeKb(), (unsigned long)Log_HeapLargestKb());
}

static void Close(void)
{
    SubGfx_TreeIconsFree();
    Text_SetRowsDark(21, 24, false);
    Text_SetBubble(false);                          // (the ink palette back)
    Ui_SkyOff();
    free(sV);
    sV = NULL;
}

static s8 sClearArm = -1;   // (beta B54) the key whose clear was asked for once (the next tap clears it)

static void Bind(int k)
{
    u8 i = sSel != WEB_NONE ? Web_SkillIndex(sSel) : 0xFF;
    if (i == 0xFF) {                                // no skill selected: A resets to the basic attack, others clear,
        u8 none = k == 0 ? HOTKEY_BASIC : HOTKEY_EMPTY;   // on a second tap (one stray tap used to wipe a key)
        if (gPlayer.hotkey[k] == none)
            return;
        if (sClearArm != k) {
            sClearArm = (s8)k;
            Ui_Toast("Tap again to clear", TC_MUTED);
            return;
        }
        gPlayer.hotkey[k] = none;
        sClearArm = -1;
        Ui_Toast(k == 0 ? "Basic attack" : "Cleared", TC_MUTED);
        return;
    }
    sClearArm = -1;
    const SkillData *s = Skill_Def(i);
    if (s->kind == SK_PASSIVE) {
        Ui_Toast("Passive skills are always on", TC_MUTED);
        return;
    }
    if (!gPlayer.skillLv[i] && !Skill_Granted(i)) {   // (or granted by worn gear, another branch's)
        Ui_Toast("Learn it first", TC_RED);
        return;
    }
    if (gPlayer.hotkey[k] == i) {                   // tap again: unbind
        gPlayer.hotkey[k] = k == 0 ? HOTKEY_BASIC : HOTKEY_EMPTY;
        return;
    }
    for (int j = 0; j < HOTKEY_COUNT; j++)          // one button per skill
        if (gPlayer.hotkey[j] == i)
            gPlayer.hotkey[j] = j == 0 ? HOTKEY_BASIC : HOTKEY_EMPTY;
    gPlayer.hotkey[k] = i;
}

static void Act(void)
{
    if (sSel == WEB_NONE)
        return;
    if (gWebNodes[sSel].kind == WEB_START) {
        if (gWebNodes[sSel].cls == gPlayer.classId) {
            bool ask = Talent_RespecCost() && Talent_RespecCost() <= gPlayer.meso;
            if ((!ask || UiSure_Tap(SURE_RESET)) && Talent_Reset())     // (the first tap asks; the second pays)
                Talent_RespecCounted();             // (R6)
        }
    } else if (Borrowing(sSel)) {
        Borrow_Pick(gWebNodes[sSel].ref);
    } else {
        Web_Learn(sSel);
    }
    sDirty = true;
}

static void HoldStart(u8 how)
{
    sHold = gWebNodes[sSel].kind != WEB_START ? how : HOLD_OFF;
    sHoldT = 0;
}

static void HoldTick(const UiTouch *t)
{
    bool on = sCard && sSel != WEB_NONE && !sGods &&
              (sHold == HOLD_TOUCH ? t->held && Tree_InCardButton(CardX(), t->x, t->y) : (keysHeld() & KEY_A) != 0);
    if (!on || (sHoldT >= 20 && !Learnable(sSel)))
        sHold = HOLD_OFF;
    else if (++sHoldT >= 24) {                      // after a third of a second, 15 a second
        sHoldT = 20;
        Act();
    }
}

static bool sTapTight;      // the last NodeAt had a second node almost as close (zoomed out, beta B17)

static u16 NodeAt(int px, int py)
{
    u16 best = WEB_NONE;
    int bd = 13 * 13, b2 = 1 << 30;
    for (u16 n = 0; n < WEB_NODE_COUNT; n++) {
        if (Hidden(n))
            continue;
        int dx = ScrX(n) - px, dy = ScrY(n) - py, d = dx * dx + dy * dy;
        if (d < bd) {
            b2 = bd;
            bd = d;
            best = n;
        } else if (d < b2) {
            b2 = d;
        }
    }
    // two nodes within a few px of each other's distance from the tap: which one was meant is a guess
    sTapTight = best != WEB_NONE && b2 < 13 * 13 && b2 - bd < 40;
    return best;
}

// D-pad: the nearest node in that direction (within ~60 degrees of it)
static void Hop(int dx, int dy)
{
    int ox = sSel != WEB_NONE ? gWebNodes[sSel].x : sCamX, oy = sSel != WEB_NONE ? gWebNodes[sSel].y : sCamY;
    u16 best = WEB_NONE;
    int bs = 1 << 30;
    for (u16 n = 0; n < WEB_NODE_COUNT; n++) {
        if (n == sSel || Hidden(n))
            continue;
        int vx = gWebNodes[n].x - ox, vy = gWebNodes[n].y - oy;
        int along = vx * dx + vy * dy, side = abs(vx * dy - vy * dx);
        if (along <= 0 || side * 10 > along * 17)
            continue;
        int score = along + side * 2;
        if (score < bs) {
            bs = score;
            best = n;
        }
    }
    if (best != WEB_NONE) {
        sSel = best;
        Focus(best);
        sDirty = true;
    }
}

static void NavKeys(u16 nav)
{
    if (nav & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN))
        UiSure_Clear();
    if (nav & KEY_LEFT)       Hop(-1, 0);
    else if (nav & KEY_RIGHT) Hop(1, 0);
    else if (nav & KEY_UP)    Hop(0, -1);
    else if (nav & KEY_DOWN)  Hop(0, 1);
    else if (nav & KEY_A) {
        if (sSel == WEB_NONE)
            Hop(0, -1);
        else if (sCard) {
            Act();
            HoldStart(HOLD_KEY);
        } else
            sCard = true;
        sDirty = true;
    }
}

static void Update(const UiTouch *t)
{
    if (!sV) {
        if (t->down)
            Ui_Back();
        return;
    }
    if (t->down && Favor_Revealed() && Ui_In(t->x, t->y, GODS_PILL_X, GODS_PILL_Y - 2, GODS_PILL_W, 18) &&
        !(sCard && (sGods ? Tree_InCard(GodCardX(), t->x, t->y) : sSel != WEB_NONE && Tree_InCard(CardX(), t->x, t->y)))) {
        SwitchView(!sGods);
        Draw();
        return;
    }
    if (sGods) {
        if (gUiNav)
            GodsNav(gUiNav);
        if (t->down) {
            if (sCard && sGod >= 0 && Tree_InCardButton(GodCardX(), t->x, t->y)) {
                Favor_Learn((u8)sGod);
                sDirty = true;
            } else if (sCard && sGod >= 0 && Tree_InCard(GodCardX(), t->x, t->y)) {
                /* on the card */
            } else if (t->y >= BAR_Y - 2) {
                if (Ui_In(t->x, t->y, BACK_X, BAR_Y - 2, BACK_W, 20)) {
                    Ui_Back();
                    return;
                }
            } else {
                s8 g;
                u8 tt;
                if (GodsAt(t->x, t->y, &g, &tt)) {
                    sCard = !(sCard && sGod == g && sGt == tt);
                    sGod = g;
                    sGt = tt;
                } else {
                    sCard = false;
                }
                sDirty = true;
            }
        }
        if (sDirty)
            Draw();
        return;
    }
    if (UiSure_Lapsed())
        sDirty = true;
    if (sHold)
        HoldTick(t);
    if (gUiNav)
        NavKeys(gUiNav);
    bool onCard = sCard && sSel != WEB_NONE && Tree_InCard(CardX(), t->x, t->y);   // (its title zoomed the map)
    if (t->down && !onCard && Ui_In(t->x, t->y, ZOUT_X - 5, STRIP_Y0, Z_W + 9, 18)) {
        SetZoom(sZoom - 1);
        Draw();
        return;
    }
    if (t->down && !onCard && Ui_In(t->x, t->y, ZIN_X - 5, STRIP_Y0, Z_W + 9, 18)) {
        SetZoom(sZoom + 1);
        Draw();
        return;
    }
    if (t->down) {
        if (sCard && sSel != WEB_NONE) {
            int cx = CardX();
            if (Tree_InCardButton(cx, t->x, t->y)) {
                Act();
                HoldStart(HOLD_TOUCH);
                Draw();
                return;
            }
            if (InAuto(t->x, t->y)) {
                u8 a = AutoSkill();
                Skill_AutoToggle(a);
                Ui_Toast(Skill_AutoOn(a) ? "Auto-hunt uses it" : "Auto-hunt leaves it", Skill_AutoOn(a) ? TC_GREEN : TC_MUTED);
                Save_RequestSoon();
                Draw();
                return;
            }
            if (UiSure_Any())                       // a tap anywhere else: Reset asks again
                UiSure_Clear(), sDirty = true;
            if (Tree_InCard(cx, t->x, t->y)) {      // (beta B17) a tap on the card closes it
                sCard = false;
                Draw();
                return;
            }
        }
        if (t->y >= BAR_Y - 2) {                    // the bar
            if (Ui_In(t->x, t->y, BACK_X, BAR_Y - 2, BACK_W, 20)) {
                Ui_Back();
                return;
            }
            if (gPlayer.classId == CLASS_TINKERER && Ui_In(t->x, t->y, SHOP_X, BAR_Y - 2, SHOP_W, 20)) {
                Ui_PushPage(&gPageWorkshop);
                return;
            }
            if (gPlayer.classId == EVOLVE_CLASS && Ui_In(t->x, t->y, SHOP_X, BAR_Y - 2, SHOP_W, 20)) {
                Ui_PushPage(&gPageEvolve);
                return;
            }
            if (Ui_In(t->x, t->y, ROW_X, BAR_Y - 2, ROW_W, 20)) {
                sRow ^= 1;
                sDirty = true;
                return;
            }
            for (int j = 0; j < HOTKEY_ROW; j++)
                if (Ui_In(t->x, t->y, KEYS_X + j * KEY_W, BAR_Y - 2, KEY_W - 2, 20)) {
                    Bind(sRow * HOTKEY_ROW + j);
                    Save_RequestSoon();
                    sDirty = true;
                }
        } else if (t->y >= CAN_Y0) {                // the map: a press that may become a drag
            sPress = true;
            sDrag = false;
            sPressX = t->x;
            sPressY = t->y;
            sCam0X = sCamX;
            sCam0Y = sCamY;
        }
    } else if (t->held && sPress) {
        int dx = t->x - sPressX, dy = t->y - sPressY;
        if (!sDrag && abs(dx) + abs(dy) > DRAG_PX) {
            sDrag = true;
            sCard = false;                          // panning: the card would chase its node
        }
        if (sDrag) {
            s16 nx = (s16)(sCam0X - dx * 256 / kZoom[sZoom]), ny = (s16)(sCam0Y - dy * 256 / kZoom[sZoom]);
            if (nx != sCamX || ny != sCamY) {
                sCamX = nx;
                sCamY = ny;
                Clamp();
                sDirty = true;
            }
        }
    } else if (t->up && sPress) {
        sPress = false;
        if (!sDrag) {                               // a tap: the node under it, or close the card
            u16 n = NodeAt(sPressX, sPressY);
            if (n != WEB_NONE && sTapTight && sZoom + 1 < ZOOMS) {   // (beta B17) crowded: zoom in there
                sCamX = (s16)(sCamX + (sPressX - VIEW_CX) * 256 / kZoom[sZoom]);
                sCamY = (s16)(sCamY + (sPressY - VIEW_CY) * 256 / kZoom[sZoom]);
                Clamp();
                sSel = WEB_NONE;
                SetZoom(sZoom + 1);
            } else if (n != WEB_NONE) {
                sCard = !(sCard && sSel == n);
                sSel = n;
            } else {
                sCard = false;
                sSel = WEB_NONE;
            }
            sDirty = true;
        }
        sDrag = false;
    }
    static u8 sBarShown = 0xFF;                     // a preset picked on the header: the key bar follows
    if (sBarShown != gPlayer.hotbar) {
        sBarShown = gPlayer.hotbar;
        sDirty = true;
    }
    if (sDirty)
        Draw();
}

static bool Back(void)
{
    if (!sV)
        return false;
    if (sCard) {
        sCard = false;
        UiSure_Clear();
        Draw();
        return true;
    }
    if (sGods) {                                    // B in the Gods view: back to the web
        SwitchView(false);
        Draw();
        return true;
    }
    return false;
}

const UiPageDef gPageSkills = { Open, Update, Close, Back, false, true };
