#include <stdlib.h>
#include "mail.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "fixed.h"
#include "inventory.h"
#include "loadout.h"
#include "onramp.h"
#include "player.h"
#include "quest.h"
#include "rep.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"
#include "textfile.h"
#include "festival.h"
#include "gen/assets.h"
#include "gen/tables.h"

static MailBox sBox;                    // mail[0] = newest
static PostBox sPost;                   // v33: the post between your characters (mail.h)
static PostGotX sPostX;                 // v86: slots 5-12's got rings

static u32 Now(void) { return (u32)time(NULL); }

static const PostSave *PostOf(int i)    // a hero's letter: its pool entry
{
    const MailSave *m = i >= 0 && i < MAIL_MAX ? &sBox.mail[i] : NULL;
    return m && m->kind == MAIL_PLAYER && m->param < POST_IN && sPost.in[m->param].id ? &sPost.in[m->param] : NULL;
}

bool Mail_IsPlayer(int i) { return PostOf(i) != NULL; }

int Mail_Count(void)
{
    int n = 0;
    while (n < MAIL_MAX && sBox.mail[n].kind != MAIL_NONE)
        n++;
    return n;
}

int Mail_Unread(void)
{
    int n = 0;
    for (int i = 0; i < MAIL_MAX; i++)
        n += sBox.mail[i].kind != MAIL_NONE && !sBox.mail[i].read;
    return n;
}

// the envelope by the minimap: below ONRAMP_MAIL_LV not for a festival's gifts or a town's letter
bool Mail_News(void)
{
    if (gPlayer.level >= ONRAMP_MAIL_LV)
        return Mail_Unread() > 0;
    for (int i = 0; i < MAIL_MAX; i++) {
        u8 k = sBox.mail[i].kind;
        if (k != MAIL_NONE && !sBox.mail[i].read && k != MAIL_FESTIVAL && k != MAIL_CARD && k != MAIL_REP)
            return true;                            // (a full bag's parcel, another hero's letter: at once)
    }
    return false;
}

const MailSave *Mail_Get(int i) { return i >= 0 && i < Mail_Count() ? &sBox.mail[i] : NULL; }

static u16 ItemOf(u32 hash)
{
    if (!hash)
        return ITEM_NONE;
    for (int i = 0; i < ITEM_COUNT; i++)
        if (gItemHash[i] == hash)
            return (u16)i;
    return ITEM_NONE;
}

u16 Mail_CountAt(int i, int k)
{
    const MailSave *m = Mail_Get(i);
    const PostSave *p = PostOf(i);
    if (p)
        return k >= 0 && k < POST_ITEMS && p->item[k].item ? p->item[k].count : 0;
    return m && k >= 0 && k < MAIL_ITEMS && m->item[k] ? m->count[k] : 0;
}

u16 Mail_ItemAt(int i, int k)
{
    if (!Mail_CountAt(i, k))
        return ITEM_NONE;
    const PostSave *p = PostOf(i);
    return ItemOf(p ? p->item[k].item : Mail_Get(i)->item[k]);
}

u32 Mail_Meso(int i)
{
    const MailSave *m = Mail_Get(i);
    const PostSave *p = PostOf(i);
    return p ? p->meso : m ? m->meso : 0;
}

bool Mail_HasAttachments(int i)
{
    if (!Mail_Get(i))
        return false;
    if (Mail_Meso(i))
        return true;
    for (int k = 0; k < MAIL_SLOTS_MAX; k++)
        if (Mail_CountAt(i, k))
            return true;
    return false;
}

void Mail_MarkRead(int i)
{
    if (i >= 0 && i < Mail_Count() && !sBox.mail[i].read) {
        sBox.mail[i].read = 1;
        Save_RequestSoon();
    }
}

static const char *const kSource[MSRC_COUNT] = { "a quest reward", "dungeon loot", "something you crafted", "a trap's catch",
                                                 "a prize", "your vault" };

