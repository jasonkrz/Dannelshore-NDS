// The ROM's own version (the patch system: docs/PATCHING.md). A content patch on the SD card names the ROM
// version it was built for ("base" in patch.txt) and is ignored by any other ROM. Bump this for every new .nds, in
// step with the top heading of docs/PATCH_NOTES.md (tools/make_patch.py checks the two agree).
#pragma once

#define GAME_VERSION "1.4.9"

// The update server when the SD card has no dannelshore/update_url.txt (the Cloudflare Worker in
// tools/update_host, serving the "updates" release of the private GitHub repo over plain HTTP). An update_url.txt
// overrides it; one whose first line isn't an http:// address ("off") turns checking off.
#define UPDATE_DEFAULT_URL "http://dannelshore-updates.dotjson.workers.dev/"

// The server that takes bug reports (tools/ticket_host, docs/BUG_REPORT.md), overridden by dannelshore/ticket_url.txt the same
// way. Empty: none, reports stay on the SD card.
#define TICKET_DEFAULT_URL "http://dannelshore-tickets.dotjson.workers.dev/"
