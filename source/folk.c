// Townsfolk. Not monsters: nothing targets them,
// they don't fight, drop or count anywhere. Cities get 6, towns 3, in two looks per town (mobs.json family
// "townsfolk", ai "folk"; two looks = two of the monster palettes towns don't use). Each one strolls along a
// floor: walks a while, stops, turns, and stops to look at you when you pass close by. Drawn with the
// monster sprites towns never use (OAM_MOB_FIRST..; Mobs_Draw hides them first, Folk_Draw runs after).
#include "testmode.h"
#include "folk.h"
#include "scene.h"
#include "follower.h"
#include <stdlib.h>

#include "fixed.h"
#include "gfx.h"
#include "mob.h"
#include "drops.h"
#include "level.h"
#include "errand.h"
#include "event.h"
#include "market.h"
#include "quest.h"
#include "calendar.h"
#include "mount.h"
#include "npc.h"
#include "rep.h"
#include "text.h"
#include "ui_common.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "gen/tables.h"
#include "nav.h"
#include "player.h"
#include "textfile.h"
#include "festival.h"
#include "film.h"
#include "log.h"
#include "vision.h"
#include "companion.h"
#include "gen/assets.h"

#define FOLK_MAX    8
#define FOLK_LOOKS  3     // a city shows up to three looks, a town two
#define NEAR_X      45
#define NEAR_Y      18

typedef struct {
    bool on;
    bool wait;                  // back after a scene, their spot still in the picture: on once it isn't
    MobId species;
    s32 x, y;                   // feet, px
    s32 x0, x1;                 // its floor (px)
    s8 dir;
    u8 anim, step, tick;
    u16 idle;                   // frames until it changes its mind
    bool watching;              // stopped to look at the player
    u8 look;                    // skin / hair / clothes variant (Gfx_LookPal), 0 = the species' own
    s32 goal;                   // coming over to say hello: the spot to stop at (-1 = none)
} Folk;

static Folk F[FOLK_MAX];
// (Performance) a crowd: while a song is played (mg_perform.c keeps it topped up each frame), the first n
// townsfolk on the hero's floor walk over and stand watching, quietly; it fades on its own when the playing stops
u8 gFolkCrowd, gFolkCrowdT;
static u8 sCount;
static bool sOff;                               // unloaded for a scene
static u16 sCalm;                               // ... frames since it ended
#define CALM_BACK (60 * 4)                      // a talk or a second scene behind the first comes sooner than that
#define OAM_FOLK_BUBBLE (OAM_MOB_FIRST + 13)    // the "..." over whoever is talking (towns: a free monster sprite)
#define CHAT_COOLDOWN   (60 * 15)               // frames between two lines, anyone (was 7 s)
#define CHAT_SHOW       (60 * 4)                // the bubble stays this long
static u16 sChatCd, sBubble;
static s8 sTalker = -1;
static u16 sLastLine = 0xFFFF;

static struct { u8 kind; u16 key; s8 town; } sNews[2];     // [0] the newest
static u8 sNewsN;

void Folk_News(u8 kind, u16 key, int town)
{
    if (kind == NEWS_NONE) {
        sNewsN = 0;
        return;
    }
    if (sNewsN && sNews[0].kind == kind && sNews[0].town == (s8)town)
        sNewsN--;                                   // (two tiers at once, a class changed twice: the last one counts)
    else
        sNews[1] = sNews[0];
    sNews[0].kind = kind;
    sNews[0].key = key;
    sNews[0].town = (s8)town;
    if (sNewsN < 2)
        sNewsN++;
}

static bool GroupApplies(const ChatGroup *g, MobId species)
{
    u32 now = (u32)time(NULL);
    switch (g->kind) {
    case CHAT_LOOK:      return g->key == species;
    case CHAT_ANY:       return true;
    case CHAT_TOWN:      return gLevel.info && g->key == gLevel.info->zone;
    case CHAT_NIGHT:     return Cal_Night(now);
    case CHAT_FULL_MOON: return Cal_Night(now) && Cal_MoonPhase(now) == MOON_FULL;
    case CHAT_NEW_MOON:  return Cal_Night(now) && Cal_MoonPhase(now) == MOON_NEW;
    case CHAT_REP:       return Rep_Here() >= 0 && Rep_Tier(Rep_Here()) >= g->key;
    case CHAT_MOUNT:     return Mount_Riding();
    case CHAT_FLAG:      return Quest_Flag(g->key);
    case CHAT_QUEST:     return g->key < QUEST_COUNT && gQuest.state[g->key] == QS_DONE;
    case CHAT_CLASS:     return g->key == gPlayer.classId;
    default:             return false;            // lore: rumors only
    }
}

