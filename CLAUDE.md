# Headhunter PC Port — Agent Guide

## Build & Run

```sh
make -j$(nproc) && ./headhunter
```

Prerequisites: `libsdl2-dev`, `libgl-dev` (pkg-config resolved). C11/C99.

**⚠ CMake is outdated** — `sdk/CMakeLists.txt` lists 8 files vs Makefile's 12 (missing `adpcm`, `camera`, `memory`, `sh4math`); root `CMakeLists.txt` lists 6 src files vs Makefile's 10 (missing `ahf_fileio`, `asw_loader`, `object`, `scene_manager`). Use `make`.

Standalone utilities:
```sh
gcc -Isdk/include list_ahf.c sdk/impl/ahf_archive.c -o list_ahf   # list AHF entries
gcc -Isdk/include test_asw.c src/asw_loader.c src/ahf_fileio.c sdk/impl/ahf_archive.c -lm -o test_asw
```
Note: `test_asw.c` also needs `src/ahf_manager.c`, `src/object.c`, `src/aob_loader.c`, `sdk/impl/memory.c`, and `-Isrc` — and won't build without OpenGL/kamui2 deps for rendering stubs. Use `./headhunter` for testing instead.

## Data Files

Game requires dumped Dreamcast CD1 AHF archives. Search paths (`src/ahf_manager.c:30-35`):
1. `./dump/cd1/data/AHFDATA/`
2. `../dump/cd1/data/AHFDATA/`
3. `./AHFDATA/`
4. `""` (CWD)

Case-insensitive matching; `AHFDATA_` / `AHFData_` prefix stripped.

Extract AHF: `tools/unpack_ahf.py <file.AHF> [outdir]`

## Architecture

**SDK reimplementation** (`sdk/impl/`) — Dreamcast libs on SDL2+OpenGL:
- `kamui2.c` — renderer, input, window, texture cache; 9 render contexts
- `camera.c` — 6-type camera with orbit/dolly/shake/FOV lerp
- `sh4math.c` — SH-4 math (vec3, mat4, `_ftrv`, `_dcnv`, `_fipr`)
- `memory.c` — bump allocator, 200-entry tracking, 32-byte alignment
- `ahf_archive.c` / `pvr_texture.c` / `adpcm.c` — AHF, PVR, ADPCM decoders
- `audio64.c`, `sofdec.c`, `sg_mwa.c`, `shinobi.c`, `sh4_runtime.c` — mostly stubs

