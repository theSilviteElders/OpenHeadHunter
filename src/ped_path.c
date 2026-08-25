/* ped_path.c -- siehe ped_path.h. */

#include <stdio.h>
#include <string.h>

#include "ped_path.h"

typedef struct {
    int   used;
    int   capacity;
    int   arg_b;              /* DC-Feld +0x04, Bedeutung nicht ausgelesen */
    int   count;
    float pt[PED_PATH_POINTS_MAX][2];   /* x, z -- y schreibt API[99] nicht */
    int   overflow_warned;
} PedPath;

static PedPath g_paths[PED_PATH_MAX];
static int     g_count = 0;

int ped_path_create(int capacity, int arg_b)
{
    if (g_count >= PED_PATH_MAX) {
        fprintf(stderr, "[pfad] kein Platz mehr fuer einen weiteren Pfad "
                        "(%d)\n", PED_PATH_MAX);
        return -1;
    }
    int i = g_count++;
    PedPath *p = &g_paths[i];
    memset(p, 0, sizeof(*p));
    p->used = 1;
    p->capacity = (capacity > 0) ? capacity : 0;
    if (p->capacity > PED_PATH_POINTS_MAX) p->capacity = PED_PATH_POINTS_MAX;
    p->arg_b = arg_b;
    fprintf(stderr, "[pfad] %d angelegt: Kapazitaet %d (angefordert %d), b=%d\n",
            i, p->capacity, capacity, arg_b);
    return i;
}

int ped_path_add_point(int index, float x, float z)
{
    if (index < 0 || index >= g_count || !g_paths[index].used) return 0;
    PedPath *p = &g_paths[index];
    if (p->count >= p->capacity || p->count >= PED_PATH_POINTS_MAX) {
        /* Die DC bricht hier ab ("Too many points added to pedestrian path").
         * Abbrechen waere hier die schlechtere Treue: ein Skript, das einen
         * Punkt zu viel setzt, soll den Lauf nicht beenden. Gemeldet wird es
         * einmal je Pfad. */
        if (!p->overflow_warned) {
            p->overflow_warned = 1;
            fprintf(stderr, "[pfad] %d ist voll (%d Punkte) -- weitere fallen "
                            "weg\n", index, p->count);
        }
        return 0;
    }
    p->pt[p->count][0] = x;
    p->pt[p->count][1] = z;
    p->count++;
    return 1;
}

int ped_path_count(void) { return g_count; }

int ped_path_point_count(int index)
{
    return (index >= 0 && index < g_count) ? g_paths[index].count : 0;
}

int ped_path_capacity(int index)
{
    return (index >= 0 && index < g_count) ? g_paths[index].capacity : 0;
}

int ped_path_point(int index, int k, float out[2])
{
    if (index < 0 || index >= g_count || !out) return 0;
    const PedPath *p = &g_paths[index];
    if (k < 0 || k >= p->count) return 0;
    out[0] = p->pt[k][0];
    out[1] = p->pt[k][1];
    return 1;
}

void ped_path_reset_all(void)
{
    memset(g_paths, 0, sizeof(g_paths));
    g_count = 0;
}

void ped_path_dump(const char *why)
{
    fprintf(stderr, "[pfad] %s -- %d Pfad(e)\n", why ? why : "", g_count);
    for (int i = 0; i < g_count; i++) {
        const PedPath *p = &g_paths[i];
        fprintf(stderr, "[pfad]   [%d] %d/%d Punkte, b=%d", i, p->count,
                p->capacity, p->arg_b);
        if (p->count > 0)
            fprintf(stderr, "  erster (%.0f, %.0f)  letzter (%.0f, %.0f)",
                    (double)p->pt[0][0], (double)p->pt[0][1],
                    (double)p->pt[p->count-1][0], (double)p->pt[p->count-1][1]);
        fprintf(stderr, "\n");
    }
}
