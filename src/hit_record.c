/* (776) The event-0x1d record -- see hit_record.h. */
#include "hit_record.h"

/* The handle is a tag in the top byte plus a running serial: no object
 * slot, script value or small counter looks like it, and a stale handle
 * (its ring entry reused) is told apart by the serial. */
#define HIT_TAG      0x7e000000u
#define HIT_TAG_MASK 0xff000000u
#define HIT_SERIAL   0x00ffffffu

static struct { HitRecord rec; uint32_t serial; int used; } s_ring[HIT_RECORD_RING];
static uint32_t s_serial;

uint32_t hit_record_make(int kind, float damage, int source)
{
    s_serial = (s_serial + 1) & HIT_SERIAL;
    if (s_serial == 0) s_serial = 1;
    int i = (int)(s_serial % HIT_RECORD_RING);
    s_ring[i].rec.kind = kind;
    s_ring[i].rec.damage = damage;
    s_ring[i].rec.source = source;
    s_ring[i].serial = s_serial;
    s_ring[i].used = 1;
    return HIT_TAG | s_serial;
}

int hit_record_get(uint32_t handle, HitRecord *out)
{
    if ((handle & HIT_TAG_MASK) != HIT_TAG) return 0;
    uint32_t serial = handle & HIT_SERIAL;
    int i = (int)(serial % HIT_RECORD_RING);
    if (!s_ring[i].used || s_ring[i].serial != serial) return 0;
    if (out) *out = s_ring[i].rec;
    return 1;
}
