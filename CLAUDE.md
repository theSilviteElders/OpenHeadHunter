# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

> **Authoritative reference**: `AGENTS.md` — format specs, AOB tag details, bone/skinning invariants, render architecture. Read it before touching `aob_loader.c` or `asw_loader.c`.
> **Correction**: the note that used to be here (claiming POIN needs stride 16) was itself wrong and has been retracted — ground truth (decompiled `FUN_8c0b8a06`) confirms POIN/NVER/BPNT/VERT are **always stride 12** (3 floats), with no simple/complex mode branching at all. See `AGENTS.md`'s "Vertex format (POIN)" section and the `aob_viewer` invariants below.
> **Progress bars**: see the top of `AGENTS.md` for the two maintained completion bars (ASB script-API coverage, game-asset file coverage) — regenerate with `python3 tools/progress_bars.py`.

## Build & Run

```sh
make -j$(nproc)          # builds ./headhunter, ./aob_viewer, ./pvr_to_ppm, ./asset_debug, ...
./headhunter             # requires game data (see Data Files below)
./asset_debug            # Sichtgeraet fuer .AOB/.AOA, .ADP und .4XM (siehe unten)
./aob_viewer "/path/to/file.AOB"             # standalone, no game data needed
./aob_viewer "/path/to/file.AOB" --labels    # enable vertex index labels on start
./aob_viewer "/path/to/file.AOB" --save out.ppm   # render one frame, save PPM, quit
./pvr_to_ppm "/path/to/file.PVR" out.ppm     # decode a texture to a viewable image
```

Requires `libsdl2-dev`, `libgl-dev` (resolved via pkg-config) and `libopenal-dev` (linked directly, for `positional_audio.c`). C11. **CMake is outdated** — use Make only.

Build with ASB script VM instruction tracing: `ASB_TRACE=1 make -j$(nproc)`.

Pre-built reference binaries: `runable/headhunter_v{1,2,4}`

**Extract AHF archive**: `python3 tools/unpack_ahf.py <file.AHF> [outdir]`

**`asset_debug` -- ein Fenster fuer die drei Asset-Familien** (todo.md (597)). Kein Spielzustand,
kein Archiv: es liest die entpackten Dateien unter `assets/` direkt und zeigt genau eine davon.
Vier Modi, umschaltbar mit `0`/`1`/`2`/`3`:

In jedem Modus blaettert `SPACE` vor und `BACKSPACE` zurueck.

| Modus | Inhalt | Tasten |
|-------|--------|--------|
| 0 | Uebersicht, laedt nichts | 0/1/2/3 |
| 1 | Modell (`.AOB`) + Animation (`.AOA`/`.AIA`) | `A` Animation laden/anhalten, `LINKS`/`RECHTS` Clip wechseln, `L` Lichtquelle, `R` Kamera zurueck, Maus/Rad |
| 2 | Klang (`.ADP`), mit Wellenform + Abspielmarke | `R` nochmal abspielen |
| 3 | Film (`.4XM`), Bild + Ton | `W` Wiederholung an/aus (Vorgabe: an), `R` von vorn |

```sh
./asset_debug                                   # startet in Modus 0
./asset_debug --mode 1 --pick JACKHALFACTION    # gezielt eine Datei (10443 .AOB!)
./asset_debug --mode 3 --shot /tmp/f.ppm --after 3   # kopfloses Standbild nach 3 s
./asset_debug --selftest                        # ohne Fenster/GL, druckt Messwerte
```

Drei Dinge, die dabei zu wissen sind:
- Der Modellpfad haengt am **freistehenden** Leser aus `sdk/external/aob_viewer`, nicht am Lader des
  Spiels: `src/aob_loader.c`'s `aob_load()` geht ausschliesslich ueber `game_ahf_find_entry()` und
  kennt gar keinen Dateisystempfad (siehe `src/paths.h`). Der `.ADP`-Dekoder dagegen ist der des
  Spiels (`sdk/impl/audio64.c`), dessen Archivschicht mit Attrappen erfuellt wird -- wie in
  `tools/adp_walk.c`.
