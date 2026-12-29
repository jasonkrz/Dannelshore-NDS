#include "guide.h"
#include <string.h>
#include "minigame.h"
#include "save.h"
#include "petcare.h"
#include "text.h"
#include "ui_slots.h"

extern const UiPageDef gPageMail, gPageStorage;

// Tips: one per page (it pops up over the page the first time it opens), plus Journal-only ones (page NULL:
// always listed in the Guide tab). Keep each to ~8 lines of the 208 px pop-up.
const GuideTip gGuideTips[] = {
    // (instructions "clearer and concise without ai slop prose", then: write them the way a
    // person would, "Pull up fresh plants, but slowly!") Order = the saved seen bits. Titles are matched by
    // scene.c. Each pops up over its page (Guide_Tick).
    { NULL, "Menu mode",
      "SELECT turns auto-hunt on and off. While it's running, the D-pad moves through menus, " GLY_A " opens things "
      "and " GLY_B " goes back. " GLY_X ", " GLY_Y ", " GLY_R " and " GLY_L " still use your skills." },
    { &gPageBag, "Bag",
      "Tap an item to see its card. Drag items between slots to move them, or into the trash to throw them "
      "away. In town you can drag them onto the merchant to sell them. Tap the $ on a card to mark an item for "
      "selling, and shops will put it first. A check on gear means you can wear it." },
    { &gPageEquip, "Equipment",
      "Tap anything you're wearing to look at it or take it off. Tap an empty slot to pick gear from your bag. "
      "Cosmetic items change your look without taking up a slot." },
    { &gPageSkills, "Skills",
      "Drag the web or use the D-pad to look around. Green nodes are ready to learn. Skills cost SP and "
      "talents cost talent points. Bind your active skills to " GLY_A ", " GLY_Y " and " GLY_X " below, and hold " GLY_R " to use the second "
      "row. Switch between your bars with 1, 2 and 3 at the top right. Spend favor on blessings under Gods." },
    { &gPageLife, "Life skills",
      "A gold edge means you can use that profession right where you're standing. A green dot means there's a "
      "spot for it somewhere on this map. Cooking, alchemy, smithing, tailoring and crafting work at town "
      "stations or anywhere with a travel kit." },
    { &gPageJournal, "Journal",
      "Your bestiary, the story so far, factions, feats, your collection log and this guide all live here. Every tip you've seen is "
      "kept here too, along with every class." },
    { &gPageQuests, "Quests",
      "All your quests and errands are here, along with the daily stamp card, events and dungeons. Tap a quest "
      "to see its steps." },
    { &gPageMarket, "Free Market",
      "Buy from other adventurers or put your own items up for sale. Prices shift throughout the day. Keep "
      "walking past their stalls to find the Grist stalls, with modern clothes, wings, crowns, unique mounts "
      "and seasonal goods." },
    { &gPageWorld, "World map",
      "Tap a place to see what lives there. You can also draw notes and stamps on the map with the stylus." },
    { &gPageEnhance, "Scrolls",
      "Pick the gear you want to scroll. Every scroll uses up an upgrade slot, even if it fails. Some scrolls "
      "can destroy the item, but you'll always be asked first." },
    { &gPageArmory, "Armorer",
      "The Armorer sells gear around your level, mostly for your class. The stock changes every 4 hours and "
      "every town has its own. Tap a piece to look it over, then Buy. They can also reforge a line on your gear." },
    { &gPageShop, "Shops",
      "Every shopkeeper sells their own trade, so talk to one to browse. Tap an item to buy it, or switch to "
      "Sell. The merchant in your Bag opens the town's general store." },
    { &gPageQuests, "Classes",
      "Every hero starts out as a Beginner. Once you reach level 10, a trainer at the Academy can teach you a "
      "class, and that choice is for good. Your class's starter kit goes straight to your Bag. After that, "
      "class gear comes from monsters and Armorers." },
    { NULL, "Hunting on your own",
      "Auto-hunt drinks HP and MP potions for you. Monsters you defeat yourself drop rarer loot (x1.5). If you "
      "don't touch the DS for 5 minutes, the chip turns grey and says AFK, and auto-hunt finds half as many "
      "items until you press a button. Meso and EXP never change." },
    { NULL, "Auto-hunt",
      "Tap the chip at the top left of this screen or press SELECT, and your hero will hunt on their own. "
      "They'll pick targets, climb ropes and drink potions. Tap it again whenever you want to take over." },
    { &gPageGrist, "Grist",
      "You earn Grist from feats, Hard quests and the daily stamp card. Spend it with Bouffon the Conjurer at "
      "Oakhaven's carnival, or at the Grist stalls in the Free Market. Skills and mounts you buy show up here, "
      "and you can ride straight from this page." },
    { &gPageStorage, "Storage",
      "All your heroes share one vault. Pick something, set how many, then Take or Store it. Tapping it a second "
      "time does the same. Hold an item to look it over.", true },
    { &gPageMail, "Mail",
      "Send gear, potions and meso to your other heroes. You can make more heroes at character select. Tap "
      "items in your bag to attach them and tap the note box to write a message. You'll see the postage and "
      "delivery time before you send.", true },
    { &gPageChest, "Loot rooms",
      "Tap a piece to look it over, or Take all to carry everything off." },
    { &gPageWorkshop, "Workshop",
      "The higher Assemble Turret's level, the more turrets you can have out at once. Monsters can wreck them! "
      "Press the turret key while it's recharging to blow them all up and get your scrap back." },
    { &gPageSkills, "The web",
      "You can learn a node once you own one next to it. Each class has its own part of the web, and the nodes "
      "between two neighbouring classes are open to both. Your first talent point in a branch picks its "
      "subclass. Grist skills sit in the centre." },
    { &gPageSettings, "Saving",
      "The game saves itself every minute and whenever you change maps. Save now saves right away." },
    { &gPageQuests, "Finding quests",
      "Look for a gold ! over people and doors in town. Bulletin boards are full of quests too." },
    { &gPageLife, "Farming and pets",
      "Picking herbs sometimes turns up seeds. Watered plots grow faster and give a bigger harvest. Send out "
      "brings your pet to your side and Call back sends it home. You can only swap pets in town." },
    { &gPagePetCare, "Training",
      "Stroke the comb along the fur from head to tail. Rub your pet to pet it. Drag food to its mouth. To train, "
      "swipe down for Sit, flick up for Jump, draw a circle for Spin, swipe across for Roll Over, zigzag side to side "
      "for Play Dead, or up and down for Dance. When dancing, tap as the ring closes." },
    // account-wide things, tagged "Account" in the Journal
    { &gPageWardrobe, "Wardrobe",
      "Every look you collect is kept here and shared by all your heroes.", true },
    { NULL, "Scroll case",
      "Scrolls you store go in one case that all your heroes share.", true },
    { NULL, "Legacy",
      "Legacy feats belong to your whole account. Each one gives every hero a bonus, and some give a title. "
      "Find them under Feats, Legacy.", true },
    { NULL, "Hardcore",
      "A Hardcore hero has one life. While they live they get +10% EXP and +10% drops, and they can earn "
      "Hardcore Legacy feats. If they fall, they stay in the inn's memorial.", true },
    { NULL, "Camp",
      "Heroes under Save & Options takes you back to the Wayfarer's Inn to pick another hero. It can't be used "
      "in combat, in a dungeon or in a boss arena, and Hardcore heroes can only leave from a town.", true },
    { NULL, "Mounts and pets",
      "Every mount and pet one of your heroes owns belongs to all of them. A pet's training and tricks go with it "
      "from hero to hero. Each hero picks their own mount and the pet that's out.", true },
    { NULL, "Heirlooms",                            // heirloom.h
      "Heirlooms come from Bouffon's Curios in Oakhaven. Once one is bought it belongs to the whole account, and "
      "every hero takes a copy there for free. Their stats grow with the hero's level. Each adds EXP, up to 30% "
      "for all of them together.", true },
};
const int gGuideTipCount = sizeof gGuideTips / sizeof gGuideTips[0];
_Static_assert(sizeof gGuideTips / sizeof gGuideTips[0] <= GUIDE_TIP_MAX, "gGuideSeen: more tips than their bits");