void Mail_Text(int i, char *from, int nf, char *subject, int ns, char *body, int nb)
{
    const MailSave *m = Mail_Get(i);
    from[0] = subject[0] = body[0] = 0;
    if (!m)
        return;
    switch (m->kind) {
    case MAIL_WELCOME:
        snprintf(from, nf, "The Maple Post");
        snprintf(subject, ns, "Welcome to the Maple Post!");
        snprintf(body, nb, "Parcels that don't fit in your bag wait here for you. A gift to start!");
        break;
    case MAIL_OVERFLOW:
        snprintf(from, nf, "The Maple Post");
        snprintf(subject, ns, "Kept for you");
        if (m->param == MSRC_VAULT)         // a hero's old vault that the shared one had no room for
            snprintf(body, nb, "The shared vault was full, so we kept these from your old one.");
        else
            snprintf(body, nb, "Your bag was full when %s came, so we kept it. Make room and take it.",
                     kSource[m->param < MSRC_COUNT ? m->param : 0]);
        break;
    case MAIL_REP: {
        int town = m->param >> 4;
        u8 tier = m->param & 15;
        const char *tn = town < REP_TOWN_COUNT ? gRepTowns[town].name : "A town";
        snprintf(from, nf, "%s", tn);
        snprintf(subject, ns, "You're %s here!", Rep_TierName(tier));
        snprintf(body, nb, "%s speaks well of you: %u%% off in our shop.%s", tn, tier * 5 > 20 ? 20 : tier * 5,
                 tier == REP_HONORED ? " Rare stock is open to you!" : "");
        break;
    }
    case MAIL_STORY: {                              // item[0] = the quest's hash (no attachment: count 0)
        for (int q = 0; q < QUEST_COUNT; q++)
            if (gQuestHash[q] == m->item[0] && gQuests[q].letterFrom) {
                snprintf(from, nf, "%s", gQuests[q].letterFrom);
                snprintf(subject, ns, "%s", gQuests[q].letterSubject);
                Text_Copy(gQuests[q].letterBody, body, nb);
            }
        break;
    }
    case MAIL_ERRAND: {                             // param = townsfolk species | town << 8
        int town = m->param >> 8;
        const char *tn = town < REP_TOWN_COUNT ? gRepTowns[town].name : "town";
        snprintf(from, nf, "%s of %s", (m->param & 0xFF) < MOB_SPECIES_COUNT ? gMobNames[m->param & 0xFF] : "A friend", tn);
        snprintf(subject, ns, "Thank you!");
        snprintf(body, nb, "You were a great help. Here's what I promised. Come by %s again!", tn);
        break;
    }
    case MAIL_EVENT: {                              // Pie vs Cake's result (eventgame.c)
        int side = m->param & 3, n = m->param >> 3;
        bool won = m->param & 4;
        const char *mine = side == 1 ? "Pie" : "Cake", *other = side == 1 ? "Cake" : "Pie";
        snprintf(from, nf, "%s", side == 1 ? "Pie Lord Tiara" : "Cake Boss Daniel");
        if (won) {
            snprintf(subject, ns, "Team %s wins!", mine);
            snprintf(body, nb, "Pie vs Cake is over and Team %s came out ahead! You put %d point%s on the board. "
                     "Here is your share of the prize. Same time next year?", mine, n, n == 1 ? "" : "s");
        } else {
            snprintf(subject, ns, "Team %s won this time", other);
            snprintf(body, nb, "Pie vs Cake is over: Team %s edged us out. You put %d point%s on the board all the "
                     "same, so here's a little something for your trouble. Next year!", other, n, n == 1 ? "" : "s");
        }
        break;
    }
    case MAIL_FESTIVAL: {                           // a festival meter tier (festival.c)
        int f = m->param >> 4, k = m->param & 15;
        if (f >= FESTIVAL_COUNT || k >= gFestivals[f].tierCount || !gFestivals[f].meterName)
            break;
        const FestivalDef *d = &gFestivals[f];
        snprintf(from, nf, "The Festival Herald");
        snprintf(subject, ns, "%s: tier %d", d->meterName, k + 1);
        snprintf(body, nb, "Thanks to everyone across Dannelshore, the %s reached tier %d during the %s. %s%s"
                 "Here is a little something for your part in it.", d->meterName, k + 1, gEvents[d->event].name,
                 d->tiers[k].perk ? d->tiers[k].perk : "", d->tiers[k].perk ? ". " : "");
        break;
    }
    case MAIL_VEIL: {                               // a letter from the dead (festival.c)
        int f = m->param >> 8, k = m->param & 0xFF;
        if (f >= FESTIVAL_COUNT || k >= gFestivals[f].letterCount)
            break;
        const char *const *l = &gFestivals[f].letters[k * 3];
        snprintf(from, nf, "%s", l[0]);
        snprintf(subject, ns, "%s", l[1]);
        snprintf(body, nb, "%s", l[2]);
        break;
    }
    case MAIL_GIFT: {                               // a thank-you for a Frostfall gift (festival.c)
        int f = m->param >> 8, k = m->param & 0x7F;
        if (f >= FESTIVAL_COUNT || k >= gFestivals[f].giftCount)
            break;
        const FestGift *g = &gFestivals[f].gifts[k];
        bool then = (m->param & FEST_GIFT_THEN) && g->thenName;    // who answered when it was sent
        snprintf(from, nf, "%s", then ? g->thenName : g->name);
        snprintf(subject, ns, "%s", then ? g->thenSubject : g->subject);
        snprintf(body, nb, "%s", then ? g->thenBody : g->body);
        break;
    }
    case MAIL_CARD: {                               // the Anniversary's day-one gift / stamp card (festival.c)
        int f = m->param >> 8, k = m->param & 0xFF;
        if (f >= FESTIVAL_COUNT || k > 2)
            break;
        const FestivalDef *d = &gFestivals[f];
        snprintf(from, nf, "The Festival Herald");
        if (!k) {
            snprintf(subject, ns, "Happy %s!", gEvents[d->event].name);
            snprintf(body, nb, "Dannelshore is a year older today, and so is everyone in it. Cake comes first, the "
                     "party after. Happy %s!", gEvents[d->event].name);
        } else {
            snprintf(subject, ns, "Stamp card: %u stamps", d->cardAt[k - 1]);
            snprintf(body, nb, "%u days of the %s on your card. Not many people get that far. This one's for you.",
                     d->cardAt[k - 1], gEvents[d->event].name);
        }
        break;
    }
    case MAIL_ZONE: {                               // a town's arc finished (quest.c Quest_ZoneCheck)
        const RepTown *t = m->param < REP_TOWN_COUNT ? &gRepTowns[m->param] : NULL;
        if (!t || !t->payBody)
            break;
        snprintf(from, nf, "%s", t->payFrom);
        snprintf(subject, ns, "%s", t->paySubject);
        const char *pb = t->payBody;
        for (int k = 0; k < t->payAltCount; k++)   // the version that matches what you did
            if (Quest_Flag(gPayAlts[t->payAltFirst + k].flag)) {
                pb = gPayAlts[t->payAltFirst + k].body;
                break;
            }
        snprintf(body, nb, "%s", pb);
        break;
    }
    case MAIL_PLAYER: {                             // param = sPost.in index
        const PostSave *p = PostOf(i);
        if (!p)
            break;
        bool parcel = p->meso != 0 || (p->flags & POST_TAKEN);   // still a parcel once emptied
        for (int k = 0; k < POST_ITEMS; k++)
            parcel |= p->item[k].item != 0;
        char note[POST_NOTE + 4];
        if (p->note[0])
            snprintf(note, sizeof note, "\"%.*s\"", POST_NOTE - 1, p->note);
        else
            snprintf(note, sizeof note, "(no note)");
        if (p->flags & POST_BOUNCED) {              // your own letter: nobody of that name to take it
            snprintf(from, nf, "The Maple Post");
            snprintf(subject, ns, "Returned: no such hero");
            snprintf(body, nb, "Nobody named %.15s lives in your house now, so your %s came back. %s",
                     p->toName, parcel ? "parcel" : "letter", note);
        } else if (p->flags & POST_RETURNED) {
            snprintf(from, nf, "%.15s", p->fromName[0] ? p->fromName : "A friend");
            snprintf(subject, ns, "Returned by %.15s", p->fromName[0] ? p->fromName : "a friend");
            snprintf(body, nb, "%.15s sent your %s back, untouched. %s", p->fromName[0] ? p->fromName : "They",
                     parcel ? "parcel" : "letter", note);
        } else {
            snprintf(from, nf, "%.15s", p->fromName[0] ? p->fromName : "A friend");
            snprintf(subject, ns, "A %s from %.15s", parcel ? "parcel" : "letter", p->fromName[0] ? p->fromName : "a friend");
            snprintf(body, nb, "%s", note);
        }
        break;
    }
    default:
        break;
    }
}

