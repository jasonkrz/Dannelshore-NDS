// Shared bottom-screen UI helpers + the page interface. Pages are standalone
// modules (open/update/close) so the launcher can change (icon tiles, a
// roll-out Character menu) without touching page code.
#pragma once
#include <nds.h>
#include <stddef.h>

typedef struct {
    bool down, held, up;    // stylus pressed this frame / held / released this frame
    int x, y;               // pixels (last known position while held)
} UiTouch;

typedef struct {
    void (*open)(void);
    void (*update)(const UiTouch *t);
    void (*close)(void);
    // B (menu mode): return true when the page dealt with it (e.g. closed its card) or will in update;
    // NULL / false = leave the page (pop back, else home).
    bool (*back)(void);
    bool ownKeys;           // the page reads A / B itself (talk, death, minigames): no global B
    bool navKeys;           // menu keys even in manual play: the D-pad / A / B drive the page, not the hero
                            // (the Talents tree, the treasure chest); read from gUiNav
} UiPageDef;

#define UI_HEADER_H   40     // px: header panel (map / meso / status chip)
#define UI_BACK_X     22     // tiles
#define UI_BACK_Y     19
#define UI_MESO_X     232    // px: where coins fly to (header meso counter)
#define UI_MESO_Y     6
int Ui_MesoX(void);   // the header's meso total, its middle (ui_sub.c)