- Die Filme liegen **nicht** unter `assets/`: `MOVIES/*.4XM` sitzt direkt im GD-ROM-Dateisystem.
  `asset_debug` leitet den Pfad aus den konfigurierten Archivwurzeln ab (`.../AHFDATA/` ->
  `.../MOVIES`) und nimmt nur die erste Wurzel, die etwas hergibt -- `dump_v2/cd1` und
  `dump/cd1/data` sind dieselbe Extraktion und wuerden sonst jeden Film doppelt listen.
- Abgespielt wird der Film ueber **`ffmpeg` als Unterprozess** (Roh-RGB + s16le durch je ein Rohr).
  `.4XM` ist seit Jahren in FFmpeg (`libavformat/4xm.c`) -- damit kostet die Wiedergabe keine
  libav-Bauabhaengigkeit, aber `ffmpeg`/`ffprobe` muessen zur Laufzeit da sein.
- Das Bild haengt an der **Tonuhr**, und der dekodierte Ton ist regelmaessig ein Stueck KUERZER
  als das Bild (SCENE34.4XM: 13,47 s gegen 13,50 s). Laeuft der Ton aus, traegt ab da die Wanduhr
  weiter -- ohne das bleibt die Uhr stehen, das letzte Bild wird nie faellig und der Film friert
  ein, statt zu enden oder zu wiederholen. Siehe `video_audio_clock()` und todo.md (598).

**Decode a PVR texture to a viewable image**: `./pvr_to_ppm <file.PVR> out.ppm` — reuses the game's own decoder (`sdk/impl/pvr_texture.c`), so the output always matches what the game/`aob_viewer` actually sample. Useful for telling a UV-mapping bug apart from genuinely corrupt/wrong texture data (compare the raw atlas against the 3D render).

## Data Files

Game reads Dreamcast CD1 AHF archives. Search order (`src/ahf_manager.c:30-35`):
`./dump/cd1/data/AHFDATA/` → `../dump/cd1/data/AHFDATA/` → `./AHFDATA/` → CWD

Case-insensitive; `AHFDATA_`/`AHFData_` prefix stripped automatically.

`headhunter.cfg` (key=value, next to the binary) holds `window_width`/`window_height`/`fov_degrees`/`vsync`/`ahf_index`/`starting_scene` — loaded by `config_load()` on startup, written back by `config_save()` on exit. Missing file falls back to defaults.

## Architecture

Two binaries share most of the source:

**`headhunter`** — full game port skeleton:
- `src/main.c` → `game_init()` → `game_main_loop()` → `game_shutdown()`
- `src/config.c` — `headhunter.cfg` load/save
- `src/game_main.c` — two-scene system: browser (AHF asset viewer) + level; also drives per-frame ASB script dispatch and gamepad input (SDL_GameController mirrors keyboard actions in both scenes)
- `src/aob_loader.c` — `.AOB` model parser (DOWM header + tag stream, bone hierarchy, skinning)
- `src/aoa_loader.c` — `.AOA`/`.AIA` animation parser (IANI/AOA_ containers, ANGL/POS2/HGT_ keyframes, SLERP)
- `src/asw_loader.c` — `.ASW` level parser (scene graph, inline geometry, BSPG collision)
- `src/object.c` — 200-slot entity system with transform pipeline, animation playback
- `src/scene_manager.c` — 50-slot scene state machine
- `src/ahf_manager.c` / `ahf_fileio.c` — AHF archive loading
- `src/positional_audio.c` — OpenAL 3D positional audio for world sounds (ADP files found in the current AHF), running alongside `audio64`'s 2D ambient loops
- `src/asb_vm.c` / `src/asb_api.c` — ASB script bytecode VM (33-opcode stack machine, see `asb_vm.h`) and its 619-entry `CALL_API` stub table; wired into `game_main.c`'s per-frame loop via `g_level_scripts` (`asb_manager_t`)
- `src/game_state.h` — `GameState` struct; `_DAT_8c*` Ghidra globals → `g_state.field` macros
- `sdk/impl/` — Dreamcast SDK reimplemented on SDL2+OpenGL (`kamui2.c` is the renderer; most other SDK files are stubs)

**`aob_viewer`** (`sdk/external/aob_viewer/`) — standalone AOB inspector. Independent of `src/` and `sdk/impl/`. Supports three header formats: no-header (tag stream at byte 0), standard DOWM, and DOWMAP01 (363-entry offset table). Has its own parser (`aob_parser.c`), renderer, and GLSL shaders.

