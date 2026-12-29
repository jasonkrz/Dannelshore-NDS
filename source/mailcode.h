// Mail codes (docs/ROADMAP.md "Mail codes"): one plain item sent to a FRIEND's DS as an 18-character
// code read out loud (no link cable, no Wi-Fi). The Mail page's Code tab makes and redeems them (ui_mail.c).
//
// - The friend reads out their 4-character post code (from their hero id); the sender types it in, picks a bag
//   stack + count and gets the code. The item leaves the bag at once (the code IS the parcel; save written).
// - The code holds: item hash 32 + count 10 + sender id 16 (hero id & 0xFFFF) + serial 12 + version 4, and a
//   16-bit CRC keyed with a game secret AND the recipient's post code: typos fail, and so does any other hero.
// - Redeeming notes (sender id, serial) in a ring: the same code twice is refused.
// - Plain items only (v1): gear with scroll upgrades / crafted bonuses and starred items are refused.
// The algorithm is mirrored by tools/mailcode.py (encode / decode / selftest); change both together.
#pragma once
#include <nds.h>

#define MCODE_LEN      18           // characters in a code (90 bits, Crockford base32)
#define MCODE_POST_LEN 4            // characters in a post code (20 bits)
#define MCODE_VERSION  1            // the code's 4-bit version (a later one could carry upgraded gear)
#define MCODE_MAX_COUNT 1023        // 10 bits
#define MCODE_RING     128          // redeemed (sender, serial) pairs remembered
#define MCODE_SENT     4            // codes you made, kept so you can read them out again

typedef struct { u32 item; u16 count, serial; u32 post; } MailCodeSent;      // 12 B
typedef struct {
    u16 serial;                     // codes made so far (the low 12 bits go in the next code)
    u8 ringHead, sentHead;          // next ring entry / next sent entry
    u32 redeemed[MCODE_RING];       // 1 << 31 | sender << 12 | serial (0 = free)
    MailCodeSent sent[MCODE_SENT];  // the last codes you made (count 0 = free)
} MailCodeSave;                     // 564 B (save v42)

typedef struct { u8 ver; u32 item; u16 count, sender, serial; } MailCodeFields;

// ---- the codec (no game state)
enum { MCODE_OK, MCODE_BAD_CHAR, MCODE_BAD_LEN, MCODE_BAD_CHECK, MCODE_BAD_VERSION };
u32 MailCode_PostOf(u32 heroId);                                    // 20-bit post code of a hero id
void MailCode_PostText(u32 post, char out[MCODE_POST_LEN + 1]);
bool MailCode_ParsePost(const char *s, u32 *post);                  // 4 characters (case / O / I / L forgiven)
void MailCode_Encode(const MailCodeFields *f, u32 post, char out[MCODE_LEN + 1]);
int MailCode_Decode(const char *code, u32 post, MailCodeFields *f);
void MailCode_Group(const char *code, char *out, int n);            // "ABCDEF GHJKMN PQRSTV"

// ---- the game
void MailCode_MyPost(char out[MCODE_POST_LEN + 1]);                 // this hero's post code
const char *MailCode_CanSend(u8 tab, u8 idx);                       // NULL = that bag stack can go by code
// Takes count of that stack out of the bag, writes the save, fills out (18 chars). NULL = done, else why not.
const char *MailCode_Make(u8 tab, u8 idx, u16 count, const char *post, char out[MCODE_LEN + 1]);
// The item goes into the bag (all of it or nothing), the save is written. NULL = done, else why not.
const char *MailCode_Redeem(const char *code, u16 *item, u16 *count);
int MailCode_SentCount(void);
// i = 0 newest. The code again + what it carried and for whom.
bool MailCode_Sent(int i, char code[MCODE_LEN + 1], u16 *item, u16 *count, char post[MCODE_POST_LEN + 1]);
void MailCode_Capture(MailCodeSave *out);
void MailCode_Apply(const MailCodeSave *in);