void Ui_Box(int x, int y, int w, int h, const u16 nine[9]);   // tiles, 9-slice
u16 *Ui_MapForEdit(void);           // the UI layer's tile map (marks it dirty): a page's own tile tweaks
void Ui_PagePanel(void);
void Ui_PanelShade(int pct);                                   // parchment brightness (100 = normal; bag: darker)                                       // page background panel (parchment)
void Ui_ClearPanelRows(int row0, int row1);
// A composed backdrop under the header instead of the parchment (tools/ui_backdrops.py: "quests" notice board,
// "journal", "life" workbench, "home" hub, "parch" generic). Call in a page's open() after Ui_PagePanel; the next
// page switch turns it off. False = no art (the parchment stays). Not with BG icons (Ui_DrawIcon) or Ui_TreePanel.
bool Ui_Backdrop(const char *name);
// (perf, wave 4F) read a backdrop ahead, a few KB a call (call it each frame while it's about to be wanted):
// the next Ui_Backdrop(name) takes it from RAM instead of the card. Ui_BackdropPrefetch(NULL) lets it go.
void Ui_BackdropPrefetch(const char *name);
bool Ui_BackdropPrefetched(const char *name);   // that one is held (part or all read)
bool Ui_BackdropOn(void);                    // transparent tile rows (a bitmap backdrop shows through)
bool Ui_BackdropPatch(const char *name);        // a small picture over part of the backdrop shown (ui/pl_<name>.bin, tools/place_art.py)
extern const UiPageDef gPagePast;           // (ui_respec.c) past battles (recall.h)
extern const UiPageDef gPageReport;         // (ui_report.c) Report a bug: pushed over Options
extern const UiPageDef gPageWardrobe;       // (ui_collect.c) the Wardrobe: pushed, Back pops it
// A MapleStory interior backdrop with smoked-glass panels where the page writes (ui_backdrops.py "armory", "mail",
// "enhance", "workshop", "away", "guide", "options"): loads it and switches the page's text rows
// to the light-on-dark palette; the next page switch puts the ink rows back. False = no art: parchment + ink stay.
bool Ui_BackdropDark(const char *name);
void Ui_BackdropClear(void);                // the backdrop off (the pet battle's fight: a minigame scene)
#ifdef UI_TOUR
void UiTour_Next(void);                     // L + R + START in UI_TOUR builds: the next page (screenshots)
#endif
enum { UI_TONE_NORMAL, UI_TONE_DIM, UI_TONE_GLOW };
// Item card for a tapped item link: icon + name + bag count, placed above the tap (below if no
// room) and kept inside [minX, maxX] / below minY. Needs SubGfx_Acquire. Ui_HideItemCard hides the
// icon; the page redraws itself to clear the card.
#define ITEM_CARD_CELL 31
void Ui_ItemCard(u16 item, int tx, int ty, int minX, int maxX, int minY);
void Ui_HideItemCard(void);
void Ui_DrawIcon(u16 icon, int tx, int ty, u8 tone);            // 32x32 UiIcon at tile (tx, ty) on the icon layer
void Ui_ClearIcon(int tx, int ty);
void Ui_IconsOnTop(bool top);                                 // icon layer above the text layer (mail seals), off = normal
void Ui_IconsReset(void);                                      // done by every page switch
// Dark painted panels instead of the parchment (Skills / Talents): tiles in the icon slots' space, so
// the page shows no BG icons (ui_tree.c draws them as sprites). Reset, then up to 8 panels (tile rect + tint RGB15).
void Ui_TreeReset(void);
bool Ui_TreePanel(int tx, int ty, int tw, int th, u16 tint);
bool Ui_TreePanelEx(int tx, int ty, int tw, int th, u16 tint, bool flat);
// The night sky behind the skill web: BG2 at prio 3 (no BG icons on that page), scrolled for parallax.
void Ui_SkyOn(void);
void Ui_SkyScroll(int x, int y);
extern u8 gUiSkyX, gUiSkyY;
void Ui_SkyOff(void);
void Ui_DrawBack(void);
bool Ui_InBack(int px, int py);
// (+ 24) the pages' common Back pill (bottom right), tab pill (the chosen one green) and the 3 s
// "Sure?". A Back button does what B does: Ui_Back (the page's own back(), else the page under it, else home).
#define UI_BACKP_X 196
#define UI_BACKP_Y 172
#define UI_BACKP_W 56
void Ui_BackPill(void);
bool Ui_BackHit(const UiTouch *t);                            // the stylus went down on it
void Ui_Back(void);
void Ui_TabPill(int x, int y, int w, int h, const char *label, bool on);
// a bag tab's glyph + name centred on cx in w px: the small font if it's tight, the glyph alone
// if even that won't fit (small = the caller's font is the small one already)
void Ui_DrawCatLabel(int cx, int y, int w, int tab, u8 col);
int  Ui_NavTab(u16 nav, int cur, int n);                      // Left / Right: the tab beside cur (round the ends), -1 = no
// the first tap on something that asks: false (its button reads "Sure?" while UiSure_On); the same again within 3 s:
// true. UiSure_Lapsed: it just ran out (once), the page redraws. A page change or UiSure_Clear drops it.
bool UiSure_Tap(u32 key);
bool Ui_LoadoutSwitch(int k);               // (loadout.h) loadout k on, with its toast; false = not now
bool UiSure_On(u32 key);
bool UiSure_Any(void);
bool UiSure_Lapsed(void);
void UiSure_Clear(void);
void Ui_GoHome(void);
void Ui_SwitchPage(const UiPageDef *page);                    // page -> page (e.g. Skills -> Class)
const UiPageDef *Ui_CurrentPage(void);      // NULL = home
bool Ui_IsPushed(void);                     // a page is pushed over another (Ui_PushPage)
void Ui_PushPage(const UiPageDef *page);                      // open on top; Ui_PopPage returns to the current page
void Ui_PushPageOver(const UiPageDef *page);                  // the same over a pushed page (one level more)
bool Ui_PushedOver(void);                                       // this page came from Ui_PushPageOver
void Ui_PopPage(void);
// Page transitions (ui_sub.c): every switch covers the bottom screen, builds the page in the dark
// and uncovers it once it is in VRAM. UI_TRANSITION = the default style (Settings can change it).
#define UI_TR_OFF  0        // instant (the old behaviour: the page is rebuilt on screen)
#define UI_TR_FADE 1        // fade through black (master brightness), ~8 frames out + 8 in
#define UI_TR_WIPE 2        // page-turn wipe (windows 0 / 1), right to left in, left to right back
#define UI_TR_THEMED 3      // per-page themes from home (ui_trans.c: parchment page turn, the folded map...), else fade
#ifndef UI_TRANSITION
#define UI_TRANSITION UI_TR_THEMED
#endif
extern u8 gUiTrStyle;
// Sub-screen window rectangles (REG_WINxH/V_SUB, write-only) go through here so a transition can put a page's
// own windows back (the minigame's title clip, Chop's notch glow). w = 0 / 1.
void Ui_SubWindow(int w, u16 h, u16 v);
void Ui_SubWindowShadow(u16 h[2], u16 v[2]);                   // the rectangles as last set
const UiPageDef *Ui_SettingsPage(void);                        // the Save / Settings page
extern u16 gUiKeysDown;
// Menu mode: while auto-hunt plays, A / B / D-pad drive the bottom screen instead of
// the hero (main.c strips them from the game). The keys pressed for the UI this frame (0 when not).
extern u16 gUiNav;                                        // this frame's pressed buttons (for pages that take A)
void Ui_HeaderDirty(void);                                     // redraw header next frame
// the tracked quest's pin beside a line of text (9 x 11, its plate blue): edge / ink = the page's colours
void Ui_TrackPin(int x, int y, bool turnin, u8 edge, u8 ink);
void Ui_Toast(const char *msg, u8 color);                      // shows in the header chip line
void Ui_ToastFor(const char *msg, u8 color, u16 frames);        // same, shown longer (chatter); long ones scroll
void Ui_ToastNow(const char *msg, u8 color);                   // on show at once, ahead of the queue (Braced)
// toasts wait their turn: up to 4 behind the one on show, red and gold before white and muted, the
// same text once. Ui_ToastTap: one that does something when it is tapped (an errand), only while it is the one on show.
void Ui_ToastTap(const char *msg, u8 color, u16 frames, bool (*tap)(void));
void Ui_FormatThousands(char *out, size_t n, unsigned long v);
void Ui_FormatShort(char *out, size_t n, unsigned long v);       // 9,999 / 12.3K / 4.5M / 1.2B (header)
static inline bool Ui_In(int px, int py, int x, int y, int w, int h)
{
    return px >= x && px < x + w && py >= y && py < y + h;
}

