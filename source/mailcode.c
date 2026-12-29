// Mail codes (mailcode.h). The bit layout, CRC and keystream must match tools/mailcode.py exactly:
//
//   code (90 bits, MSB first) = W (74) | CHECK (16), written as 18 Crockford base32 characters
//   P (74)  = ver 4 | item hash 32 | count 10 | sender 16 | serial 12
//   CHECK   = CRC-16/CCITT (poly 0x1021, init 0xFFFF) fed a bit at a time, MSB first: kSecret's bytes, P, post (20)
//   W       = P xor keystream(CHECK) (xorshift32), so neighbouring serials don't give look-alike codes
#include "mailcode.h"
#include <stdio.h>
#include <string.h>

#include "enhance.h"
#include "inventory.h"
#include "loadout.h"
#include "mail.h"
#include "save.h"
#include "ui_common.h"
#include "gen/assets.h"

static const char kAlpha[33] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
static const char kSecret[] = "Dannelshore post 2026";
#define P_BITS 74
#define CODE_BITS (5 * MCODE_LEN)

static MailCodeSave sCodes;

// ------------------------------------------------------------------ codec

u32 MailCode_PostOf(u32 heroId) { return (heroId * 0x9E3779B1u) >> 12; }

static void Put(u8 *bits, int *at, u32 v, int n)
{
    for (int i = n - 1; i >= 0; i--)
        bits[(*at)++] = (u8)((v >> i) & 1);
}

static u32 Get(const u8 *bits, int *at, int n)
{
    u32 v = 0;
    while (n--)
        v = v << 1 | bits[(*at)++];
    return v;
}

static u16 CrcBit(u16 c, u8 b)
{
    u8 top = (u8)(c >> 15);
    c = (u16)(c << 1);
    return (top ^ b) ? (u16)(c ^ 0x1021) : c;
}

static u16 CheckOf(const u8 *p, u32 post)
{
    u16 c = 0xFFFF;
    for (const char *s = kSecret; *s; s++)
        for (int i = 7; i >= 0; i--)
            c = CrcBit(c, (u8)(((u8)*s >> i) & 1));
    for (int i = 0; i < P_BITS; i++)
        c = CrcBit(c, p[i]);
    for (int i = 19; i >= 0; i--)
        c = CrcBit(c, (u8)((post >> i) & 1));
    return c;
}

static void Whiten(u8 *p, u16 check)            // p ^= the keystream (its own inverse)
{
    u32 s = (u32)check * 0x9E3779B1u ^ 0x5EC2E7A1u;
    if (!s)
        s = 1;
    for (int i = 0; i < P_BITS; i += 32) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        for (int k = 0; k < 32 && i + k < P_BITS; k++)
            p[i + k] ^= (u8)((s >> (31 - k)) & 1);
    }
}

static int Digit(char ch)                       // Crockford: case-free, O = 0, I / L = 1; -1 bad, -2 skip
{
    if (ch == ' ' || ch == '-')
        return -2;
    if (ch >= 'a' && ch <= 'z')
        ch = (char)(ch - 32);
    if (ch == 'O')
        ch = '0';
    if (ch == 'I' || ch == 'L')
        ch = '1';
    const char *at = ch ? strchr(kAlpha, ch) : NULL;
    return at ? (int)(at - kAlpha) : -1;
}

void MailCode_PostText(u32 post, char out[MCODE_POST_LEN + 1])
{
    for (int i = 0; i < MCODE_POST_LEN; i++)
        out[i] = kAlpha[(post >> (5 * (MCODE_POST_LEN - 1 - i))) & 31];
    out[MCODE_POST_LEN] = 0;
}

bool MailCode_ParsePost(const char *s, u32 *post)
{
    u32 v = 0;
    int n = 0;
    for (; s && *s; s++) {
        int d = Digit(*s);
        if (d == -2)
            continue;
        if (d < 0 || n >= MCODE_POST_LEN)
            return false;
        v = v << 5 | (u32)d;
        n++;
    }
    if (n != MCODE_POST_LEN)
        return false;
    *post = v;
    return true;
}

void MailCode_Encode(const MailCodeFields *f, u32 post, char out[MCODE_LEN + 1])
{
    u8 bits[CODE_BITS];
    int at = 0;
    Put(bits, &at, f->ver, 4);
    Put(bits, &at, f->item, 32);
    Put(bits, &at, f->count, 10);
    Put(bits, &at, f->sender, 16);
    Put(bits, &at, f->serial, 12);
    u16 check = CheckOf(bits, post);
    Whiten(bits, check);
    Put(bits, &at, check, 16);
    at = 0;
    for (int i = 0; i < MCODE_LEN; i++)
        out[i] = kAlpha[Get(bits, &at, 5)];
    out[MCODE_LEN] = 0;
}

int MailCode_Decode(const char *code, u32 post, MailCodeFields *f)
{
    u8 bits[CODE_BITS];
    int n = 0, at = 0;
    for (; code && *code; code++) {
        int d = Digit(*code);
        if (d == -2)
            continue;
        if (d < 0)
            return MCODE_BAD_CHAR;
        if (n >= MCODE_LEN)
            return MCODE_BAD_LEN;
        Put(bits, &at, (u32)d, 5);
        n++;
    }
    if (n != MCODE_LEN)
        return MCODE_BAD_LEN;
    at = P_BITS;
    u16 check = (u16)Get(bits, &at, 16);
    Whiten(bits, check);
    if (CheckOf(bits, post) != check)
        return MCODE_BAD_CHECK;
    at = 0;
    f->ver = (u8)Get(bits, &at, 4);
    f->item = Get(bits, &at, 32);
    f->count = (u16)Get(bits, &at, 10);
    f->sender = (u16)Get(bits, &at, 16);
    f->serial = (u16)Get(bits, &at, 12);
    return f->ver == MCODE_VERSION && f->count ? MCODE_OK : MCODE_BAD_VERSION;
}