// ------------------------------------------------------------------ rumors (rare, useful chatter)

// townsfolk talk naming a boss ("A Leviathan haunts the pier, they say.") makes it a Journal entry
static void HeardOf(const char *said)
{
    for (u32 l = 0; l < LEVEL_COUNT; l++)
        for (int k = 0; k < BOSS_MAX; k++) {
            MobId s = gLevels[l].bosses[k].species;
            if (s != MOB_NONE && !Bestiary_Secret(s) && !Bestiary_Known(s) && strstr(said, gMobNames[s]))
                Bestiary_MarkKnown(s);
        }
}

static bool RumorBoss(char *out, int n)
{
    const LevelInfo *here = gLevel.info;
    u16 pool[128], np = 0, near = 0;
    for (int pass = 0; pass < 2 && !np; pass++)       // this region first, then anywhere
        for (u32 l = 0; l < LEVEL_COUNT && np < 128; l++) {
            const LevelInfo *li = &gLevels[l];           // arenas and field bosses; not dungeon floors
            if (li->dungeon == 0xFF && li->bosses[0].species != MOB_NONE && li->bosses[0].spawn != BOSS_QUEST &&
                (pass || li->regionId == here->regionId))   // (not a story boss: it's the plot's)
                pool[np++] = (u16)l;
            near = (u16)np;
        }
    (void)near;
    if (!np)
        return false;
    const LevelInfo *li = &gLevels[pool[Rng_Range(np)]];
    const BossDef *d = &li->bosses[Rng_Range(li->bosses[1].species != MOB_NONE ? 2 : 1)];
    if (Bestiary_Secret(d->species))
        return false;
    const char *b = gMobNames[d->species], *z = li->name;
    Bestiary_MarkKnown(d->species);                   // heard of: a Journal entry
    int k;
    switch (d->spawn) {
    case BOSS_USE:       k = snprintf(out, n, "They say using %s in %s wakes the %s.", gItems[d->item].name, z, b); break;
    case BOSS_TRASH:     k = snprintf(out, n, "Throw away %s in %s, if you dare. The %s answers.", gItems[d->item].name, z, b); break;
    case BOSS_NIGHT:     k = snprintf(out, n, "The %s stalks %s after dark.", b, z); break;
    case BOSS_FULL_MOON: k = snprintf(out, n, "The %s only shows in %s under a full moon.", b, z); break;
    case BOSS_NEW_MOON:  k = snprintf(out, n, "On moonless nights the %s haunts %s.", b, z); break;
    case BOSS_KILLS:     k = snprintf(out, n, "Thin out %s and the %s comes to see why.", z, b); break;
    default:             k = snprintf(out, n, "The %s lairs in %s. It always comes back.", b, z); break;
    }
    if (k > 0 && k < n - 8) {                           // what it takes, if anything
        if (d->reqQuest != QUEST_NONE && d->reqQuest < QUEST_COUNT)
            snprintf(out + k, n - k, " Not before %s, though.", gQuests[d->reqQuest].name);
        else if (d->reqLife != 0xFF && d->reqLife < LIFE_COUNT)
            snprintf(out + k, n - k, " Needs %s Lv %u, I hear.", gLifeSkills[d->reqLife].name, d->reqLifeLv);
        else if (d->reqKills)
            snprintf(out + k, n - k, " Only veterans of %lu fights.", (unsigned long)d->reqKills);
    }
    return true;
}

