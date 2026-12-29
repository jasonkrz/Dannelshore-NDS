// Mail: letters and parcels collected at a town mailbox (NPC "mailbox" in every town).
// While there's unread mail an envelope bobs next to the minimap on the top screen. Single-player sources:
// rewards that didn't fit in the bag (merged into one "Kept for you" parcel per source), reputation
// tier-ups (a letter + a small gift from the town), the Postmaster's welcome. Sending (to your other
// characters / friends' games) comes with character slots (docs/ROADMAP.md). Saved by item hash (v24).
//
// Send: letters + parcels between your own characters (save slots), save v33.
// Each slot is its own save file and only the active hero is in RAM, so the post never writes another
// hero's file: mail in transit lives in the SENDER's outbox (PostBox.out, written atomically with the items
// leaving the bag), and the recipient PULLS it from that file once it has arrived (Mail_PostSync: at login,
// when the next one is due, at the mailbox), noting its id in its own "got" ring. The sender drops an outbox
// entry once it sees that id in the recipient's file. Every step is one ordinary save of the active hero
// (.tmp / .old renames, CRC), so a power cut anywhere leaves the parcel in exactly one place: still in the
// outbox (delivered again, the got ring stops a second copy) or in the inbox.
#pragma once
#include <nds.h>
#include "enhance.h"

#define MAIL_MAX   16
#define MAIL_ITEMS 3                // system mail's attachment slots (MailSave)
#define MAIL_SLOTS_MAX 4            // most attachment slots any letter shows (player mail: POST_ITEMS)

// tunable: delivery takes POST_DELAY_MIN..MAX seconds of DS-clock time (returns too)
#ifndef POST_DELAY_MIN
#define POST_DELAY_MIN (5 * 60)
#endif
#ifndef POST_DELAY_MAX
#define POST_DELAY_MAX (15 * 60)
#endif
#define POST_ITEMS 4                // attachment slots of a letter you send
#define POST_NOTE  32               // note text (31 chars + NUL)
#define POST_IN    8                // player letters your inbox holds at once (more wait in the post)
#define POST_OUT   8                // letters you can have in the post at once
#define POST_SLOTS 4                // the got rings inside PostBox (slots 1-4)
#define POST_SLOTS_X 8              // (v86) slots 5-12's rings, appended to the save (PostGotX)
#define POST_GOT   8                // ids remembered per sending slot (>= POST_OUT: see mail.c)
#define POST_FEE_BASE 30            // postage: a letter ...
#define POST_FEE_ITEM 30            // ... + per attached stack ...
#define POST_FEE_MESO 10            // ... + when meso goes with it
enum { POST_RETURNED = 1, POST_TAKEN = 2, POST_BOUNCED = 4 };   // PostSave.flags

typedef struct {
    u32 item;                       // item hash (0 = empty)
    u16 count, _p;
    ItemEnhSave enh;                // gear keeps its scroll upgrades ...
    CraftSave craft;                // ... and crafted bonus stats
    u8 tier, rf;                    // (save v78) its bonus lines' tiers (enhance.h ItemEnh.tier; older: 0 = T1); (v79) its reforge count (ItemEnh.rf; older: 0)
} PostItem;                         // 48 B

typedef struct {
    u32 id;                         // unique per letter (0 = free entry)
    u32 fromChar, toChar;           // character ids (0 = an older save not stamped yet: matched by name)
    u32 sentAt, arriveAt;           // unix (DS clock) times
    u32 meso;
    char fromName[16], toName[16];
    char note[POST_NOTE];
    u8 fromSlot, toSlot, flags, _p;
    PostItem item[POST_ITEMS];
} PostSave;                         // 284 B

typedef struct {
    u32 charId, seq;                // this hero's id (random, made once) + letters sent
    PostSave in[POST_IN];           // player letters in the inbox (MailSave.param = index here)
    PostSave out[POST_OUT];         // sent, in the post until the other hero has it
    u32 got[POST_SLOTS][POST_GOT];  // ids received from each slot (ring, newest at gotHead - 1)
    u8 gotHead[POST_SLOTS];
} PostBox;                          // 4684 B

// (save v86: 12 hero slots) the got rings for slots 5-12: PostBox sits mid-save and can't grow
typedef struct {
    u32 got[POST_SLOTS_X][POST_GOT];
    u8 gotHead[POST_SLOTS_X];
} PostGotX;                         // 264 B

