// Check for updates over Wi-Fi: see update.h and docs/PATCHING.md.
//
// Two halves. The worker cothread only talks to the network: it joins the WFC access point, then serves one HTTP GET at
// a time into a small buffer (non-blocking sockets, so every wait is bounded and can be stopped). The main thread does
// everything else in Update_Tick: it reads the manifest, writes the downloaded bytes to the SD card, checks the CRCs
// and swaps files into place. Keeping the SD card on one thread means the FAT driver is never entered twice at once.
#include "update.h"
#include <dswifi9.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include "patch.h"
#include "log.h"
#include "watchdog.h"
#include "romdelta.h"
#include "version.h"
#include "music.h"
#include "sfx.h"

#ifndef ROM_NAME
#define ROM_NAME "dannelshore"          // (the Makefile passes NAME)
#endif

#define WIFI_WAIT_FRAMES  (60 * 25)     // joining the access point (1.0.21: was 15 s, a 3DS needed spamming)
#define IP_WAIT_FRAMES    (60 * 15)     // (1.0.21) then an IP address from the router (DHCP)
#define DNS_TRIES         6             // (1.0.21) the server's name, asked again a second apart
#define GET_TRIES         3             // (1.0.21) a request that got nothing back at all, made again
#ifndef RAM_SLACK
#define RAM_SLACK         (384 * 1024)  // heap left over when a delta downloads into RAM (test builds: -D)
                                        // (1 MB -> 384 KB, with the song out of RAM during an update)
#endif
#define ALONE_SLACK       (128 * 1024)  // the same on the Updating screen: only Wi-Fi needs any
#define IDLE_FRAMES       (60 * 10)     // no byte in or out this long: the server isn't answering
#define STREAM_BYTES      16384         // worker -> main hand-over buffer
#define MANIFEST_BYTES    (128 * 1024)  // the longest patch.txt; its buffer grows from MANIFEST_FIRST
#define MANIFEST_FIRST    4096          // (128 KB at once was more than a busy map has free)
#define COPY_BYTES        STREAM_BYTES  // a reused local file is copied this much a frame (through sStream)
#define MAX_FILES         4096
#define OFFER_FRAMES      (60 * 120)    // Wi-Fi stays up this long for the Download button
#define SPACE_MARGIN      (2u * 1024 * 1024)    // free space kept on top of what a download needs

// ------------------------------------------------------------------ worker (network only)

enum { REQ_NONE, REQ_PENDING, REQ_RUNNING, REQ_DONE, REQ_FAILED };
enum { ERR_NONE, ERR_NO_WIFI, ERR_NO_HOST, ERR_NO_ANSWER, ERR_TIMEOUT, ERR_HTTP, ERR_BAD_DATA, ERR_SD, ERR_MEMORY,
       ERR_STOPPED };

static cothread_t sWorker = -1;         // made once, never ends (see Worker)
static bool sSession;                   // main: a session is running (until the worker reports it done)
static volatile bool sQuit;             // main -> worker: wind down (Wi-Fi off)
static volatile s8 sWifi;               // worker: 0 joining, 1 up, -1 failed
static volatile u8 sReq;                // REQ_*
static volatile u8 sReqErr;
static volatile u16 sHttpCode;
static volatile bool sReqCancel;        // main -> worker: drop the current GET
static char sReqPath[224];              // URL path of the GET (after the base prefix)
static volatile u32 sReqFrom;           // the GET picks up at this byte ("Range: bytes=N-"; 0 = all)
static volatile u32 sLen;               // Content-Length (0 = not sent)
static u8 *sStream;                     // STREAM_BYTES, from the first check on (16 KB the game never had otherwise)
static volatile u32 sFill;              // bytes waiting in sStream for the main thread
static u32 sPostLen;                    // (bug reports) the request is a POST of this many bytes of sStream (0: a GET)
static char sPostHead[80];              // its own header lines
static char sReply[48];                 // the first line that came back

static char sHost[64], sPrefix[128];
static u16 sPort = 80;
static struct sockaddr_in sAddr;
static bool sResolved;
static bool sNetUp;                     // dswifi has been started: its threads need a turn every frame from now on

static volatile u32 sFrames;            // counted by Update_Tick (the worker's time limits)

// (on a 3DS: "kept spamming update until it got 'no update server' then got the download ... Is there
// a way to visualize network connectivity / check for these things before downloading") the connection, step by
// step: the worker marks each one, the Sync page lists them and Update_Line names the step a check is on or failed at.
enum { NS_JOIN, NS_IP, NS_DNS, NS_SERVER, NS_COUNT };
enum { NSS_NOT, NSS_WORKING, NSS_OK, NSS_FAILED };
static volatile u8 sNetSt[NS_COUNT];
static char sNetInfo[NS_COUNT][40];
static volatile bool sGotBody;          // the current GET has had body bytes (no blind retry then)

static void NetMark(int step, u8 st, const char *info)
{
    sNetSt[step] = st;
    if (info)
        snprintf(sNetInfo[step], sizeof sNetInfo[step], "%s", info);
}

static bool WaitFrames(int n)           // the worker sits out n frames; false = told to stop
{
    for (int f = 0; f < n; f++) {
        if (sQuit || sReqCancel)
            return false;
        cothread_yield_irq(IRQ_VBLANK);
    }
    return !sQuit && !sReqCancel;
}

// Wait for news: a message from the ARM7 (network data arrives that way; dswifi's own thread, higher priority, has
// handed it to lwIP by the time we run) or, with `frame`, the next vblank (the main thread empties sStream then).
// Never a plain cothread_yield loop: a worker that is always ready starved the main thread (melonDS:
// the download stopped at 11% and the title froze). False = stop.
//
// (a real 3DS: the 1.2.2 delta stopped at ~60% twice, nothing logged) a connection that went quiet sends
// no FIFO message, so a worker waiting only for one never woke to see its idle limit: the bar sat still for good. The
// next vblank wakes it too (once a frame, as WaitFrames: not the always-ready loop above).
static bool Pause(bool frame)
{
    cothread_yield_irq(frame ? IRQ_VBLANK : IRQ_RECV_FIFO | IRQ_VBLANK);
    return !sQuit && !sReqCancel;
}

static int Resolve(void)
{
    if (sResolved)
        return ERR_NONE;
    memset(&sAddr, 0, sizeof sAddr);
    sAddr.sin_family = AF_INET;
    sAddr.sin_port = htons(sPort);
    if (inet_aton(sHost, &sAddr.sin_addr)) {    // a numeric address: no DNS
        sResolved = true;
        NetMark(NS_DNS, NSS_OK, "numeric");
        return ERR_NONE;
    }
    NetMark(NS_DNS, NSS_WORKING, "looking up");
    for (int a = 0; a < DNS_TRIES; a++) {   // (1.0.21) the router's DNS can lag the join by a few seconds
        struct addrinfo hints = { 0 }, *res = NULL;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(sHost, NULL, &hints, &res) == 0 && res) {
            sAddr.sin_addr = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
            freeaddrinfo(res);
            sResolved = true;
            NetMark(NS_DNS, NSS_OK, "found");
            return ERR_NONE;
        }
        if (res)
            freeaddrinfo(res);
        char b[24];
        snprintf(b, sizeof b, "try %d of %d", a + 2, DNS_TRIES);
        if (a + 1 < DNS_TRIES) {
            NetMark(NS_DNS, NSS_WORKING, b);
            if (!WaitFrames(60))
                return ERR_STOPPED;
        }
    }
    NetMark(NS_DNS, NSS_FAILED, "not found");
    return ERR_NO_HOST;
}

static bool Wouldblock(void) { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS; }

