# Headhunter PC Port — Agent Guide

## Build & Run

```sh
# Make (simple, fast)
make -j$(nproc) && ./headhunter

# CMake
mkdir -p build && cd build && cmake .. && make -j$(nproc) && ./headhunter
```

Prerequisites: `libsdl2-dev`, `libgl-dev` (pkg-config resolved). C11/C99.

## Architecture

**SDK reimplementation** (`sdk/`) — Dreamcast system libraries ported to SDL2+OpenGL:
- `sdk/impl/kamui2.c` — renderer, input, window, texture cache; main entry point for all drawing
- `sdk/impl/ahf_archive.c` — `.AHF` archive reader (proprietary asset bundle format)
- `sdk/impl/pvr_texture.c` — PowerVR texture decoding
- `sdk/impl/audio64.c`, `sofdec.c`, `sg_mwa.c`, `shinobi.c`, `sh4_runtime.c` — audio/video/BIOS stubs
- `sdk/include/` — public headers (all SDK structs/types)

**Game code** (`src/`):
- `src/main.c` — entry: `game_init()` → `game_main_loop()` loop → `game_shutdown()`
- `src/game_init.c` — system/render/audio init, region setup
- `src/game_main.c` — main loop tick: keyboard-driven texture/AHF browser, AOB model auto-test on startup
- `src/ahf_manager.c` — wraps `ahf_archive` for game's AHF loading pattern; hardcoded search paths for game data
- `src/ahf_fileio.c` — AHF-backed GD-ROM file I/O reimplementation
- `src/aob_loader.c` — `.AOB` model parser + renderer (binary chunk-based format)
- `src/game_state.h` — `GameState` struct consolidates all Ghidra `_DAT_*` globals with legacy-address macros

**State**: Very early port. Most game functions are empty stubs (`FUN_8c*`). The app is currently a texture/AHF browser — SPACE cycles archives, TAB/RIGHT/LEFT pages through textures in a grid. AOB auto-test runs 3 models on startup.

## Data Files

Game requires dumped Dreamcast CD1 AHF archives. Search paths in `src/ahf_manager.c:30-36`:
1. `./dump/cd1/data/AHFDATA/`
2. `../dump/cd1/data/AHFDATA/`
3. `./AHFDATA/`
4. `""` (CWD)

Case-insensitive filename matching. `AHFDATA_*` prefix on filenames is stripped.

## Tools

- `tools/unpack_ahf.py <file.AHF> [outdir]` — extract AHF archive contents
- `tools/dat_freq.py [dir]` — scan Ghidra decompiled C files for `DAT_*` global frequency (reverse-engineering utility)
- `list_ahf.c` — standalone AHF lister: `gcc -Isdk/include list_ahf.c sdk/impl/ahf_archive.c -o list_ahf && ./list_ahf`

## Conventions

- Macros in `game_state.h` map Ghidra `_DAT_8cXXXXXX` → `g_state.field` so decompiled code drops in with minimal edits
- All `FUN_8c*` names keep their original Ghidra address to track which functions remain stubbed
- No test framework — the binary itself is the test
- No CI, linter, or formatter config present


## Headhunter File Formats

[./docs/formats.md](./docs/formats.md)

## Progress

### ✅ Phase 1 — Render Pipeline & Game Loop (completed)
- [x] **Dual render contexts**: 9 render targets (1 list + 3 opaque + 3 transparent + 1 punch-through + 1 shadow) per original, per-context projection/batch/state
- [x] **Camera system**: 0x178-byte Camera struct, projection/perspective, look-at/view matrix, 6 types (free, fixed, follow, first-person, cinematic, helicopter), orbit/dolly/shake/FOV lerp
- [x] **SH-4 math intrinsics**: vec3 dot/cross/length/normalize, mat4 mul/invert/transpose/look-at/perspective, `_ftrv`, `_dcnv`, `_ftrv_mul`
- [x] **Scene manager**: state machine with 50 named scenes, init/update/render/shutdown callbacks, transition queuing; 2 scenes active (browser + level)
- [x] **Timing**: delta-time in `kmRender()`, `kmyGetDeltaTime()` for updates, vsync via `kmyWaitVBlank`/`kmySetVsync`, window title FPS counter