static bool RumorMarket(char *out, int n)
{
    MarketOffer o[MARKET_OFFERS];
    Market_Offers(o);
    int best = -1, score = 0;
    for (int i = 0; i < MARKET_OFFERS; i++) {
        if (o[i].bought || o[i].item >= ITEM_COUNT)
            continue;
        int s = gItems[o[i].item].rarity * 2 + o[i].enh.ok * 3;
        if (s > score) { score = s; best = i; }
    }
    if (best < 0 || score < 4)                          // only rare stuff or real upgrades
        return false;
    if (o[best].enh.ok)
        snprintf(out, n, "Saw a %s +%u on the Free Market! Pricey.", gItems[o[best].item].name, o[best].enh.ok);
    else
        snprintf(out, n, "Someone's selling a %s on the Free Market. Rare!", gItems[o[best].item].name);
    return true;
}

static bool RumorEvent(char *out, int n)
{
    int soon = -1;
    u32 soonT = 86400;
    for (int e = 0; e < EVENT_COUNT; e++) {
        if (Event_Active(e)) {
            snprintf(out, n, "%s is on right now.", gEvents[e].name);
            return true;
        }
        u32 t = Event_SecsToChange(e);
        if (t && t < soonT) { soonT = t; soon = e; }
    }
    if (soon < 0)
        return false;
    if (soonT >= 3600)
        snprintf(out, n, "%s starts in about %lu hours.", gEvents[soon].name, (unsigned long)(soonT / 3600));
    else
        snprintf(out, n, "%s starts within the hour!", gEvents[soon].name);
    return true;
}

static bool RumorLore(char *out, int n)
{
    for (int k = 0; k < CHAT_GROUP_COUNT; k++)
        if (gChatGroups[k].kind == CHAT_LORE && gChatGroups[k].count) {
            Text_Copy(CHAT_LINE(gChatGroups[k].first + Rng_Range(gChatGroups[k].count)), out, n);
            return true;
        }
    return false;
}

// something worth knowing instead of small talk: true = out holds it (gold = an errand you can take)
static bool Rumor(int i, char *out, int n, bool *offer)
{
    *offer = false;
    for (int tries = 0; tries < 4; tries++) {
        switch (Rng_Range(5)) {
        case 0:
            if (Errand_Offer((u8)F[i].species, Rep_Here(), out, n)) { *offer = true; return true; }
            break;
        case 1: if (RumorBoss(out, n)) return true; break;
        case 2: if (RumorMarket(out, n)) return true; break;
        case 3: if (RumorEvent(out, n)) return true; break;
        default: if (RumorLore(out, n)) return true; break;
        }
    }
    return false;
}

// the line about what is new about you, told now and then forgotten; 0xFFFF = nothing new here
static u16 NewsLine(void)
{
    for (int k = 0; k < sNewsN; k++) {
        if (sNews[k].town >= 0 && sNews[k].town != Rep_Here())
            continue;                               // (that town's own news)
        u8 kind = sNews[k].kind;
        u16 key = sNews[k].key;
        if (!k)
            sNews[0] = sNews[1];
        sNewsN--;
        for (int g = 0; g < CHAT_GROUP_COUNT; g++)
            if (gChatGroups[g].kind == kind && gChatGroups[g].key == key && gChatGroups[g].count && GroupApplies(&gChatGroups[g], MOB_NONE))
                return gChatGroups[g].first + (u16)Rng_Range(gChatGroups[g].count);
        k--;                                        // (it no longer holds: the other one)
    }
    return 0xFFFF;
}

