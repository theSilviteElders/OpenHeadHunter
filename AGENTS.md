# Headhunter PC Port — Agent Guide

## Build & Run

```sh
make -j$(nproc) && ./headhunter
```

Prerequisites: `libsdl2-dev`, `libgl-dev` (pkg-config resolved). C11/C99.

**⚠ CMake is outdated** — both `CMakeLists.txt` files lag the Makefile by 8+
source files. Use `make` as the authoritative build system.

## Architecture

**SDK reimplementation** (`sdk/impl/`) — Dreamcast libs on SDL2+OpenGL:
- `kamui2.c` — renderer, input, window, texture cache; 9 render contexts
- `camera.c` — 6-type camera with orbit/dolly/shake/FOV lerp
- `sh4math.c` — SH-4 math intrinsics (vec3, mat4, `_ftrv`, `_dcnv`, `_fipr`)
- `memory.c` — bump allocator, 200-entry tracking table, 32-byte alignment
- `ahf_archive.c` / `pvr_texture.c` / `adpcm.c` — AHF, PVR, ADPCM decoders
- `audio64.c`, `sofdec.c`, `sg_mwa.c`, `shinobi.c`, `sh4_runtime.c` — mostly stubs

**Game code** (`src/`):
- `main.c` — entry: `game_init()` → `game_main_loop()` → `game_shutdown()`
- `game_main.c` — two-scene system (browser + level), all input, AOB auto-test
- `game_init.c` — system/render/audio init (4MB work area), region setup
- `ahf_manager.c` — AHF loading with 4 search paths (see Data Files)
- `ahf_fileio.c` — GD-ROM file I/O via AHF (retains `FUN_8c0a*` names but real code)
- `aob_loader.c` — .AOB model parser/renderer (binary chunk format)
- `asw_loader.c` — .ASW level file parser: scene graph with NAME/OBJS/BSPG tags
- `object.c` — 200-slot entity/object system with transform pipeline
- `scene_manager.c` — 50-slot scene state machine
- `game_state.h` — `GameState` struct with `_DAT_8cXXXXXX` → `g_state.field` macros

**State**: ~510 functions across 22 C files, ~272 stubs (~53%). ~6,874 Ghidra
`FUN_8c*` files in parent `ghidra_output/` waiting to be ported.

## Data Files

Game requires dumped Dreamcast CD1 AHF archives. Search paths (`src/ahf_manager.c:30-35`):
1. `./dump/cd1/data/AHFDATA/`
2. `../dump/cd1/data/AHFDATA/`
3. `./AHFDATA/`
4. `""` (CWD)

Case-insensitive matching; `AHFDATA_` / `AHFData_` prefix stripped.

## Conventions

- `FUN_8c*` names keep their Ghidra address for tracking stubs
- `ahf_fileio.c` has real `FUN_8c0a*` implementations (not stubs)
- No test framework — the binary is the test. No CI, linter, or formatter.

## Controls

| Key | Action |
|---|---|
| SPACE | Cycle AHF archives (both scenes) |
| TAB / LEFT / RIGHT | Texture pages (browser) |
| R | Toggle PVR grid / AOB viewer (browser) |
| L | Switch browser ↔ level scene |
| A | Load first .ASW from current archive (level) |
| S | Play first .ADP sound (level) |
| UP / DOWN | Cycle ADP files in archive (level) |
| Mouse drag | Orbit camera |
| Scroll | Dolly zoom |

## Tools

- `tools/unpack_ahf.py <file.AHF> [outdir]` — extract AHF archive contents
- `tools/dat_freq.py [dir]` — scan Ghidra output for `DAT_*` frequency
- `list_ahf.c` — standalone AHF lister: `gcc -Isdk/include list_ahf.c sdk/impl/ahf_archive.c -o list_ahf`
- Parent `scripts/` — Ghidra decompilation automation (`decompile_headhunter.sh`, ExportDecompiledFunctions.java)

## Reference

- `docs/formats.md` — AHF, AOB, PVR specs (SFD/ADX/SG_MWA stubs only)
- `./CLAUDE.md` — legacy duplicate of this file (will drift)

## PVR Texture Format

### Supported Encoding Types

| Category (`tex_type & 0xFF00`) | Name | Description | Status |
|---|---|---|---|
| `0x0300` | `KM_TEXTURE_VQ` | VQ without mipmaps | Supported |
| `0x0400` | `KM_TEXTURE_VQ_MIP` | VQ with full mipmap chain | Supported (Jun 2026) |

Pixel format sub-types (`tex_type & 0x00FF`): `0x00` ARGB1555, `0x01` RGB565, `0x02` ARGB4444, `0x05` RGB555.

