#!/bin/bash
# Builds arm7/arm7_dswifi_maxmod.elf: BlocksDS 1.25.0's own ARM7 core with two repairs in maxmod's ARM7 side
# (ticket PV6852, all sound gone for good after a while):
#  1. mmFrame turns interrupts back on while it works, so its own timer could enter it again halfway through reading a
#     command: the rest was read as other commands. A second entry now only does the timing-critical part.
#  2. the command ring was 256 bytes with no check: now 1024 (its two positions 16 bits).
# Run inside the pinned image, with an empty folder on /w and this one on /out:
#   docker run --rm -v <empty>:/w -v <repo>/arm7:/out <image in build.sh> bash /out/make_arm7.sh
set -e
export BLOCKSDS=/opt/wonderful/thirdparty/blocksds/core
cd /w; rm -rf mx sdk
git clone -q -c advice.detachedHead=false --depth 1 -b v1.25.0-blocks https://github.com/blocksds/maxmod mx
git clone -q -c advice.detachedHead=false --depth 1 -b v1.25.0 --filter=blob:none --sparse https://github.com/blocksds/sdk sdk
(cd sdk; git sparse-checkout set sys/arm7/main_core)
cd mx
perl -0pi -e 's/void mmFrame\(void\)\n\{\n    if \(mmIsInitialized\(\)\)\n    \{\n        mmMixerPre\(\); [^\n]*\n        REG_IME = 1;/static volatile mm_byte mm_frame_busy;\n\nvoid mmFrame(void)\n{\n    if (mmIsInitialized())\n    {\n        mmMixerPre(); \/\/ critical timing\n        if (mm_frame_busy) \/\/ entered again from its own timer: the outer one goes on\n            return;\n        mm_frame_busy = 1;\n        REG_IME = 1;/; s/(    mmProcessComms\(\);\n)\}/$1    mm_frame_busy = 0;\n}/' source/ds/arm7/main_ds7.c
sed -i 's/^#define FIFO_SIZE 256/#define FIFO_SIZE 1024/' source/ds/arm7/comms_ds7.c
sed -i 's/^volatile mm_byte mmFifoPosition/volatile mm_hword mmFifoPosition/' source/ds/arm7/comms_ds7.c
grep -c '^volatile mm_hword mmFifoPosition' source/ds/arm7/comms_ds7.c
git diff > /out/maxmod_1.25.0.patch
[ "$(grep -c mm_frame_busy source/ds/arm7/main_ds7.c)" = 4 ] && grep -q "FIFO_SIZE 1024" source/ds/arm7/comms_ds7.c
make ds7 -j4 > /w/mm.log 2>&1 || { tail -20 /w/mm.log; exit 1; }
cp $(find . -name libmm7.a | head -1) $BLOCKSDS/libs/maxmod/lib/libmm7.a
cd /w/sdk/sys/arm7/main_core; make dswifi_maxmod > /w/core.log 2>&1 || { tail -20 /w/core.log; exit 1; }
cp arm7_dswifi_maxmod.elf /out/
/opt/wonderful/toolchain/gcc-arm-none-eabi/bin/arm-none-eabi-size arm7_dswifi_maxmod.elf $BLOCKSDS/sys/arm7/main_core/arm7_dswifi_maxmod.elf