enum MailKind { MAIL_NONE, MAIL_WELCOME, MAIL_OVERFLOW, MAIL_REP, MAIL_ERRAND, MAIL_STORY, MAIL_PLAYER,
                MAIL_EVENT,     // Pie vs Cake's result (eventgame.c): param = side | won << 2 | slices << 3
                MAIL_FESTIVAL,  // a festival meter tier's gift (festival.c): param = festival << 4 | tier
                MAIL_VEIL,      // a festival letter (Night of Veils' shrines): param = festival << 8 | letter
                MAIL_ZONE,      // a town's whole arc done: its main quest giver's letter; param = gRepTowns index
                MAIL_GIFT,      // a thank-you for a Frostfall gift (festival.c): param = festival << 8 | gift
                MAIL_CARD,      // the Anniversary: param = festival << 8 | 0 day-one gift, 1 + k card prize k
                MAIL_KIND_COUNT };
enum MailSource { MSRC_QUEST, MSRC_DUNGEON, MSRC_CRAFT, MSRC_TRAP, MSRC_PRIZE, MSRC_VAULT, MSRC_COUNT };   // (PRIZE:; VAULT:) // MAIL_OVERFLOW param

typedef struct {
    u8 kind, read;
    u16 param;                  // overflow: MailSource; rep: gRepTowns index << 4 | tier
    u32 item[MAIL_ITEMS];       // item hash (0 = empty)
    u16 count[MAIL_ITEMS];
    u16 _pad;
    u32 meso;
    u32 at;                     // unix time sent
} MailSave;                     // 32 B

typedef struct { MailSave mail[MAIL_MAX]; u32 flags; } MailBox;   // flags bit 0 = welcome sent

int Mail_Count(void);
bool Mail_News(void);               // unread mail the HUD shows (a new hero's: mail.c)
int Mail_Unread(void);
const MailSave *Mail_Get(int i);    // newest first
#define MAIL_BODY_MAX 400       // a letter's body (Act 1's story letters run ~280 characters)
void Mail_Text(int i, char *from, int nf, char *subject, int ns, char *body, int nb);
u16 Mail_ItemAt(int i, int k);      // k < MAIL_SLOTS_MAX; ITEM_NONE if empty / unknown
u16 Mail_CountAt(int i, int k);
bool Mail_EnhAt(int i, int k, ItemEnh *out);   // a hero's parcel: that gear's upgrades (false = none)
u32 Mail_Meso(int i);
bool Mail_HasAttachments(int i);
u8 Mail_Seal(int i);                // story letters: the UiIcon pressed on it (ui_icons.json seals), 0xFF none
void Mail_MarkRead(int i);
int Mail_Take(int i);               // attachments into the bag / purse: returns how many item stacks stayed behind
void Mail_Delete(int i);

// sending
bool Mail_Send(u8 kind, u16 param, const u16 *items, const u16 *counts, int n, u32 meso);
void Mail_Overflow(u16 item, u16 count, u8 source);   // a reward that didn't fit in the bag
void Mail_OnRepTier(int town, u8 tier);
void Mail_OnLoad(void);             // the welcome letter, once per save
void Mail_Story(int quest);         // that quest's letter (quests.json letter; found again by quest hash)

void Mail_Capture(MailBox *out);
void Mail_Apply(const MailBox *in);

// ---- the post between your characters (Send tab)
typedef struct {                    // another hero of this save who can get mail
    u8 slot, classId;
    u16 level;
    u32 charId;
    char name[16];
} PostHero;
int Post_Heroes(PostHero *out, int max);   // your other characters (reads their save files)
typedef struct { u8 tab, idx; u16 count; } PostAttach;   // a bag stack to send (whole stack)
u32 Post_Fee(int stacks, u32 meso);
// Items + meso + postage leave now; the letter goes into your outbox and the save is written at once.
// Returns NULL on success, else why not.
const char *Post_Send(const PostHero *to, const PostAttach *att, int n, u32 meso, const char *note, u32 *arriveIn);
int Post_InTransit(u32 *nextIn);    // your letters in the post (+ seconds until the next one arrives)
bool Mail_CanReturn(int i);         // a hero's letter, nothing taken yet, not itself a returned one
const char *Mail_Return(int i);     // back to its sender (after a delay); NULL = done, else why not
bool Mail_IsPlayer(int i);
void Mail_PostSync(void);           // deliver what has arrived for you + tidy your outbox (reads the other slots)
void Mail_Tick(void);               // once a second: syncs when the next letter is due, login / arrival toasts
u32 Post_HeroId(void);              // this hero's id (random, made once at load; 0 before that)
void Post_Capture(PostBox *out, PostGotX *x);
void Post_Apply(const PostBox *in, const PostGotX *x);