// One GET into sStream. The main thread drains sStream between our frames.
static int Get(const char *path)
{
    int e = Resolve();
    if (e)
        return e;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0)
        return ERR_MEMORY;
    unsigned long one = 1;
    ioctl(s, FIONBIO, &one);
    e = ERR_NONE;
    u32 idle = sFrames;
    if (connect(s, (struct sockaddr *)&sAddr, sizeof sAddr) < 0 && !Wouldblock()) {
        closesocket(s);
        return ERR_NO_ANSWER;
    }
    char req[512], range[40] = "";
    u32 from = sReqFrom, skip = 0;      // skip: a server that ignored the range sent it all: drop what we have
    if (from)
        snprintf(range, sizeof range, "Range: bytes=%lu-\r\n", (unsigned long)from);
    int reqLen = snprintf(req, sizeof req,
                          "GET %s%s HTTP/1.0\r\nHost: %s\r\nUser-Agent: Dannelshore/" GAME_VERSION "\r\n"
                          "%sConnection: close\r\n\r\n", sPrefix, path, sHost, range);
    int sent = 0;
    while (sent < reqLen) {             // (also waits out the connect: send fails until it's up)
        int n = send(s, req + sent, (size_t)(reqLen - sent), 0);
        if (n > 0) {
            sent += n;
            idle = sFrames;
        } else if (n < 0 && !Wouldblock() && errno != ENOTCONN) {
            e = ERR_NO_ANSWER;
            break;
        }
        if (!Pause(false)) { e = ERR_STOPPED; break; }
        if (sFrames - idle > IDLE_FRAMES) { e = ERR_NO_ANSWER; break; }
    }
    char head[1024];
    int headLen = 0;
    bool inBody = false;
    u32 got = 0;
    sLen = 0;
    idle = sFrames;
    while (!e) {
        if (inBody && sFill == STREAM_BYTES) {  // full: the main thread empties it next frame
            if (!Pause(true)) { e = ERR_STOPPED; break; }
            continue;
        }
        u8 *dst = inBody ? sStream + sFill : (u8 *)head + headLen;
        u32 room = inBody ? STREAM_BYTES - sFill : sizeof head - 1 - (u32)headLen;
        if (!inBody && !room) { e = ERR_BAD_DATA; break; }
        int n = recv(s, dst, room, 0);
        if (n == 0)
            break;                      // the server closed: done
        if (n < 0) {
            if (!Wouldblock()) { e = ERR_NO_ANSWER; break; }
            if (!Pause(false)) { e = ERR_STOPPED; break; }
            if (sFrames - idle > IDLE_FRAMES) { e = ERR_TIMEOUT; break; }
            continue;
        }
        idle = sFrames;
        if (inBody) {
            got += (u32)n;
            if (skip) {                 // (the start we already have)
                u32 d = skip < (u32)n ? skip : (u32)n;
                memmove(dst, dst + d, (u32)n - d);
                n -= (int)d;
                skip -= d;
            }
            sFill += (u32)n;
        } else {
            headLen += n;
            head[headLen] = 0;
            char *end = strstr(head, "\r\n\r\n");
            if (!end)
                continue;
            int code = 0;
            if (sscanf(head, "HTTP/%*s %d", &code) != 1) { e = ERR_BAD_DATA; break; }
            sHttpCode = (u16)code;
            if (!(code == 200 || (code == 206 && from))) { e = ERR_HTTP; break; }
            if (code == 200)
                skip = from;
            for (char *p = head; p < end; p++)
                if ((p == head || p[-1] == '\n') && !strncasecmp(p, "Content-Length:", 15))
                    sLen = (u32)strtoul(p + 15, NULL, 10);
            inBody = true;
            sGotBody = true;
            u32 rest = (u32)(head + headLen - (end + 4));       // body bytes that came with the headers
            got = rest;
            u32 d = skip < rest ? skip : rest;
            skip -= d;
            memcpy(sStream, end + 4 + d, rest - d);
            sFill = rest - d;
        }
        if (inBody && sLen && got >= sLen)
            break;
    }
    if (!e && (!inBody || (sLen && got != sLen)))
        e = ERR_NO_ANSWER;              // cut off
    closesocket(s);
    return e;
}

// One POST (a part of a bug report, report.c): the body is sPostLen bytes of sStream, the answer one short line. sHttpCode
// says how it went, ERR_HTTP for anything but 200.
static int Post(const char *path)
{
    int e = Resolve();
    if (e)
        return e;
    sHttpCode = 0;
    sReply[0] = 0;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0)
        return ERR_MEMORY;
    unsigned long one = 1;
    ioctl(s, FIONBIO, &one);
    if (connect(s, (struct sockaddr *)&sAddr, sizeof sAddr) < 0 && !Wouldblock()) {
        closesocket(s);
        return ERR_NO_ANSWER;
    }
    char b[640];
    int len = snprintf(b, sizeof b,
                       "POST %s%s HTTP/1.0\r\nHost: %s\r\nUser-Agent: Dannelshore/" GAME_VERSION "\r\n"
                       "Content-Type: application/octet-stream\r\nContent-Length: %lu\r\n%sConnection: close\r\n\r\n",
                       sPrefix, path, sHost, (unsigned long)sPostLen, sPostHead);
    if (len >= (int)sizeof b) {
        closesocket(s);
        return ERR_BAD_DATA;
    }
    int all = len + (int)sPostLen, sent = 0, got = 0;
    u32 idle = sFrames;
    e = ERR_NONE;
    while (sent < all) {
        int left = sent < len ? len - sent : all - sent;
        int n = send(s, sent < len ? b + sent : (const char *)sStream + (sent - len), (size_t)(left > 1400 ? 1400 : left), 0);
        if (n > 0) {
            sent += n;
            idle = sFrames;
            continue;                   // as much as the stack takes
        }
        if (n < 0 && !Wouldblock() && errno != ENOTCONN)
            break;                      // (a server that refuses early answers and closes: read what it said)
        if (!Pause(false)) { e = ERR_STOPPED; break; }
        if (sFrames - idle > IDLE_FRAMES) { e = ERR_NO_ANSWER; break; }
    }
    idle = sFrames;
    while (!e && got < (int)sizeof b - 1) {
        int n = recv(s, b + got, sizeof b - 1 - (size_t)got, 0);
        if (n == 0)
            break;
        if (n < 0) {
            if (!Wouldblock())
                break;
            if (!Pause(false)) { e = ERR_STOPPED; break; }
            if (sFrames - idle > IDLE_FRAMES) { e = ERR_TIMEOUT; break; }
            continue;
        }
        got += n;
        idle = sFrames;
    }
    closesocket(s);
    if (e)
        return e;
    b[got] = 0;
    int code = 0;
    char *body = strstr(b, "\r\n\r\n");
    if (sscanf(b, "HTTP/%*s %d", &code) != 1 || (code == 200 && !body))
        return ERR_NO_ANSWER;
    sHttpCode = (u16)code;
    sGotBody = true;
    snprintf(sReply, sizeof sReply, "%.*s", (int)strcspn(body ? body + 4 : "", "\r\n"), body ? body + 4 : "");
    return code == 200 ? ERR_NONE : ERR_HTTP;
}

// One session: Wi-Fi on, GETs until told to stop, Wi-Fi off
static void Session(void)
{
    if (Wifi_CheckInit()) {
        // (a later session: the library stays initialised, see out:) (a later session never joined the access
        // point, "No Wi-Fi connection" until a restart, worst after the lid had turned the radio off: the library is
        // put back in Internet mode, and waited for, before connecting)
        Wifi_EnableWifi();
        Wifi_InternetMode();
        for (int f = 0; f < 120 && !Wifi_LibraryModeReady() && !sQuit; f++)
            cothread_yield_irq(IRQ_VBLANK);
    } else if (!Wifi_InitDefault(INIT_ONLY | WIFI_ATTEMPT_DSI_MODE)) {
        sWifi = -1;
        return;
    }
    for (int i = 0; i < NS_COUNT; i++)
        NetMark(i, NSS_NOT, "");
    NetMark(NS_JOIN, NSS_WORKING, "joining");
    Wifi_AutoConnect();                 // the access points saved in the console's Wi-Fi settings
    bool again = false;                 // (1.0.21) one more AutoConnect after a "cannot connect"
#ifdef DEBUG_WIFI_LOG
    int lastSt = -1;
#endif
    for (int f = 0;; f++) {
        int st = Wifi_AssocStatus();
#ifdef DEBUG_WIFI_LOG
        if (st != lastSt) {             // (test builds, melonDS: a log line from the worker; never on hardware)
            Log("wifi: frame %d status %d (mode ready %d)", f, st, (int)Wifi_LibraryModeReady());
            lastSt = st;
        }
#endif
        if (st == ASSOCSTATUS_ASSOCIATED)
            break;
        // (the first second's "cannot connect" can be the last session's, before the new attempt shows)
        if (st == ASSOCSTATUS_CANNOTCONNECT && f > 60 && !again) {
            again = true;               // (1.0.21) a 3DS's first try often fails: once more before giving up
            NetMark(NS_JOIN, NSS_WORKING, "trying again");
            Wifi_AutoConnect();
        } else if ((st == ASSOCSTATUS_CANNOTCONNECT && f > 180) || f > WIFI_WAIT_FRAMES || sQuit) {
            NetMark(NS_JOIN, NSS_FAILED, st == ASSOCSTATUS_CANNOTCONNECT ? "couldn't join" : "no answer");
            sWifi = -1;
            goto out;
        }
        cothread_yield_irq(IRQ_VBLANK);
    }
    {
        int r = Wifi_GetData(WIFIGETDATA_RSSI, 0, NULL), bars;   // DS: 0..255; DSi: dBm
        bars = r < 0 ? (r >= -55 ? 4 : r >= -65 ? 3 : r >= -75 ? 2 : 1) : 1 + (r > 255 ? 255 : r) * 3 / 255;
        char b[24];
        snprintf(b, sizeof b, "signal %d/4", bars);
        NetMark(NS_JOIN, NSS_OK, b);
    }
    // (1.0.21) associated isn't online: wait for the router's DHCP to hand out an address (a 3DS asked the server's
    // name before it had one: "Update server not found" until the button was pressed again and again)
    NetMark(NS_IP, NSS_WORKING, "waiting");
    for (int f = 0;; f++) {
        u32 ip = Wifi_GetIP();
        if (ip && ip != 0xFFFFFFFFu) {
            char b[24];
            snprintf(b, sizeof b, "%lu.%lu.%lu.%lu", (unsigned long)(ip & 255), (unsigned long)(ip >> 8 & 255),
                     (unsigned long)(ip >> 16 & 255), (unsigned long)(ip >> 24));
            NetMark(NS_IP, NSS_OK, b);
            break;
        }
        if (f > IP_WAIT_FRAMES || sQuit) {
            NetMark(NS_IP, NSS_FAILED, "none from the router");
            sWifi = -1;
            goto out;
        }
        cothread_yield_irq(IRQ_VBLANK);
    }
    sWifi = 1;
    while (!sQuit) {
        if (sReq == REQ_PENDING) {
            sReq = REQ_RUNNING;
            sReqCancel = false;
            if (sNetSt[NS_SERVER] != NSS_OK)
                NetMark(NS_SERVER, NSS_WORKING, "asking");
            int e = ERR_NONE;
            for (int a = 0; a < GET_TRIES; a++) {   // (1.0.21) nothing back at all: ask again, a second later
                sGotBody = false;
                e = sPostLen ? Post(sReqPath) : Get(sReqPath);
                if (!(e == ERR_NO_HOST || e == ERR_NO_ANSWER) || sGotBody || a + 1 == GET_TRIES || !WaitFrames(60))
                    break;
            }
            if (!e || sGotBody || e == ERR_HTTP)
                NetMark(NS_SERVER, NSS_OK, e == ERR_HTTP ? "answered with an error" : "answered");
            else if (e != ERR_STOPPED)
                NetMark(NS_SERVER, NSS_FAILED, e == ERR_NO_HOST ? "not found" : e == ERR_TIMEOUT ? "stopped answering"
                        : "no answer");
            sReqErr = (u8)e;
            sReq = e ? REQ_FAILED : REQ_DONE;
        }
        cothread_yield_irq(IRQ_VBLANK);
    }
out:
    // Radio off, library kept: dswifi 1.24's Wifi_Deinit can't stop lwIP (it calls libndsCrash, "DSWifi can't be
    // disabled if lwIP is active"), so the next check reuses the initialised library (Wifi_EnableWifi above).
    Wifi_DisconnectAP();
}