`aob_model_t` (in `aob_parser.h`) carries:
- `all_vertices[]` / `all_indices[]` — flat merged geometry (POIN positions only, UV=0; fallback path used only when a model has no UV data at all)
- `draw_verts[]` / `draw_indices[]` — UV-expanded geometry built by `build_draw_verts()` directly from each SIND corner's own `(vertex_idx, uv_idx, argb_idx)` triple (used for rendering when `n_draw_verts > 0`; this is the normal path for any textured model)
- `uv_table[4096][2]` — raw UVVE UV coordinates
- **Retracted, no longer exists**: `seam_vertex_map[512]`/`seam_hints_dl[]`/`seam_hints_sind[]`/`seam_hints_dlb[]`/`build_seam_map()` — an earlier, more complicated seam-reconstruction approach (OOB SIND index → separate DL-section lookup) that's been fully superseded (see the SIND invariant below) and removed from the source; if you see these names in old session notes, they're stale.

## Critical Invariants

**Software pre-transform** — all vertex transforms are done in CPU before submitting to OpenGL (`aob_render_with_matrix`, `aob_render_skinned`, `obj_render_opaque_skinned`). Never use GL matrix push/pop for game objects — vertices are submitted before `render_contexts()` flushes them, so GL matrix state is lost.

**Matrix format** — 3×4 row-major, translation at `m[3]`/`m[7]`/`m[11]`, row-vector convention (`v' = v × M`). `mul_3x4` is duplicated in both `aob_loader.c` and `object.c` — keep both in sync.

**LINK bone slots** — LINK entries' low 16 bits are **bone slots** (matching CHLD/3DTM pair indices), NOT node array indices. Always resolve via `slot_to_node[bone]`, never `nodes[bone]` directly.

**TREE tag** — first u16 is the **child count**, not a bone slot. TREE itself does not create a node. The embedded CHLD/3DTM sub-tags are found naturally by the flat parser.

**SIND is a triple stream, not a flat index list** — ground truth: decompiled `FUN_8c0b935c` (the real SURF/SIND reader) confirms each SIND "point" (strip corner) is an independent `(vertex_idx, uv_idx, argb_idx)` u16 triple, not a single vertex index. `vertex_idx` is local to the owning object's own POIN range (rebased to a global index in a post-parse pass, since SIND commonly precedes its own object's POIN in the file). This single finding retired the earlier, more complicated "OOB SIND index = UV-seam duplicate, resolved via a separate DL section" model (`seam_vertex_map`/`build_seam_map`, now removed) — a seam vertex just naturally gets its own `(vertex_idx, uv_idx, argb_idx)` triple with a different `uv_idx`, no special-casing needed. Implemented identically in both parsers: `sdk/external/aob_viewer/aob_parser.c`'s `build_draw_verts()` and `src/aob_loader.c` (search either for `FUN_8c0b935c`).

**POIN vertex stride** — always stride 12 (3 floats: x,y,z), unconditionally. Ground truth: decompiled `FUN_8c0b8a06` (the shared reader for POIN/NVER/BPNT/VERT) reads exactly `count * 0xc` bytes with no mode branching at all. The previous claim here (stride 16, "w padding") was itself the bug — retracted after hand-decoding JACKHALFACTION.AOB's body mesh byte-for-byte; see `AGENTS.md`'s "Vertex format (POIN)" section for the full writeup.

## Naming Conventions

- `FUN_8c*` names preserve Ghidra addresses for stub tracking.
- `_DAT_8c*` globals → `g_state.field` macros (see `game_state.h`).
- `ahf_fileio.c` has real implementations despite its `FUN_8c0a*` names.
- `JACK.AOB` (22KB) is accessories only (goggles, gun, watch). Full body mesh is `JACKHALFACTION.AOB` (212KB). **J key** loads JACKHALFACTION.AOB from HERO.AHF.

## Outstanding Work

