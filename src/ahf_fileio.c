#include "ahf_fileio.h"
#include "game_state.h"
#include "ahf_manager.h"
#include <string.h>
#include <stdint.h>
#include <stdlib.h>

// Handle structure layout (matching Dreamcast offsets):
// +0x00000: buffer (0x19000 bytes) — AHF mode: first ptr-size bytes hold entry data ptr
// +0x19000: GD-ROM fd (4 bytes, set to 0 in AHF mode)
// +0x19004: buffer position (4 bytes, unused in AHF)
// +0x19008: sector tracking (4 bytes, unused in AHF)
// +0x1900c: flag (4 bytes, unused in AHF)
// +0x19014: file size (4 bytes)
// +0x1901c: read position (4 bytes)

#define HH_ENTRY_PTR   0
#define HH_GDROM_FD    0x19000
#define HH_BUF_POS     0x19004
#define HH_FILE_SIZE   0x19014
#define HH_FILE_POS    0x1901c
#define HH_HANDLE_SZ   0x19020

#define MAX_HANDLES 4

// Handle table: maps small int IDs to real pointers
static uint8_t *g_handles[MAX_HANDLES] = {NULL};

static int handle_register(uint8_t *ptr)
{
    for (int i = 0; i < MAX_HANDLES; i++) {
        if (!g_handles[i]) {
            g_handles[i] = ptr;
            return i + 1;
        }
    }
    return 0;
}

static uint8_t *handle_ptr(int id)
{
    if (id < 1 || id > MAX_HANDLES) return NULL;
    return g_handles[id - 1];
}

static void handle_unregister(int id)
{
    if (id >= 1 && id <= MAX_HANDLES)
        g_handles[id - 1] = NULL;
}

static void path_toupper(char *p)
{
    for (; *p; p++)
        if (*p >= 'a' && *p <= 'z')
            *p -= 32;
}

// AHF-backed fopen — replaces FUN_8c0a1ff8
// Returns int handle ID (1..MAX_HANDLES) or 0 on failure
int FUN_8c0a1ff8(const char *path, int mode)
{
    (void)mode;
    if (!_DAT_8c147b6c) return 0;

    char buf[256];
    buf[0] = '\0';
    strncat(buf, path, sizeof(buf) - 1);
    path_toupper(buf);

    if (!game_ahf_find_entry(buf))
        return 0;

    uint8_t *h = (uint8_t *)calloc(1, HH_HANDLE_SZ);
    if (!h) return 0;

    *(const void **)(h + HH_ENTRY_PTR) = game_ahf_entry_data();
    *(uint32_t *)(h + HH_FILE_SIZE) = game_ahf_entry_size();
    *(uint32_t *)(h + HH_FILE_POS) = 0;
    *(uint32_t *)(h + HH_GDROM_FD) = 0;

    int id = handle_register(h);
    if (!id) { free(h); return 0; }
    return id;
}

// AHF-backed fread — replaces FUN_8c0a2388
// Returns number of elements read
int FUN_8c0a2388(void *dst, int elem_size, int elem_count, int handle)
{
    uint8_t *h = handle_ptr(handle);
    if (!h || !dst) return 0;

    const void *entry_data = *(const void **)(h + HH_ENTRY_PTR);
    if (!entry_data) return 0;

    uint32_t file_size = *(uint32_t *)(h + HH_FILE_SIZE);
    uint32_t position  = *(uint32_t *)(h + HH_FILE_POS);

    int total = elem_size * elem_count;
    if (position + total > file_size) {
        if (position >= file_size) return 0;
        total = file_size - position;
    }

    memcpy(dst, (const uint8_t *)entry_data + position, (size_t)total);
    *(uint32_t *)(h + HH_FILE_POS) = position + total;

    return total / elem_size;
}

// AHF-backed fclose — replaces FUN_8c0a22ec
void FUN_8c0a22ec(int handle)
{
    uint8_t *h = handle_ptr(handle);
    if (!h) return;
    handle_unregister(handle);
    free(h);
}

// AHF-backed fseek — replaces FUN_8c0a25e4
// whence: 0=SEEK_SET, 1=SEEK_CUR
int FUN_8c0a25e4(int handle, int offset, int whence)
{
    uint8_t *h = handle_ptr(handle);
    if (!h) return -1;

    uint32_t file_size = *(uint32_t *)(h + HH_FILE_SIZE);
    uint32_t position  = *(uint32_t *)(h + HH_FILE_POS);

    switch (whence) {
    case 0:
        position = (offset < 0) ? 0 : (uint32_t)offset;
        break;
    case 1:
        if (offset < 0 && (uint32_t)(-offset) > position)
            position = 0;
        else
            position += offset;
        break;
    default:
        return -1;
    }

    if (position > file_size)
        position = file_size;
    *(uint32_t *)(h + HH_FILE_POS) = position;
    return 0;
}