// The worker lives for the rest of the run, parked between sessions: in this libnds a cothread that ended and was
// cothread_deleted took the key and touch input with it (melonDS: the title stopped answering).
static volatile bool sSessionGo, sSessionDone;
static int Worker(void *arg)
{
    (void)arg;
    for (;;) {
        while (!sSessionGo)
            cothread_yield_irq(IRQ_VBLANK);
        sSessionGo = false;
        Session();
        sSessionDone = true;
    }
    return 0;
}

// ------------------------------------------------------------------ main thread

typedef enum { PH_NONE, PH_WIFI, PH_MANIFEST, PH_FILES, PH_ROM, PH_DELTA, PH_BUILD, PH_SAVE, PH_VERIFY,
               PH_POST } Phase;
typedef struct { char *rel; u32 size, crc; } Want;

static UpdState sState;
static Phase sPhase;
static char sLine[160];
static char sSrvVer[24], sSrvBase[24], sRomVer[24], sRomFile[64], sRomName[64];
static u32 sRomSize, sRomCrc;
static char *sMan;                      // patch.txt as downloaded
static u32 sManLen, sManCap;
static Want *sWant;
static int sWantN, sWantI;
static u32 sTotal, sDone;               // download bytes: all / so far
static FILE *sOut;                      // the file being written
static char sOutPath[256];
static u32 sOutCrc, sOutLen;
static FILE *sCopyIn;                   // a file reused from the current patch
static int sNeedFiles;
static u32 sIdle;
static u32 sNeedBytes;

// a ROM delta (romdelta.h): the server's "delta" line that fits the ROM on the card
typedef struct {
    char ver[24], file[96];
    u32 size, crc, toSize, toCrc;
} Delta;
static Delta sDl;
static bool sIsDelta;                   // the offer (UPD_ROM_AVAILABLE) is sDl, not the whole .nds
static bool sDeltaFailed;               // a delta build failed this run: offer the whole .nds instead
static char sDlSrc[256];                // the ROM the delta reads (the running one)
static char sDlNew[256], sDlFinal[256]; // the built ROM, and the name it takes at the next start
static char sDlPath[96];                // the downloaded delta
static bool sMineKnown;
static u32 sMySize, sMyHead;            // the ROM on the card: its size and header CRC (RomDelta_Identify)
// (1.0.21, a real 3DS in DSi mode: three delta downloads stopped dead at 1-68 %, nothing logged; the same download
// in melonDS's DS mode finished) a delta comes down into RAM, Wi-Fi goes off, and only then is it written to the card:
// the radio and the SD card are never busy at once. Without the RAM (DS mode: ~1 MB free) it streams to the card.
static u8 *sRam;
static u32 sRamPos;                     // PH_SAVE: bytes of sRam written to the card so far
static u32 sSpeedFrom;                  // the frame the current download started (KB/s on the line)
static u8 sResumes;                     // times this download picked up after a drop (TryResume)
static u8 sTenth;                       // the last 10% step logged
// a download or install runs with the song out of RAM (music.c Music_Hold: its 200-290 KB module is the biggest
// thing the heap holds that nothing needs meanwhile); it comes back when the update ends, however it ends.
static bool sHeld;                      // the song was let go for this update
static s32 sHeldMod = -1;               // the one that was playing (the title's; in the world music.c picks again)
static bool sAlone;                     // the Updating screen (updater.h): the heap is the update's
static u32 sMinLargestKb;               // the install's lowest largest free block (the log's peak)
// (a real 3DS: "The new ROM was damaged" after a delta that streamed to the card with Wi-Fi up: its CRC
// is taken over the bytes as they arrived, not as the card kept them) the delta on the card is read back and checked
// before the build, with Wi-Fi off
static FILE *sVerIn;
static u32 sVerCrc, sVerLen;

static void HeapNote(const char *when)
{
    Log("update: %s, heap free %lu KB, largest block %lu KB", when, (unsigned long)Log_HeapFreeKb(),
        (unsigned long)Log_HeapLargestKb());
}

static void HoldHeap(void)              // before a download: the song goes
{
    if (sHeld || sAlone)
        return;
    HeapNote("before the download");
    sHeldMod = Sound_MusicNow();
    Music_Hold(true);
    Sound_MusicStop();
    sHeld = true;
    HeapNote("song out of RAM");
}

void Update_Alone(void) { sAlone = true; sHeld = false; }

static void ReleaseHeap(void)           // the update is over: the song may come back
{
    if (!sHeld)
        return;
    sHeld = false;
    Music_Hold(false);
    if (sHeldMod >= 0)
        Sound_MusicPlay((u32)sHeldMod);
    sHeldMod = -1;
}

static const char *ErrText(int e)
{
    switch (e) {
    case ERR_NO_WIFI:   return sNetSt[NS_IP] == NSS_FAILED ? "No Wi-Fi connection: no IP address from the router"
                               : sNetSt[NS_JOIN] == NSS_FAILED ? "No Wi-Fi connection: couldn't join the access point"
                               : "No Wi-Fi connection";
    case ERR_NO_HOST:   return "Update server not found (DNS)";
    case ERR_NO_ANSWER: return "No answer from the update server";
    case ERR_TIMEOUT:   return "The update server stopped answering";
    case ERR_HTTP:      return NULL;    // with its code, below
    case ERR_BAD_DATA:  return "The update server sent something unreadable";
    case ERR_SD:        return "Couldn't write to the SD card";
    case ERR_MEMORY:    return "Not enough memory for the update";
    case ERR_STOPPED:   return "Update stopped";
    default:            return "Update failed";
    }
}

static void CloseOut(bool keep)
{
    if (sOut) {
        fclose(sOut);
        sOut = NULL;
        if (!keep)
            remove(sOutPath);
    }
    if (sCopyIn) {
        fclose(sCopyIn);
        sCopyIn = NULL;
    }
}

static void FreeWants(void)
{
    for (int i = 0; i < sWantN; i++)
        free(sWant[i].rel);
    free(sWant);
    sWant = NULL;
    sWantN = sWantI = 0;
}

static void FailText(const char *why);

static void Fail(int e)
{
    char b[72];
    if (e == ERR_HTTP)
        snprintf(b, sizeof b, "Update server error %u", (unsigned)sHttpCode);
    else
        snprintf(b, sizeof b, "%s", ErrText(e));
    FailText(b);
}

static void FailText(const char *why)
{
    CloseOut(false);
    RomDelta_Abort();                   // (a ROM build in progress: its half-written file goes)
    if (sVerIn) {
        fclose(sVerIn);
        sVerIn = NULL;
    }
    if (sPhase == PH_DELTA || sPhase == PH_BUILD || sPhase == PH_SAVE || sPhase == PH_VERIFY)
        remove(sDlPath);
    free(sRam);
    sRam = NULL;
    snprintf(sLine, sizeof sLine, "%s", why);
    sState = UPD_FAILED;
    sPhase = PH_NONE;
    Log("update failed: %s", sLine);
    sQuit = true;                       // Wi-Fi off
    FreeWants();
    free(sMan);
    sMan = NULL;
    HeapNote("update failed");
    ReleaseHeap();
}

static void Finish(UpdState st)         // a check or download is over: Wi-Fi off
{
    Log("update: %s", st == UPD_UP_TO_DATE ? "up to date" : st == UPD_AVAILABLE ? "content update available"
        : st == UPD_ROM_AVAILABLE ? "new .nds available"
        : st == UPD_READY ? (sIsDelta ? "ROM update built" : "content update downloaded")
        : st == UPD_ROM_READY ? "new .nds downloaded" : "done");
    sState = st;
    sPhase = PH_NONE;
    sQuit = true;
    FreeWants();
    free(sMan);
    sMan = NULL;
    ReleaseHeap();
}

// ------------------------------------------------------------------ SD card space

static s64 sFree = -2;                  // bytes free on the game's drive: -2 not asked yet, -1 unknown