u8 Mail_Seal(int i)
{
    const MailSave *m = Mail_Get(i);
    if (!m || m->kind != MAIL_STORY)
        return 0xFF;
    for (int q = 0; q < QUEST_COUNT; q++)
        if (gQuestHash[q] == m->item[0] && gQuests[q].letterFrom)
            return gQuests[q].letterSeal;
    return 0xFF;
}

bool Mail_EnhAt(int i, int k, ItemEnh *out)
{
    if (i < 0 || i >= Mail_Count() || k < 0 || k >= POST_ITEMS || !PostOf(i))
        return false;
    const PostItem *pi = &sPost.in[sBox.mail[i].param].item[k];
    u16 it = pi->item ? ItemOf(pi->item) : ITEM_NONE;
    if (it == ITEM_NONE || gItems[it].type != ITYPE_EQUIP)
        return false;
    Enh_FromSave(out, &pi->enh, &pi->craft, pi->tier);
    out->rf = pi->rf;
    return !Enh_Empty(out);
}

int Mail_Take(int i)
{
    if (i < 0 || i >= Mail_Count())
        return 0;
    MailSave *m = &sBox.mail[i];
    int left = 0;
    if (PostOf(i)) {                                // a hero's parcel: gear goes back with its upgrades
        PostSave *p = &sPost.in[m->param];
        bool moved = false;
        for (int k = 0; k < POST_ITEMS; k++) {
            PostItem *pi = &p->item[k];
            if (!pi->item || !pi->count)
                continue;
            u16 it = ItemOf(pi->item);
            if (it == ITEM_NONE) {                  // the item no longer exists
                pi->item = 0;
                pi->count = 0;
                continue;
            }
            if (gItems[it].type == ITYPE_EQUIP) {
                ItemEnh e;
                Enh_FromSave(&e, &pi->enh, &pi->craft, pi->tier);
                e.rf = pi->rf;
                while (pi->count && Inv_AddEquip(it, &e) >= 0) {
                    pi->count--;
                    moved = true;
                }
            } else {
                u16 rest = Inv_Add(it, pi->count);
                moved |= rest != pi->count;
                pi->count = rest;
            }
            if (!pi->count)
                pi->item = 0;
            left += pi->count != 0;
        }
        if (p->meso) {
            gPlayer.meso += p->meso;
            p->meso = 0;
            moved = true;
        }
        if (moved)
            p->flags |= POST_TAKEN;                 // can't be returned once you took something
        m->read = 1;
        Ui_HeaderDirty();
        Save_RequestSoon();
        return left;
    }
    for (int k = 0; k < MAIL_ITEMS; k++) {
        if (!m->count[k])
            continue;
        u16 it = ItemOf(m->item[k]);
        if (it == ITEM_NONE) {                      // the item no longer exists
            m->count[k] = 0;
            continue;
        }
        u16 rest = Inv_Add(it, m->count[k]);
        m->count[k] = rest;
        left += rest != 0;
    }
    if (m->meso) {
        gPlayer.meso += m->meso;
        m->meso = 0;
    }
    m->read = 1;
    Ui_HeaderDirty();
    Save_RequestSoon();
    return left;
}