void MailCode_Group(const char *code, char *out, int n)
{
    int o = 0;
    for (int i = 0; code[i] && o < n - 1; i++) {
        if (i && i % 6 == 0 && o < n - 2)
            out[o++] = ' ';
        out[o++] = code[i];
    }
    out[o] = 0;
}

// ------------------------------------------------------------------ the game

static u32 MyPost(void) { return MailCode_PostOf(Post_HeroId()); }

void MailCode_MyPost(char out[MCODE_POST_LEN + 1]) { MailCode_PostText(MyPost(), out); }

static u16 ItemOf(u32 hash)
{
    for (int i = 0; hash && i < ITEM_COUNT; i++)
        if (gItemHash[i] == hash)
            return (u16)i;
    return ITEM_NONE;
}

const char *MailCode_CanSend(u8 tab, u8 idx)
{
    if (tab >= INV_TABS || idx >= gInv.capacity[tab] || gInv.slot[tab][idx].item == ITEM_EMPTY || !gInv.slot[tab][idx].count)
        return "Pick something from your bag";
    u16 it = gInv.slot[tab][idx].item;
    if (Loadout_Holds(it, Inv_Enh(tab, idx)) >= 0)
        return "A loadout uses that piece";
    if (!Enh_Empty(Inv_Enh(tab, idx)))
        return "Upgraded or crafted gear can't go by code: send it by letter";
    if (gItems[it].stars)
        return "Starred items can't go by code yet";
    return NULL;
}

const char *MailCode_Make(u8 tab, u8 idx, u16 count, const char *post, char out[MCODE_LEN + 1])
{
    const char *why = MailCode_CanSend(tab, idx);
    if (why)
        return why;
    u32 to;
    if (!post || !MailCode_ParsePost(post, &to))
        return "Type your friend's post code (4 characters)";
    if (to == MyPost())
        return "That's your own post code";
    if (!Post_HeroId())
        return "The post doesn't know you yet: try again";
    ItemStack *st = &gInv.slot[tab][idx];
    if (!count || count > st->count || count > MCODE_MAX_COUNT)
        return "Pick how many (up to 1,023)";
    sCodes.serial++;
    MailCodeFields f = { MCODE_VERSION, gItemHash[st->item], count, (u16)(Post_HeroId() & 0xFFFF),
                         (u16)(sCodes.serial & 0xFFF) };
    MailCode_Encode(&f, to, out);
    MailCodeSent *s = &sCodes.sent[sCodes.sentHead % MCODE_SENT];
    *s = (MailCodeSent){ f.item, f.count, f.serial, to };
    sCodes.sentHead = (u8)((sCodes.sentHead + 1) % MCODE_SENT);
    Inv_RemoveAt(tab, idx, count);
    Save_Write();                                   // the item leaves and the code is noted in one write
    return NULL;
}

const char *MailCode_Redeem(const char *code, u16 *item, u16 *count)
{
    MailCodeFields f;
    switch (MailCode_Decode(code, MyPost(), &f)) {
    case MCODE_OK:
        break;
    case MCODE_BAD_LEN:
        return "A code has 18 characters";
    case MCODE_BAD_CHAR:
        return "That isn't a code";
    case MCODE_BAD_VERSION:
        return "A code from a newer game: update to redeem it";
    default:
        return "That code doesn't work: check each letter (it opens for one post code only)";
    }
    u32 key = 1u << 31 | (u32)f.sender << 12 | f.serial;
    for (int i = 0; i < MCODE_RING; i++)
        if (sCodes.redeemed[i] == key)
            return "You've already redeemed that code";
    u16 it = ItemOf(f.item);
    if (it == ITEM_NONE)
        return "That item isn't in this version of the game";
    if (Inv_Room(it) < f.count)
        return "Make room in your bag first";
    Inv_Add(it, f.count);
    sCodes.redeemed[sCodes.ringHead % MCODE_RING] = key;
    sCodes.ringHead = (u8)((sCodes.ringHead + 1) % MCODE_RING);
    Save_Write();                                   // the item arrives and the code is spent in one write
    if (item)
        *item = it;
    if (count)
        *count = f.count;
    return NULL;
}

int MailCode_SentCount(void)
{
    int n = 0;
    for (int i = 0; i < MCODE_SENT; i++)
        n += sCodes.sent[i].count != 0;
    return n;
}

bool MailCode_Sent(int i, char code[MCODE_LEN + 1], u16 *item, u16 *count, char post[MCODE_POST_LEN + 1])
{
    if (i < 0 || i >= MailCode_SentCount())
        return false;
    const MailCodeSent *s = &sCodes.sent[(sCodes.sentHead + MCODE_SENT - 1 - i) % MCODE_SENT];
    MailCodeFields f = { MCODE_VERSION, s->item, s->count, (u16)(Post_HeroId() & 0xFFFF), s->serial };
    MailCode_Encode(&f, s->post, code);
    if (item)
        *item = ItemOf(s->item);
    if (count)
        *count = s->count;
    if (post)
        MailCode_PostText(s->post, post);
    return true;
}

void MailCode_Capture(MailCodeSave *out) { *out = sCodes; }

void MailCode_Apply(const MailCodeSave *in)
{
    sCodes = *in;
    sCodes.ringHead %= MCODE_RING;
    sCodes.sentHead %= MCODE_SENT;
}