static void FreeRefresh(void)
{
    const char *root = Patch_Root();
    const char *colon = strchr(root, ':');
    char drive[16];
    snprintf(drive, sizeof drive, "%.*s/", colon ? (int)(colon - root + 1) : 0, root);
    struct statvfs v;
    sFree = colon && statvfs(drive, &v) == 0 ? (s64)v.f_bavail * (s64)(v.f_frsize ? v.f_frsize : v.f_bsize) : -1;
}

static void Megs(char *out, size_t n, u64 b, bool up)   // "64 MB", "3.1 GB"
{
    const u64 mb = 1024 * 1024;
    if (b >= 1024 * mb) {
        u64 t = b * 10 / (1024 * mb);
        snprintf(out, n, "%lu.%lu GB", (unsigned long)(t / 10), (unsigned long)(t % 10));
    } else {
        snprintf(out, n, "%lu MB", (unsigned long)(up ? (b + mb - 1) / mb : b / mb));
    }
}

const char *Update_FreeLine(void)
{
    static char line[32];
    if (sFree == -2)
        FreeRefresh();
    if (sFree < 0)
        return "";
    char b[16];
    Megs(b, sizeof b, (u64)sFree, false);
    snprintf(line, sizeof line, "SD card: %s free", b);
    return line;
}

static u32 FileSize(const char *path)
{
    struct stat st;
    return path[0] && stat(path, &st) == 0 ? (u32)st.st_size : 0;
}

// Room for `need` bytes (plus the margin), counting `reclaim` bytes the download deletes first. No: the line says so.
static bool RoomFor(u64 need, u64 reclaim)
{
    FreeRefresh();
    if (sFree < 0)
        return true;                    // (unknown: the writes say if it's full)
    need += SPACE_MARGIN;
    if ((u64)sFree + reclaim >= need)
        return true;
    char a[16], b[16], msg[64];
    Megs(a, sizeof a, need, true);
    Megs(b, sizeof b, (u64)sFree + reclaim, false);
    snprintf(msg, sizeof msg, "Needs %s free, %s free", a, b);
    Log("update: not enough space: need %llu bytes, %llu free (+%llu reclaimable)", (unsigned long long)need,
        (unsigned long long)sFree, (unsigned long long)reclaim);
    FailText(msg);
    return false;
}

// The server's address: <root>/<file>'s first line that says something, else the built-in one
bool Update_ServerFrom(const char *file, const char *def, char *out, size_t n)
{
    char path[64];
    snprintf(path, sizeof path, "%s/%s", Patch_Root(), file);
    FILE *f = fopen(path, "r");
    if (!f) {                                   // no file: the built-in server (version.h)
        snprintf(out, n, "%s", def);
        return out[0] != 0;
    }
    bool ok = false;
    while (!ok && fgets(out, (int)n, f)) {
        char *p = out;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '#' || *p == '\r' || *p == '\n' || !*p)
            continue;
        memmove(out, p, strlen(p) + 1);
        out[strcspn(out, " \t\r\n")] = 0;
        ok = true;
    }
    fclose(f);
    return ok && !strncmp(out, "http://", 7);
}

// "http://host[:port]/prefix/" -> sHost, sPort, sPrefix (always ends in '/')
static bool ParseUrlOf(const char *url)
{
    const char *h = url + 7, *slash = strchr(h, '/'), *end = slash ? slash : h + strlen(h);
    const char *colon = memchr(h, ':', (size_t)(end - h));
    size_t hl = (size_t)((colon ? colon : end) - h);
    if (!hl || hl >= sizeof sHost)
        return false;
    memcpy(sHost, h, hl);
    sHost[hl] = 0;
    sPort = colon ? (u16)atoi(colon + 1) : 80;
    if (!sPort)
        sPort = 80;
    snprintf(sPrefix, sizeof sPrefix, "%s", slash ? slash : "/");
    size_t pl = strlen(sPrefix);
    if (sPrefix[pl - 1] != '/' && pl + 1 < sizeof sPrefix) {
        sPrefix[pl] = '/';
        sPrefix[pl + 1] = 0;
    }
    sResolved = false;
    return true;
}

static bool ParseUrl(void)
{
    char url[200];
    return Update_ServerFrom("update_url.txt", UPDATE_DEFAULT_URL, url, sizeof url) && ParseUrlOf(url);
}

bool Update_HasServer(void)
{
    char url[200];
    return Update_ServerFrom("update_url.txt", UPDATE_DEFAULT_URL, url, sizeof url);
}

UpdState Update_State(void) { return sState; }
bool Update_Busy(void) { return sState == UPD_CHECKING || sState == UPD_DOWNLOADING; }
const char *Update_Line(void) { return sLine; }
const char *Update_ServerVersion(void) { return sSrvVer; }
const char *Update_RomName(void) { return sRomName; }
int Update_Percent(void) { return sTotal ? (int)((u64)sDone * 100 / sTotal) : 0; }

int Update_NetStep(int i, const char **name, const char **info)
{
    static const char *const kName[NS_COUNT] = { "Wi-Fi", "IP address", "Server name", "Update server" };
    if (i < 0 || i >= NS_COUNT)
        return -1;
    *name = kName[i];
    *info = sNetInfo[i];
    return sNetSt[i];
}

static void RequestFrom(const char *path, u32 from)
{
    if (!sDone)
        sSpeedFrom = sFrames;
    sReqFrom = from;
    sPostLen = 0;
    snprintf(sReqPath, sizeof sReqPath, "%s", path);
    sFill = 0;
    sReqCancel = false;
    sReq = REQ_PENDING;
}

static void Request(const char *path) { RequestFrom(path, 0); }

static bool sRestart;                   // a session is winding down: start the next one when it's done
static bool sLidStopped;                // the lid stopped the session in flight (Update_Tick: no "No Wi-Fi" for it)

static void BeginSession(void)
{
    sQuit = false;
    sWifi = 0;
    sSessionDone = false;
    sSession = true;
    sSessionGo = true;
}

static bool StartWorker(void)
{
    if (sSession) {
        if (sQuit)
            sRestart = true;
        return true;                    // still up (a check, then Download)
    }
    if (!sStream && !(sStream = malloc(STREAM_BYTES)))
        return false;
    if (sWorker < 0) {
        sWorker = cothread_create(Worker, NULL, 16 * 1024, 0);
        if (sWorker < 0)
            return false;
        sNetUp = true;
    }
    sReq = REQ_NONE;
    BeginSession();
    return true;
}

void Update_Check(void)
{
    if (Update_Busy() || sPhase == PH_POST || (sSession && sState != UPD_AVAILABLE && sState != UPD_ROM_AVAILABLE) ||
        sState == UPD_READY || sState == UPD_ROM_READY)   // (downloaded: nothing more until the next start)
        return;
    sSrvVer[0] = sRomVer[0] = sRomName[0] = 0;
    if (!ParseUrl()) {
        snprintf(sLine, sizeof sLine, "No update server set");
        sState = UPD_FAILED;
        return;
    }
    if (!StartWorker()) {
        Fail(ERR_MEMORY);
        return;
    }
    sIdle = 0;
    sState = UPD_CHECKING;
    sPhase = PH_WIFI;
    snprintf(sLine, sizeof sLine, "Checking for updates");
}

// ------------------------------------------------------------------ sending a bug report (report.c)
// The same worker and access point as an update, one or the other: a report never starts while a check or download runs, and
// a check asked for meanwhile waits (Update_Check). The state and line of the last check stay as they are.

static u8 sPost;                        // POST_*
static const char *sPostErr;

static void PostFail(const char *why)
{
    sPost = POST_FAILED;
    sPostErr = why;
}

bool Update_PostStart(const char *url)
{
    if (Update_Busy() || sPhase != PH_NONE || (sSession && !sQuit && sReq == REQ_RUNNING))
        return false;
    HoldHeap();
    if (!ParseUrlOf(url) || !StartWorker()) {
        ReleaseHeap();
        return false;
    }
    sPhase = PH_POST;
    sPost = POST_JOINING;
    sPostErr = NULL;
    return true;
}

u8 *Update_PostBuf(void) { return sStream; }

void Update_Post(const char *path, const char *head, u32 n)
{
    Request(path);
    sReq = REQ_NONE;                    // (nothing until the length and the head are in)
    snprintf(sPostHead, sizeof sPostHead, "%s", head);
    sPostLen = n;
    sPost = POST_SENDING;
    sReq = REQ_PENDING;
}

int Update_PostState(int *code, const char **reply, const char **err)
{
    *code = sHttpCode;
    *reply = sReply;
    *err = sPostErr;
    return sPost;
}

void Update_PostEnd(void)
{
    if (sPhase != PH_POST)
        return;
    sPhase = PH_NONE;
    sReqCancel = true;
    sQuit = true;                       // Wi-Fi off
    sRestart = false;
    ReleaseHeap();
}

static void PostTick(void)
{
    if (sPost == POST_JOINING) {
        if (sWifi < 0 && !sRestart)
            PostFail("No Wi-Fi connection");
        else if (sWifi > 0 && !sQuit)
            sPost = POST_READY;
    } else if (sPost == POST_SENDING) {
        if (sReq == REQ_DONE) {
            sReq = REQ_NONE;
            sPost = POST_OK;
        } else if (sReq == REQ_FAILED) {
            sReq = REQ_NONE;
            if (sReqErr != ERR_HTTP)
                sHttpCode = 0;
            PostFail(sReqErr == ERR_NO_HOST ? "Report server not found" : NULL);    // (no answer: report.c tries again)
        }
    }
}

bool Update_IsDelta(void) { return sIsDelta; }