void Mail_Delete(int i)
{
    int n = Mail_Count();
    if (i < 0 || i >= n)
        return;
    if (sBox.mail[i].kind == MAIL_PLAYER && sBox.mail[i].param < POST_IN)   // its pool entry is free again
        memset(&sPost.in[sBox.mail[i].param], 0, sizeof(PostSave));
    memmove(&sBox.mail[i], &sBox.mail[i + 1], sizeof(MailSave) * (MAIL_MAX - 1 - i));
    memset(&sBox.mail[MAIL_MAX - 1], 0, sizeof(MailSave));
    Save_RequestSoon();
}

bool Mail_Send(u8 kind, u16 param, const u16 *items, const u16 *counts, int n, u32 meso)
{
    int count = Mail_Count();
    if (count == MAIL_MAX) {                        // full: drop the oldest read letter with nothing in it,
        int drop = -1;                              // else the oldest letter
        for (int i = MAIL_MAX - 1; i >= 0 && drop < 0; i--)
            if (sBox.mail[i].read && !Mail_HasAttachments(i))
                drop = i;
        for (int i = MAIL_MAX - 1; i >= 0 && drop < 0; i--)     // ... then any letter with nothing in it
            if (!Mail_HasAttachments(i))
                drop = i;
        if (drop < 0)                                           // every letter holds a parcel: say so
            Ui_Toast("Mailbox full: the oldest parcel was lost", TC_RED);
        Mail_Delete(drop >= 0 ? drop : MAIL_MAX - 1);
    }
    memmove(&sBox.mail[1], &sBox.mail[0], sizeof(MailSave) * (MAIL_MAX - 1));
    MailSave *m = &sBox.mail[0];
    memset(m, 0, sizeof *m);
    m->kind = kind;
    m->param = param;
    for (int k = 0; k < n && k < MAIL_ITEMS; k++) {
        m->item[k] = items[k] < ITEM_COUNT ? gItemHash[items[k]] : 0;
        m->count[k] = m->item[k] ? counts[k] : 0;
    }
    m->meso = meso;
    m->at = Now();
    Save_RequestSoon();
    return true;
}