// one line from every group that applies, {town} / {mount} filled in
static void Chatter(int i)
{
    char rum[88];
    bool offer;
    u16 news = NewsLine();
    if (news == 0xFFFF && Rng_Range(100) < 20 && Rumor(i, rum, sizeof rum, &offer)) {   // now and then: something useful
        char out[112];
        snprintf(out, sizeof out, "%s: \"%s\"", gMobNames[F[i].species], rum);
        if (offer)
            Ui_ToastTap(out, TC_GOLD, 60 * 6, Errand_AcceptPending);
        else
            Ui_ToastFor(out, TC_BLUE, CHAT_SHOW + 60);
        sTalker = (s8)i;
        sBubble = offer ? 60 * 6 : CHAT_SHOW;
        sChatCd = CHAT_COOLDOWN;
        return;
    }
    // gossip about your deeds (flag / quest groups) is a few lines among many: 2 times in 5 the town talks about
    // nothing else, when it has something to say ("lived-in")
    bool deeds = Rng_Range(5) < 2;
    u16 pool = news != 0xFFFF;
    for (int pass = 0; pass < 2 && !pool; pass++) {
        if (pass)
            deeds = false;                          // nothing to gossip about yet: the usual talk
        for (int k = 0; k < CHAT_GROUP_COUNT; k++)
            if (GroupApplies(&gChatGroups[k], F[i].species) &&
                    (!deeds || gChatGroups[k].kind == CHAT_FLAG || gChatGroups[k].kind == CHAT_QUEST))
                pool += gChatGroups[k].count;
    }
    if (!pool)
        return;
    u16 pick = (u16)Rng_Range(pool), line = news;
    for (int tries = 0; news == 0xFFFF && tries < 2; tries++) {
        u16 n = pick;
        for (int k = 0; k < CHAT_GROUP_COUNT; k++) {
            const ChatGroup *g = &gChatGroups[k];
            if (!GroupApplies(g, F[i].species) || (deeds && g->kind != CHAT_FLAG && g->kind != CHAT_QUEST))
                continue;
            if (n < g->count) { line = g->first + n; break; }
            n -= g->count;
        }
        if (line != sLastLine || pool == 1)
            break;
        pick = (u16)((pick + 1) % pool);                // not the same line twice running
    }
    sLastLine = line;
    char out[112], *o = out;                     // (the toast holds 111)
    const char *town = gLevel.info ? gLevel.info->name : "town";
    const char *mount = Mount_Active() >= 0 ? gMounts[Mount_Active()].name : "mount";
    o += snprintf(out, sizeof out, "%s: \"", gMobNames[F[i].species]);
    char said[80];
    Text_Copy(CHAT_LINE(line), said, sizeof said);
    if (gTest.on)
        Log("test: %s: %s", news == 0xFFFF ? "chat" : "news", said);
    for (const char *s = said; *s && o < out + sizeof out - 2; s++) {
        const char *rep = !strncmp(s, "{town}", 6) ? town : !strncmp(s, "{mount}", 7) ? mount : NULL;
        if (rep) {
            o += snprintf(o, (size_t)(out + sizeof out - 2 - o), "%s", rep);
            if (o > out + sizeof out - 2)
                o = out + sizeof out - 2;               // a long name was cut: stay inside the buffer
            s += rep == town ? 5 : 6;
        } else {
            *o++ = *s;
        }
    }
    *o++ = '"';
    *o = 0;
    HeardOf(out);
    Ui_ToastFor(out, TC_WHITE, CHAT_SHOW);
    sTalker = (s8)i;
    sBubble = CHAT_SHOW;
    sChatCd = CHAT_COOLDOWN;
}

// standing on a placed NPC hides them and their quest "!" (a passer-by parked on
// Quartermaster Brann, the first quest of the game): folk don't stop or stare there, they stroll on
// (beta B14) nor in front of a portal: its name label sat on their heads ("Outside The Castle")
#define PORTAL_KEEP_DX 38
static bool BadSpot(s32 fx, s32 fy)
{
    for (int i = 0; i < Npc_Count(); i++) {
        s32 x, y;
        Npc_Pos(i, &x, &y);
        if (abs_s32(x - fx) < 26 && abs_s32(y - fy) < 24)
            return true;
    }
    for (u32 i = 0; gLevel.info && i < gLevel.info->portalCount; i++) {
        const Portal *p = &gPortals[gLevel.info->portalFirst + i];
        if (abs_s32(p->x - fx) < PORTAL_KEEP_DX && abs_s32(p->y - fy) < 24)
            return true;
    }
    return false;
}

static bool InPicture(const Folk *f)
{
    s32 sx, sy;
    return Gfx_ToScreen(f->x - 20, f->y - 48, 40, 48, &sx, &sy);
}

bool Folk_Seen(void)
{
    for (int i = 0; i < sCount; i++)
        if (F[i].on && InPicture(&F[i]))
            return true;
    return false;
}

static bool Shared(MobId s)                          // someone else wears this art too
{
    int a = Companion_Active(), m = Mount_Active();
    return Follower_Species() == s || Festival_Costume() == s || (a >= 0 && gCompanions[a].mob == s) ||
           (m >= 0 && gMounts[m].species == s);
}

// scene, talk, scene; a vision; a film: one story, and nobody comes back in between
static bool StoryOn(void) { return Scene_Active() || Vision_Active() || Film_Pending(); }

