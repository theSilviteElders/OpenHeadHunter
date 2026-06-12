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

- [x] Export JACK.AOB to dump/analyse for head analysis
- [x] Analyse JACK.AOB head: NOT audio (no ADX/MP3/WAV), NOT video (no FILM/SOFD/SOFT), NOT container (no RIFF/FORM) — it's a `DOWM` model index resource
- [x] Test complex models: BACK_RING.AOB (9 verts), JACK.AOB (227 verts), JACKACTIONOUTFIT.AOB (1107 verts, 19 bones), ANGELAATBAR.AOB (96 verts) — all load with >3 vertices
- [x] Fixed `bspg_parse` header format: reads two u16s (sub_count, type_count) instead of one u32; stores raw data for future sub-type dispatch
- [x] Created `aoa_loader.c`/`aoa_loader.h` — IANI/AOA format parser (ANIM/LOOP/DATA/ANGL tags)
- [ ] Implement BSPG sub-section parser (27-entry sub-object format from `FUN_8c0bdd40` — needs Ghidra/emulator)
      * BSPG → BSPT → GBSP hierarchy in ASW files
      * BSPG header: two u16s (sub_obj_count, type_count) + type_count * u16 type indices + per-object data
      * GBSP contains actual collision geometry (BSP tree + triangle fans)
      * Full parsing blocked without the Dreamcast binary sub-type dispatch table
- [x] Implement BWGT parser for per-vertex bone weight data
      * BWGT (tag 0x11) stores u16 count + 16-byte entries (uint16 indices + float weights)
      * BONE tag is a section marker (0 bytes payload)
      * JACKHALFACTION.AOB: 244/1228 weighted vertices, max 4 influences, sums = 1.0
      * Unmapped BWGT slots (71, 43, 64, …) lack 3DTM matrices → fall back to identity transforms
- [x] Wire AOA/AIA animation clips into AOB bone hierarchy
      * AOB models reference AOA files by name convention (e.g. JACK.AOB + JACK.AOA in same AHF)
      * `object.c`: `obj_play_anim`, `obj_stop_anim`, `obj_update_anim` implemented; auto-loads matching AOA in `objman_create_from_aob`

## Known Issues

- POIN count may appear as 65535 for mode-0-unfriendly headers; subtag parser now handles modes 1-4 but edge cases may remain in rare format variants
- ~~TEXA texture name atlas implemented: parsed in `parse_surf_subtags` (null-terminated strings), assigned to surfaces inside IND\x04 via `texa_idx` and to main-loop surfaces via post-IND\x04 step~~
- Animation data parsing done in aoa_loader.c (AOA/AIA/IANI). AOB browser viewer auto-loads matching AOA. Level scene: M toggle, N cycle clips.
- BONE tag is a section marker (0 bytes payload). BWGT (tag 0x11) is the real per-vertex bone weight data.
- TREE first u16 is a CHILD COUNT, NOT a slot value. Fixed: TREE now reads 2 bytes (count), no node creation. The flat parser finds embedded CHLD/3DTM sub-tags naturally. Previously, `offset += 6` skipped the first CHLD sub-tag, losing its slot value (slot[0]=1). The resulting `slot_to_node` for used slots {0,1,3} was unchanged due to last-write-wins behavior.
- LINK bone slots must be resolved through `slot_to_node[]`, NOT used as direct node indices. Both `aob_render_skinned` and `obj_render_opaque_skinned` now use `slot_to_node[bone]` instead of `nodes[bone]`. Bug caused unweighted vertices (984/1228 in JACKHALFACTION) to use the wrong node's world matrix, producing garbled geometry.