void Mail_Overflow(u16 item, u16 count, u8 source)
{
    if (item >= ITEM_COUNT || !count)
        return;
    u32 h = gItemHash[item];
    for (int i = 0; i < Mail_Count(); i++) {        // add to an unread parcel from the same source
        MailSave *m = &sBox.mail[i];
        if (m->kind != MAIL_OVERFLOW || m->read || m->param != source)
            continue;
        for (int k = 0; k < MAIL_ITEMS; k++)
            if (m->count[k] && m->item[k] == h && m->count[k] + count <= 0xFFFF) {
                m->count[k] += count;
                Save_RequestSoon();
                return;
            }
        for (int k = 0; k < MAIL_ITEMS; k++)
            if (!m->count[k]) {
                m->item[k] = h;
                m->count[k] = count;
                Save_RequestSoon();
                return;
            }
    }
    Mail_Send(MAIL_OVERFLOW, source, &item, &count, 1, 0);
    char b[96];
    snprintf(b, sizeof b, "Bag full: %s sent to your mailbox", gItems[item].name);
    Ui_Toast(b, TC_GOLD);
}

void Mail_Story(int quest)
{
    if (quest < 0 || quest >= QUEST_COUNT)
        return;
    Mail_Send(MAIL_STORY, 0, NULL, NULL, 0, 0);
    sBox.mail[0].item[0] = gQuestHash[quest];       // the letter's text lives with its quest
    Ui_Toast("A letter arrived. Check a mailbox", TC_GOLD);
}

void Mail_OnRepTier(int town, u8 tier)
{
    if (town < 0 || tier == 0)
        return;
    // the letter only: it was 1,000 x tier^2 meso a town (30K a town to Exalted)
    Mail_Send(MAIL_REP, (u16)(town << 4 | tier), NULL, NULL, 0, 0);
}

static u32 Mix(u32 a, u32 b)
{
    u32 h = a * 0x9E3779B1u ^ b * 0x85EBCA6Bu;
    h ^= h >> 16; h *= 0x7FEB352D; h ^= h >> 15; h *= 0x846CA68B; h ^= h >> 16;
    return h;
}

static void Welcome(void);
static u8 sToastWait;                   // Mail_Tick seconds until the arrival toast

void Mail_OnLoad(void)
{
    if (!sPost.charId) {                            // a new hero, or a save from before v33: an id for the post
        while (!sPost.charId)
            sPost.charId = Mix(Now() ^ Rng_Next(), (u32)REG_VCOUNT << 16 ^ (u32)Save_Slot() ^ gPlayer.exp);
        Save_RequestSoon();
    }
    Welcome();
    Mail_PostSync();                                // letters that arrived while you were away
    sToastWait = 3;                                 // say so once the game is on screen
}

static void Welcome(void)
{
    if ((sBox.flags & 1) || gPlayer.level < ONRAMP_MAIL_LV)     // at Lv 2 (Mail_Tick)
        return;
    sBox.flags |= 1;
    u16 items[2] = { ITEM_NONE, ITEM_NONE }, counts[2] = { 5, 5 };
    for (int i = 0; i < ITEM_COUNT; i++) {          // a few starter potions, if they exist
        if (!strcmp(gItems[i].name, "Red Potion")) items[0] = (u16)i;
        if (!strcmp(gItems[i].name, "Blue Potion")) items[1] = (u16)i;
    }
    int n = (items[0] != ITEM_NONE) + (items[1] != ITEM_NONE);
    if (items[0] == ITEM_NONE) { items[0] = items[1]; counts[0] = counts[1]; }
    Mail_Send(MAIL_WELCOME, 0, items, counts, n, 500);
}

void Mail_Capture(MailBox *out) { *out = sBox; }

void Mail_Apply(const MailBox *in) { sBox = *in; }

// ------------------------------------------------------------------ the post between your characters
//
// Why a ring of POST_GOT ids per sending slot is enough: the sender drops an outbox entry as soon as it sees
// the id in our ring, and while the sender isn't loaded it can't send more. So the ids we hold that the
// sender still keeps are at most its POST_OUT outstanding letters, and they're our most recent ones from it.

static u32 sNextAt;                     // when the next letter for us (or a bounce) is due: sync then
static u16 sArrived;                    // letters delivered since the last toast
static char sArrivedFrom[16];
static bool sFullSaid;

void Post_Capture(PostBox *out, PostGotX *x) { *out = sPost; *x = sPostX; }

u32 Post_HeroId(void) { return sPost.charId; }   // (mail codes: the post code + sender id, mailcode.c)

