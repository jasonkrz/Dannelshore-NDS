#include "demo.h"
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "inventory.h"
#include "log.h"
#include "player.h"
#include "skill.h"
#include "talent.h"
#include "gen/assets.h"

static bool sOn;
// the hero kept aside: ~10 KB (and the bag's ~6, Inv_Keep) for as long as the demonstration runs
static struct { Player hero; WebSave web[WEB_SAVE_MAX]; } *sKeep;

bool Demo_Active(void) { return sOn; }

// the class's best piece for a slot at this level (the highest level it may wear; class gear before anyone's)
static u16 BestFor(u8 slot)
{
    u16 best = ITEM_NONE;
    int bestScore = -1;
    for (int i = 0; i < ITEM_COUNT; i++) {
        const ItemData *it = &gItems[i];
        if (it->type != ITYPE_EQUIP || it->slot != slot || !Player_CanEquip((u16)i))
            continue;
        int score = it->reqLevel * 4 + (it->reqClassMask ? 2 : 0);
        if (score > bestScore) {
            bestScore = score;
            best = (u16)i;
        }
    }
    return best;
}

void Demo_Start(u8 classId, u16 level)
{
    if (classId >= CLASS_COUNT)
        return;
    if (!sOn) {                                     // (a demo after a demo: the hero kept is still the real one)
        sKeep = Asset_Alloc(sizeof *sKeep);
        if (!sKeep || !Inv_Keep()) {                // (no room: the hero stays who they are)
            Log("demo: no memory");
            free(sKeep);
            sKeep = NULL;
            return;
        }
        sKeep->hero = gPlayer;
        Talent_Capture(sKeep->web);
        sOn = true;
    }
    Player *p = &gPlayer;
    p->classId = classId;
    p->level = level;
    p->mobPath = 0;
    const ClassData *c = &gClasses[classId];
    for (int i = 0; i < 4; i++)
        p->baseStat[i] = 0;
    for (u8 i = 0; i < c->baseCount; i++)
        if (c->base[i].stat <= STAT_LUK)
            p->baseStat[c->base[i].stat - STAT_STR] = (u16)c->base[i].value;
    p->baseStat[c->apStat[0] - STAT_STR] += c->apSplit[0] * (level - 1);
    p->baseStat[c->apStat[1] - STAT_STR] += c->apSplit[1] * (level - 1);
    Skill_ResetForClass();                          // (talents too: a demo has no subclass)
    for (u8 i = 0; i < Skill_Count(); i++) {        // every skill of its tiers so far, at a fair level
        const SkillData *s = Skill_Def(i);
        if (s->spec != 0xFF || Skill_TierLevel(s->treeRow) > level)
            continue;
        p->skillLv[i] = s->maxLevel < 10 ? s->maxLevel : 10;
    }
    for (int row = 12; row >= 0; row--)             // the bar: its newest skills first
        for (u8 i = 0; i < Skill_Count(); i++)
            if (p->skillLv[i] && Skill_Def(i)->treeRow == row)
                Skill_AutoBind(i);
    memset(p->cosmetic, 0xFF, sizeof p->cosmetic);  // (ITEM_NONE: the class's gear shows, not the hero's outfit)
    memset(p->equipEnh, 0, sizeof p->equipEnh);
    for (int s = 0; s < SLOT_COUNT; s++)
        p->equip[s] = ITEM_NONE;
    Player_RecalcStats();
    for (int pass = 0; pass < 2; pass++)            // (a weapon's stats can open a better helm)
        for (u8 s = 0; s < SLOT_COUNT; s++)
            if (s != SLOT_BODY)
                p->equip[s] = BestFor(s);
    for (u8 i = 0; i < c->kitCount; i++)            // its ammunition and the like
        if (gItems[c->kit[i].item].type != ITYPE_EQUIP)
            Inv_Add(c->kit[i].item, 999);
    for (u8 i = 0; i < Skill_Count(); i++)
        for (int a = 0; a < 3; a++)
            if (Skill_Def(i)->ammo[a] != ITEM_NONE && Skill_Def(i)->ammo[a] < ITEM_COUNT)
                Inv_Add(Skill_Def(i)->ammo[a], 999);
    Player_RecalcStats();
    p->hp = Player_MaxHp();
    p->mp = Player_MaxMp();
    Player_ApplyClassLook();
    Player_RefreshLooks(0xFFFFFFFF);
}

void Demo_End(void)
{
    if (!sOn)
        return;
    sOn = false;
    Skill_ResetForClass();                          // (summons, statuses and combo of the demo gone)
    Body body = gPlayer.body;                       // (the hero stays where the demo left them)
    s8 facing = gPlayer.facing;
    gPlayer = sKeep->hero;
    gPlayer.body = body;
    gPlayer.facing = facing;
    Talent_Apply(sKeep->web);
    Inv_PutBack();
    free(sKeep);
    sKeep = NULL;
    Player_RecalcStats();
    Player_ApplyClassLook();
    Player_RefreshLooks(0xFFFFFFFF);
}