void Update_Deferred(const char *line)
{
    snprintf(sLine, sizeof sLine, "%s", line);
    Finish(UPD_READY);
}

void Update_Stop(void)
{
    if (sSession && !Update_Busy())     // (a check or download still going finishes first, then turns it off)
        sQuit = true;
}

// The new .nds's path: <rom dir>/<name>_new.nds, or <name>.nds when this ROM is already the _new one (the old file is
// then the one not running, and the newer download replaces it).
static void RomTarget(char *out, size_t n, const char **name)
{
    const char *rom = Patch_RomPath();
    char dir[200] = "", base[64] = "dannelshore";
    if (rom[0]) {
        const char *sl = strrchr(rom, '/');
        const char *file = sl ? sl + 1 : strchr(rom, ':') + 1;
        snprintf(dir, sizeof dir, "%.*s", (int)(file - rom), rom);
        snprintf(base, sizeof base, "%s", file);
        char *dot = strrchr(base, '.');
        if (dot)
            *dot = 0;
    } else {
        snprintf(dir, sizeof dir, "%.*s/", (int)(strchr(Patch_Root(), '/') - Patch_Root()), Patch_Root());
    }
    size_t bl = strlen(base);
    if (bl > 4 && !strcmp(base + bl - 4, "_new"))
        base[bl - 4] = 0;
    else if (bl + 4 < sizeof base)
        strcat(base, "_new");
    snprintf(out, n, "%s%s.nds", dir, base);
    if (name)
        *name = strrchr(out, '/') ? strrchr(out, '/') + 1 : out;
}

// The ROM a delta reads: the running one (argv[0]); with no path from the loader, <drive>:/dannelshore.nds (the same
// fallback as the save's name, save.c). Its size and header CRC pick the server's delta line.
static void MineIdentify(void)
{
    const char *rom = Patch_RomPath();
    if (rom[0]) {
        snprintf(sDlSrc, sizeof sDlSrc, "%s", rom);
    } else {
        const char *root = Patch_Root(), *colon = strchr(root, ':');
        snprintf(sDlSrc, sizeof sDlSrc, "%.*s/" ROM_NAME ".nds", colon ? (int)(colon - root + 1) : 0, root);
    }
    sMineKnown = RomDelta_Identify(sDlSrc, &sMySize, &sMyHead);
    Log("update: this ROM %s: %s", sDlSrc, sMineKnown ? "found" : "not readable (no delta updates)");
    if (sMineKnown)
        Log("update: this ROM is %lu bytes, header crc %08lx", (unsigned long)sMySize, (unsigned long)sMyHead);
}

// Where the delta's ROM is built and the name it takes: <dir>/<name>_new.nds, renamed to <dir>/<name>.nds (the running
// file) at the next start. Running as <name>_new.nds (a whole-.nds download of 1.0.3-1.0.5): built straight as
// <name>.nds, the name a forwarder knows.
static void DeltaPaths(void)
{
    const char *sl = strrchr(sDlSrc, '/');
    const char *file = sl ? sl + 1 : strchr(sDlSrc, ':') ? strchr(sDlSrc, ':') + 1 : sDlSrc;
    char base[96];
    size_t fl = strlen(file);                       // (a file name: a long one is cut, as before; no format warning)
    if (fl >= sizeof base)
        fl = sizeof base - 1;
    memcpy(base, file, fl);
    base[fl] = 0;
    char *dot = strrchr(base, '.');
    if (dot)
        *dot = 0;
    int dl = (int)(file - sDlSrc);
    size_t bl = strlen(base);
    if (bl > 4 && !strcmp(base + bl - 4, "_new")) {
        base[bl - 4] = 0;
        snprintf(sDlFinal, sizeof sDlFinal, "%.*s%s.nds", dl, sDlSrc, base);
        snprintf(sDlNew, sizeof sDlNew, "%s", sDlFinal);
    } else {
        snprintf(sDlFinal, sizeof sDlFinal, "%s", sDlSrc);
        snprintf(sDlNew, sizeof sDlNew, "%.*s%s_new.nds", dl, sDlSrc, base);
    }
    snprintf(sDlPath, sizeof sDlPath, "%s/rom.delta", Patch_Root());
}

static void HumanSize(char *out, size_t n, u32 b)
{
    if (b < 1024)
        snprintf(out, n, "%lu B", (unsigned long)b);
    else if (b < 1024 * 1024)
        snprintf(out, n, "%lu KB", (unsigned long)((b + 1023) / 1024));
    else
        snprintf(out, n, "%lu.%lu MB", (unsigned long)(b / (1024 * 1024)), (unsigned long)(b % (1024 * 1024) * 10 / (1024 * 1024)));
}

static bool SameAsLocal(const Want *w)
{
    u32 size, crc;
    return Patch_Find(w->rel, &size, &crc) && size == w->size && crc == w->crc;
}

// patch.txt from the server: what it offers and whether it's for this ROM
static void ReadManifest(void)
{
    if (!sManLen || strncmp(sMan, "dannelshore-patch 1", 19)) {
        Fail(ERR_BAD_DATA);
        return;
    }
    char *copy = malloc(sManLen + 1);
    if (!copy) {
        Fail(ERR_MEMORY);
        return;
    }
    memcpy(copy, sMan, sManLen + 1);
    FreeWants();
    int cap = 0;
    sSrvBase[0] = 0;
    sDl.ver[0] = 0;
    sIsDelta = false;
    bool ok = true;
    for (char *line = copy, *next; ok && line && *line; line = next) {
        next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        line[strcspn(line, "\r")] = 0;
        unsigned long size, crc;
        char rel[160], ver[24];
        if (!strncmp(line, "version ", 8)) {
            snprintf(sSrvVer, sizeof sSrvVer, "%s", line + 8);
        } else if (!strncmp(line, "base ", 5)) {
            snprintf(sSrvBase, sizeof sSrvBase, "%s", line + 5);
        } else if (!strncmp(line, "rom ", 4)) {
            if (sscanf(line + 4, "%23s %lu %lx %63s", ver, &size, &crc, sRomFile) == 4) {
                snprintf(sRomVer, sizeof sRomVer, "%s", ver);
                sRomSize = (u32)size;
                sRomCrc = (u32)crc;
            }
        } else if (!strncmp(line, "delta ", 6)) {
            // delta <to-version> from <from-version> <from-size> <from-crc> <from-head> size <size> <crc>
            //       to <to-size> <to-crc> <file>          (tools/make_patch.py; one line per ROM it applies to)
            Delta d;
            char from[24];
            unsigned long fs, fc, fh, ds, dc, ts, tc;
            if (sscanf(line + 6, "%23s from %23s %lu %lx %lx size %lu %lx to %lu %lx %95s", d.ver, from, &fs, &fc,
                       &fh, &ds, &dc, &ts, &tc, d.file) == 10 && !strstr(d.file, "..")) {
                d.size = (u32)ds;
                d.crc = (u32)dc;
                d.toSize = (u32)ts;
                d.toCrc = (u32)tc;
                if (!sMineKnown)
                    MineIdentify();
                if (sMineKnown && sMySize >= (u32)fs && (u32)fh == sMyHead &&
                    (!sDl.ver[0] || Patch_VersionCmp(d.ver, sDl.ver) > 0))
                    sDl = d;
            }
        } else if (!strncmp(line, "file ", 5)) {
            if (sscanf(line + 5, "%lu %lx %159s", &size, &crc, rel) != 3 || sWantN >= MAX_FILES || strstr(rel, "..")) {
                ok = false;
                break;
            }
            if (sWantN == cap) {
                cap = cap ? cap * 2 : 64;
                Want *g = realloc(sWant, sizeof *g * (size_t)cap);
                if (!g) { ok = false; break; }
                sWant = g;
            }
            Want *w = &sWant[sWantN];
            if (!(w->rel = strdup(rel))) { ok = false; break; }
            w->size = (u32)size;
            w->crc = (u32)crc;
            sWantN++;
        }
    }
    free(copy);
    if (!ok || !sSrvVer[0] || !sSrvBase[0]) {
        FreeWants();
        Fail(ERR_BAD_DATA);
        return;
    }
    char sz[16];
    if (!strcmp(sSrvBase, GAME_VERSION)) {          // content for this ROM
        if (Patch_VersionCmp(sSrvVer, Patch_ContentVersion()) <= 0) {
            snprintf(sLine, sizeof sLine, "Up to date (%s)", Patch_ContentVersion());
            Finish(UPD_UP_TO_DATE);
            return;
        }
        sNeedFiles = 0;
        sNeedBytes = 0;
        for (int i = 0; i < sWantN; i++)
            if (!SameAsLocal(&sWant[i])) {
                sNeedFiles++;
                sNeedBytes += sWant[i].size;
            }
        HumanSize(sz, sizeof sz, sNeedBytes);
        snprintf(sLine, sizeof sLine, "%s available: %d file%s, %s", sSrvVer, sNeedFiles, sNeedFiles == 1 ? "" : "s", sz);
        sState = UPD_AVAILABLE;
        sPhase = PH_NONE;               // Wi-Fi stays up for Download
        return;
    }
    if (sDl.ver[0] && !sDeltaFailed && Patch_VersionCmp(sDl.ver, GAME_VERSION) > 0) {   // a delta for this ROM
        DeltaPaths();
        sIsDelta = true;
        snprintf(sRomVer, sizeof sRomVer, "%s", sDl.ver);
        HumanSize(sz, sizeof sz, sDl.size);
        snprintf(sLine, sizeof sLine, "%s available: %s", sDl.ver, sz);
        Log("update: %s offered as a delta (%s, %lu bytes -> %lu), from %s", sDl.ver, sDl.file,
            (unsigned long)sDl.size, (unsigned long)sDl.toSize, sDlSrc);
        sState = UPD_ROM_AVAILABLE;
        sPhase = PH_NONE;
        return;
    }
    if (sRomVer[0] && Patch_VersionCmp(sRomVer, GAME_VERSION) > 0) {     // the server's content is for a newer ROM
        const char *name;
        char path[256];
        RomTarget(path, sizeof path, &name);
        snprintf(sRomName, sizeof sRomName, "%s", name);
        HumanSize(sz, sizeof sz, sRomSize);
        snprintf(sLine, sizeof sLine, "%s needs a new .nds: %s", sRomVer, sz);
        sState = UPD_ROM_AVAILABLE;
        sPhase = PH_NONE;
        return;
    }
    if (Patch_VersionCmp(sSrvBase, GAME_VERSION) > 0)      // (a newer ROM's content and no ROM to go with it)
        snprintf(sLine, sizeof sLine, "%s needs ROM %s", sSrvVer, sSrvBase);
    else
        snprintf(sLine, sizeof sLine, "Up to date (%s)", Patch_ContentVersion());
    Finish(UPD_UP_TO_DATE);
}