void UiLife_OpenSkill(int skill);                              // Life page straight on one skill (gathering spot chip)
extern const UiPageDef gPageWorkshop;
extern const UiPageDef gPageEvolve;                           // the Mob class's evolution (ui_evolve.c)
extern const UiPageDef gPageSettings;                        // Save & Options (ui_sub.c)
extern const UiPageDef gPageChest;
extern const UiPageDef gPageRespec;                           // the Memory Keeper's resets (ui_respec.c)
extern const UiPageDef gPageClassWrit;                        // the Class Change Writ's class list (ui_respec.c)
bool UiRespec_UseWrit(void);                                  // the Bag's Use on the Writ: opens the list or toasts why not; never spends it
extern const UiPageDef gPageStable;                           // a town's Mount Store (ui_stable.c)
extern const UiPageDef gPageCroft;                            // the Croft Ledger (ui_croft.c)
void UiCroft_OpenPets(void);          // the pet collection from Training (no nests: those are at the Croft)
void UiCroft_Open(bool petHouse);                              // the Ledger, or the Pet House: Pets alone
extern const UiPageDef gPageFarm;                             // every farm plot at once (ui_farm.c)
void UiFarm_Open(void);
extern const UiPageDef gPageSalon;                            // hair stylists (ui_salon.c)
extern const UiPageDef gPageGearPower;                       // break down, powers, raise (ui_gearpower.c)
extern const UiPageDef gPageReforge;                          // (R8) the Armorer's reforge (ui_reforge.c)
extern const UiPageDef gPageLiquid;                           // Odette the Appraiser buys cosmetics for Grist (ui_liquid.c)
void UiWorldMap_OpenTeleport(u16 item);   // the Teleport Rock: the map, its Go on every visited zone
void UiWorldMap_OpenAt(int level);   // the world map over this page, that zone picked (its card)
extern const UiPageDef gPageBag, gPageEquip, gPageSkills, gPageWorld, gPageTalk, gPageJournal, gPageLife, gPageDeath, gPageQuests,
                       gPageMarket, gPageAway, gPageShop, gPageEnhance, gPageGrist, gPageArmory,
                       gPageLootFilter;
void UiGrist_Open(void);                                       // Grist page (pushed over the current page)
void UiEnhance_Open(u16 scroll);                               // Scroll page for this scroll (pushed over the Bag)
void UiQuests_OpenDaily(void);                                 // the daily stamp card
void UiDungeon_Ask(int dungeon, u32 level);                    // the dungeon entry window (ui_dungeon.c)
bool UiDungeon_Up(void);
extern const UiPageDef gPageVault;                             // the weekly chest (ui_vault.c)
void UiVault_Open(bool claim);                                 // claim: at the chest (take a piece); else progress only

// the elements (data_types.h Element): a small sign and its name
#define UI_ELEM_PX 9
const char *Ui_ElemName(u8 e);
void Ui_ElemIcon(int x, int y, u8 e, bool paper);    // paper: on the journal's page
int  Ui_ElemRow(int x, int y, u8 bits, bool resists, bool small);   // a monster's weak / resisted ones on that page: its end x
