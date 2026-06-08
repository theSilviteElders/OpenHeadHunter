# Headhunter PC Port — Todo

## Completed (recent)

- ~~Remove temporary debug output (math tests, model dumps, allocator test)~~
- ~~Implement `aob_render_skinned` — per-surface vertex transform by bone world matrices~~
- ~~AOB browser viewer now uses skinned rendering~~
- ~~Combined-mode grid: AOB entries show colored placeholder instead of blank tiles~~
- ~~Optimize BSPG section scanning to u32-aligned (4x faster skip)~~
- ~~Fix ASW external AOB loading bug: `aob_load` return check was inverted (`== 0` → was never loading external refs)~~
- ~~Added AOB model cache for browser viewer (`browser_get_aob`/`browser_clear_aob_cache`) — avoids reloading model from archive every frame~~
- ~~Fixed `obj_render_opaque_skinned` — changed from `glPushMatrix/glLoadMatrixf(view*bone)` to software pre-transform (was broken by delayed `context_flush`)~~
- ~~Fixed idle bone animation — changed from accumulating rotation to `sinf(time)` oscillation~~
- ~~Added `J` key auto-load of JACK.AOB into browser scene for bone hierarchy inspection (loads from HERO.AHF, renders with skinned pipeline, reverts on R/SPACE/arrow)~~
- ~~Added `B` key bone hierarchy overlay (`aob_draw_bones`) — draws parent→child lines (red) + joint markers (green=root, yellow=child)~~
- ~~Fixed non-skinned object rendering — replaced `glPushMatrix/glMultMatrixf/glPopMatrix` (broken by delayed `context_flush`) with `aob_render_with_matrix()` software pre-transform~~
- ~~Added `aob_render_with_matrix(matrix)` — generic AOB renderer with 4x4 world matrix; `aob_render` now calls it with identity~~
- ~~Added AOB model wireframe thumbnail rendering in combined-mode grid (post-render hook, immediate GL, orthographic per-tile viewport + auto-centering + 3/4 rotation)~~
- ~~Replaced single-slot AOB cache with 48-slot multi-model cache (avoids reloading cached models each frame)~~
- ~~Added bounding box computation (center + extent) to AOBModel during load~~
- ~~Fixed `mul_3x4` bug — computed `b*a` instead of `a*b`, breaking all bone world transforms with non-identity parent rotation (fixed in both `aob_loader.c` and `object.c` copies)~~
- ~~Subtag POIN parser now handles modes 1-4 (was mode-0 only, causing vertex data to be skipped for non-default POIN formats)~~
- ~~TEXA tag added to `IS_SURF_SUBTAG` + skip handler in `parse_surf_subtags` (prevents false scan-through inside IND\x04 containers)~~
- ~~Added MANI/ANIM/LOOP animation tag stubs with diagnostic logging~~
- ~~Added BONE tag switch case handler (was in IS_KNOWN_TOPLEVEL but no switch entry)~~
- ~~Removed BONE from IS_KNOWN_TOPLEVEL to prevent false-positive byte-scan matches~~

## Next Steps

- [ ] Export JACK.AOB in /home/robino/Coding/Reverse Engineering/Headhunter/pc_port/dump/analyse
- [ ] Analyse the data Head from JACK.AOB (how to -> /home/robino/Coding/Reverse Engineering/Headhunter/pc_port/docs/AOB-file-extension-check.md)
    - [ ] is this a audio file format -> YES / NO
    - [ ] is this a video stream file format  -> YES / NO
    - [ ] is this a container format  -> YES / NO
- [ ] Test complex model (e.g. BACK_RING.AOB from ANGELA_F1.AHF) to validate >3 vertex counts
- [ ] Implement BSPG sub-section parser (27-entry sub-object format from `FUN_8c0bdd40` — needs Ghidra/emulator)
- [ ] Implement BONE tag parser for per-vertex bone weight data (multi-bone skinning)
- [ ] Implement ANIM/MANI/LOOP animation tag parsing

## Known Issues

- POIN count may appear as 65535 for mode-0-unfriendly headers; subtag parser now handles modes 1-4 but edge cases may remain in rare format variants
- TEXA data is skipped but its texture names are not used (atlas lookup not yet implemented)
- No animation data parsing yet (MANI, ANIM, LOOP tags logged but skipped)
- BONE tag (per-vertex skinning weights) recognized but not parsed
