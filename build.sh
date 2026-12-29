#!/usr/bin/env sh
# Build the ROM inside the pinned BlocksDS Docker image (v1.25.0).
# Usage: ./build.sh [make args...]   e.g. ./build.sh clean
set -e
IMAGE="skylyrac/blocksds@sha256:0c848438b763b70486472a1c965ef1dd55a61a8d9e33b3eaf0edb00dad20b6d7"
cd "$(dirname "$0")"
MSYS_NO_PATHCONV=1 docker run --rm -v "$(pwd -W 2>/dev/null || pwd)":/work -w /work "$IMAGE" make -j"$(nproc 2>/dev/null || echo 4)" "$@"
# Over 256 MiB the ROM's card size goes to 512 MB: melonDS pads the copy on its SD card to that, the card is
# full, and the game boots without its save. docs/PATCHING.md
if [ -f dannelshore.nds ] && [ "$(wc -c < dannelshore.nds)" -gt 268435456 ]; then
    echo "ERROR: dannelshore.nds is $(wc -c < dannelshore.nds) bytes, over the 268435456 limit (256 MiB): don't install or publish it" >&2
    exit 1
fi
