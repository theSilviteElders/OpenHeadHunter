# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

> **Authoritative reference**: `AGENTS.md` — format specs, AOB tag details, bone/skinning invariants, render architecture. Read it before touching `aob_loader.c` or `asw_loader.c`.

## Build & Run

```sh
make -j$(nproc)          # builds ./headhunter and ./aob_viewer
./headhunter             # requires game data (see Data Files below)
./aob_viewer "/path/to/file.AOB"   # standalone, no game data needed
```

Requires `libsdl2-dev`, `libgl-dev` (resolved via pkg-config). C11. **CMake is outdated** — use Make only.

Pre-built reference binaries: `runable/headhunter_v{1,2,4}`

**Extract AHF archive**: `python3 tools/unpack_ahf.py <file.AHF> [outdir]`

## Data Files

Game reads Dreamcast CD1 AHF archives. Search order (`src/ahf_manager.c:30-35`):
`./dump/cd1/data/AHFDATA/` → `../dump/cd1/data/AHFDATA/` → `./AHFDATA/` → CWD

Case-insensitive; `AHFDATA_`/`AHFData_` prefix stripped automatically.

## Architecture

Two binaries share most of the source:

**`headhunter`** — full game port skeleton:
- `src/main.c` → `game_init()` → `game_main_loop()` → `game_shutdown()`
- `src/game_main.c` — two-scene system: browser (AHF asset viewer) + level
- `src/aob_loader.c` — `.AOB` model parser (DOWM header + tag stream, bone hierarchy, skinning)
- `src/aoa_loader.c` — `.AOA`/`.AIA` animation parser (IANI/AOA_ containers, ANGL/POS2/HGT_ keyframes, SLERP)
- `src/asw_loader.c` — `.ASW` level parser (scene graph, inline geometry, BSPG collision)
- `src/object.c` — 200-slot entity system with transform pipeline, animation playback
- `src/scene_manager.c` — 50-slot scene state machine
- `src/ahf_manager.c` / `ahf_fileio.c` — AHF archive loading
- `src/game_state.h` — `GameState` struct; `_DAT_8c*` Ghidra globals → `g_state.field` macros
- `sdk/impl/` — Dreamcast SDK reimplemented on SDL2+OpenGL (`kamui2.c` is the renderer; most other SDK files are stubs)

**`aob_viewer`** (`sdk/external/aob_viewer/`) — standalone AOB inspector with its own parser (`aob_parser.c`), renderer, and shader. Independent of `src/` and `sdk/impl/`. Supports three header formats: no-header (tag stream at byte 0), standard DOWM, and DOWMAP01 (363-entry offset table).

## Critical Invariants

**Software pre-transform** — all vertex transforms are done in CPU before submitting to OpenGL (`aob_render_with_matrix`, `aob_render_skinned`, `obj_render_opaque_skinned`). Never use GL matrix push/pop for game objects — vertices are submitted before `render_contexts()` flushes them, so GL matrix state is lost.

**Matrix format** — 3×4 row-major, translation at `m[3]`/`m[7]`/`m[11]`, row-vector convention (`v' = v × M`). `mul_3x4` is duplicated in both `aob_loader.c` and `object.c` — keep both in sync.

**LINK bone slots** — LINK entries' low 16 bits are **bone slots** (matching CHLD/3DTM pair indices), NOT node array indices. Always resolve via `slot_to_node[bone]`, never `nodes[bone]` directly.

**TREE tag** — first u16 is the **child count**, not a bone slot. TREE itself does not create a node. The embedded CHLD/3DTM sub-tags are found naturally by the flat parser.

**SIND indices are absolute** — they reference the global vertex buffer across all OBJS in the file, not local to each OBJS group. SIND indices ≥ POIN count are UV-seam duplicates: a DL section after SIND maps them back to a base vertex (same XYZ, different UV). This is resolved by `seam_vertex_map[]` in `aob_model_t` and `build_seam_map()` in the aob_viewer parser.

**POIN vertex stride** — all POIN data uses stride 16 (4 floats: x,y,z,w). The w component is padding and ignored. Mode 0 (simple, cc=0, vc≤128) uses the same 16-byte stride as complex mode — a prior bug defaulted `comp=3` giving stride 12, which corrupted all vertices after the first.

## Naming Conventions

- `FUN_8c*` names preserve Ghidra addresses for stub tracking.
- `_DAT_8c*` globals → `g_state.field` macros (see `game_state.h`).
- `ahf_fileio.c` has real implementations despite its `FUN_8c0a*` names.
- `JACK.AOB` (22KB) is accessories only (goggles, gun, watch). Full body mesh is `JACKHALFACTION.AOB` (212KB). **J key** loads JACKHALFACTION.AOB from HERO.AHF.

## Outstanding Work

`todo.md` has full roadmap. Active gaps:
- UV-seam vertex deduplication: SIND OOB indices need DL section analysis to resolve UV-correct positions (seam_vertex_map partially implemented in aob_viewer)
- UV coordinates not yet in VBO (UVVE parsed but not rendered)
- BSPG sub-section parser (27-entry dispatch from `FUN_8c0bdd40` — tags documented in `AGENTS.md`; full payload parsing still needs Ghidra)
- ASB script engine (Phase 4 — critical-path blocker for game logic)

## Controls (runtime)

| Key | Action |
|-----|--------|
| SPACE | Cycle AHF archives |
| TAB / ← / → | Texture pages (browser) |
| R | Toggle PVR grid / AOB viewer / combined |
| L | Switch browser ↔ level scene |
| A | Load first .ASW from current archive |
| J | Load JACKHALFACTION.AOB (full body mesh from HERO.AHF) |
| B | Toggle bone hierarchy overlay |
| S / ↑ / ↓ | Play / cycle .ADP sounds |
| M | Toggle animation play/pause (level scene) |
| N | Cycle animation clip (level scene) |
| Mouse drag / Scroll | Orbit / dolly zoom |
| P | Save screenshot (PPM) |