static bool MkdirsFor(const char *path)         // the folders above a file
{
    char p[256];
    snprintf(p, sizeof p, "%s", path);
    for (char *s = strchr(strchr(p, ':') ? strchr(p, ':') + 2 : p, '/'); s; s = strchr(s + 1, '/')) {
        *s = 0;
        mkdir(p, 0777);
        *s = '/';
    }
    return true;
}

static char sNewDir[64];

static void NextFile(void);

static bool OpenOut(const char *path)
{
    snprintf(sOutPath, sizeof sOutPath, "%s", path);
    MkdirsFor(sOutPath);
    sOut = fopen(sOutPath, "wb");
    sOutCrc = 0;
    sOutLen = 0;
    return sOut != NULL;
}

static void WriteManifestAndFinish(void)
{
    char tmp[96], man[96];
    snprintf(tmp, sizeof tmp, "%s/patch.tmp", sNewDir);
    snprintf(man, sizeof man, "%s/patch.txt", sNewDir);
    FILE *f = fopen(tmp, "wb");
    bool ok = f && fwrite(sMan, 1, sManLen, f) == sManLen;
    if (f)
        ok = fclose(f) == 0 && ok;
    remove(man);
    if (!ok || rename(tmp, man) != 0) {     // (patch.txt last: until it's there the folder is ignored)
        remove(tmp);
        Fail(ERR_SD);
        return;
    }
    FreeWants();
    snprintf(sLine, sizeof sLine, "%s downloaded: in use from the next start", sSrvVer);
    Finish(UPD_READY);
}

// the next file of the content download: copied from the current patch when unchanged, else fetched
static void NextFile(void)
{
    while (sWantI < sWantN) {
        Want *w = &sWant[sWantI];
        char path[256];
        snprintf(path, sizeof path, "%s/%s", sNewDir, w->rel);
        if (!OpenOut(path)) {
            Fail(ERR_SD);
            return;
        }
        const char *local = SameAsLocal(w) ? Patch_Find(w->rel, NULL, NULL) : NULL;
        if (local && (sCopyIn = fopen(local, "rb")))
            return;                     // Update_Tick copies it
        char url[200];
        snprintf(url, sizeof url, "%s", w->rel);
        Request(url);
        return;
    }
    WriteManifestAndFinish();
}

void Update_Download(void)
{
    if (sPhase == PH_POST || !ParseUrl())
        return;                         // (a report is on its way; its server isn't this one)
    if (sState == UPD_AVAILABLE || sState == UPD_ROM_AVAILABLE)
        HoldHeap();
    if (sState == UPD_AVAILABLE) {
        if (!RoomFor(sNeedBytes, 0)) {
            ReleaseHeap();
            return;
        }
        snprintf(sNewDir, sizeof sNewDir, "%s/patch.new", Patch_Root());
        Patch_RemoveTree(sNewDir);
        mkdir(Patch_Root(), 0777);
        if (mkdir(sNewDir, 0777) != 0) {
            Fail(ERR_SD);
            return;
        }
        sTotal = 0;
        for (int i = 0; i < sWantN; i++)
            sTotal += sWant[i].size;
        sDone = 0;
        sWantI = 0;
        sState = UPD_DOWNLOADING;
        sPhase = PH_FILES;
        snprintf(sLine, sizeof sLine, "Downloading %s", sSrvVer);
        if (!StartWorker() || sWifi < 0) {
            Fail(ERR_NO_WIFI);
            return;
        }
        NextFile();
    } else if (sState == UPD_ROM_AVAILABLE && sIsDelta) {
        // room for the delta and the whole new ROM; what's there from an earlier try goes first. Short of that, the
        // last update's <name>_old.nds is let go too (the swap would delete it anyway).
        char part[264], old[264];
        snprintf(part, sizeof part, "%s.part", sDlNew);
        RomDelta_OldPath(old, sizeof old, sDlFinal);
        u32 reclaim = FileSize(part) + FileSize(sDlPath) + (strcmp(sDlNew, sDlFinal) ? FileSize(sDlNew) : 0);
        u32 oldSize = strcmp(old, sDlSrc) ? FileSize(old) : 0;
        FreeRefresh();
        u64 need = (u64)sDl.toSize + sDl.size + SPACE_MARGIN;
        if (oldSize && sFree >= 0 && (u64)sFree + reclaim < need && (u64)sFree + reclaim + oldSize >= need) {
            Log("update: removing %s for room", old);
            remove(old);
        }
        if (!RoomFor((u64)sDl.toSize + sDl.size, reclaim)) {
            ReleaseHeap();
            return;
        }
        remove(part);
        if (strcmp(sDlNew, sDlFinal))
            remove(sDlNew);
        free(sRam);
        sRam = malloc(sDl.size);
        void *slack = sRam ? malloc(sAlone ? ALONE_SLACK : RAM_SLACK) : NULL;    // (room left for the game: else stream to the card)
        if (sRam && !slack) {
            free(sRam);
            sRam = NULL;
        }
        free(slack);
        sOutCrc = 0;
        sOutLen = 0;
        if (!sRam && !OpenOut(sDlPath)) {
            Fail(ERR_SD);
            return;
        }
        Log("update: the delta downloads %s", sRam ? "into RAM, then to the card with Wi-Fi off" : "to the card");
        HeapNote("the delta's buffer chosen");
        sTotal = sDl.size;
        sDone = 0;
        sResumes = 0;
        sTenth = 0;
        sState = UPD_DOWNLOADING;
        sPhase = PH_DELTA;
        snprintf(sLine, sizeof sLine, "Downloading %s", sDl.ver);
        Log("update: downloading %s (%lu bytes) -> %s", sDl.file, (unsigned long)sDl.size, sDlPath);
        if (!StartWorker() || sWifi < 0) {
            Fail(ERR_NO_WIFI);
            return;
        }
        Request(sDl.file);
    } else if (sState == UPD_ROM_AVAILABLE) {
        char path[256];
        RomTarget(path, sizeof path, NULL);
        char part[264];
        snprintf(part, sizeof part, "%s.part", path);
        if (!RoomFor(sRomSize, FileSize(part) + FileSize(path))) {
            ReleaseHeap();
            return;
        }
        if (!OpenOut(part)) {
            Fail(ERR_SD);
            return;
        }
        sTotal = sRomSize;
        sDone = 0;
        sResumes = 0;
        sTenth = 0;
        sState = UPD_DOWNLOADING;
        sPhase = PH_ROM;
        snprintf(sLine, sizeof sLine, "Downloading %s", sRomName);
        if (!StartWorker() || sWifi < 0) {
            Fail(ERR_NO_WIFI);
            return;
        }
        Request(sRomFile);
    }
}

// (a real 3DS: the 1.2.2 delta stalled at ~60% and started over from 0 each time) a delta or a .nds
// whose connection dropped or went quiet picks up at the bytes already in hand (the mirror answers "Range: bytes=N-",
// tools/update_host/worker.js), a few times, before it fails. log.txt also gets a line every 10%, to place a stall.
#define RESUME_TRIES 5
static bool TryResume(const char *file)
{
    if (!(sReqErr == ERR_TIMEOUT || sReqErr == ERR_NO_ANSWER) || !sOutLen || sResumes >= RESUME_TRIES)
        return false;
    sResumes++;
    Log("update: the download stopped at %d%% (%lu of %lu bytes: %s); picking up there, try %d of %d",
        Update_Percent(), (unsigned long)sOutLen, (unsigned long)sTotal,
        sReqErr == ERR_TIMEOUT ? "no data for 10 s" : "connection dropped", sResumes, RESUME_TRIES);
    snprintf(sLine, sizeof sLine, "Connection dropped at %d%%: picking up there", Update_Percent());
    sReq = REQ_NONE;
    RequestFrom(file, sOutLen);
    return true;
}

