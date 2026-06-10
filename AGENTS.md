# Headhunter PC Port — Agent Guide

## Build & Run

```sh
make -j$(nproc) && ./headhunter
```

Requires `libsdl2-dev`, `libgl-dev` (pkg-config resolved). C11.

**⚠ CMake is outdated** — both root and `sdk/CMakeLists.txt` miss source files vs Makefile. Use `make`.

Pre-built test binaries: `runable/headhunter_v4`

## Data Files

Game needs dumped Dreamcast CD1 AHF archives. Search paths (`src/ahf_manager.c:30-35`):
`./dump/cd1/data/AHFDATA/` → `../dump/cd1/data/AHFDATA/` → `./AHFDATA/` → CWD

Case-insensitive matching; `AHFDATA_` / `AHFData_` prefix stripped.
Extract AHF: `tools/unpack_ahf.py <file.AHF> [outdir]`

## Architecture

**SDK** (`sdk/impl/`) — Dreamcast libs reimplemented on SDL2+OpenGL:
- `kamui2.c` — renderer, input, window, texture cache, 9 render contexts
- `camera.c`, `sh4math.c`, `memory.c`, `adpcm.c`, `ahf_archive.c`, `pvr_texture.c`
- `audio64.c`, `sofdec.c`, `sg_mwa.c`, `shinobi.c`, `sh4_runtime.c` — mostly stubs

**Game code** (`src/`) — decompiled port logic:
- `main.c` → `game_init()` → `game_main_loop()` → `game_shutdown()`
- `game_main.c` — two-scene system (browser + level), camera auto-framing
- `aob_loader.c` — .AOB model parser/renderer (binary chunk format, bone hierarchy); `aob_render_skinned()` transforms vertices by bone world matrices
- `asw_loader.c` — .ASW level parser (scene graph + inline geometry + BSPG collision)
- `object.c` — 200-slot entity system with transform pipeline
- `scene_manager.c` — 50-slot scene state machine
- `ahf_manager.c` / `ahf_fileio.c` — AHF loading and GD-ROM file I/O
- `game_state.h` — `GameState` struct, `_DAT_8c*` → `g_state.field` macros

## AOB Format Notes

### File layout
- **DOWM header** at file start: first 4 bytes `DOWM`, then null-terminated name string, then (offset,size) uint32LE pairs terminated by (0,0). Tag stream starts after the terminator (scan byte-by-byte for first known top-level tag).
- **Tag stream** is a flat sequence of 4-byte tag + payload. JACK.AOB tag order: VERS → RADI → PSLI → COLI → LGLI → TREE → 3DTM → 22× (CHLD → 3DTM) → OBJS groups...

### Vertex format (POIN)
- **All vertices have stride 16** (4 floats x,y,z,w). The 4th float (w) is padding/ignored.
- **cc=0**: simple mode with vc_byte ≤ 128. Uses 4-float stride despite `comp` defaulting to 3 — **bug was `comp=3` giving stride 12, causing every vertex after the first to read `(w_n-1, x_n, y_n)` instead of `(x_n, y_n, z_n)`**. Fixed by changing default comp to 4.
- **cc=1**: complex mode, also stride 16 (4 floats). ELSE branch misreads the format — needs separate fix.
- **SIND indices are ABSOLUTE** — they reference into the global vertex buffer shared across all OBJS in the file, not local to each OBJS group.
- **OBJS without POIN** share vertices from the last POIN in the same file. Only 2 POINs in JACK.AOB (121+106=227 verts total); Casio surfaces have no POIN and reference Wp_Spas vertices.

### Bone hierarchy
- All 23 bones are at root level (parent=-1). TREE creates root, CHLD leaves + enters sibling. World transform = local matrix (no parent accumulation).
- LINK values: Goggles=0x00790006 (bone 6), Wp_Spas_Second=0x006a000a (bone 10), All_CasioWatch=0x006b0009 (bone 9). Bone index is lower 16 bits.
- HalfAction_Body uses LINK cnt=20 for skinned geometry.

### JACK.AOB vs JACKHALFACTION.AOB
- **JACK.AOB** (22KB) is ONLY accessories (Goggles, Wp_Spas_Second, All_CasioWatch). Not a standalone model.
- **JACKHALFACTION.AOB** (212KB) has the full body mesh: HalfAction_Body, All_Head, All_Shoe_Left/Right, All_CheapShadow, Goggles_Head, All_Shades, Action_Belt, Action_Holster, plus weapons (Wp_Spas, Wp_Mp5, Wp_BlackGuardian, etc.).
- The browser viewer loads JACK.AOB via J key — shows only accessories.

