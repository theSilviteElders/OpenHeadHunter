/* world_sensors.c -- see world_sensors.h.
 *
 * TRIP WIRES.  API[588] (FUN_8c098864) appends a segment; FUN_8c0988c0, once
 * a frame after the object loop (FUN_8c04d830), sends each one through the
 * object query FUN_8c11658c with mask 0xffc0 and posts event 0x12 (object
 * hit, index) to the level script for every wire that is crossed.  The
 * static level is not asked.
 *
 * PUSH BOXES.  API[219] (FUN_8c03f760) appends (object, x length, z length);
 * FUN_8c03fb08 runs every active enemy and then the hero through
 * FUN_8c03f7ac.  The box lies in the object's own axes, half sides
 * 25 + 0.5 * length (0x8c03f950 / 0x8c03f954).  A figure inside all four
 * sides -- the height is not looked at -- is moved out through the nearest
 * one, by exactly its distance to it. */
#include "world_sensors.h"
#include "object.h"
#include "hero_body.h"
#include "asb_level.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_WIRES 32
#define MAX_BOXES 10                    /* the DC's three arrays, 0x28 bytes each */

static struct { float a[3], b[3]; int last; } s_wire[MAX_WIRES];
static int s_wires;
static struct { int object; float hx, hz; } s_box[MAX_BOXES];
static int s_boxes;

static int trace(void)
{
    static int t = -1;
    if (t < 0) t = getenv("HH_SENSOR_TRACE") ? 1 : 0;
    return t;
}

static int enabled(void)                /* HH_WORLD_SENSORS=0 = alt */
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_WORLD_SENSORS"); on = !(e && e[0] == '0'); }
    return on;
}

void world_sensors_reset(void) { s_wires = s_boxes = 0; }
int  push_box_count(void) { return enabled() ? s_boxes : 0; }

int trip_wire_add(const float from[3], const float to[3])
{
    if (s_wires >= MAX_WIRES) { fprintf(stderr, "[sensor] mehr als %d Draehte\n", MAX_WIRES); return -1; }
    memcpy(s_wire[s_wires].a, from, sizeof s_wire[0].a);
    memcpy(s_wire[s_wires].b, to, sizeof s_wire[0].b);
    s_wire[s_wires].last = -1;
    return s_wires++;
}

void push_box_add(int object, float len_x, float len_z)
{
    if (s_boxes >= MAX_BOXES) { fprintf(stderr, "[sensor] mehr als %d Schiebekaesten\n", MAX_BOXES); return; }
    s_box[s_boxes].object = object;
    s_box[s_boxes].hx = 25.0f + 0.5f * len_x;
    s_box[s_boxes].hz = 25.0f + 0.5f * len_z;
    s_boxes++;
}

void trip_wires_tick(void)
{
    if (!enabled()) return;
    static int tick;
    if (trace() && s_boxes && tick++ % 60 == 0)
        for (int i = 0; i < s_boxes; i++) {
            GameObject *o = objman_get(objman_get_global(), s_box[i].object);
            if (o) fprintf(stderr, "[sensor] Kasten %d bei (%.0f, %.0f, %.0f) Gier %.2f, Clipzeit %.1f\n",
                           s_box[i].object, o->pos[0], o->pos[1], o->pos[2], o->rot[1], o->anim_time);
        }
    for (int i = 0; i < s_wires; i++) {
        int obj = dyn_hull_hit_object(s_wire[i].a, s_wire[i].b, 0xffc0u);
        if (trace() && obj != s_wire[i].last) {
            GameObject *o = obj >= 0 ? objman_get(objman_get_global(), obj) : NULL;
            fprintf(stderr, "[sensor] Draht %d: %s (%d)\n", i, o ? o->name : "frei", obj);
        }
        s_wire[i].last = obj;
        if (obj >= 0) asb_event_to_level_script(0x12, (uint32_t)obj, (uint32_t)i);
    }
}

int push_boxes_apply(GameObject *f)
{
    int moved = 0;
    if (!enabled() || !f) return 0;
    for (int i = 0; i < s_boxes; i++) {
        GameObject *o = objman_get(objman_get_global(), s_box[i].object);
        if (!o || o == f) continue;
        static const float side[4][2] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
        const float zero[3] = { 0, 0, 0 };
        float c[3], best = 40000.0f, push[2] = { 0, 0 };
        int inside = 1;
        obj_local_to_world(o, zero, c);
        for (int k = 0; k < 4 && inside; k++) {
            const float n[3] = { side[k][0], 0.0f, side[k][1] };
            float w[3], h = side[k][0] != 0.0f ? s_box[i].hx : s_box[i].hz;
            obj_local_to_world(o, n, w);
            float nx = w[0] - c[0], nz = w[2] - c[2], l = sqrtf(nx * nx + nz * nz);
            if (l < 1e-6f) { inside = 0; break; }
            nx /= l; nz /= l;
            float d = h - ((f->pos[0] - o->pos[0]) * nx + (f->pos[2] - o->pos[2]) * nz);
            if (d < 0.0f) inside = 0;
            else if (d < best) { best = d; push[0] = nx * d; push[1] = nz * d; }
        }
        if (!inside) continue;
        f->pos[0] += push[0]; f->pos[2] += push[1];
        moved = 1;
        if (trace()) fprintf(stderr, "[sensor] Kasten %d schiebt '%s' um (%.0f, %.0f) nach (%.0f, %.0f, %.0f)\n",
                             s_box[i].object, f->name, push[0], push[1], f->pos[0], f->pos[1], f->pos[2]);
    }
    return moved;
}
