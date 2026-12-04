#include "memory.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

typedef struct {
    void   *ptr;
    int     size;
    int     in_use;
} MemEntry;

static struct {
    uint8_t *pool;
    int      pool_size;
    int      pool_used;
    int      alignment;

    MemEntry entries[MEM_MAX_ENTRIES];
    int      entry_count;   // number of tracked entries
    int      entry_watermark;
} g_mem;

void mem_init(void *pool, int pool_size)
{
    g_mem.pool      = (uint8_t *)pool;
    g_mem.pool_size = pool_size;
    g_mem.pool_used = 0;
    g_mem.alignment = MEM_ALIGNMENT;
    g_mem.entry_count = 0;
    g_mem.entry_watermark = 0;

    memset(g_mem.entries, 0, sizeof(g_mem.entries));
    fprintf(stderr, "[mem] Allocator initialized: pool=%p size=%d align=%d max_entries=%d\n",
            pool, pool_size, MEM_ALIGNMENT, MEM_MAX_ENTRIES);
}

static int g_mem_peak_entries;
static int g_mem_peak_bytes;

int mem_peak_entries(void) { return g_mem_peak_entries; }
int mem_peak_bytes(void)   { return g_mem_peak_bytes; }

static int align_up(int size, int alignment)
{
    return (size + alignment - 1) & ~(alignment - 1);
}

static MemEntry *find_free_entry(void)
{
    for (int i = 0; i < MEM_MAX_ENTRIES; i++) {
        if (!g_mem.entries[i].in_use) {
            g_mem.entries[i].in_use = 1;
            if (i + 1 > g_mem.entry_watermark)
                g_mem.entry_watermark = i + 1;
            g_mem.entry_count++;
            return &g_mem.entries[i];
        }
    }
    return NULL;
}

static MemEntry *find_entry_by_ptr(const void *ptr)
{
    for (int i = 0; i < MEM_MAX_ENTRIES; i++) {
        if (g_mem.entries[i].in_use && g_mem.entries[i].ptr == ptr)
            return &g_mem.entries[i];
    }
    return NULL;
}

void *mem_alloc(int size)
{
    if (size <= 0) return NULL;

    int aligned = align_up(size, g_mem.alignment);

    if (g_mem.pool_used + aligned > g_mem.pool_size) {
        fprintf(stderr, "[mem] alloc(%d) FAILED: pool full (%d/%d used)\n",
                size, g_mem.pool_used, g_mem.pool_size);
        return NULL;
    }

    MemEntry *entry = find_free_entry();
    if (!entry) {
        fprintf(stderr, "[mem] alloc(%d) FAILED: no free entries (max %d)\n",
                size, MEM_MAX_ENTRIES);
        return NULL;
    }

    // Bump-allocate from pool
    void *ptr = g_mem.pool + g_mem.pool_used;
    g_mem.pool_used += aligned;

    // Ensure alignment
    uintptr_t addr = (uintptr_t)ptr;
    if (addr % g_mem.alignment != 0) {
        fprintf(stderr, "[mem] WARNING: alignment mismatch at %p (align %d)\n",
                ptr, g_mem.alignment);
    }

    entry->ptr  = ptr;
    entry->size = size;

    {   /* (605) Hoechststand mitschreiben. Ohne ihn ist jede Groesse oben
         * eine Schaetzung, und die naechste Grenze reisst wieder
         * unbemerkt. */
        int used = 0, i;
        for (i = 0; i < MEM_MAX_ENTRIES; i++) if (g_mem.entries[i].ptr) used++;
        if (used > g_mem_peak_entries) g_mem_peak_entries = used;
        if (g_mem.pool_used > g_mem_peak_bytes) g_mem_peak_bytes = g_mem.pool_used;
    }

    return ptr;
}

void mem_free(void *ptr)
{
    if (!ptr) return;

    MemEntry *entry = find_entry_by_ptr(ptr);
    if (!entry) {
        fprintf(stderr, "[mem] free(%p) FAILED: not found in allocation table\n", ptr);
        return;
    }

    entry->in_use = 0;
    g_mem.entry_count--;

    /* Der Pool gab frueher NIE Platz zurueck ("bump allocator doesn't
     * reclaim pool space on free"). Das ist die Ursache des Fehlerbildes
     * "alloc(584) FAILED: pool full (4193984/4194304 used)": `GameObject`
     * ist der einzige Nutzer dieses Pools (584 Byte, `objman_alloc`), ein
     * grosses Level legt 3567 Objekte an -- 1,99 MB -- und `objman_clear()`
     * gab beim Levelwechsel zwar die Tabelleneintraege frei, nicht aber den
     * Platz. Beim ZWEITEN Laden desselben Levels steht der Zeiger bei
     * 3,97 MB von 4,00 MB, und die naechste Anforderung scheitert. Genau
     * die Zahl, die im Fehler steht. Siehe todo.md (554).
     *
     * Zwei Regeln, beide sicher, solange nur eine Sorte Objekt aus diesem
     * Pool kommt (gemessen: `mem_alloc` hat genau einen Aufrufer):
     *
     *   1. LIFO-Ruecknahme -- wer den obersten Block freigibt, bekommt ihn
     *      zurueck. Deckt einzelne Freigaben in umgekehrter Anlegereihenfolge.
     *   2. Leerer Pool -- ist kein Eintrag mehr belegt, faengt der Zeiger
     *      wieder bei 0 an. Das ist der Fall, den `objman_clear()` erzeugt,
     *      und er raeumt den Pool vollstaendig, unabhaengig von der
     *      Freigabereihenfolge. */
    {
        int aligned = align_up(entry->size, g_mem.alignment);
        if ((char *)entry->ptr + aligned == (char *)g_mem.pool + g_mem.pool_used)
            g_mem.pool_used -= aligned;          /* Regel 1 */
        if (g_mem.entry_count <= 0) {
            g_mem.entry_count = 0;
            g_mem.pool_used = 0;                 /* Regel 2 */
        }
    }
    entry->ptr = NULL;
    entry->size = 0;
}

void *mem_realloc(void *ptr, int new_size)
{
    if (!ptr) return mem_alloc(new_size);
    if (new_size <= 0) { mem_free(ptr); return NULL; }

    MemEntry *entry = find_entry_by_ptr(ptr);
    if (!entry) {
        fprintf(stderr, "[mem] realloc(%p, %d) FAILED: not found\n", ptr, new_size);
        return NULL;
    }

    // If same size or smaller, return the same pointer
    if (new_size <= entry->size)
        return ptr;

    // Allocate new, copy, free old
    void *new_ptr = mem_alloc(new_size);
    if (!new_ptr) return NULL;

    memcpy(new_ptr, ptr, entry->size);
    mem_free(ptr);

    return new_ptr;
}

int mem_get_entry_count(void)
{
    return g_mem.entry_count;
}

int mem_get_used_size(void)
{
    return g_mem.pool_used;
}

int mem_get_pool_size(void)
{
    return g_mem.pool_size;
}

void *FUN_8c016a18(int size)
{
    return mem_alloc(size);
}
