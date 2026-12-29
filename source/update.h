// Check for updates over Wi-Fi (docs/PATCHING.md).
//
// The server is plain HTTP: the base URL is the first line of <drive>:/dannelshore/update_url.txt, else version.h's
// UPDATE_DEFAULT_URL. Under it the game asks for patch.txt (patch.h's manifest, with a "rom" line when a newer .nds
// exists), then the listed files. A content update downloads into dannelshore/patch.new/ and is swapped in at the next
// boot (Patch_Init); a new .nds downloads beside the running one as <name>_new.nds (the two share the save). A code
// update with a "delta" line for this ROM downloads only the delta and builds <name>_new.nds from it (romdelta.h), which
// takes the running ROM's name at the next start. Every download first checks the SD card has room for it.
//
// The network side runs in a cothread (dswifi's lwIP needs the main thread to yield): call Update_Tick once a frame
// wherever a check can be running (the game loop, the title), and wait for the vblank with Update_WaitVBlank in loops
// that have nothing else to do. Wi-Fi is the console's own (WFC) settings; DSi-mode WPA2 when the console has it.
#pragma once
#include <nds.h>
#include <stddef.h>

typedef enum {
    UPD_IDLE,            // no check yet
    UPD_CHECKING,        // joining Wi-Fi / asking the server
    UPD_UP_TO_DATE,
    UPD_AVAILABLE,       // a content update for this ROM (Update_Download)
    UPD_ROM_AVAILABLE,   // a newer .nds (Update_Download)
    UPD_DOWNLOADING,
    UPD_READY,           // content update downloaded: in use from the next start
    UPD_ROM_READY,       // the new .nds is on the SD card (Update_RomName)
    UPD_FAILED,          // Update_Line says why
} UpdState;

bool Update_HasServer(void);        // update_url.txt names an http:// server
bool Update_ServerFrom(const char *file, const char *def, char *out, size_t n);    // <root>/<file>'s address, else def

// sending a bug report in parts (report.c). Start (Wi-Fi on, the song out of memory), then once READY fill PostBuf
// (16 KB) and Post; OK: the reply's first line, then the next Post. End turns Wi-Fi off.
enum { POST_JOINING, POST_READY, POST_SENDING, POST_OK, POST_FAILED };
bool Update_PostStart(const char *url);     // false: an update is running, or no memory
u8 *Update_PostBuf(void);
void Update_Post(const char *path, const char *head, u32 n);
int Update_PostState(int *code, const char **reply, const char **err);     // code: HTTP, 0 = no answer; err: failed for good
void Update_PostEnd(void);
void Update_Check(void);            // starts a check (no-op while one runs)
void Update_Download(void);         // after UPD_AVAILABLE / UPD_ROM_AVAILABLE
void Update_Stop(void);             // Wi-Fi off, after any check or download still running
void Update_Tick(void);             // once a frame
void Update_WaitVBlank(void);
void Update_Suspend(void);          // before the console sleeps: the radio off (any check or download stops)
void Update_Resume(void);           // after it wakes: the radio back on       // swiWaitForVBlank, letting the network run meanwhile when it's busy

UpdState Update_State(void);
void Update_Alone(void);            // (updater.h) nothing else runs any more: the song goes and never comes back
bool Update_IsDelta(void);          // UPD_ROM_AVAILABLE is a small ROM delta, not a whole .nds
void Update_Deferred(const char *line);     // the update waits for the next start: Wi-Fi off, the line says so
bool Update_Busy(void);             // checking or downloading
const char *Update_Line(void);      // the state in a few words ("Up to date", "1.0.4 available: 3 files, 120 KB")
const char *Update_ServerVersion(void);   // what the server offers ("" before a check answers)
const char *Update_RomName(void);   // the new .nds's file name (UPD_ROM_AVAILABLE / UPD_ROM_READY)
int Update_Percent(void);           // downloading: 0..100
// (1.0.21) the connection, step by step (Wi-Fi joined, IP address, server name, server answered): i 0..3. Returns
// 0 not reached, 1 working, 2 ok, 3 failed (-1: no such step); name and info ("signal 3/4", "192.168.1.20") filled.
int Update_NetStep(int i, const char **name, const char **info);
const char *Update_FreeLine(void);  // "SD card: 3.1 GB free" ("" when the card can't say); asked once, then after
                                    // each download