void Folk_Leave(void)
{
    sCalm = 0;
    if (!sCount)
        return;
    u32 was = Log_HeapFreeKb();
    int pals = Pal_FreeCount();
    for (int i = 0; i < sCount; i++) {
        F[i].on = F[i].wait = false;
        Gfx_Hide(OAM_MOB_FIRST + i);
        Gfx_DropCell(OAM_MOB_FIRST + i);
    }
    for (int i = 0; i < sCount; i++)
        if (!Shared(F[i].species))
            Gfx_DropMob(F[i].species);
    Gfx_DropLooks();
    Gfx_Hide(OAM_FOLK_BUBBLE);
    sTalker = -1;
    sBubble = 0;
    sCount = 0;
    sOff = true;
    Log("folk: off for a scene, heap %lu -> %lu KB, palettes %d -> %d", (unsigned long)was,
        (unsigned long)Log_HeapFreeKb(), pals, Pal_FreeCount());
}

static bool OnNpc(const Folk *f) { return BadSpot(f->x, f->y); }

// (beta B7: at Exalted a lad came over and stood inside the hero, and no greeting showed) a lad who comes
// over to say hello walks to a spot a body-width from the hero, on its own side if it can (else the other), inside
// its own stretch, not on an NPC's or a portal's spot nor on another lad; it stops there and says its line
#define GREET_DX 26
static bool GreetSpot(int i, s32 px, s32 *out)
{
    const Folk *f = &F[i];
    s32 side = f->x >= px ? 1 : -1;
    for (int k = 0; k < 6; k++) {
        s32 sd = (k & 1) ? -side : side;
        s32 x = px + sd * (GREET_DX + (k >> 1) * 12);
        if (x < f->x0 || x > f->x1 || BadSpot(x, f->y))
            continue;
        bool taken = false;
        for (int j = 0; j < sCount && !taken; j++)
            if (j != i && F[j].on)
                taken = abs_s32((F[j].goal >= 0 ? F[j].goal : F[j].x) - x) < 18;
        if (!taken) {
            *out = x;
            return true;
        }
    }
    return false;
}

static void SetAnim(Folk *f, u8 a)
{
    if (f->anim == a)
        return;
    f->anim = a;
    f->step = f->tick = 0;
}

static void Place(bool unseen);
void Folk_OnMapChange(void)
{
    sOff = StoryOn();                                // a story goes on across the change: they wait for its end
    sCalm = 0;
    Place(false);
}