void Post_Apply(const PostBox *in, const PostGotX *x)
{
    sPost = *in;
    sPostX = *x;
    // the inbox and its pool must agree (Mail_Apply ran first): a hero's letter without its entry goes,
    // an entry no letter points at is freed
    bool used[POST_IN] = { false };
    for (int i = Mail_Count() - 1; i >= 0; i--) {
        if (sBox.mail[i].kind != MAIL_PLAYER)
            continue;
        u16 k = sBox.mail[i].param;
        if (k < POST_IN && sPost.in[k].id && !used[k])
            used[k] = true;
        else {
            sBox.mail[i].param = 0xFFFF;            // nothing to free
            Mail_Delete(i);
        }
    }
    for (int k = 0; k < POST_IN; k++)
        if (!used[k])
            memset(&sPost.in[k], 0, sizeof sPost.in[k]);
}

// a slot's ring: PostBox's for slots 1-4, PostGotX's for 5-12 (v86)
static u32 *GotRing(PostBox *b, PostGotX *x, int slot, u8 **head)
{
    if (slot < 0 || slot >= POST_SLOTS + POST_SLOTS_X)
        return NULL;
    if (slot < POST_SLOTS) {
        *head = &b->gotHead[slot];
        return b->got[slot];
    }
    *head = &x->gotHead[slot - POST_SLOTS];
    return x->got[slot - POST_SLOTS];
}

static bool GotIn(const PostBox *b, const PostGotX *x, int slot, u32 id)
{
    u8 *head;
    const u32 *r = id ? GotRing((PostBox *)b, (PostGotX *)x, slot, &head) : NULL;
    for (int k = 0; r && k < POST_GOT; k++)
        if (r[k] == id)
            return true;
    return false;
}

static void GotAdd(int slot, u32 id)
{
    u8 *head;
    u32 *r = GotRing(&sPost, &sPostX, slot, &head);
    if (!r || GotIn(&sPost, &sPostX, slot, id))
        return;
    r[*head % POST_GOT] = id;
    *head = (u8)((*head + 1) % POST_GOT);
}

static int PoolFree(void)
{
    for (int k = 0; k < POST_IN; k++)
        if (!sPost.in[k].id)
            return k;
    return -1;
}

// room for one more letter without Mail_Send dropping a parcel
static bool InboxRoom(void)
{
    if (PoolFree() < 0)
        return false;
    if (Mail_Count() < MAIL_MAX)
        return true;
    for (int i = 0; i < MAIL_MAX; i++)
        if (!Mail_HasAttachments(i))
            return true;
    return false;
}

static void AddLetter(const PostSave *p, u8 flags, u32 at)
{
    int k = PoolFree();
    if (k < 0)
        return;
    sPost.in[k] = *p;
    sPost.in[k].flags = flags;
    Mail_Send(MAIL_PLAYER, (u16)k, NULL, NULL, 0, 0);
    sBox.mail[0].at = at;
}

static int OutFree(void)
{
    for (int k = 0; k < POST_OUT; k++)
        if (!sPost.out[k].id)
            return k;
    return -1;
}

static u32 NewId(void)
{
    u32 id;
    do id = Mix(sPost.charId, ++sPost.seq); while (!id);
    return id;
}

static u32 Delay(void) { return POST_DELAY_MIN + (POST_DELAY_MAX > POST_DELAY_MIN ? Rng_Range(POST_DELAY_MAX - POST_DELAY_MIN + 1) : 0); }

static bool ForMe(const PostSave *e, int me)
{
    if (!e->id || e->toSlot != me)
        return false;
    return e->toChar ? e->toChar == sPost.charId : !strncmp(e->toName, gPlayer.name, sizeof e->toName);
}

static bool IsHero(const PostSave *o, const SavePeek *p)
{
    if (!p->used)
        return false;
    return o->toChar ? o->toChar == p->charId : !strncmp(o->toName, p->name, sizeof o->toName);
}

static void Due(u32 at)
{
    if (!sNextAt || at < sNextAt)
        sNextAt = at;
}

