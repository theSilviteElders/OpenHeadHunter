#ifndef HH_MEMORY_H
#define HH_MEMORY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* (605) 4096 war die Grenze, die in FACTORYAREA zuerst riss -- und zwar
 * NICHT die, nach der es aussah. `MAX_OBJECTS` in `src/object.h` stand
 * ebenfalls auf 4096, und der Lader meldete "4096 objects": zwei
 * voneinander unabhaengige Grenzen mit demselben Wert, weshalb die eine wie
 * die andere aussah. Gebremst hat diese hier -- die Zahl der
 * VERWALTUNGSEINTRAEGE, nicht die der Objekte:
 *
 *     [mem] alloc(N) FAILED: no free entries (max 4096)   2808 mal
 *
 * Jeder `GameObject` belegt einen Eintrag; FACTORYAREA will 6903 Objekte
 * allein aus seinem `.ASW`, FACTORYAREA_NIGHT 7743. Der Pool selbst ist
 * die zweite Grenze und lag mit 4 MB fast genauso knapp (4096 x 584 B =
 * 2,4 MB, die fehlenden 2808 haetten ihn gesprengt) -- beide sind
 * mitgewachsen, siehe `src/game_init.c`.
 *
 * Die Zahlen sind nicht geraten: `mem_peak_entries()`/`mem_peak_bytes()`
 * melden am Ende jedes Laufs, wie weit es wirklich gekommen ist. */
#define MEM_MAX_ENTRIES  16384
#define MEM_ALIGNMENT    32

void  mem_init(void *pool, int pool_size);
void *mem_alloc(int size);
void  mem_free(void *ptr);
void *mem_realloc(void *ptr, int new_size);
int   mem_get_entry_count(void);
int   mem_get_used_size(void);
int   mem_get_pool_size(void);

// Direct SH-4 ABI entry points
void *FUN_8c016a18(int size);

/* Hoechststand seit `mem_init()` -- damit die Groessen oben gemessen und
 * nicht geschaetzt sind. */
int mem_peak_entries(void);
int mem_peak_bytes(void);

#ifdef __cplusplus
}
#endif

#endif