`todo.md` has full roadmap. Active gaps:
- ~~UV-seam vertex deduplication~~ **STALE, corrected (2026-07)**: fully resolved, not partial — see the corrected SIND invariant above. `build_draw_verts()` handles every seam case via SIND's own per-corner UV index, no separate DL-section pass needed.
- ~~UV coordinates not yet wired to GL rendering~~ **STALE, corrected (2026-07)**: this is already fully implemented — `renderer.c`'s fallback draw path uploads `draw_verts`' UV attribute (attrib slot 1) into the VBO, loads a PVR texture per `surf_range`, and sets `uHasTexture` dynamically per draw call based on whether that range has a bound texture ID. Verified visually, not just by reading the wiring: `./aob_viewer assets/HERO/OBJECT/JACK/JACKHALFACTION.AOB --save` produces a real texture-mapped render (fabric/skin patterns visible on the body mesh), not flat colours.
- ~~BSPG sub-section parser (27-entry dispatch from `FUN_8c0bdd40`...)~~ **STALE, corrected**: the real collision pipeline (`bspg_parse`/`FUN_8c0bbaa0` + BSPT/GBSP) was already implemented and is rendering solid+wireframe collision geometry; `FUN_8c0bdd40`-based `bspg_parse_subobj_stream()` is dead code, never called. The actual remaining collision gap is response/physics (BSP tree queries for gameplay, not parsing) — see `todo.md` Phase 5
- ASB script VM is implemented and wired into the per-frame loop (33 opcodes, 619 `CALL_API` stubs), but most stubs are no-ops. API[88]/[601]/[41] were previously mislabeled "spawn_object"/anim-play/"play_sound" from their table position alone — ground-truthed via Ghidra and corrected: API[88] is actually an object-*type* animation-clip preloader (now implemented: resolves+parses the referenced `.aoa`/`.aia` from the current AHF, see `asb_api.c`'s `api_088`), API[601] is a HUD/menu index store (unrelated to animation), API[41] cancels entries in a generic job queue (unrelated to audio). API[368] plus siblings 370/371/372 all write into the same fixed-stride record table — traced deep enough (full 619/619 Ghidra coverage, see `scripts/ForceAsbApiFunctions.java`) to find that table is actually a 16-voice priority-based **3D sound-emitter** system feeding a confirmed real `acDigiSetPan`/`acDigiRequestEvent` call, not object spawning — meaning these four are likely the real script→audio bindings, not script→spawn. This isn't yet reconciled with `asb_api.c`'s existing `api_368`/`spawn_npc_at`, which treats it as an NPC spawn and empirically produces sane enemy placement — see `todo.md` Phase 4 before changing that code

## Controls

### `headhunter`

| Key | Action |
|-----|--------|
| SPACE | Cycle AHF archives |
| TAB / ← / → | Texture pages (browser) |
| R | Toggle PVR grid / AOB viewer / combined |
| L | Switch browser ↔ level scene |
| A | Load first .ASW from current archive |
| J | Load JACKHALFACTION.AOB (full body mesh from HERO.AHF) |
| B | Toggle bone hierarchy overlay |
| S | Play first ADP sound from current archive |
| WASD / ← / → / ↑ / ↓ | Move Jack (when spawned) / pan camera in XZ (when no player) |
| Mouse wheel | Zoom in / out (level scene) |
| F | Toggle depth fog (level scene) |
| H | Toggle directional lighting (level scene) |
| M | Toggle animation play/pause (level scene) |
| O | Toggle position markers for non-geometry objects (lights, AI markers, etc.) |
| N | Cycle animation clip (level scene) |
| Mouse drag / Scroll | Orbit / dolly zoom (browser scene) |
| P | Save screenshot (PPM) |

Gamepad (SDL_GameController) mirrors the keyboard actions above in both scenes — analog sticks for movement/camera, triggers/buttons for the mapped keys.

### `aob_viewer`

| Key | Action |
|-----|--------|
| 1 | Mode 1 — vertex points only (POIN) |
| 2 | Mode 2 — vertex points + wireframe (POIN + SIND) |
| 3 | Mode 3 — solid surfaces (POIN + SIND + SURF, default) |
| 4 | Mode 4 — ring loops (GL_LINE_LOOP per N vertices) |
| W | Cycle modes 1→2→3→4→1 |
| B | Toggle bone joint overlay |
| L | Toggle vertex index labels |
| T | Toggle test strip (line 0→1→…→N through POIN) |
| G | Toggle extra ring loops overlay |
| [ / ] | Decrease / increase ring size |
| R | Reset camera |
| P | Save screenshot to `/tmp/aob_shot.ppm` |
| ESC / Q | Quit |
| Left-drag | Orbit camera |
| Right-drag | Pan target up/down |
| Scroll | Zoom |
