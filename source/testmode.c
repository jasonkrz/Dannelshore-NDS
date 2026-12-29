#include "testmode.h"
#include "data_types.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

TestMode gTest;

void TestMode_Load(const char *savePath)
{
    char path[260];
    snprintf(path, sizeof path, "%s", savePath);
    char *dot = strrchr(path, '.');
    if (!dot)
        return;
    snprintf(dot, sizeof path - (size_t)(dot - path), ".test");
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    gTest.on = true;
    char line[64];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        int v = atoi(eq + 1);
        if (!strcmp(line, "dungeon_auto"))
            gTest.dungeonAuto = v != 0;
        else if (!strcmp(line, "boss_mech"))
            gTest.bossMech = (u8)(v < 0 || v > MECH_COUNT ? 0 : v);
        else if (!strcmp(line, "boss_kills"))
            gTest.bossKills = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
        else if (!strcmp(line, "crush_old"))
            gTest.crushOld = v != 0;
        else if (!strcmp(line, "hog"))
            gTest.hog = (u16)v;
        else if (!strcmp(line, "boss_hp"))
            gTest.bossHp = (u8)(v < 0 ? 0 : v > 100 ? 100 : v);
        else if (!strcmp(line, "fill"))
            gTest.fill = v != 0;
        else if (!strcmp(line, "vmove"))
            gTest.vmove = (u8)v;
        else if (!strcmp(line, "vault_fail"))
            gTest.vaultFail = (u8)v;
        else if (!strcmp(line, "cut"))
            gTest.cut = (u8)v;
        else if (!strcmp(line, "cast_all"))
            gTest.castAll = v != 0;
        else if (!strcmp(line, "ult_gap"))
            gTest.ultGap = v != 0;
        else if (!strcmp(line, "mount_cycle"))
            gTest.mountCycle = (u8)(v < 0 ? 0 : v > 60 ? 60 : v);
        else if (!strcmp(line, "god"))
            gTest.god = v != 0;
        else if (!strcmp(line, "mg_win"))
            gTest.mgWin = v != 0;
        else if (!strcmp(line, "worldboss"))
            gTest.worldBoss = v != 0;
        else if (!strcmp(line, "hard_open"))
            gTest.hardOpen = v != 0;
        else if (!strcmp(line, "night"))
            gTest.night = v != 0;
        else if (!strcmp(line, "fest_mobs"))
            gTest.festMobs = v > 0;
        else if (!strcmp(line, "vault"))
            gTest.vault = (u8)(v < 0 ? 0 : v > 2 ? 2 : v);
        else if (!strcmp(line, "hard_here"))
            gTest.hardHere = v != 0;
        else if (!strcmp(line, "entry"))
            gTest.entry = v != 0;
        else if (!strcmp(line, "enrage_s"))
            gTest.enrageS = (u16)(v < 0 ? 0 : v > 3600 ? 3600 : v);
        else if (!strcmp(line, "endless_lives"))
            gTest.endlessLives = (u8)(v < 0 ? 0 : v > 99 ? 99 : v);
        else if (!strcmp(line, "run_cleared"))
            gTest.runCleared = (u16)(v < 0 ? 0 : v > 0xFFFF ? 0xFFFF : v);
        else if (!strcmp(line, "spawn_x"))
            gTest.spawnX = (s16)(v < 0 ? 0 : v > 4000 ? 4000 : v);
        else if (!strcmp(line, "visitors"))
            gTest.visitors = v != 0;
        else if (!strcmp(line, "life"))
            gTest.life = v != 0;
        else if (!strcmp(line, "shop"))
            gTest.shop = v != 0;
        else if (!strcmp(line, "page"))
            gTest.page = (s16)(v < 0 || v > 200 ? 0 : v);
        else if (!strcmp(line, "lure"))
            gTest.lure = v != 0;
        else if (!strcmp(line, "ail"))
            gTest.ail = (u32)v;
        else if (!strcmp(line, "day_add"))
            gTest.dayAdd = (s16)v;
        else if (!strcmp(line, "nest"))
            gTest.nest = (u8)v;
        else if (!strcmp(line, "powers"))
            gTest.powers = (u8)(v < 0 ? 0 : v > 9 ? 9 : v);
        else if (!strcmp(line, "elements"))
            gTest.elements = v != 0;
        else if (!strcmp(line, "scrolls"))
            gTest.scrolls = v != 0;
        else if (!strcmp(line, "scene"))
            gTest.scenePlus1 = (u8)(v < 0 || v > 250 ? 0 : v + 1);
        else if (!strcmp(line, "boot"))
            gTest.boot = v != 0;
        else if (!strcmp(line, "croft"))
            gTest.croft = v != 0;
        else if (!strcmp(line, "sound_stress"))
            gTest.soundStress = (u8)(v < 0 ? 0 : v > 40 ? 40 : v);
        else if (!strcmp(line, "music_fast"))
            gTest.musicFast = v != 0;
        else if (!strcmp(line, "spawn_y"))
            gTest.spawnY = (s16)(v < 0 ? 0 : v > 4000 ? 4000 : v);
        else if (!strcmp(line, "news"))
            gTest.news = v != 0;
        else if (!strcmp(line, "heirlooms"))
            gTest.heirlooms = v != 0;
        else if (!strcmp(line, "give")) {
            snprintf(gTest.give, sizeof gTest.give, "%s", eq + 1);
            gTest.give[strcspn(gTest.give, "\r\n ")] = 0;
        } else if (!strcmp(line, "film")) {
            snprintf(gTest.film, sizeof gTest.film, "%s", eq + 1);
            gTest.film[strcspn(gTest.film, "\r\n")] = 0;
        } else if (!strcmp(line, "mg")) {
            snprintf(gTest.mg, sizeof gTest.mg, "%s", eq + 1);
            gTest.mg[strcspn(gTest.mg, "\r\n")] = 0;
        } else if (!strcmp(line, "season")) {
            snprintf(gTest.season, sizeof gTest.season, "%s", eq + 1);
            gTest.season[strcspn(gTest.season, "\r\n ")] = 0;
        }
    }
    fclose(f);
}
