#ifndef HH_AHF_FILEIO_H
#define HH_AHF_FILEIO_H

#include <stdint.h>

// AHF-backed file I/O — replaces GD-ROM file access in AHF mode.
// When _DAT_8c147b6c is non-zero, all operations read from the loaded
// AHF archive instead of the GD-ROM filesystem.
//
// Handles are small integer IDs (1..MAX_HANDLES), 0 = invalid.
// This avoids pointer-truncation issues on 64-bit platforms.

int  FUN_8c0a1ff8(const char *path, int mode);
int  FUN_8c0a2388(void *dst, int elem_size, int elem_count, int handle);
void FUN_8c0a22ec(int handle);
int  FUN_8c0a25e4(int handle, int offset, int whence);

#endif