**Game code** (`src/`):
- `main.c` — entry: `game_init()` → `game_main_loop()` → `game_shutdown()`
- `game_main.c` — two-scene system (browser + level), input, AOB auto-test, stubs for 16 render/audio functions; `level_frame_camera()` helper for auto-framing
- `game_init.c` — system/render/audio init (4MB work area), region setup
- `ahf_manager.c` — AHF loading, 4 search paths; path matching strips `HEADHUNTER\` prefix, falls back to filename-only match
- `ahf_fileio.c` — GD-ROM file I/O via AHF (real code, retains `FUN_8c0a*` names)
- `aob_loader.c` — .AOB model parser/renderer (binary chunk format)
- `asw_loader.c` — .ASW level file parser (scene graph + inline geometry; BSPG collision/morph parser scans forward for next tag)
- `object.c` — 200-slot entity/object system with transform pipeline; `objman_render_all` sets context once per pass
- `scene_manager.c` — 50-slot scene state machine
- `game_state.h` — `GameState` struct, `_DAT_8cXXXXXX` → `g_state.field` macros

**Status**: ~543 functions across 22 source files, ~50% stubs. ~6,874 Ghidra `FUN_8c*` decompilations in parent `ghidra_output/`. Ported render pipeline: `FUN_8c159fc0/e20/a220/a3c0` (frame mgmt), `FUN_8c0e4006` (framerate gov), `FUN_8c15f1a6` (DCache flush), `FUN_8c122784` (G2 FIFO DMA), `FUN_8c016df8` (projection via `DAT_8c149f5c` PAL/NTSC flag), `FUN_8c11eca4` (866-line main game init/loop → audio buf calc + scene loop delegate).

## Conventions

- `FUN_8c*` names keep their Ghidra address for stub tracking
- `ahf_fileio.c` has real implementations (not stubs) despite `FUN_8c0a*` names
- No test framework, CI, linter, or formatter — the binary is the test
- Format specs: `docs/formats.md` (AHF, AOB, PVR, ASW)
- `session-ses_*.md` files are chat session dumps, not project sources

## Controls

| Key | Action |
|---|---|
| SPACE | Cycle AHF archives |
| TAB / LEFT / RIGHT | Texture pages (browser) |
| R | Toggle PVR grid / AOB viewer |
| L | Switch browser ↔ level scene |
| A | Load first .ASW from current archive |
| S / UP / DOWN | Play / cycle .ADP sounds |
| Mouse drag / Scroll | Orbit / dolly zoom |

## Status (2026-06-07)

- **FUN_8c11eca4** (866-line main game init/render loop) ported as standalone function — computes audio buffer sizes, sets `_DAT_8c30f724/728/72c/730` from screen dims, delegates per-frame to `game_main_loop()` + `FUN_8c016df8()`; SH-4 TA FIFO writes (250+ lines) and AICA DMA loop (260+ lines) dropped (handled by kamui2/SDL2 on PC)
- **ASW level loading**: POS_ tag positions now applied to GameObjects; bounding-sphere radius copied from AOB model for culling/camera framing
- **Level scene camera**: auto-frames bounding box of loaded objects via `level_frame_camera()` helper (centroid + `max_extent * 1.5f` distance, far plane = `max_extent * 4.0f`); reframes after 'A'-press ASW reload
- **Level scene init**: auto-searches all AHF archives for one containing `.ASW` files before loading (no more empty level on L press from initial HEADHUNTER archive)
- **BSPG section skip**: fixed — `sec_size` field is NOT a byte count (DUMMY: `sec_size=7` vs 54 actual bytes; BEACHAREA: `sec_size=262702` vs 606382 actual bytes). Now scans for next top-level tag within 1MB boundary instead.
- **Audio**: fully wired — ADPCM decoder (`adpcm.c`), AHF loading (`audio64.c:load_adp_from_ahf`), SDL audio output via callback mixing (16 channels, pan/volume/loop support); `a64FileInit()` called from `game_init()`, `acDigiRequestEvent()` plays sounds on S-key
- **Rendering optimization**: `kmySetRenderContext` moved out of per-object loops in `objman_render_all()` — set once per opaque/transparent pass instead of per-object
- **FUN_8c11eca4 audio buf integration**: audio buffer computation (`_DAT_8c30f724/728/72c/730` from w/h) inlined into `browser_scene_init()`; all remaining FUN_8c11* stubs verified as Dreamcast hardware ops or virtual thunks — correctly returning success values for PC
- **FUN_8c11eca4 as primary loop**: `game_main_loop()` now calls `FUN_8c11eca4` on first entry (after scene bootstrap), which drives the per-frame delegate to `game_main_loop_tick()` — matching the original Dreamcast game flow
- **Exit conditions wired**: `g_input.quit_requested` → `g_scene.flags[0xcf] = 0` → FUN_8c11eca4 loop exits → clean `game_shutdown()` via simplified `main()` (no explicit while loop)
- **AOB scene-graph hierarchy**: `aob_load()` now parses `TREE`, `3DTM`, `CHLD`, `3DND`, `2DND`, `LINK`, `BONE`, `DYN_A` tags into an `AOBNode[]` tree with parent-child relationships, 3×4 column-major local matrices, and node names; `aob_compute_world()` computes world transforms from the parent chain; `aob_dump()` prints hierarchy summary
- **Object animation pipeline**: `objman_update_all()` recomputes bone world transforms per-frame for all objects with AOB hierarchy, applying `obj->pos/rot/scale` at the root and accumulating through the parent chain; static objects (`OBJ_FLAG_STATIC`) skip per-frame update; demo idle animation rotates first child of root around Y axis
- **Key hierarchies found**: JACK.AOB, JACKACTIONOUTFIT.AOB, JACKHALFACTION.AOB, ANGELA.AOB (HERO.AHF) — all have TREE+3DTM+CHLD+3DND+BONE+LINK; all enemy biker/SWAT/guard models (ENEMIES.AHF) have full BONE+LINK hierarchy; highpoly weapons have CHLD+3DND+LINK but no BONE
- `_DAT_8c30f728`/`72c`/`730` macros added to `game_state.h` for audio buffer fields
- `bspg_parse()` now stores the BSPG count header field; sub-tag format (27 types from `FUN_8c0bdd40`) uses runtime-initialized constant table — full parser deferred
- Built with `make -j$(nproc)` — clean compile (1 unused-param warning)
- standalone `test_asw.c` no longer builds cleanly without full game deps (OpenGL, kamui2, aob_loader, game_state). Use `./headhunter` SDL binary for testing instead.

## Next Steps (prioritized)

1. Implement full BSPG sub-section parser (27-entry sub-object format from `FUN_8c0bdd40` — needs Ghidra/emulator to extract tag constant table)
2. Load character model (JACK.AOB) in level scene for visual bone hierarchy verification
3. Surface-to-bone association for skinned rendering
4. Benchmark BSPG scanning performance — if byte-by-byte through 606KB becomes an issue, switch to u32-aligned tag search

## Tools

- `tools/unpack_ahf.py` — extract AHF archives
- `tools/dat_freq.py` — scan Ghidra output for `DAT_*` frequency
- Parent `scripts/` — Ghidra decompilation automation (not yet committed)