void Guide_MarkSeen(int i)
{
    if (i < 0 || i >= gGuideTipCount || Guide_Seen(i))
        return;
    gGuideSeen[i >> 5] |= 1u << (i & 31);
    Save_RequestSoon();
}

u32 gGuideSeen[2];
u32 gMgSeen[3];

void Guide_Reset(void)
{
    memset(gGuideSeen, 0, sizeof gGuideSeen);
    memset(gMgSeen, 0, sizeof gMgSeen);
}

void Guide_MgMark(int bit)
{
    if (bit >= 0 && bit < GUIDE_MG_BITS)
        gMgSeen[bit >> 5] |= 1u << (bit & 31);
}

int Guide_MgSeenCount(void)
{
    int n = 0;
    for (int i = 0; i < gMgGuideCount; i++)
        n += Guide_MgSeen(gMgGuide[i].bit);
    return n;
}

static bool sInline;
void Guide_SetInlineCard(bool up) { sInline = up; }

int Guide_SeenCount(void)
{
    int n = 0;
    for (int i = 0; i < gGuideTipCount; i++)
        n += Guide_Seen(i) || !gGuideTips[i].page;
    return n;
}

// A page may have more than one tip (Quests, then Classes): the first not yet seen, one per visit.
int Guide_TipFor(const UiPageDef *page)
{
    for (int i = 0; i < gGuideTipCount; i++)
        if (gGuideTips[i].page == page && !Guide_Seen(i))
            return i;
    return -1;
}

// ------------------------------------------------------------------ the tip pop-up
// the page opens
// as usual; once it's built, its tip pops up over it in the item tooltip's navy box (ui_slots.c UiTip_ShowNote).

static int sPending = -1;

void Guide_Queue(int tip) { sPending = tip; }

bool Guide_Tick(void)
{
    if (sPending < 0 || sPending >= gGuideTipCount || UiTip_Up())
        return false;
    int t = sPending;
    sPending = -1;
    Guide_MarkSeen(t);
    UiTip_ShowNote(gGuideTips[t].title, gGuideTips[t].text);
    return UiTip_Up();
}

bool Guide_CardOpen(void) { return UiTip_NoteUp() || (sInline && Ui_CurrentPage() == &gPageMinigame); }

void Guide_Show(int tip, const UiPageDef *next)
{
    if (next)
        Ui_SwitchPage(next);
    sPending = tip;
}
