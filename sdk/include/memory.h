#ifndef HH_MEMORY_H
#define HH_MEMORY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MEM_MAX_ENTRIES  4096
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

#ifdef __cplusplus
}
#endif

#endif
