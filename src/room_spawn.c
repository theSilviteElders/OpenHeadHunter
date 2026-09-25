/* room_spawn.c -- siehe room_spawn.h fuer die ROM-Grundlage. */
#include <stdio.h>
#include <stdlib.h>

#include "room_spawn.h"

int room_spawn_eligible(int mode, int in_cell)
{
    /* Wort fuer Wort die Kette des ROM. Ein `mode`, den sie nicht kennt --
     * und 3 ist der haeufigste des Korpus --, faellt hinten heraus. */
    if (mode == ROOM_SPAWN_MODE_ALL) return 1;
    if (in_cell < 0) {
        /* Ohne Zellenbegriff sind 1 und 2 nicht entscheidbar. Sie wie Modus 0
         * zu behandeln ist die vorsichtige Wahl: sie setzt zu viele Punkte
         * zu, nie zu wenige, und steht hier benannt. */
        if (mode == ROOM_SPAWN_MODE_IN_CELL || mode == ROOM_SPAWN_MODE_NOT_IN_CELL)
            return 1;
        return 0;
    }
    if (mode == ROOM_SPAWN_MODE_IN_CELL)     return in_cell != 0;
    if (mode == ROOM_SPAWN_MODE_NOT_IN_CELL) return in_cell == 0;
    return 0;
}

int room_spawn_mode_can_spawn(int mode)
{
    return mode == ROOM_SPAWN_MODE_ALL ||
           mode == ROOM_SPAWN_MODE_IN_CELL ||
           mode == ROOM_SPAWN_MODE_NOT_IN_CELL;
}

int room_spawn_pick(int mask, int count)
{
    /* FUN_8c06e9b0: `if (maske == 0) -1; else zufall % anzahl`. Der GANZE
     * Wert entscheidet, nicht Bit 0 -- siehe Kopf. */
    if (mask == 0 || count <= 0) return -1;
    return rand() % count;
}

void room_spawn_selftest(void)
{
    static int done = 0;
    const char *e = getenv("HH_ROOM_SPAWN_TEST");
    if (done || !e || e[0] == '0') return;
    done = 1;

    fprintf(stderr, "[raum-test] Modus: 0=%d/%d  1=%d/%d  2=%d/%d  3=%d/%d "
                    "(in Zelle / ausserhalb)\n",
            room_spawn_eligible(0, 1), room_spawn_eligible(0, 0),
            room_spawn_eligible(1, 1), room_spawn_eligible(1, 0),
            room_spawn_eligible(2, 1), room_spawn_eligible(2, 0),
            room_spawn_eligible(3, 1), room_spawn_eligible(3, 0));
    fprintf(stderr, "[raum-test] Modus 3 kann spawnen: %d (erwartet 0); "
                    "Modus 0: %d (erwartet 1)\n",
            room_spawn_mode_can_spawn(3), room_spawn_mode_can_spawn(0));
    fprintf(stderr, "[raum-test] ohne Zellenwissen: 1=%d 2=%d (beide 1, "
                    "als Modus 0 behandelt), 3=%d (0)\n",
            room_spawn_eligible(1, -1), room_spawn_eligible(2, -1),
            room_spawn_eligible(3, -1));
    /* Die Maske: 0 -> -1, jeder andere Wert -> ein Index. Genau hier lag der
     * Unterschied zwischen `& 1` und `!= 0`. */
    int p0 = room_spawn_pick(0, 5), p2 = room_spawn_pick(2, 5), p1 = room_spawn_pick(1, 5);
    fprintf(stderr, "[raum-test] Wahl: maske 0 -> %d (erwartet -1), "
                    "maske 2 -> %d, maske 1 -> %d (beide 0..4) -- %s\n",
            p0, p2, p1,
            (p0 == -1 && p2 >= 0 && p2 < 5 && p1 >= 0 && p1 < 5) ? "ok" : "FALSCH");
}
