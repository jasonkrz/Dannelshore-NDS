# Dannelshore: A Cresthill Story, a BlocksDS ARM9 ROM. Build it with ./build.sh (Docker).

NAME		:= dannelshore
GAME_TITLE	:= Dannelshore
GAME_SUBTITLE	:= A Cresthill Story
# the banner icon: Sir Emberfoot asleep on a Mossy Mushroom
GAME_ICON	:= icon.gif
GAME_AUTHOR	:= homebrew

SOURCEDIRS	:= source
INCLUDEDIRS	:= source
# packed art, maps and films live on the cartridge filesystem
NITROFSDIR	:= nitrofs
# sound effects and music, packed by mmutil into nitro:/soundbank.bin
AUDIODIRS	:= audio

# -Os keeps the ROM/RAM footprint small; hot loops can opt into ARM with *.arm.c
CFLAGS		:= $(EXTRA_CFLAGS) -DROM_NAME=\"$(NAME)\" -std=gnu11 -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Werror=implicit-function-declaration

BLOCKSDS	?= /opt/wonderful/thirdparty/blocksds/core
# every scanKeys / swiWaitForVBlank counts as a live frame (source/watchdog.c)
LDFLAGS		:= -Wl,--wrap=scanKeys,--wrap=swiWaitForVBlank
# maxmod for sound, dswifi for Check for updates
LIBS		:= -ldswifi9 -lmm9 -lnds9
LIBDIRS		:= $(BLOCKSDS)/libs/dswifi $(BLOCKSDS)/libs/maxmod
# BlocksDS's ARM7 core with maxmod's sound side repaired (arm7/make_arm7.sh); ARM7=stock: BlocksDS's own
ifeq ($(ARM7),stock)
ARM7ELF		:= $(BLOCKSDS)/sys/arm7/main_core/arm7_dswifi_maxmod.elf
else
ARM7ELF		:= arm7/arm7_dswifi_maxmod.elf
endif
include $(BLOCKSDS)/sys/default_makefiles/rom_arm9/Makefile
