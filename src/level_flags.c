/* level_flags.c -- see level_flags.h. Tables copied from 1ST_READ.BIN. */
#include "level_flags.h"
#include <stdio.h>
#include <stdlib.h>

static const short k_door[LEVEL_FLAGS_LEVELS] = {   /* 0x8c150e74 */
       0,    0,   20,   40,   60,   80,  100,  120,  140,  160,  180,  200,
     220,  240,  260,  280,  300,  320,  340,  360,  380,  400,  420,  440,
     460,  480,  500,  520,  540,  560,  580,  600,  620,  600,  620,  640,
     660,  680,  700,  720,  740,  760,  780,  800,  820,  840,  860,  880,
     900,  920,  940,  960,  980, 1000, 1020, 1040, 1060, 1080, 1100, 1120,
    1140, 1160, 1180, 1200, 1220, 1240, 1260, 1280, 1300, 1320, 1340, 1360,
    1380, 1400, 1420, 1440, 1460, 1480, 1500, 1520, 1540, 1560, 1580, 1600,
    1620, 1640, 1660, 1680, 1700, 1720, 1740, 1760,
};

static const short k_item[LEVEL_FLAGS_LEVELS] = {   /* 0x8c150fe4 */
       0,    0,   20,   40,   60,   80,  100,  120,  140,  160,  180,  200,
     220,  240,  260,  280,  300,  320,  340,  360,  380,  400,  420,  440,
     460,  480,  500,  520,  540,  560,  580,  600,  620,  640,  660,  680,
     700,  720,  740,  760,  780,  800,  820,  840,  860,  880,  900,  920,
     940,  960,  980, 1000, 1020, 1040, 1060, 1080, 1100, 1120, 1140, 1160,
    1180, 1200, 1220, 1240, 1260, 1280, 1300, 1320, 1340, 1360, 1380, 1400,
    1420, 1440, 1460, 1480, 1500, 1520, 1540, 1560, 1580, 1600, 1620, 1640,
    1660, 1680, 1700, 1720, 1740, 1760, 1780, 1800,
};

static const short k_loat[LEVEL_FLAGS_LEVELS] = {   /* 0x8c151154 */
       0,    0,   25,   50,   75,  100,  125,  150,  175,  200,  225,  250,
     275,  300,  325,  350,  375,  400,  425,  450,  475,  500,  525,  550,
     575,  600,  625,  650,  675,  700,  725,  750,  775,  800,  825,  850,
     875,  900,  925,  950,  975, 1000, 1025, 1050, 1075, 1100, 1125, 1150,
    1175, 1200, 1225, 1250, 1275, 1300, 1325, 1350, 1375, 1400, 1425, 1450,
    1475, 1500, 1525, 1550, 1575, 1600, 1625, 1650, 1675, 1700, 1725, 1750,
    1775, 1800, 1825, 1850, 1875, 1900, 1925, 1950, 1975, 2000, 2025, 2050,
    2075, 2100, 2125, 2150, 2175, 2200, 2225, 2250,
};

static int s_level;   /* 0x8c150e60 */

static int on(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_LEVEL_FLAG_BASE"); v = !(e && e[0] == '0'); }
    return v;
}

void level_flags_set_level(int n)
{
    s_level = n;
    if (getenv("HH_LEVEL_FLAG_TRACE"))
        fprintf(stderr, "[levelflag] Level %d: Basis Tuer %d, Gegenstand %d, Blickpunkt %d\n", n,
                level_flag_door(0), level_flag_item(0), level_flag_loat(0));
}

int level_flags_level(void) { return s_level; }

static int base(const short *t)
{
    if (!on() || s_level < 0 || s_level >= LEVEL_FLAGS_LEVELS) return 0;
    return t[s_level];
}

int level_flag_door(int index) { return base(k_door) + index; }
int level_flag_item(int index) { return base(k_item) + index; }
int level_flag_loat(int index) { return base(k_loat) + index; }