VQ decoding reads a 256-entry codebook (2048 bytes) + per-level index data (1 byte per 2×2 block). Category 0x0400 textures have mip-chain index data appended after the base level; the decoder reads only the codebook + base-level indices.

No GBIX-prefixed textures found across all 70+ AHF archives.

## ASW (.ASW) Level File Format

### Overview
ASW files are **scene graphs** containing both scene structure AND inline geometry. Each object begins with a `NAME` tag, followed by AOB-like chunk data (POIN, SIND, UVVE, TEXT, etc.) and metadata tags (3DTM, RADI, BBOX, POS_). Level geometry is embedded inline; only special/interactive objects (POLICECARS, PALM, GATEBOM_BA, etc.) have separate .AOB files under `OBJECT/<level>/`.

### File Structure (top-down)
```
WRLD       — world section marker (0 bytes)
VERS       — version string, 4 bytes (e.g. "0201")
OBJS       — marks start of object definitions
  NAME     — [u16 len] [string] — object name
             Followed by mixed inline data until OBJE:
             * AOB chunks: POIN, SIND, UVVE, TEXT, SURF, etc.
             * Metadata:   3DTM (48B), RADI, BBOX (24B), POS_ (12B)
  OBJE     — end of object definition
  (repeat NAME+OBJE for each scene object)
BSPG       — collision BSP tree — NOT renderable
BSPT       — BSP tree node data
EEOF/EOF_  — end of file
```

### Key Design Decisions
- **Geometry IS inlined** — each object's mesh data follows its NAME tag as AOB chunks.
- **Hybrid loading**: `asw_load()` first tries inline mesh parsing via `parse_inline_mesh()`, then falls back to external `OBJECT/<name>.AOB` for special objects.
- **BSPG is BSP collision**, not triangle mesh — skip using its explicit `[u32 size]` field.
- **LE byte order** for all multi-byte values.
- **No universal tag-size-value format** — each tag uses its own scheme.
- **Object names** are scene-graph node names (250+ per level), not file paths. Examples: `LODdummy_GrayHouseNorth`, `tunnel6_walls`, `Roadmain_06`, `Water_Pillar_Wave_19`.

### Archive Organization (BEACHAREA.AHF example)
- `OBJECT\BEACHAREA\BEACHAREA.ASW` — scene graph with inline geometry (~4.2MB)
- `OBJECT\BEACHAREA\*.AOB` — special objects (POLICECARS, PALM, GATEBOM_BA...)
- `OBJECT\BEACHAREA\*.AMA` — animation data
- `TEXTURE\BEACHAREA\*.PVR` — level textures
- Level map AOBs live under `OBJECT\MAPS\` (shared across archives)

### BSPG is NOT renderable
Confirmed by analyzing BEACHAREA.ASW:
- The BSPG body contains repeating `[u32 4] + [4×float3]` sequences — these are **morph target deltas**, not vertex positions.
- The 28-byte prefix defines 7 vertex-index-range pairs for destructible collision geometry.
- The 27-entry OBJS tag dispatcher (`FUN_8c0bdd40`) cannot match BSPG data because `FUN_8c124068` compares both parameters as pointers, but BSPG provides raw binary data.

## Functions analyzed

| Function | Tags | Purpose | Status |
|---|---|---|---|
| `FUN_8c0bfd46` | 17 | Main .AOB object parser (calls `FUN_8c0bdd40` at case 0xD) | C code read |
| `FUN_8c0bdd40` | 27 | BSPG sub-object parser (switch cases 0-0x1A) | Tag init unknown |
| `FUN_8c124068` | — | Null-terminated uint32 string compare | C code read |
| `FUN_8c0a2388` | — | File read function | Known signature |
| `FUN_8c09bf34` | — | `malloc` equivalent | Known signature |
| `FUN_8c09c008` | — | `calloc` equivalent | Known signature |
| `FUN_8c0b8638` | — | Object ID allocator (case 1) | Not read |
| `FUN_8c0b885a` | — | Sub-parser (case 4) | Not read |
| `FUN_8c0b8a06` | — | Data allocation+copier (cases 0xC, 0xF, 0x10) | Not read |
| `FUN_8c0b935c` | — | Per-face vertex processing (case 0x14) | Not read |
| `FUN_8c0bf1bc` | — | Post-processing (case 0x15) | Not read |
| `FUN_8c0ba380` | — | Array reader (cases 8, 0xD, 0xE, 0x12) | Not read |
| `FUN_8c0bcdd0` | — | Vertex data reader (case 0xA inner loop) | Not read |
| `FUN_8c010514` | — | Render state update (return path) | Not read |
