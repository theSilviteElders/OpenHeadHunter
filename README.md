# OpenHeadHunter

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/eu-ai-icons/ai-generated-white.svg">
  <img src="docs/eu-ai-icons/ai-generated-black.svg" height="32"
       alt="AI generated: the source code and documentation of this project were generated with AI.">
</picture>

https://github.com/theSilviteElders/OpenHeadHunter.git

An open-source PC reimplementation of **Headhunter** (Sega Dreamcast, Amuze/Sega 2001) for Linux, built from an analysis of the original code.

> **This repository contains no game files.** To play, you need your own original discs; the game data is read locally from them. Not included: models, textures, sounds, movies, scripts, the `1ST_READ.BIN` program, and decompiled code of the original.

## Goal

Headhunter should **play on the PC the way it does on the Dreamcast**: same behaviour, same physics, same AI, same puzzles and level transitions. The engine is **understood and rebuilt as readable code**, not emulated and not machine-translated.

That means:
- Every game rule is readable C code that cites the ROM location it comes from. This lets the port be checked, repaired, and later extended (resolution, widescreen, controls, mods).
- The game's file formats (AHF, AOB, AOA, ASW, ASB, ACM, PVR, ADP, 4XM, …) are documented and readable with the project's own tools.
- A part is finished only when it matches the original in a side-by-side comparison, not when it merely "looks right".

## Approach

1. **Ground truth from the ROM.**
   - The original program is read with Ghidra (headless, with Function ID databases built from the Katana SDK) and with the project's own SH-4 tools: disassembler, lifter, writer and caller search.
   - Ghidra's FPU decompilation is often wrong for this binary, so decisive spots are **checked against the raw opcodes**.
2. **Small, evidenced steps.**
   - Every change is a numbered entry in `todo.md` (currently over 1700). An entry records the ROM finding with addresses, what was built, the measurement, and the regression run.
   - Disproved assumptions stay in the log with the reason, instead of silently disappearing.
3. **A control arm for every behaviour change.**
   - The new behaviour is the default; the old one stays available through an environment variable, e.g. `HH_BIKE_CAM_OLD=1`.
   - Before and after can be compared at any time.
4. **Measure, don't guess.**
   - Headless runs (`SDL_VIDEODRIVER=offscreen`, fixed time step) with traces (`HH_*_TRACE`) and single-frame captures.
   - A regression test across three levels.
   - Path probes that trigger level exits without a player: `HH_USE_GOTO`, `HH_ZONE_GOTO`, `HH_GOD`, `HH_MSGBOX_AUTO`, …
5. **Comparison with the running original.**
   - The game runs in Flycast, and memory values are read live (motorbike, enemies, camera).
   - Joint play sessions compare port and original side by side, including video recordings.
   - Open points for those sessions are collected in `docs/gemeinsam.md`.