## TODO / Next Steps

### Phase 2 — Gameplay Core Systems
- [x] **Custom memory allocator** (FUN_8c016a18): 200-entry block allocator, 32-byte alignment — used for all entity/object allocation
- [x] **Object/entity system**: 0x9C-byte object struct, 200-entry object table (DAT_8c189340), objman alloc/free/get/create/render with transform pipeline
- [ ] **Static level geometry**: parse BSPG/BSPT/3DTM/WROA/WPED/HPL_ chunks in ASW files for level mesh rendering + collision
- [ ] **Player**: movement, collision, weapon switching, interaction
- [ ] **AI subgoal FSM**: 0x4A0-byte enemy stride, 0x25-byte subgoal blocks, 27 subgoal types (approach, attack, patrol, search, cover, alert, idle, etc.), action/search point nav graph
- [ ] **Weapon system**: 14 weapons (Phat4, NeuroStunner, MP5, Uzi, ShotGun, MissileLauncher, Bomb, Mine, etc.), 8 ricochet + 6 fly-by sound types
- [ ] **Collision detection**: static geo + entity collision against level meshes
- [ ] **Inventory / items**: collect, equip, use

### Phase 3 — Content & UI
- [ ] **Cutscene system**: 17 chunk-type loader, dialog triggers, scripted camera/animation/character placement
- [ ] **HUD/UI**: health, ammo, weapon selector, minimap, objective text
- [ ] **Menus**: main menu, pause, inventory, options (assets in MAINMENU.AHF, VRMENU.AHF)
- [ ] **Puzzles**: safe-cracking (5 language variants, 13 sprites), bomb defusal (3 rounds × 10 positions)
- [ ] **21 BGM tracks**: TITLESCREEN, JacksTheme, JacksWalk, AngelasWalk, Greywolf, TheMall, TheBank, TheAquadome, LabExploring, ZweibergsCreature, FinalConflict, etc.
- [ ] **Dialog system**: VOICE.AHF + subtitle strings, character response trees

### Phase 4 — SDK Backend Gaps
- [x] **ADPCM decoder**: AICA 4-bit step-based decoder with HPF, clamping, correct coefficient table
- [ ] **Audio** (remaining): ADX decoder, CD-DA streaming, MIDI sequence playback, Yamaha AICA DSP wrappers
- [ ] **Video**: implement Sofdec decoder (sofdec.c) for FMV cutscenes
- [ ] **Input**: SDL game controller (XInput/DirectInput) mapped to Maple pad; multi-controller (4 ports, priority swap)
- [ ] **Save**: VMU save block read/write (0x200-byte blocks), `vmsfs` library calls → file-backed save slots
- [ ] **GD-ROM status**: drive/disc/busy states for loading screens

### Phase 5 — Polish & QA
- [ ] **Debug menus**: AI debug overlay (patrol paths, vision cones, enemy info, collision, accuracy)
- [ ] **Loading screens**: asset streaming with progress feedback
- [ ] **Error handling**: missing AHF assets, failed texture loads, corrupted files
- [ ] **Performance**: profile bottleneck (batch_flush, texture cache, GL state changes), optimise strip rendering
- [ ] **Controls rebinding**: keyboard + controller remapping UI

### Stub Count (current)
- 359 total functions across src/ + sdk/impl/
- ≈269 stubs (≈75%) — mostly in audio64.c (100%), sofdec.c (94%), shinobi.c (97%), sg_mwa.c (100%), kamui2 peripheral functions (77%)
- 90 functional functions: AHF loader, PVR decoder, AOB loader, basic renderer, texture cache, input polling, SH-4 runtime math
- 3437 Ghidra FUN_8c* files waiting to be ported


### Controls

- SPACE — cycle AHF archives
- TAB/RIGHT/LEFT — texture pages (in PVR grid mode)
- R — toggle PVR grid / AOB viewer
- L — switch to level scene (shows test AOB + loaded objects from ASW)
- A — load first .ASW file from current archive
- S — play first .ADP sound from current archive
- Mouse drag — orbit camera
- Scroll — dolly zoom