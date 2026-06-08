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
- **Post-render hook** (`kmySetPostRenderHook` in kamui2) runs after `render_contexts()` but before swap. Used for bone overlay (B key) and AOB wireframe thumbnails in Combined mode (R key). Both use immediate GL — safe because contexts are already flushed.
- **Animation stubs** (`src/aob_loader.c`): `MANI`, `ANIM`, `LOOP` tags are recognized and logged but skipped (format unknown). `BONE` tag (per-vertex skinning) handled similarly — added to switch with skip-to-next-tag, removed from `IS_KNOWN_TOPLEVEL` to prevent false-positive byte-scan matches.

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