static void Place(bool unseen)
{
    for (int i = 0; i < FOLK_MAX; i++) {
        F[i].on = false;
        Gfx_Hide(OAM_MOB_FIRST + i);
    }
    sCount = 0;
    sTalker = -1;
    sBubble = 0;
    Gfx_Hide(OAM_FOLK_BUBBLE);
    const LevelInfo *li = gLevel.info;
    if (!li || !li->town || li->noFolk || FOLK_SPECIES_COUNT == 0 || gMobCount || sOff)
        return;
    // this town's looks, each needs a free monster palette.
    // a running festival dresses every town in its own looks (content/folk.json festivals); else the town's
    // own (folk.json towns); else two from the everyday pool, stable per town
    MobId looks[FOLK_LOOKS];
    u8 nl = 0;
    int cap = li->type == ZONE_CITY ? 3 : 2;
    // (Emberfoot stopped following "in main peridot square") the strollers are scenery: in a city
    // during a festival their looks took the last sprite palettes, and the hero's own companion pet (it comes out a
    // moment after the map, companion.c LOAD_WAIT) then found none. Leave it one. (A quest follower's species is
    // already loaded by now: Follower_OnMapChange runs first.)
    int ca = Companion_Active();
    u8 spare = ca >= 0 && !Gfx_Mob(gCompanions[ca].mob) ? 1 : 0;
    const MobId *set = NULL;
    int fi = Festival_Current();
    if (fi >= 0 && fi < FOLK_FEST_COUNT && gFolkFest[fi][0] != MOB_NONE)
        set = gFolkFest[fi];
    for (int t = 0; !set && t < FOLK_TOWN_COUNT; t++)
        if (gFolkTowns[t].zone == li->zone)
            set = gFolkTowns[t].look;
    if (set) {
        for (int k = 0; k < 3 && nl < cap; k++)
            if (set[k] != MOB_NONE && (Gfx_Mob(set[k]) || Pal_FreeCount() > spare) && Gfx_AddMob(set[k]))
                looks[nl++] = set[k];
    } else
        for (int k = 0; k < 2; k++) {
            MobId sp = gFolkSpecies[(li->zone * 7 + k * 3) % FOLK_SPECIES_COUNT];
            if (nl && looks[0] == sp)
                sp = gFolkSpecies[(li->zone * 7 + k * 3 + 1) % FOLK_SPECIES_COUNT];
            if ((Gfx_Mob(sp) || Pal_FreeCount() > spare) && Gfx_AddMob(sp))
                looks[nl++] = sp;
        }
    if (!nl)
        return;
    // floors wide enough to stroll on (5+ tiles)
    u8 segs[NAV_MAX_SEGS], ns = 0;
    for (int s = 0; s < gNav.segCount && ns < NAV_MAX_SEGS; s++)
        if (gNav.seg[s].x1 - gNav.seg[s].x0 >= 5)
            segs[ns++] = (u8)s;
    if (!ns)
        return;
    // fewer of
    // them, each on its own stretch.
    // a stretch on a floor of its own, the widest floors first (a multi-level street: one per level),
    // only then lanes of one floor; a lane under 120 px gets no one
    int want = li->type == ZONE_CITY ? 4 : 2;
    for (int a = 0; a < ns; a++)                        // widest first
        for (int b = a + 1; b < ns; b++)
            if (gNav.seg[segs[b]].x1 - gNav.seg[segs[b]].x0 > gNav.seg[segs[a]].x1 - gNav.seg[segs[a]].x0) {
                u8 t = segs[a]; segs[a] = segs[b]; segs[b] = t;
            }
    int nfl = 0;                                        // floors of 15+ tiles (120 px): one stroller each
    while (nfl < ns && nfl < want && gNav.seg[segs[nfl]].x1 - gNav.seg[segs[nfl]].x0 >= 15)
        nfl++;
    if (!nfl)
        nfl = 1;
    s32 lx0s[FOLK_MAX], lx1s[FOLK_MAX], rows[FOLK_MAX];
    int nlane = 0;
    for (int k = 0; k < nfl; k++) {
        const NavSeg *s = &gNav.seg[segs[k]];
        s32 a0 = s->x0 * 8 + 6, a1 = s->x1 * 8 + 2;
        int per = k == 0 ? 1 + (want - nfl) : 1;        // the widest floor takes the rest
        while (per > 1 && (a1 - a0) / per < 120)
            per--;
        for (int q = 0; q < per && nlane < FOLK_MAX; q++) {
            lx0s[nlane] = a0 + (a1 - a0) * q / per;
            lx1s[nlane] = a0 + (a1 - a0) * (q + 1) / per;
            rows[nlane++] = s->row * 8;
        }
    }
    want = nlane < want ? nlane : want;
    u32 rng = li->zone * 2654435761u;
    for (int i = 0; i < want && i < FOLK_MAX; i++) {
        rng = rng * 1103515245u + 12345u;
        Folk *f = &F[i];
        f->on = true;
        f->species = looks[i % nl];
        f->x0 = lx0s[i] + 12;                           // its own stretch, a gap to the next one's
        f->x1 = lx1s[i] - 12;
        if (f->x1 <= f->x0)
            f->x1 = f->x0 + 1;
        f->x = f->x0 + (s32)((rng >> 16) % (u32)(f->x1 - f->x0 + 1));
        f->y = rows[i];
        f->dir = (rng >> 4) & 1 ? 1 : -1;
        f->anim = 0xFF;
        SetAnim(f, ANIM_STAND);
        f->idle = 30 + (rng >> 20) % 120;
        f->watching = false;
        f->goal = -1;
        f->look = (u8)((rng >> 24) % 5);               // a different face in the crowd
        f->wait = unseen && InPicture(f);
        f->on = !f->wait;
        sCount = (u8)(i + 1);
        if (gTest.on)
            Log("test: stroller %s, x %d to %d, y %d", gMobNames[f->species], (int)f->x0, (int)f->x1, (int)f->y);
    }
}