static void LogTenths(void)
{
    int t = Update_Percent() / 10;
    if (t <= sTenth || t >= 10)
        return;
    sTenth = (u8)t;
    u32 fr = sFrames - sSpeedFrom;
    Log("update: %d%% (%lu of %lu bytes, %lu KB/s)", t * 10, (unsigned long)sOutLen, (unsigned long)sTotal,
        fr ? (unsigned long)((u64)sDone * 60 / fr / 1024) : 0ul);
}

static bool Sink(const u8 *b, u32 n)            // bytes from the worker -> the manifest or the open file
{
    if (sPhase == PH_MANIFEST) {
        if (sManLen + n > MANIFEST_BYTES)
            return false;
        if (sManLen + n > sManCap) {
            u32 cap = sManCap;
            while (cap < sManLen + n)
                cap *= 2;
            char *g = realloc(sMan, cap + 1);
            if (!g)
                return false;
            sMan = g;
            sManCap = cap;
        }
        memcpy(sMan + sManLen, b, n);
        sManLen += n;
        sMan[sManLen] = 0;
        return true;
    }
    if (sRam && sPhase == PH_DELTA) {   // (1.0.21) into RAM: no SD card while Wi-Fi is up
        if (sOutLen + n > sDl.size)
            return false;
        memcpy(sRam + sOutLen, b, n);
        sOutCrc = Patch_Crc32(sOutCrc, b, n);
        sOutLen += n;
        sDone += n;
        return true;
    }
    if (!sOut)
        return true;
#ifdef DEBUG_SINK_YIELD
    // (test builds: the DSi SD driver's yield mid-write, which melonDS's DS-mode DLDI never does; whole frames, so the
    // worker can receive more, and finish a GET, while a write is in progress, as on a real 3DS)
    for (int i = 0; i < 2; i++)
        cothread_yield_irq(IRQ_VBLANK);
#endif
    if (fwrite(b, 1, n, sOut) != n)
        return false;
    sOutCrc = Patch_Crc32(sOutCrc, b, n);
    sOutLen += n;
    sDone += n;
    return true;
}

static bool CloseChecked(u32 size, u32 crc)     // the file just written: complete and intact?
{
    bool ok = sOut && fclose(sOut) == 0;
    sOut = NULL;
    if (ok && sOutLen == size && sOutCrc == crc)
        return true;
    remove(sOutPath);
    return false;
}

static void FileDone(void)
{
    Want *w = &sWant[sWantI];
    if (!CloseChecked(w->size, w->crc)) {
        Fail(ERR_BAD_DATA);
        snprintf(sLine, sizeof sLine, "A downloaded file was damaged");
        return;
    }
    sWantI++;
    snprintf(sLine, sizeof sLine, "Downloading %s: %d%%", sSrvVer, Update_Percent());
    NextFile();
}

static void RomDone(void)
{
    if (!CloseChecked(sRomSize, sRomCrc)) {
        Fail(ERR_BAD_DATA);
        snprintf(sLine, sizeof sLine, "The download was damaged");
        return;
    }
    char path[256];
    RomTarget(path, sizeof path, NULL);
    remove(path);
    if (rename(sOutPath, path) != 0) {
        Fail(ERR_SD);
        return;
    }
    snprintf(sLine, sizeof sLine, "%s (%s) is on the SD card: launch it to play", sRomName, sRomVer);
    Finish(UPD_ROM_READY);
}

// The delta is on the card: check it, let Wi-Fi go, start building the new ROM from it
static void StartBuild(void);
static void StartVerify(void);

static void DeltaDone(void)
{
    if (sRam) {                         // (1.0.21) checked in RAM; written once Wi-Fi is off (PH_SAVE)
        if (sOutLen != sDl.size || sOutCrc != sDl.crc) {
            Log("update: the delta arrived damaged (%lu bytes, crc %08lx; wanted %lu / %08lx)", (unsigned long)sOutLen,
                (unsigned long)sOutCrc, (unsigned long)sDl.size, (unsigned long)sDl.crc);
            FailText("The download was damaged");
            return;
        }
        Log("update: delta downloaded and verified in RAM (%lu bytes); Wi-Fi off, then the card", (unsigned long)sDl.size);
        sQuit = true;
        sPhase = PH_SAVE;
        sRamPos = 0;
        sTotal = sDl.size;
        sDone = 0;
        snprintf(sLine, sizeof sLine, "Saving %s: 0%%", sDl.ver);
        return;
    }
    if (!CloseChecked(sDl.size, sDl.crc)) {
        Log("update: the delta arrived damaged (%lu bytes, crc %08lx; wanted %lu / %08lx)", (unsigned long)sOutLen,
            (unsigned long)sOutCrc, (unsigned long)sDl.size, (unsigned long)sDl.crc);
        FailText("The download was damaged");
        return;
    }
    Log("update: delta downloaded and verified (%lu bytes)", (unsigned long)sDl.size);
    sQuit = true;                       // (the network's part is over)
    StartVerify();
}

static void StartVerify(void)          // the delta as the card kept it, read back (Wi-Fi off: Update_Tick)
{
    sVerIn = fopen(sDlPath, "rb");
    if (!sVerIn) {
        FailText("Couldn't read the download");
        return;
    }
    setvbuf(sVerIn, NULL, _IONBF, 0);   // (straight into sStream: no FILE buffer on the heap)
    sVerCrc = sVerLen = 0;
    sTotal = sDl.size;
    sDone = 0;
    sPhase = PH_VERIFY;
    snprintf(sLine, sizeof sLine, "Checking %s: 0%%", sDl.ver);
}

static void VerifyTick(void)
{
    for (int i = 0; i < 8; i++) {       // 128 KB a frame
        size_t n = fread(sStream, 1, STREAM_BYTES, sVerIn);
        sVerCrc = Patch_Crc32(sVerCrc, sStream, (u32)n);
        sVerLen += (u32)n;
        sDone = sVerLen;
        if (n == STREAM_BYTES)
            continue;
        fclose(sVerIn);
        sVerIn = NULL;
        if (sVerLen != sDl.size || sVerCrc != sDl.crc) {
            Log("update: the delta on the card is damaged (%lu bytes, crc %08lx; wanted %lu / %08lx)",
                (unsigned long)sVerLen, (unsigned long)sVerCrc, (unsigned long)sDl.size, (unsigned long)sDl.crc);
            FailText("The download was damaged");
            return;
        }
        Log("update: the delta on the card checks out");
        StartBuild();
        return;
    }
    snprintf(sLine, sizeof sLine, "Checking %s: %d%%", sDl.ver, Update_Percent());
}

static void StartBuild(void)
{
    char part[264];
    snprintf(part, sizeof part, "%s.part", sDlNew);
    HeapNote("before the install");
    if (!RomDelta_Begin(sDlPath, sDlSrc, part)) {
        sDeltaFailed = true;
        FailText(RomDelta_Error());
        return;
    }
    sTotal = RomDelta_Total();
    sDone = 0;
    sPhase = PH_BUILD;
    sMinLargestKb = (u32)Log_HeapLargestKb();
    HeapNote("install started");
    snprintf(sLine, sizeof sLine, "Installing %s: 0%%", sDl.ver);
}

// the delta from RAM to the card, 256 KB a frame, once the Wi-Fi session is over
static void SaveTick(void)
{
    if (!sOut && !OpenOut(sDlPath)) {
        Fail(ERR_SD);
        return;
    }
    u32 n = sDl.size - sRamPos;
    if (n > 256 * 1024)
        n = 256 * 1024;
    if (n && fwrite(sRam + sRamPos, 1, n, sOut) != n) {
        Fail(ERR_SD);
        return;
    }
    sRamPos += n;
    sDone = sRamPos;
    if (sRamPos < sDl.size) {
        snprintf(sLine, sizeof sLine, "Saving %s: %d%%", sDl.ver, Update_Percent());
        return;
    }
    bool ok = fclose(sOut) == 0;
    sOut = NULL;
    free(sRam);
    sRam = NULL;
    if (!ok) {
        remove(sDlPath);
        FailText("Couldn't write to the SD card");
        return;
    }
    Log("update: delta saved to %s", sDlPath);
    StartVerify();
}

static void BuildTick(void)
{
    RdStep r = RomDelta_Step();
    sDone = RomDelta_Done();
    if ((sFrames & 15) == 0 || r != RD_RUNNING) {   // (a probe is ~20 mallocs: every 16th frame)
        u32 lk = (u32)Log_HeapLargestKb();
        if (lk < sMinLargestKb)
            sMinLargestKb = lk;
    }
    if (r != RD_RUNNING)
        Log("update: install peak: largest free block down to %lu KB", (unsigned long)sMinLargestKb);
    if (r == RD_RUNNING) {
        snprintf(sLine, sizeof sLine, "Installing %s: %d%%", sDl.ver, Update_Percent());
        return;
    }
    if (r == RD_FAILED) {
        sDeltaFailed = true;            // (the next check offers the whole .nds, when the server has it)
        FailText(RomDelta_Error()[0] ? RomDelta_Error() : "The new ROM was damaged");
        return;
    }
    char part[264];
    snprintf(part, sizeof part, "%s.part", sDlNew);
    remove(sDlNew);
    if (rename(part, sDlNew) != 0 ||
        !RomDelta_WriteMarker(sDl.ver, sDlNew, sDlFinal, RomDelta_Total(), RomDelta_ToCrc())) {
        Log("update: couldn't put %s in place", sDlNew);
        remove(part);
        remove(sDlNew);
        FailText("Couldn't write to the SD card");
        return;
    }
    remove(sDlPath);
    FreeRefresh();
    snprintf(sLine, sizeof sLine, "%s downloaded: in use from the next start", sDl.ver);
    Finish(UPD_READY);
}