## Conventions & Gotchas

- `FUN_8c*` names keep their Ghidra address for stub tracking
- `ahf_fileio.c` has real implementations despite `FUN_8c0a*` names
- `_DAT_8c*` globals map to `g_state.field` macros (see `game_state.h`)
- No test framework, CI, linter, or formatter — run the binary to test
- `docs/formats.md` — AHF, AOB, PVR, ASW format specs
- `session-ses_*.md` are chat session logs, not project docs
- `todo.md` has current development priorities
- Standalone `test_asw.c` also needs `ahf_manager.c`, `object.c`, `aob_loader.c`, `memory.c`, `-Isrc`, and won't build without OpenGL/kamui2 stubs — use `./headhunter`
- Rendering uses software pre-transform throughout (`aob_render_with_matrix`, `aob_render_skinned`, `obj_render_opaque_skinned`) to avoid `context_flush` timing issues — GL matrix push/pop would be lost because vertices are submitted early but rendered later by `render_contexts()`.
- `aob_render()` now calls `aob_render_with_matrix(identity)` for backward compat.
- AOB browser viewer has a 48-slot model cache (`browser_get_aob`/`browser_clear_aob_cache`) — avoids reloading the entire model from AHF archive each frame. Entry list cached in `cache_browser_list()`; `browser_get_aob` loads + caches per-path on first access.
- **Matrix format**: 3×4 row-major (3 rows × 4 columns), translation at `m[3]`, `m[7]`, `m[11]`. Vertex transform: `v' = v × M` (row-vector on left). Duplicate `mul_3x4` in both `aob_loader.c` and `object.c` — keep both in sync. Fixed a bug where `mul_3x4` computed `b*a` instead of `a*b` (wrong parent×child composition), causing bone world transforms to be incorrect with non-identity parent rotation.
- **Vertex stride = 16**: All POIN vertices have 4 floats (x,y,z,w) regardless of cc_byte. The `comp` default was `3` giving stride 12 — fixed to `4` (stride 16) in both `aob_loader.c` POIN handlers (main loop and `parse_surf_subtags`). The 4th float is read but ignored (`vals[3]`).
- **JACK.AOB is accessories only** (22KB, goggles+gun+watch). Full body mesh is in JACKHALFACTION.AOB (212KB) with 23 bones, `HalfAction_Body` (skinned, 20 LINK entries), `All_Head`, `All_Shades`, `Action_Belt`, weapons, etc.
- **JACKHALFACTION.AOB POINs use cc=1** (4-component mode). The ELSE branch misparses these — reads vc/cc bytes as a "mode word", then garbage for vert/comp counts. Needs fixing to handle cc=1 as direct 4-float data.
- **Post-render hook** (`kmySetPostRenderHook` in kamui2) runs after `render_contexts()` but before swap. Used for bone overlay (B key) and AOB wireframe thumbnails in Combined mode (R key). Both use immediate GL — safe because contexts are already flushed.
- **Animation parser** (`src/aoa_loader.c`): `MANI`, `ANIM`, `LOOP` tags belong to `.AOA`/`.AIA` format, not AOB. `aoa_parse_iani()` handles IANI container (`.AIA` files); `aoa_parse()` handles AOA_ container (`.AOA` files with multiple ANIM clips). DATA sections contain tagged records: `ANGL` (bone rotation + translation as quaternion), `POS2` (position), `HGT_` (height). Added to `SRC_OBJS` in Makefile.
- **BSPG format** (`src/asw_loader.c`): BSPG header is two u16s (`sub_obj_count`, `type_count`) followed by `type_count * u16` type indices and per-object data. The 27-entry sub-type dispatch table from `FUN_8c0bdd40` is needed for full parsing. The BSPG → BSPT → GBSP hierarchy forms the collision geometry. `bspg_parse()` reads the header; the payload is still skipped until the dispatch table is extracted from the Dreamcast binary.

## Controls (runtime)

| Key | Action |
|---|---|
| SPACE | Cycle AHF archives |
| TAB / LEFT / RIGHT | Texture pages (browser) |
| R | Toggle PVR grid / AOB viewer / combined |
| L | Switch browser ↔ level scene |
| A | Load first .ASW from current archive |
| J | Load JACK.AOB (browser: inspect bone hierarchy; level: place at scene center) |
| B | Toggle bone hierarchy overlay (AOB viewer) |
| S / UP / DOWN | Play / cycle .ADP sounds |
| Mouse drag / Scroll | Orbit / dolly zoom |