void Folk_Update(void)
{
    Errand_Tick();
    if (sOff) {                                      // the story is over: they are about again, unseen
        sCalm = StoryOn() || Npc_Talking() || Ui_IsPushed() || gMobCount ? 0 : sCalm + 1;
        if (sCalm < CALM_BACK)
            return;
        sOff = false;
        Place(true);                                 // (no room for them now: at the next map)
        Log("folk: %d back, heap %lu KB", sCount, (unsigned long)Log_HeapFreeKb());
    }
    if (sChatCd)
        sChatCd--;
    if (sBubble && !--sBubble)
        sTalker = -1;
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    int town = Rep_Here();
    u8 tier = town >= 0 ? Rep_Tier(town) : REP_STRANGER;
    if (gFolkCrowdT)
        gFolkCrowdT--;
    int crowd = gFolkCrowdT ? gFolkCrowd : 0, gathered = 0;
    for (int i = 0; i < sCount; i++) {
        Folk *f = &F[i];
        if (f->wait && !InPicture(f))
            f->wait = false, f->on = true;
        if (!f->on)
            continue;
        if (gathered < crowd && abs_s32(py - f->y) < NEAR_Y && abs_s32(px - f->x) < 140) {
            gathered++;                                   // in the crowd: over to the hero, then watch
            if (f->watching)
                f->idle = 90;                             // (held while the song goes on)
            else if (f->goal < 0) {
                s32 g;
                if (GreetSpot(i, px, &g))
                    f->goal = g;
            }
        }
        bool near = abs_s32(px - f->x) < NEAR_X && abs_s32(py - f->y) < NEAR_Y;
        bool inside = abs_s32(px - f->x) < GREET_DX - 6 && abs_s32(py - f->y) < NEAR_Y;   // in the hero's body
        if (f->goal >= 0) {                               // on the way over to say hello
            s32 g;
            if (abs_s32(px - f->x) > 150 || abs_s32(py - f->y) >= NEAR_Y || !GreetSpot(i, px, &g)) {
                f->goal = -1;                             // gone, or nowhere to stand: never mind
                SetAnim(f, ANIM_STAND);
                f->idle = 40 + Rng_Range(60);
            } else if (abs_s32(g - f->x) <= 1) {          // there: face the hero and say hello
                f->goal = -1;
                f->watching = true;
                f->idle = 150 + Rng_Range(90);
                SetAnim(f, ANIM_STAND);
                if (!sChatCd && !Npc_Talking() && !gFolkCrowdT)   // (a crowd listens)
                    Chatter(i);
            } else {                                      // (the hero may move: the spot follows)
                f->goal = g;
                f->dir = g > f->x ? 1 : -1;
                SetAnim(f, ANIM_MOVE);
                f->idle = 0;
            }
        } else if (near && !f->watching && f->anim != ANIM_MOVE) {
            // a stranger they step round and leave be; the better they know you, the more often they
            // stop to greet you, and from Revered on they come over to you now and then (within their own stretch)
            static const u8 kGreet[REP_TIER_COUNT] = { 0, 20, 40, 60, 75 };   // % a pass: they stop and talk
            s32 g;
            if (Rng_Range(100) < kGreet[tier] && GreetSpot(i, px, &g)) {
                f->goal = g;                              // (the next frame walks there, or greets if already there)
            } else {                                      // out of your way
                f->dir = px >= f->x ? -1 : 1;
                SetAnim(f, ANIM_MOVE);
                f->idle = 70;
            }
        }
        if (f->goal >= 0) {
            // walking over: no idle timer
        } else if (f->watching) {
            f->dir = px >= f->x ? 1 : -1;
            if (!near || !--f->idle) {
                f->watching = false;
                f->idle = 40 + Rng_Range(60);
            } else if (inside) {                          // the hero walked into them: a step back, then hello again
                f->watching = false;
                s32 g;
                if (GreetSpot(i, px, &g))
                    f->goal = g;
            }
        } else if (f->idle) {
            f->idle--;
        } else if (f->anim == ANIM_MOVE) {                  // done walking: stand a while
            if (OnNpc(f) || inside) {
                f->idle = 16;                                 // ...but not on someone's spot (or the hero): a few steps more
            } else {
                SetAnim(f, ANIM_STAND);
                f->idle = 60 + Rng_Range(180);
            }
        } else if (OnNpc(f)) {                                // placed (or left) standing on an NPC: move off
            SetAnim(f, ANIM_MOVE);
            f->idle = 30;
        } else {                                              // off again, often the other way
            if (Rng_Range(3))
                f->dir = -f->dir;
            s32 g;
            if (tier >= REP_REVERED && abs_s32(px - f->x) < 150 && abs_s32(py - f->y) < NEAR_Y && Rng_Range(100) < 35 &&
                    GreetSpot(i, px, &g))
                f->goal = g;                                // someone who knows you: over to say hello
            SetAnim(f, ANIM_MOVE);
            f->idle = 50 + Rng_Range(150);
        }
        if (f->anim == ANIM_MOVE && (f->tick & 1) == 0) {
            f->x += f->dir;
            if (f->goal >= 0 && ((f->dir > 0 && f->x > f->goal) || (f->dir < 0 && f->x < f->goal)))
                f->x = f->goal;                             // (arrives next frame)
            if (f->x <= f->x0 || f->x >= f->x1) {
                f->x = clamp_s32(f->x, f->x0, f->x1);
                f->dir = -f->dir;
            }
        }
        const MobGfx *g = Gfx_Mob(f->species);
        if (!g)
            continue;
        const AnimRange *r = &g->hdr.anims[f->anim];
        if (!r->count)
            continue;
        if (++f->tick >= g->delay[r->first + f->step]) {
            f->tick = 0;
            if (++f->step >= r->count)
                f->step = 0;
        }
    }
}