void Mail_PostSync(void)
{
    static PostGotX scanX;
    static SavePeek peek;
    int me = Save_Slot();
    u32 now = Now();
    bool changed = false, full = false;
    PostBox *scan = malloc(sizeof *scan);       // the other hero's post (read only: 4.6 KB only while it looks)
    if (!scan) {
        sNextAt = now + 60;
        return;
    }
    sNextAt = 0;
    for (int k = 0; k < SAVE_SLOTS && k < POST_SLOTS + POST_SLOTS_X; k++) {
        if (k == me)
            continue;
        bool used = Save_PeekPost(k, &peek, scan, &scanX);
        // 1. letters for us in that hero's outbox
        for (int j = 0; used && j < POST_OUT; j++) {
            const PostSave *e = &scan->out[j];
            if (!ForMe(e, me) || GotIn(&sPost, &sPostX, k, e->id))
                continue;
            bool dup = false;
            for (int q = 0; q < POST_IN; q++)
                dup |= sPost.in[q].id == e->id;
            if (dup) {                                  // (can't happen while the ring holds: belt and braces)
                GotAdd(k, e->id);
                changed = true;
                continue;
            }
            if (e->arriveAt > now) {
                Due(e->arriveAt);
                continue;
            }
            if (!InboxRoom()) {
                full = true;
                continue;
            }
            PostSave in = *e;
            in.fromSlot = (u8)k;
            AddLetter(&in, e->flags & POST_RETURNED, e->arriveAt);
            GotAdd(k, e->id);
            snprintf(sArrivedFrom, sizeof sArrivedFrom, "%.15s", e->fromName);
            sArrived++;
            changed = true;
        }
        // 2. our letters to that slot: delivered (drop them), or nobody there to take them (back to us)
        for (int j = 0; j < POST_OUT; j++) {
            PostSave *o = &sPost.out[j];
            if (!o->id || o->toSlot != k)
                continue;
            if (IsHero(o, &peek)) {
                if (GotIn(scan, &scanX, me, o->id)) {
                    memset(o, 0, sizeof *o);
                    changed = true;
                }
            } else if (o->arriveAt > now) {
                Due(o->arriveAt);
            } else if (InboxRoom()) {                   // (a return whose sender is gone comes back to you too)
                AddLetter(o, POST_BOUNCED | (o->flags & POST_RETURNED), now);
                memset(o, 0, sizeof *o);
                snprintf(sArrivedFrom, sizeof sArrivedFrom, "The Maple Post");
                sArrived++;
                changed = true;
            } else {
                full = true;
            }
        }
    }
    free(scan);
    // letters to a slot this build doesn't have (fewer slots than when sent): back to us too
    for (int j = 0; j < POST_OUT; j++) {
        PostSave *o = &sPost.out[j];
        if (o->id && o->toSlot >= SAVE_SLOTS && o->arriveAt <= now && InboxRoom()) {
            AddLetter(o, POST_BOUNCED | (o->flags & POST_RETURNED), now);
            memset(o, 0, sizeof *o);
            changed = true;
        }
    }
    if (full && !sFullSaid) {
        Ui_ToastFor("Mail is waiting, but your mailbox is full. Clear some letters", TC_RED, 240);
        sFullSaid = true;
    }
    if (full && !sNextAt)
        sNextAt = now + 60;                             // try again in a minute (or at the mailbox)
    if (changed)
        Save_Write();                                   // at once: the other hero's copy is dropped by this
}

void Mail_Tick(void)
{
    Welcome();
    if (sNextAt && Now() >= sNextAt) {
        Mail_PostSync();
        if (sArrived && !sToastWait)
            sToastWait = 1;
    }
    if (sToastWait && --sToastWait == 0 && sArrived) {
        char b[64];
        if (sArrived == 1 && !strcmp(sArrivedFrom, "The Maple Post"))
            snprintf(b, sizeof b, "A letter came back. Visit a mailbox");
        else if (sArrived == 1)
            snprintf(b, sizeof b, "Mail from %s! Visit a mailbox", sArrivedFrom[0] ? sArrivedFrom : "a friend");
        else
            snprintf(b, sizeof b, "%u letters arrived! Visit a mailbox", sArrived);
        Ui_ToastFor(b, TC_GOLD, 240);
        sArrived = 0;
    }
}

int Post_Heroes(PostHero *out, int max)
{
    static SavePeek p;
    int n = 0, me = Save_Slot();
    for (int k = 0; k < SAVE_SLOTS && n < max; k++) {
        if (k == me || !Save_Peek(k, &p))
            continue;
        PostHero *h = &out[n++];
        h->slot = (u8)k;
        h->classId = p.classId;
        h->level = p.level;
        h->charId = p.charId;
        snprintf(h->name, sizeof h->name, "%s", p.name[0] ? p.name : "Hero");
    }
    return n;
}

u32 Post_Fee(int stacks, u32 meso) { return POST_FEE_BASE + POST_FEE_ITEM * (u32)stacks + (meso ? POST_FEE_MESO : 0); }