6. **Test bench.** Under `recomp/`, individual ROM functions are recompiled and compared against the port's function with random inputs.
7. **Cross-checks with other projects.**
   - The static recompilation [DCRecomp/HeadHunterRecomp](https://github.com/DCRecomp/HeadHunterRecomp) (MIT) served as a cross-check for function boundaries and SDK attribution.
   - See `docs/recomp_abgleich/`.

## Status

- **Every disc 1 level** starts. The playthrough list (`docs/durchspiel.md`) tracks start, transition, and solvability per level; all 54 level transitions have been confirmed headless (the last one, S52_BOMB_SEWER_6, in `todo.md` (1444)). The first levels have been played through jointly against the original.
- **Built:**
  - Scene and mode system, the ASB script VM (all 619 API entries identified), enemy AI from the `.PPF` profiles, and the hero with his state machine.
  - Motorbike physics, collision trees, doors, elevators, and puzzles (BANKHACK, the bomb, the medallion, …).
  - Cutscenes (`.ACM`), movies (`.4XM` via FFmpeg), positional audio (OpenAL), the HUD, and the pause menu with map.
- **Disc 2** is in progress: the boss fights and the levels played as Angela are built, but not every level has been checked yet.

### ROM functions

Counted on 2026-12-30 with `tools/count_functions.py` from the Ghidra export of `1ST_READ.BIN` (disc 1; both discs carry the same program).

| | Total | Known | of which in the port | Unknown |
|---|---:|---:|---:|---:|
| Game code (below `0x8c120000`) | 3219 | 3219 | 2382 | 0 |
| SDK and runtime library (from `0x8c120000`) | 1545 | 1545 | n/a | 0 |
| **All** | **4764** | **4764 (100 %)** | | **0 (0 %)** |

- **Known:** the function has a real name, or its address is discussed in the source or the documentation. That is not the same as fully understood.
- **In the port:** the port's source cites the function; script API handlers count only if they have an effect (469 of 603). This is an upper limit: in a random sample of 40 cited functions (API handlers excluded), about 36 were really rebuilt, so roughly 2100 is realistic.
- **Known but not in the port:** 837 game functions, 134 of them script API handlers without effect; many are math, memory and memory-card helpers (`docs/funktionen_zuordnung.md`).
- **SDK names:** read off the Katana SDK R10.1 libraries the game was linked with (`tools/sdk_linkmap.py`, `docs/sdk_linkmap.csv`); 184 static functions are known by object and offset only. The `.4XM` movie player is not part of the SDK and was identified by hand (`docs/funktionen_sdk.md`).
- **SDK:** not rebuilt function by function; SDL2, OpenGL, OpenAL and the C library take its place.
- The total is a lower limit: Ghidra does not find every function.

## Repository layout

| Path | Contents |
|---|---|
| `src/` | The game: loaders, engine, AI, script VM, rendering (SDL2 + OpenGL, software pre-transform) |
| `sdk/` | Dreamcast SDK layer (Kamui, Shinobi, …) on SDL2/OpenGL, plus `aob_viewer` |
| `tools/` | Analysis and helper tools (SH-4 disassembler/lifter, ASB inspector, AHF unpacker, Blender import, …) |
| `recomp/` | Test bench: ROM function vs. port function |
| `docs/` | Formats (`formats.md`), playthrough list, joint check points, recompilation cross-check |
| `AGENTS.md` | Authoritative technical reference: formats, invariants, render architecture |
| `todo.md` | Lab notebook: every step with ROM evidence and measurement |


**Language:** this README is in English. The lab notebook `todo.md`, `AGENTS.md`, most documents in `docs/`, and many code comments are mostly in German.

## Building and running

Requirements: `libsdl2-dev`, `libgl-dev`, `libopenal-dev`, a C11 compiler, and optionally `ffmpeg` for movies.

```sh
make -j$(nproc)
./headhunter            # needs the game data, see below
./aob_viewer <file.AOB>
```

**Game data:** install it once from images of your own discs (`.gdi`, `.cue` or `.chd`); the files go to `install/` next to the executable:

```sh
./headhunter --install "<disc 1 image>" "<disc 2 image>"
```

Settings live in `headhunter.cfg` next to the executable; the file is created on first start.

Tested with the European pressing MK-5104150 V1.006 (2001-11-16).

## Legal

Headhunter is a work by Amuze and Sega. This project contains no game data and is not affiliated with the rights holders. Playing requires your own legally acquired discs.

License of the project's own code: MIT, see `LICENSE`.

## Tools

Besides `./headhunter`, `make -j$(nproc)` also builds the viewers. They don't need
a running game; each one looks at one kind of data.

### `asset_debug`: the three asset families in one window

```shell
./asset_debug                                        # mode 0, overview
./asset_debug --mode 1 --pick JACKHALFACTION         # one specific file
./asset_debug --selftest                             # no window, prints measurements
```

In every mode `SPACE` steps forward and `BACKSPACE` steps back.

| Mode | Contents | Keys |
|------|----------|------|
| 0 | Overview, loads nothing | `0` `1` `2` `3` switch mode |
| 1 | Model (`.AOB`) + animation (`.AOA`/`.AIA`) | `A` load/pause animation · `←` `→` switch clip · `L` light source · `R` camera · mouse drag/wheel |
| 2 | Sound (`.ADP`), waveform + play marker | `R` play again |
| 3 | Movie (`.4XM`), picture and sound | `W` loop on/off (default: on) · `R` restart |

Data is read from `install/assets_view/`. The movies are not there but in the GD-ROM file
system (`…/MOVIES/*.4XM`), found through the configured archive roots.
Playback runs `ffmpeg` as a subprocess, so `ffmpeg` and `ffprobe` must be
present at run time; it adds no build dependency. The derivation is in
`todo.md (597)`.

### The others

```shell
./aob_viewer "…/FILE.AOB"           # standalone AOB inspector (own parser)
./pvr_to_ppm "…/FILE.PVR" out.ppm   # view a texture with the game's decoder
./aob_preview ARCHIVE.AHF "OBJECT\FOO.AOB" /tmp/x   # one model through the GAME renderer
./adp_walk  DIRECTORY               # corpus probe .ADP
./aoa_walk  DIRECTORY               # corpus probe .AOA
./aob_walk  DIRECTORY               # corpus probe .AOB
./acm_walk  DIRECTORY               # corpus probe .ACM
./txt_walk  DIRECTORY               # corpus probe .TXT
```

`aob_viewer` and `asset_debug` use the **standalone** reader in
`sdk/external/aob_viewer/`, while `aob_preview` uses the game's own. The
duplication is deliberate: one answers "what is in the file", the other
"what does the game draw from it".