bool Folk_GiveRoom(void)
{
    for (int i = sCount - 1; i >= 0; i--) {
        MobId s = F[i].species;
        if ((!F[i].on && !F[i].wait) || Shared(s))
            continue;
        for (int j = 0; j < sCount; j++)
            if (F[j].species == s) {
                F[j].on = F[j].wait = false;
                Gfx_Hide(OAM_MOB_FIRST + j);
                if (sTalker == j)
                    sTalker = -1;
            }
        Gfx_DropMob(s);
        return true;
    }
    return false;
}

void Folk_Draw(void)
{
    // The bubble and the folk borrow monster sprite slots (OAM_MOB_FIRST..): only touch them where there
    // are townsfolk. Fields have no folk, and since the spawn increase monster #13 lives in
    // the bubble's slot: hiding it every frame made that monster invisible.
    if (!sCount)
        return;
    bool bub = sTalker >= 0 && sTalker < sCount && F[sTalker].on && Gfx_Mob(F[sTalker].species);
    if (bub) {                                      // the talk bubble, bobbing over their head
        const Folk *f = &F[sTalker];
        const MobGfx *g = Gfx_Mob(f->species);
        s32 bx, by;
        bub = Gfx_ToScreen(f->x - 8, f->y - g->hdr.originY + 2 - 14 - ((sBubble >> 3) & 1), 16, 16, &bx, &by);
        oamSet(&oamMain, OAM_FOLK_BUBBLE, bx, by, 0, SPRITE_PAL_UI, SpriteSize_16x16, SpriteColorFormat_16Color,
               Npc_CueGfx(), -1, false, !bub, false, false, false);
    } else {
        Gfx_Hide(OAM_FOLK_BUBBLE);
    }
    for (int i = 0; i < sCount; i++) {
        const Folk *f = &F[i];
        const MobGfx *g = f->on ? Gfx_Mob(f->species) : NULL;
        int id = OAM_MOB_FIRST + i;
        if (!g || !g->hdr.anims[f->anim].count) {
            Gfx_Hide(id);
            continue;
        }
        u8 frame = g->seq[g->hdr.anims[f->anim].first + f->step];
        bool flip = f->dir > 0;                         // source art faces left
        s32 ox = flip ? g->hdr.w - g->hdr.originX : g->hdr.originX;
        s32 sx, sy;
        bool vis = Gfx_ToScreen(f->x - ox, f->y - g->hdr.originY, g->hdr.w, g->hdr.h, &sx, &sy);
        oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_WORLD, Gfx_LookPal(f->species, f->look), g->size,
               SpriteColorFormat_16Color, Gfx_MobFrameIf(id, f->species, frame, vis), -1, false, !vis, flip, false, false);
    }
}