int Post_InTransit(u32 *nextIn)
{
    u32 now = Now(), next = 0;
    int n = 0;
    for (int k = 0; k < POST_OUT; k++) {
        const PostSave *o = &sPost.out[k];
        if (!o->id)
            continue;
        n++;
        if (o->arriveAt > now && (!next || o->arriveAt - now < next))
            next = o->arriveAt - now;
    }
    if (nextIn)
        *nextIn = next;
    return n;
}

const char *Post_Send(const PostHero *to, const PostAttach *att, int n, u32 meso, const char *note, u32 *arriveIn)
{
    int me = Save_Slot();
    if (!to || to->slot == me || to->slot >= SAVE_SLOTS)
        return "Pick who it goes to";
    if (n < 0 || n > POST_ITEMS)
        return "Too many items";
    if (!n && !meso && !(note && note[0]))
        return "Attach something or write a note";
    int slot = OutFree();
    if (slot < 0)
        return "Too much of your mail is in the post";
    for (int a = 0; a < n; a++) {
        if (att[a].tab >= INV_TABS || att[a].idx >= gInv.capacity[att[a].tab])
            return "That item moved";
        const ItemStack *st = &gInv.slot[att[a].tab][att[a].idx];
        if (st->item == ITEM_EMPTY || !att[a].count || att[a].count > st->count)
            return "That item moved";
        if (Loadout_Holds(st->item, Inv_Enh(att[a].tab, att[a].idx)) >= 0)
            return "A loadout uses that piece";
        for (int b = 0; b < a; b++)
            if (att[b].tab == att[a].tab && att[b].idx == att[a].idx)
                return "That item is attached twice";
    }
    u32 fee = Post_Fee(n, meso);
    if ((u64)meso + fee > gPlayer.meso)
        return "Not enough meso for that and the postage";
    PostSave *o = &sPost.out[slot];
    memset(o, 0, sizeof *o);
    u32 now = Now(), d = Delay();
    o->id = NewId();
    o->fromChar = sPost.charId;
    o->toChar = to->charId;
    o->sentAt = now;
    o->arriveAt = now + d;
    o->meso = meso;
    snprintf(o->fromName, sizeof o->fromName, "%s", gPlayer.name[0] ? gPlayer.name : "Hero");
    snprintf(o->toName, sizeof o->toName, "%s", to->name);
    if (note)
        snprintf(o->note, sizeof o->note, "%s", note);
    o->fromSlot = (u8)me;
    o->toSlot = to->slot;
    for (int a = 0; a < n; a++) {                   // copy them all first (indexes stay put), then remove
        const ItemStack *st = &gInv.slot[att[a].tab][att[a].idx];
        PostItem *pi = &o->item[a];
        pi->item = gItemHash[st->item];
        pi->count = att[a].count;
        if (att[a].tab == ITYPE_EQUIP)
        {
            Enh_ToSave(&gInv.enh[att[a].idx], &pi->enh, &pi->craft);
            pi->tier = gInv.enh[att[a].idx].tier;
            pi->rf = gInv.enh[att[a].idx].rf;
        }
    }
    for (int a = 0; a < n; a++)
        Inv_RemoveAt(att[a].tab, att[a].idx, att[a].count);
    gPlayer.meso -= meso + fee;
    Ui_HeaderDirty();
    Save_Write();                                   // the items leave and the letter is posted in one write
    if (arriveIn)
        *arriveIn = d;
    return NULL;
}

bool Mail_CanReturn(int i)
{
    const PostSave *p = PostOf(i);
    return p && !(p->flags & (POST_RETURNED | POST_BOUNCED | POST_TAKEN));
}

const char *Mail_Return(int i)
{
    if (!Mail_CanReturn(i))
        return "This letter can't go back";
    int slot = OutFree();
    if (slot < 0)
        return "Too much of your mail is in the post";
    const PostSave *p = PostOf(i);
    PostSave *o = &sPost.out[slot];
    *o = *p;
    u32 now = Now();
    o->id = NewId();
    o->toChar = p->fromChar;
    o->toSlot = p->fromSlot;
    memcpy(o->toName, p->fromName, sizeof o->toName);
    o->toName[sizeof o->toName - 1] = 0;
    o->fromChar = sPost.charId;
    o->fromSlot = (u8)Save_Slot();
    snprintf(o->fromName, sizeof o->fromName, "%s", gPlayer.name[0] ? gPlayer.name : "Hero");
    o->flags = POST_RETURNED;
    o->sentAt = now;
    o->arriveAt = now + Delay();
    Mail_Delete(i);
    Save_Write();
    return NULL;
}
