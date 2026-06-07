#include "game_state.h"

GameState g_state;

// TV/region flag (0 = PAL/50Hz, non-zero = NTSC/60Hz)
int  DAT_8c149f5c = 1;   // NTSC default

// AHF archive globals (standalone — used by game's decompiled file I/O)
int  _DAT_8c147b6c = 0;   // AHF loaded flag
int  DAT_8c147b70  = 0;   // file I/O disabled flag
int *_DAT_8c189b24 = NULL; // entry pointer table
int  _DAT_8c189ae8 = 0;    // entry count
int  _DAT_8c189b20 = 0;    // current entry index
int  _DAT_8c189ae0 = 0;    // handle ID (1 when AHF ready)