void Update_Tick(void)
{
    if (!sNetUp)
        return;
    sFrames++;
    cothread_yield();                   // the worker and dswifi's own thread get their turn (always, once it's up)
    if (sPhase == PH_BUILD) {           // (main thread only, Wi-Fi or not)
        BuildTick();
        if (!sSession)
            return;
    }
    if (sPhase == PH_SAVE && !sSession) {   // (1.0.21) Wi-Fi is off: the RAM copy goes to the card
        SaveTick();
        return;
    }
    if (sPhase == PH_VERIFY && !sSession) { // and is read back before the build
        VerifyTick();
        return;
    }
    if (!sSession)
        return;
    if (sSessionDone) {
        sSession = false;
        if (sLidStopped) {              // closing the lid stopped it: a check is simply not done; a download says so
            sLidStopped = false;
            sRestart = false;
            if (sPhase == PH_POST)
                PostFail("Stopped: the lid was closed");
            if (sPhase == PH_WIFI || sPhase == PH_MANIFEST) {
                sState = UPD_IDLE;
                sPhase = PH_NONE;
                sReq = REQ_NONE;
                sFill = 0;
                FreeWants();
                free(sMan);
                sMan = NULL;
                Log("update: check stopped by the lid");
            } else if (sPhase == PH_FILES || sPhase == PH_ROM || sPhase == PH_DELTA) {
                FailText("Stopped: the lid was closed");
            }
            return;
        }
        if (sRestart) {                 // (Download after the idle Wi-Fi went off; a request made meanwhile stands)
            sRestart = false;
            BeginSession();
            return;
        }
        if (sPhase == PH_WIFI || sPhase == PH_MANIFEST || sPhase == PH_FILES || sPhase == PH_ROM ||
            sPhase == PH_DELTA)
            Fail(sWifi < 0 ? ERR_NO_WIFI : ERR_STOPPED);
        if (sPhase == PH_POST)
            PostFail("No Wi-Fi connection");
        return;
    }
    if (sFill) {
        // (1.0.6, a real 3DS: "The download was damaged" at 39%) the DSi-mode SD driver yields while it writes, so
        // the worker can receive more into sStream during Sink; zeroing sFill afterwards threw those bytes away (a
        // file short by whatever arrived mid-write). Write what was there, keep what came since.
        u32 n = sFill;
#ifdef DEBUG_SINK_YIELD
        if (n > 2048)                   // (test builds: a slow card / network, the buffer never full when written)
            n = 2048;
#endif
        bool ok = Sink(sStream, n);
        u32 more = sFill - n;
        if (more)
            memmove(sStream, sStream + n, more);
        sFill = more;                   // (no yield between: the worker sees one consistent fill)
        if (!ok) {
            sReqCancel = true;
            Fail(sPhase == PH_MANIFEST ? ERR_BAD_DATA : ERR_SD);
            return;
        }
        // (1.0.11, a real 3DS: 1.0.10's delta "damaged", fine on a second try) the last bytes can arrive, and the
        // worker finish the GET, while that write yields: the file was then closed and checked with them still in
        // sStream. Everything is written first; a finished request is looked at on a frame that starts empty.
        if (sFill)
            return;
    }
    switch (sPhase) {
    case PH_WIFI:
        if (!sWifi) {                   // (1.0.21) which step the join is on
            if (sNetSt[NS_IP] == NSS_WORKING)
                snprintf(sLine, sizeof sLine, "Joined (%s), waiting for an IP address...", sNetInfo[NS_JOIN]);
            else if (sNetSt[NS_JOIN] == NSS_WORKING)
                snprintf(sLine, sizeof sLine, "Joining Wi-Fi%s", strcmp(sNetInfo[NS_JOIN], "trying again") ? "..."
                         : " (trying again)...");
        }
        if (sWifi < 0) {
            Fail(ERR_NO_WIFI);
        } else if (sWifi > 0) {
            if (!sMan) {
                if (!(sMan = malloc(MANIFEST_FIRST + 1))) {
                    Fail(ERR_MEMORY);
                    break;
                }
                sManCap = MANIFEST_FIRST;
            }
            sManLen = 0;
            sMan[0] = 0;
            sPhase = PH_MANIFEST;
            Request("patch.txt");
        }
        break;
    case PH_MANIFEST:
        if (sReq == REQ_RUNNING && sNetSt[NS_DNS] == NSS_WORKING)
            snprintf(sLine, sizeof sLine, "Finding the update server (%s)...", sNetInfo[NS_DNS]);
        else if (sReq == REQ_RUNNING)
            snprintf(sLine, sizeof sLine, "Asking the update server...");
        if (sReq == REQ_FAILED)
            Fail(sReqErr);
        else if (sReq == REQ_DONE) {
            sReq = REQ_NONE;
            ReadManifest();
        }
        break;
    case PH_FILES:
        if (sCopyIn) {                  // reusing the current patch's copy
            // (heap headroom) through sStream, not a 16 KB buffer of its own: a copy runs with no GET in
            // flight (NextFile requests only what it can't copy) and after the last one's bytes were written.
            if (sReq != REQ_NONE || sFill) {
                Fail(ERR_SD);           // (never: the guard keeps the shared buffer honest)
                break;
            }
            u8 *buf = sStream;
            size_t n = fread(buf, 1, COPY_BYTES, sCopyIn);
            if (n && !Sink(buf, (u32)n)) {
                Fail(ERR_SD);
                break;
            }
            if (n < COPY_BYTES) {
                fclose(sCopyIn);
                sCopyIn = NULL;
                FileDone();
            }
        } else if (sReq == REQ_FAILED) {
            Fail(sReqErr);
        } else if (sReq == REQ_DONE) {
            sReq = REQ_NONE;
            FileDone();
        } else if (sReq == REQ_RUNNING) {
            snprintf(sLine, sizeof sLine, "Downloading %s: %d%%", sSrvVer, Update_Percent());
        }
        break;
    case PH_ROM:
        if (sReq == REQ_FAILED) {
            if (!TryResume(sRomFile))
                Fail(sReqErr);
        } else if (sReq == REQ_DONE) {
            sReq = REQ_NONE;
            RomDone();
        } else {
            snprintf(sLine, sizeof sLine, "Downloading %s: %d%%", sRomName, Update_Percent());
            LogTenths();
        }
        break;
    case PH_DELTA:
        if (sReq == REQ_FAILED) {
            if (!TryResume(sDl.file))
                Fail(sReqErr);
        } else if (sReq == REQ_DONE) {
            sReq = REQ_NONE;
            DeltaDone();
        } else {
            u32 fr = sFrames - sSpeedFrom;
            if (fr >= 60 && sDone)
                snprintf(sLine, sizeof sLine, "Downloading %s: %d%% (%lu KB/s)", sDl.ver, Update_Percent(),
                         (unsigned long)((u64)sDone * 60 / fr / 1024));
            else
                snprintf(sLine, sizeof sLine, "Downloading %s: %d%%", sDl.ver, Update_Percent());
            LogTenths();
        }
        break;
    case PH_POST:
        PostTick();
        break;
    case PH_BUILD:
    case PH_SAVE:
        break;
    default:                            // an offer nobody takes: Wi-Fi off after a while (Download turns it back on)
        if ((sState == UPD_AVAILABLE || sState == UPD_ROM_AVAILABLE) && !sQuit && ++sIdle > OFFER_FRAMES)
            sQuit = true;
        break;
    }
}

// The lid (real hardware: the game froze when the lid stayed closed a while, after an update check had
// left the radio on and dswifi's thread running): before sleeping the radio goes off; waking turns it back on, so a
// later check works as before.
static bool sRadioOff;
void Update_Suspend(void)
{
    if (!sNetUp || sRadioOff)
        return;
    if (sSession && !sSessionDone) {    // a check / download in flight is stopped
        sReqCancel = true;
        sQuit = true;
        sLidStopped = true;
        // (a real 3DS log: the lid shut while the title's check was still joining the access point; the game
        // stayed in the radio-off calls below for the 79 s the lid was shut, never slept, and then said "No Wi-Fi
        // connection") The worker winds its session down first (it looks at sQuit every frame), then the radio goes off.
        for (int f = 0; f < 180 && !sSessionDone; f++)
            cothread_yield_irq(IRQ_VBLANK);
        Log("lid: Wi-Fi session %s", sSessionDone ? "wound down" : "still running after 3 s");
    }
    Watchdog_Step("lid: Wifi_DisconnectAP");
    Wifi_DisconnectAP();
#ifndef LID_KEEP_RADIO
    Watchdog_Step("lid: Wifi_DisableWifi");
    Wifi_DisableWifi();
#endif
    Watchdog_Step("lid: radio off");
    sRadioOff = true;
}

void Update_Resume(void)
{
    if (!sRadioOff)
        return;
#ifndef LID_KEEP_RADIO
    Watchdog_Step("lid: Wifi_EnableWifi");
    Wifi_EnableWifi();
#endif
    Watchdog_Step("lid: radio on");
    sRadioOff = false;
}

void Update_WaitVBlank(void)
{
    Watchdog_Feed();                    // (a frame: the freeze screen's heartbeat, watchdog.h)
    if (sNetUp)
        cothread_yield_irq(IRQ_VBLANK); // the network runs while we wait
    else
        swiWaitForVBlank();
}
