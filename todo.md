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
- [x] ~~Implement BSPG sub-section parser (27-entry sub-object format from `FUN_8c0bdd40` — needs Ghidra/emulator)~~ SUPERSEDED: the real collision-polygon format doesn't go through `FUN_8c0bdd40` at all — see the 2026-06-16 breakthrough below (`bspg_parse`/`FUN_8c0bbaa0`, `BSPT`/`FUN_8c0bc1ac`, `GBSP`/`FUN_8c0bc3c0`, all implemented and rendering). `bspg_parse_subobj_stream()` (the `FUN_8c0bdd40`-based parser this line originally meant) is still defined in `asw_loader.c` but **never called** — dead code from before the real format was found. `FUN_8c0bdd40`'s tags (incl. COLA, ground-truthed 2026-07-06) are only relevant if some rarer ASW variant actually uses this sub-object dispatch, not confirmed to exist in the corpus.
      * BSPG → BSPT → GBSP hierarchy in ASW files
      * GBSP contains actual collision geometry (BSP tree + triangle fans) — rendered as wireframe/solid; **not yet used for actual collision response** (see Phase 5, "BSPG tree traversal")
      * Full parsing blocked without the Dreamcast binary sub-type dispatch table
- [x] Implement BWGT parser for per-vertex bone weight data
      * BWGT (tag 0x11) stores u16 count + 16-byte entries (uint16 indices + float weights)
      * BONE tag is a section marker (0 bytes payload)
      * JACKHALFACTION.AOB: 244/1228 weighted vertices, max 4 influences, sums = 1.0
      * Unmapped BWGT slots (71, 43, 64, …) lack 3DTM matrices → fall back to identity transforms
- [x] Wire AOA/AIA animation clips into AOB bone hierarchy
      * AOB models reference AOA files by name convention (e.g. JACK.AOB + JACK.AOA in same AHF)
      * `object.c`: `obj_play_anim`, `obj_stop_anim`, `obj_update_anim` implemented; auto-loads matching AOA in `objman_create_from_aob`

---

## PC Port Roadmap

Complete milestones to make Headhunter fully playable on PC. Phases in recommended execution order. **Phase 4 (script engine) is the critical-path blocker** — nothing progresses without ASB interpretation.

### Phase 0 — Tooling & Asset Pipeline

| Task | Done | Notes |
|------|------|-------|
| AHF archive extraction (`tools/unpack_ahf.py`, `ahf_manager.c`) | ✅ | |
| PVR decode — VQ, twiddled, ARGB/RGB565 | ✅ | |
| PVR decode — VQ+YUV422 | ✅ | `yuv_to_rgba()` added to pvr_texture.c (BT.601 YCbCr→RGBA); 143 VQ+YUV422 textures decoded correctly instead of being misread as ARGB1555. Byte layout: `[Cb, Y0, Cr, Y1]` per 2-pixel row in codebook entry. `KM_TEXTURE_YUV422 = 0x03` added to pvr_texture.h. |
| PVR decode — TWIDDLED (0x01/0x02) | ✅ | Direct-pixel Morton-order decode: same `decode_morton` + `rot90_cw_index` path as VQ. TWIDDLED_MIP skips mip prefix of `(w²-1)/3` pixels. Verified correct with Power Stone 2 DPTEX PVR files (512×512 ARGB4444/ARGB1555). |
| PVR decode — GBIX prefix | ✅ | `pvr_skip_gbix()` strips optional 4+4+N byte GBIX preamble (N=gbix_size field). Applied in all four public functions (`pvr_header_info`, `pvr_decode_to_rgba`, `pvr_has_alpha`, `pvr_is_punch_through`). |
| PVR decode — paletted 4/8bpp | ✅ | No such textures in Headhunter data. Decoder added for completeness: decodes twiddled palette indices as grayscale (palette not embedded in PVR file — it lives in DC VRAM palette banks at runtime). Real palette would require external PVP companion file. |
| AOB tag inspector / `aob_viewer` | ✅ | |
| **Blender importer** (`tools/blender_import/`) | ✅ | AOB mesh + armature, AOA/AIA clips → NLA, PVR textures; install as zip in Blender ≥ 4.0 |
| ASW binary inspector (`tools/inspect_asw.py`) | ✅ | Standalone Python tool: object list, positions, type classification (GEO/POS/OMNI/2DOB), BSPG/BSPT/GBSP stats, tag histogram, JSON output, AHF direct loading |
| AOA/AIA animation dump tool (`tools/dump_aoa.py`) | ✅ | Per-bone keyframe summary, CSV, JSON; AHF batch mode (`--all`) |
| ADP ADPCM decode → wav export (`tools/adp_to_wav.py`) | ✅ | AICA ADPCM → 16-bit PCM WAV; single file or AHF batch; `--info` mode |
| ASB script disassembler (`tools/inspect_asb.py`) | ✅ | Interpreter confirmed via `FUN_8c0dc278` Ghidra analysis. 33 opcodes fully decoded (PUSH_INT/FLT, DEREF_INT/FLT, JMP_IF_Z, JMP, CALL_API, arithmetic, comparison, YIELD, ADDR_A/B, STORE, NOT etc). CALL_API dispatches via 619-entry function pointer table at DC `0x8C147D58`; disassembler annotates each call with the target `FUN_8cXXXXXX` address. list/disasm/stats/json modes. | |
| Full-corpus tag fuzzer — enumerate every tag across all 531 AHF entries | ✅ | `tools/tag_fuzzer.py` — structural walk; 75 known tags confirmed, 20 new candidates found |

#### Blender importer — known gaps

| Gap | Impact |
|-----|--------|
| ~~IANI quaternion-only keyframes (AIA) render without translation~~ | ✅ Fixed: IANI uses axis-angle {unit_axis, cos(half_angle)} not raw quaternion; 16-byte world-XYZ preamble correctly skipped |
| UV coordinates not in draw_verts for all AOBs (UVVE tag parsed but seam resolution incomplete) | Some meshes will have distorted or missing UVs |
| Camera animations (`CANI` blocks in `.AOA`) silently skipped | Cinematic camera paths not imported |
| PVR YUV422 Sofdec frames not decoded | Sofdec FMV frames show as solid material (blocked on Sofdec codec) |
| ~~No bone parent hierarchy (bones are positioned by world matrix, parent links not wired in Blender edit mode)~~ | ✅ Fixed: CHLD val = child count (not slot); sequential bone numbering + stack-based hierarchy; 3DTM in OBJS surface groups excluded; world matrices accumulated from local 3DTM matrices |

#### Newly discovered tags (from tag_fuzzer.py, 2026-06)

From 81 AHF / 8955 scannable entries. Tags appearing at valid tag-stream positions,
not yet handled in the C loaders:

| Tag | Files | Ext | Observed context | Notes |
|-----|-------|-----|-------------------|-------|
| `NONE` | 76/81 | AOB | zero-payload → TEXT(len, name) immediately follows | "no material" surface marker; TEXT handling already correct via default-skip |
| `COLO` | 71/81 | AOB, ASW | zero-payload → SURE, UVVE follow | coloured surface variant; AOB case silently skipped (harmless); ASW ✅ handled |
| `LGTS` | 46/81 | AOB | u16 count + u8 flags + float intensity | lights list embedded in AOB objects; silently skipped |
| `ASLF` | 45/81 | AOB | u16=1, u16=count, string array | action-slot flags? silently skipped |
| `EPSY` | 45/81 | AOB | binary payload | physics epsilon-Y? silently skipped |
| `SUNL` | 54/81 | ASW | zero-payload → LGTS immediately | sun/ambient light directive in level files; silently skipped |
| `NODE` | 48/81 | AOB | u16=0, then POSI | alternate node marker; POSI follows (see below) |
| `POSI` | 38/81 | ASW | 3–4 float payload (world-space coords) | alternate position tag (vs POS_); silently skipped |
| `INOB` | 29/81 | ASW | u16=count, then NAME | inline object reference block; silently skipped |
| `INMA` | 29/81 | ASW | zero-payload → NAME | inline matrix binding; silently skipped |
| `ROAS` | 13/81 | ASW | u16=24, flags, u32=3 | road/surface geometry in level files |
| `CANI` | 13/81 | AOA | binary keyframe data | camera animation clip (already documented in Blender gap table) |
| `OW_B` | 10/81 | AOB | string "IKE\0" → ALPA | OWned Bone? named-bone reference |
| `MIC_` | 4/81  | AOB | string "ELEVATOR" | microphone/marker anchor |

All silently skipped by the current C parser's `default: find_next_known()` path
with no rendering artefacts observed. Priority: SUNL+LGTS (lighting), POSI (collision),
INOB (object graph), ROAS (road physics) — all Phase 5+ scope.

### Phase 1 — Rendering: Mesh & Texture

#### 1a. AOB model

| Task | Done | Notes |
|------|------|-------|
| DOWM basic (OBJS/SURF/POIN/SIND/SLEN) | ✅ | |
| DOWMAP01 (363-entry offset table, JACK.AOB) | ~50% | |
| DYNA format — UV-seam vertex deduplication | ❌ | SIND indices ≥ POIN count need DC display-list analysis |
| UV coordinates on rendered surfaces (UVVE → GL) | ✅ | aob_loader: per-surface UV lookup from uv_table; aob_viewer: draw_verts UV-expanded path |
| ARGB per-surface colour | ✅ | applied only to untextured surfaces (GL_MODULATE on textured would darken) |
| Multi-bone skinning (BWGT) full correctness | ~75% | slot_to_node[0..N-1] sequential + parent hierarchy via skel stack; BWGT section 1 (DYNA body, indices up to 490) still unknown — needs Ghidra |
| `aob_viewer` SIND/BWGT local-vs-global vertex indexing | ✅ | Both SIND vertex_idx and BWGT's implicit per-entry index are LOCAL to the current object's own POIN range, not global — they commonly appear *before* their own object's POIN in the tag stream, so resolving them requires a post-parse rebase pass once every object's vert_base is known (implemented in `sdk/external/aob_viewer/aob_parser.c`). Confirmed against decompiled `FUN_8c0bdd40` (BWGT, case 0x11) and `FUN_8c0b935c` (SIND triples). |
| `src/aob_loader.c` (main game loader) SIND format + rebase port | ✅ | Ported from `aob_viewer`: `src/aob_loader.c` was still reading SIND as a flat `cnt`×u16 vertex-index list (2 bytes/point) instead of the ground-truth `cnt`×(vertex_idx,uv_idx,argb_idx) triple (6 bytes/point) — silently under-consuming the block and desyncing every tag after it (the exact "spiky star" bug already fixed in `aob_viewer`). Fixed at both call sites (top-level tag loop and the IND\x04 `parse_surf_subtags`) via a new shared `parse_sind_points()` helper. `uv_idx` is written into the already-declared-but-never-populated `uv_indices[]` (no rebase needed — `aob_render_*` already composes `surf_uv_start[si] + uv_indices[idx]` at draw time). `vertex_idx` is deferred-rebased via new `AOBModel.sind_block_*` fields (same "snapshot vertex_count at parse time, resolve once the file is fully parsed" pattern already used for LINK's `link_block_base`/`link_block_runs`) — see the `done:` section of `aob_load()`. `argb_idx` has no renderer consumer yet and is parsed only to keep the stream aligned. Same scope limitation as the existing LINK port: assumes each SIND belongs to an object that gets its *own* POIN right after (true for the common case); does not replicate `aob_viewer`'s NAME-tag object list needed for the rarer "object has no own POIN, shares an earlier object's vertices" case (e.g. Casio-in-JACK.AOB). Build clean; load logs show identical vertex/index/uv/surface/bone counts before and after (expected — the fix corrects *values*, not counts). **Visually confirmed** once the earlier Xwayland display glitch cleared: `./headhunter`'s level scene (S22_GS, SIGUSR1 screenshot) shows correctly-mapped textures (US flag, wall graffiti/posters, vending machines) and a coherent, non-shattered PUBERTBIKER enemy model — no "spiky star" corruption. |
| `aob_viewer` JACKHALFACTION.AOB full skinned correctness | ✅ 98% | **Root cause found and fixed**: LINK is a run-length-encoded PER-VERTEX bone table, not "one bone per SURF" as every earlier session (including this one, until now) assumed — ground truth traced through the actual render path (`FUN_8c0105ac`/`FUN_8c010080`, called from the SubObject renderer family `FUN_8c0c3fa4` etc.): each raw LINK u32 packs `bone_slot` (low 16 bits) + `run_length` (high 16 bits) — "the next `run_length` consecutive vertices use this bone", walked sequentially across the object's whole vertex range. Confirmed empirically: `HalfAction_Body`'s 20 LINK entries' run_lengths sum to exactly 491 (its full vertex count) while walking sequentially through skeleton slots 1→21. A single rigid per-*surface* bone (the old model) scattered a multi-bone-spanning surface like `Jack_Body_New` into the "radial starburst"/degenerate mesh seen in every earlier screenshot this session — switching to per-vertex LINK-run resolution (`aob_object_t.link_runs[]`, resolved into `vert_owner_bone[]` in the post-parse pass) immediately produced a correctly-proportioned, recognizably human body (verified visually: torso/arms/legs/head/feet all correctly posed, both isolated and in the full scene) for both JACKHALFACTION.AOB and ANGELAATBAR.AOB. Remaining 2%: BWGT is implemented but disabled by default (see below) — its absence just means no smoothing across joint seams, a minor cosmetic gap, not a structural one. |
| BWGT implemented (parse + BPNT/BLNK + blend), disabled by default | ✅ implemented, ❌ not safe to enable yet | Ground truth traced through the full render path: BWGT blends another vertex's own rigid POIN-transformed position with one or more BPNT ("bone point") positions, both independently transformed via their own LINK/BLNK run tables (byte-identical format to LINK) into a shared per-object scratch buffer (`DAT_8c25f3a0` — a *transient* scratch area reused for PVR polygon-header construction elsewhere, NOT a persistent joint table). Fully implemented in `aob_viewer`: `parse_bwgt_block` now stores primary_idx/weight + up to 3 (bpnt_idx, weight) children (previously discarded); BPNT tag data is stored (`model->bpnt_bind[]`, previously discarded); BLNK's run table is stored and resolved into `bpnt_owner_bone[]` exactly like LINK; `transform_bpnt_points()` rigidly transforms BPNT the same way POIN is; `apply_bwgt_blend()` does the actual weighted blend. **But disabled by default** (gate: env var `AOB_APPLY_BWGT=1`) — applying it to JACKHALFACTION.AOB's static bind pose makes the render WORSE: a full sweep of `HalfAction_Body` found only 44/219 BWGT-weighted vertices reference their OWN rigid position as "primary" (the pattern an earlier, partial sample had wrongly generalized from) — the other 175 reference a different, often distant vertex, and 161/219 shift by >20 units, bridging unrelated body parts into long degenerate triangles. The indexing mechanism matches the decompiled ground truth exactly (not a parsing bug), which strongly suggests BWGT is a pose-space corrective effect (muscle bulge / cloth-style secondary motion) meant to apply relative to an ANIMATED/bent skeleton — cancelling out at the bind pose in the original tool — not safe to apply unconditionally to a static rest pose. Confirming this needs animation support (pose the skeleton away from bind pose, check whether BWGT's contribution becomes small/corrective instead of an arbitrary jump). |
| `aob_viewer` POIN/NVER/BPNT/VERT parser rewrite + missing tags | ✅ | Found and fixed the actual root cause of JACKHALFACTION's "shattered mesh": `POIN` was parsed with an invented `vc_byte`/`cc_byte` simple-vs-complex mode header (stride 12 vs "read a second mode word") that happened to give the right answer only when the vertex count fit in one byte. Ground truth (decompiled `FUN_8c0b8a06`, shared verbatim by `POIN`/`NVER`/`BPNT`/ASW's `VERT`) is unconditional `u16 count + count*12 bytes` — no mode branching exists at all. Also added ~25 previously-unrecognized tags from the real 27-entry `FUN_8c0bdd40` dispatch (`OBLI`, `SHAD`, `2DPS`, `NVER`, `NLNK`, `NOLK`, `BPNT`, `BLNK`, `MIXS`+`NUMT`/`MELE`/`BMEL`/`MIXE`, `OBJE`, `VALP`, `C2NI`, `N2CI`) plus two previously-undocumented sub-formats hand-decoded from JACKHALFACTION.AOB: a small collision-hull format (`COLS`/`NODE`/`VERT`/`FACE`/`COLE`/`COLO`) and a particle-emitter format (`PSYS`/`PPAR`/`POBJ`/`PSYE`/`ENVM`), and fixed `2DOB`/`USRC`'s payload sizes (both were wrongly treated as zero-payload markers). Without these, the parser fell back to blind 2-byte-increment scanning the instant one appeared, which is exactly what happened right after JACKHALFACTION's first surface. Independently re-validated in Python: the entire JACKHALFACTION.AOB byte stream now parses with 100% correct alignment end to end. Also fixed `AOB_MAX_OBJECTS` (32 → 128): the file has 53 real NAME-tagged (sub-)objects, and the old cap silently dropped everything past the 32nd, misattributing their surfaces to whatever object was still active — this alone was the direct cause of "20 unrelated surfaces on `All_Coll_RL_Arm`". Also replaced the global per-vertex-index skinning pass with a per-(surface,corner) transform (`bind_vertices[]` + `surf->bone` in `build_draw_verts`) since a raw vertex is commonly reused by surfaces bound to different rigid bones (seams) — the old single-owner-per-index model transformed shared corners with the wrong bone. `AGENTS.md`'s and `CLAUDE.md`'s stale "POIN needs stride 16" claims (which this session's own predecessor had introduced) are corrected. |
| TAG_LODM variable payload fix | ✅ | parse_inline_mesh: `LODM` payload is `u16 count + count × f32`. Fixed skip was hardcoded to 10 (correct only for count=2). FACTORYAREA: 80 objects with count=3 (14B), 28 with count=1 (6B), 3 with count=4/5/7 — all had offset mis-aligned after LODM, causing a stale float value to be read as an unknown tag → `goto done` aborting geometry parse. Variable skip restores ~111 objects in FACTORYAREA alone. |
| LOD sub-model selection | ✅ | Post-load `lod_cull_pass()`: groups objects by base name (strips `LOD{n}_`/`LODdummy_` prefix), hides all but the highest-numbered LOD per group. LODdummy kept only when it's the sole variant. Distance-based switching not attempted — PC port always shows max detail. |
| LINK bone-to-surface semantics — DYNA format | ❌ | |
| Particle / 2D-billboard objects (`2DOB`) | ✅ | `OBJ_FLAG_BILLBOARD`: spherical billboard via `GL_MODELVIEW_MATRIX` row extraction; 35/81 ASW files, ~635 objects in FACTORYAREA |
| `aob_viewer` UV-mapped textured mesh | ✅ | PVR found via recursive filesystem search; fallback VAO uses draw_verts[] | |

#### 1b. PVR texture pipeline

| Task | Done |
|------|------|
| Paletted 4bpp / 8bpp | ✅ | Grayscale index fallback (no embedded palette in DC PVR files) |
| YUV422 (Sofdec frames) | ❌ |
| Mipmap chain | ✅ | VQ+mip (0x0400): mip_prefix skip implemented in pvr_texture.c |
| Bind AHF textures by name to AOB/ASW surfaces | ~98% | Exact path match + basename fallback; 6 missing: bil, chevrolet, cradillac, dodge_ram, wheel_texture_128x128[shade] |

#### 1c. ASW level rendering

| Task | Done | Notes |
|------|------|-------|
| Static scene graph geometry | ✅ partial | |
| Inline geometry (BSPG section 0) | ✅ partial | |
| BSPG solid geometry render | ✅ | `render_bspg_geometry()`: fan-triangulate coll_polys with flat normals, blue-gray fill; called from level post-render hook |
| BSPG geometry lighting | ✅ | H key toggle wired to BSPG: GL lighting re-enabled in post-render hook (GL_LIGHTING disabled after each context flush); manual hemisphere shading when H off |
| SUNL+LGTS sun lighting from ASW | ✅ | `TAG_SUNL` section parser in `asw_load()`: reads LGTS diffuse color (float[3] at payload+4) + NOPO sun direction (float[3]) → `kmySetLightDiffuse()` + `kmySetLightDir()` + `kmySetLighting(1)` auto-enable; 54/81 ASW files |
| LMAP payload skip fix | ✅ | parse_inline_mesh: was `offset += 4`; correct format is u16 count + count×8 bytes; eliminates ~360K spurious tag scan iterations per level load |
| Non-geometry object markers | ✅ | O key: draws cyan GL_POINTS for all position-only ASW objects (1100+ LMAP lights, AI markers, etc.) overlaid in level post-render hook |
| OMNI point-light positions | ✅ | `TAG_OMNI` payload: `POSI`(4) subtag + float[5] {x,y,z,radius,atten}; extract XYZ into `pos_out` so O-key markers show correct world-space light positions (628 OMNI lights in corpus) |
| TAG_COLO (zero-byte) handler | ✅ | parse_inline_mesh: COLO is a zero-payload marker that appears after SIND before SURE in 26 objects; was hitting `goto done`, blocking ARGB/POIN parsing for those objects |
| TAG_VALP (zero-byte) handler | ✅ | parse_inline_mesh: VALP is a zero-payload marker; added alongside COLO |
| TAG_2DOB (4-byte payload) fix | ✅ | parse_inline_mesh: 2DOB was treated as zero-byte; actual format is 4-byte payload (always `01 00 01 00`). Was the single largest stop-tag blocker (635 objects in FACTORYAREA): fixes billboards/2D-sprites that have SURF+SURS+SIND+POIN geometry. Objects created: ~3447 in FACTORYAREA (up from ~200-range before fix) |
| TAG_TEXA in parse_inline_mesh | ✅ | TEXA (texture atlas) was in is_mesh_subtag() but had no case in parse_inline_mesh switch → goto done for water/animated objects. Added case: reads null-terminated name strings into texa_names[], applies to unnamed surfaces at done: label. Also added post-processing to assign atlas names to surfaces in order. |
| TAG_2BOX stop-tag | ✅ | 2BOX (2D bounding box marker) appears after a POIN pair that defines object bounds (not renderable geometry). Added as intentional stop tag → goto done, preventing spurious float bytes from being mis-parsed as tags. |
| Skinned obj_render_opaque_skinned fixes | ✅ | Fixed two bugs: (1) alpha context was always HH_CTX_TRANS0; now correctly uses HH_CTX_PUNCHTHROUGH for surf_has_alpha==2 and HH_CTX_TRANS0 for ==1. (2) per-vertex baked lighting (vert_argb) was ignored — fixed surface color was used for all vertices; now uses vcol = vert_argb[vi] with surf_fallback for unmapped vertices, matching aob_render_with_matrix behavior. |
| TAG_MATR full 3×4 world transform | ✅ | MATR objects have LOCAL-space vertices (±25 units near origin) and MATR translation at ~8700 units. Now reads full 48-byte matrix into `matr[12]`, sets `pos_out` from translation ([3],[7],[11]), sets `has_matr=1`. TAG_POIN branches on `has_matr`: applies 3×3 rotation (matr rows 0/1/2) to store vertices in rotated-local space; obj->pos carries the translation. Previously only translation was read → vertices stored 8700 units off, appearing at wrong world position. |
| **CORRECTION**: `FUN_8c0bdd40`/COLA is dead code, not the collision blocker | ℹ️ | Went looking for `bspg_parse_subobj_stream()`'s (the `FUN_8c0bdd40`-based parser) call site to wire up the newly-decoded COLA case — **it's never called anywhere in `asw_loader.c`**. The real, working collision pipeline (`bspg_parse`/`FUN_8c0bbaa0` for polygons, `TAG_BSPT`/`FUN_8c0bc1ac` for split planes, `TAG_GBSP`/`FUN_8c0bc3c0` for the DFS BSP tree — all landed 2026-06-16, already rendering solid + wireframe collision geometry with lighting) completely bypasses `FUN_8c0bdd40`. `FUN_8c0bdd40`'s 27-tag dispatch is either fully superseded, or only relevant to some rarer ASW variant not confirmed to exist in the corpus. The `FUN_8c0bdd40`/COLA ground-truth from the last two rows is still accurate and harmless to keep documented, but implementing a COLA parser would not unblock anything currently blocked — **this whole line of investigation was chasing docs that were stale** (`CLAUDE.md`'s "Outstanding Work" bullet and two lines elsewhere in this file said "needs Ghidra" long after the real format had already been found and implemented; fixed those too). The actual remaining collision gap is response/physics (BSP tree queries for gameplay), not parsing — see Phase 5 "BSPG tree traversal". |
| BSPG sub-section 27-entry dispatch (`FUN_8c0bdd40`) — ground truth only, not wired to anything | ℹ️ | `FUN_8c0bdd40` is fully decompiled (see `AGENTS.md`'s BSPG section for the byte-exact writeup). Confirmed: C2NI/N2CI (case 0x16/0x17) hard-error in the original game, so they can never appear in valid data. VALP is a true no-op. SHAD matches the existing doc exactly. COLA (case 0x19) has a confirmed field layout (count at `+0`, three parallel `u16` arrays at `+8`/`+0x48`/`+0x88`, a variable-size trailing `u32` block at `+0xf4`) and its post-processing (`FUN_8c114a14`/`FUN_8c114954`) is per-frame LOD/budget bookkeeping (small integer counters only, no geometry) — so the trailing block, not yet decoded, is the only candidate left for actual geometry, if this path is ever needed at all (see correction above: it currently isn't). |
| Transparency / alpha sorting | ✅ | ARGB1555→CTX_PUNCHTHROUGH (alpha test, depth write); ARGB4444→CTX_TRANS0 (blend, no depth write); render order fixed to OPAQUE→PUNCHTHROUGH→TRANS |
| Dynamic object spawning from ASW scene records | ✅ partial | External AOBs auto-loaded when inline geometry absent (`OBJECT\<name>.AOB`). Matching `.AOA`/`.AIA` animation auto-loaded; animated objects cleared of `OBJ_FLAG_STATIC` so they update per-frame. Position from MATR/POS_ tag in inline block. Debug log noise (progress/trace/per-20-object prints) removed; single `[asw] loaded N objects` summary line remains. |
| INMA environmental prop spawning | ✅ | `TAG_INMA` parser in `asw_load()`: reads NAME → RADI(4) → BBOX(24) → ALPA(1) → MATR(48) sub-tag sequence; stores full 3×4 world matrix + `OBJ_FLAG_USE_WORLD_MATRIX`; `obj_render` converts to 4×4 column-major for `aob_render_with_matrix`; correct rotation/scale/translation for trees, bollards, fences, bushes; 29/81 ASW files |
| INOB inline object block | ✅ | `TAG_INOB` parser: reads u16 byte-count → if payload starts with NAME, parses NAME→RADI(4)→BBOX(24)→ALPA(1)→MATR(48) bounded by byte-count; spawns GameObject with `OBJ_FLAG_USE_WORLD_MATRIX` (same as INMA); 4301/6898 blocks parseable (62%); LODM/other variants safely skipped; 29/81 ASW files gain ~hundreds of additional env props per level |
| Depth fog (GL_EXP2, F key toggle, colour-matched clear) | ✅ |
| Flat per-strip directional lighting (GL_COLOR_MATERIAL + per-strip normal, H key toggle) | ✅ |
| Smooth per-vertex normals (intra-strip Gouraud: accumulate face normals per vertex, winding-correct) | ✅ |
| Vertex lighting / lightmaps | ✅ | Per-vertex baked ARGB from DC pre-lighting; all 3 ARGB handlers updated; modulates both textured and untextured surfaces |
| Texture repeat / mipmaps | ✅ | GL_REPEAT for tiling UVs (18% of coords exceed [0,1]); glGenerateMipmap + GL_LINEAR_MIPMAP_LINEAR for trilinear filtering |

### Phase 2 — Animation

| Task | Done |
|------|------|
| AOA keyframe parse (ANGL/POS2/HGT_) | ✅ |
| SLERP/LERP interpolation | ✅ |
| AIA multi-clip container | ✅ | Blender: loads ALL sibling AOA/AIA as NLA clips when no same-stem match; falls back to same-stem for exact matches |
| Animation blending / crossfade | ✅ | `obj_blend_to_clip()`: saves prev clip/time into `blend_prev_clip/time`, resets `blend_alpha=0`. `obj_update_anim` blends per-bone via SLERP: evaluates old clip at frozen `blend_prev_time`, new clip at advancing `anim_time`, mixes by `blend_alpha` (0→1 over 0.25s). N key wired to `obj_blend_to_clip`. |
| Root-motion extraction (HGT_ → world position delta) | ~50% | POS2/HGT_ sub-block format reverse-engineered: `{u32 type, u8 ?, u8 flag, u8 cnt_byte, u8 0} [float * (cnt_byte+1)]`. type=1/flag=0x00 = uncompressed raw frames; type=1/flag=0x80 = 4-float spline coefficients; type=3 = unknown. First uncompressed POS2 block = X positions (±0.03), second = heading/Z(?). HGT_ first float = base Y height. Data parsed into `clip->root_pos[frame*3]`; XZ application to `obj->pos` blocked pending Ghidra confirmation of POS2 block 1 semantics (values ±0.89 look like direction vector, not world Z). |
| In-animation event markers (foot-plant, fire, trigger) | ❌ |
| LOD skinning (per-bone influence caps) | ❌ |

### Phase 3 — Audio

| Task | Done | Notes |
|------|------|-------|
| ADP ADPCM decode → SDL audio stream | ✅ | Full decoder in `audio64.c`; S/Up/Down keys play/cycle; `adpcm.c` still stub |
| Streaming ambient / music loops | ✅ | Auto-start up to 4 `*_LOOP.ADP` files from current AHF archive on ASW load; `stop_ambient_loops()` / `start_ambient_loops()` helpers; wired into `level_scene_init()` and A-key reload | |
| 3D positional audio (SDL or OpenAL) | ✅ | OpenAL in `src/positional_audio.c`: `alcOpenDevice`+context, `AL_INVERSE_DISTANCE_CLAMPED` model; `TAG_WSND` parser in `asw_load()`: u16 count + per-entry `{u16 name_len, u16 flags, char[name_len] short-path, f32×3 ref/max/gain, f32×2+u32×2 padding, f32×3 world_xyz}`; filename mapped to AHF `.ADP` by suffix search (stem.ADP, case-insensitive); SDL ambient loops and OpenAL 3D sources coexist; listener follows level camera (pos+orientation) each frame; 14 level files have active WSND nodes | |
| Sofdec `.SFD` video+audio demux | ❌ | Proprietary Sega codec |
| FMV / cutscene playback | ❌ | Depends on Sofdec |

### Phase 4 — Script Engine (critical path)

The game is data-driven by `.ASB` bytecode (objects, enemies, puzzles, cutscenes). Nothing progresses without this.

| Task | Done | Approach |
|------|------|---------|
| ASB magic/header format | ✅ | magic=0x0244, header: {u32 magic, u32 instr_count, u32 data1_size, u32 jumptable_count}; frames A/B follow instructions; jump table at file end |
| Opcode table disassembly | ✅ | 33 opcodes confirmed from FUN_8c0dc278 Ghidra output; full table in `tools/inspect_asb.py` |
| Interpreter loop (`src/asb_vm.c`) | ✅ | Stack-based VM: asb_script_t struct, asb_script_load/dispatch/execute; event dispatch via jumptable; YIELD suspends correctly |
| 619-entry CALL_API stub table (`src/asb_api.c`) | ✅ | All 619 stubs generated; 75 known implementations annotated; compiles clean |
| API stack-signature scan (SH4 JSR scanner) | ✅ | Fixed SH4 scanner (PC-relative load formula was wrong); scanned all 193 unique APIs in S22_GS.AHF; fixed ~80 stubs with correct pop/push signatures; confirmed opcode table (0x00=PUSH_INT not NOP) |
| Event-type dispatch arg0 push | ✅ | REVERTED: handlers use EVENT_ARG opcode (reads event_arg0 from script struct) — no pre-push needed. Jump table indices are 1-based; dispatch uses (idx-1)*8. |
| Script startup fix: remove bogus event=1 dispatch | ✅ | `level_reload_scripts` no longer dispatches event=1 before execute_all; scripts run from instr 0 (startup code) as intended on DC |
| API[88]/[601]/[41] relabeled after ground-truth check | ✅ | These three were misnamed "spawn_object"/anim-play/"play_sound" from API-table position alone, not verified bodies. Traced via Ghidra: **API[88]** (`FUN_8c0228d0`) is actually an object-*type* animation-clip **preloader** — dispatches on `kind` to `FUN_8c0bcf24`/`FUN_8c0bdaac`/`FUN_8c0bd5f8`, all three animation-file tag parsers that build `Object\<name2><name1>.<ext>` (kind 0→`.aoa` AOA_, 1→`.aia` IANI, 2→`.ama` unknown format) and store the parsed clip into object-type `_DAT_8c24dab8[type]`'s clip-slot array at `slot` — not a runtime spawn call. **API[601]** (`FUN_8c0946ec`) just stores `DAT_8c150e54 = param`; its only known reader (`FUN_8c0948d2`) uses it as a HUD/menu font-colour-set index, not animation state. **API[41]** (`FUN_8c021cac`→`FUN_8c0a12dc`) removes N entries from a generic deferred struct-copy job queue (`DAT_8c151860`/`FUN_8c0a1268`/`FUN_8c0a1278`/`FUN_8c0a1340`) — nothing in that queue is audio-specific. Implemented in `asb_api.c`: API[88] now builds the real filename, finds it in the current AHF, and parses it via `aoa_parse`/`aoa_parse_iani` (logs result; kind=2/.ama skipped as unsupported) — but doesn't cache it anywhere, since the port has no object-type-indexed spawn system to hand a cached clip to (spawning is by AOB path, see `objman_create_from_aob`/API[368]). API[601]/[41] left as plain stack-pops with corrected comments. |
| **CORRECTION below**: this table's spawn calls are actually a 3D sound-emitter system, not object spawning — see the row after next | ⚠️ | **Found a whole spawn-request family, not just API[368]**: got full Ghidra decompile coverage of all 619 CALL_API targets (previously only 75/619 — Ghidra's auto-analysis never discovers function-pointer-table targets on its own; force-created the rest via a new `scripts/ForceAsbApiFunctions.java` postScript). API[368]'s real body (`FUN_8c0275d8` → `FUN_8c0d4294`) writes a fixed-stride (0x5c bytes) record — position, a `short` type field, a "kind" byte (values 1/2/5/6/9/10 seen, chosen from two bools: "has scale/height" and a flags param) — into a global slot table indexed by a monotonic counter (`_DAT_8c2c1898`), and returns the old counter value as a handle. **APIs 370/371/372** (`FUN_8c027678`/`FUN_8c027718`/`FUN_8c027798` → `FUN_8c0d468a`/`FUN_8c0d44c0`/`FUN_8c0d4892`) write into the exact same table via near-identical sibling functions with slightly different argument layouts — almost certainly spawn variants for different entity categories (prop/pickup/trigger-zone?), not yet distinguished. The table is consumed once per frame by `FUN_8c0d3798` (664 lines, not fully traced) and reset/compacted by `FUN_8c0d5072`/`FUN_8c0d6d40`/`FUN_8c0d2814`. Kill/despawn specifically not found yet — none of the 10 functions touching this table look like a "remove slot N" op, so it may live elsewhere (freed on consume?) or need tracing `FUN_8c0d3798` fully. Only API[368] is wired into `asb_api.c` so far (PC-side fallback spawn); 370-372 are unimplemented stubs. |
| Level entities are static, not dynamically spawned/killed | ℹ️ | `FUN_8c0c1de8` (GameData tag 6 handler) is the *allocator* for the live-entity table: reads a count from the level's GameData file and `FUN_8c09bf34`-allocates `count * 0xc` bytes for `DAT_8c14b0ac`/`_DAT_8c23556c` once, at level load — confirmed by `FUN_8c094e6c` (full game/level reset) zeroing `DAT_8c14b0ac`/`_DAT_8c23556c` (entities), `DAT_8c14b0a0`/`_DAT_8c233ea8` (doors), and `DAT_8c150dec`/`DAT_8c150df0` (items) together as one group. So level-designer-placed doors/items/objects are fixed-size arrays populated once per level, not a dynamic spawn/despawn pool — "kill" in the traditional roguelike sense (remove from array) doesn't apply to them. Runtime-created objects (via `FUN_8c09934a` directly, i.e. API[14]/[133]) are the actual dynamic case. |
| Object record field map + a "set_obj_state" pairing found | ℹ️ | The 0x204-byte object record `FUN_8c09934a` builds has several already-useful fields, cross-confirmed against existing `asb_api.c` comments: offset `+4` = type descriptor ptr (`_DAT_8c24dab8[type]`), `+0x18c..` = per-object script-instance slot array (cap 5, see `FUN_8c021598`/API[15]: "too many scripts linked to one object" error past slot 5), `+0x1da` = outfit/skin variant index, `+0x1e0` = script-slot count, `+0x1e5` = mesh/render-mode (1/2/3, cleared to 0 by API[35]/`FUN_8c021ae4`), `+0x1e7` = outfit-variant index (read by API[37]/[38] to index into the type's variant array), `+0x1e8` = a generic attribute byte — **read** by the already-correctly-labeled API[32] `get_obj_state` (`FUN_8c021a58`) and **written** by API[33] (`FUN_8c021a88`, currently an unlabeled stub in `asb_api.c`) — i.e. **API[33] is `set_obj_state`**, the write counterpart of the existing API[32]. `+0x1ea` = a separate state-machine byte (values like `0x35`/`0x36` seen set elsewhere on script-link and item-load), written generically by API[43] (`FUN_8c021d0c`, currently an unlabeled stub). Neither API[32]/[33]'s "state" nor API[43]'s "0x1ea" byte was traced far enough to find a specific "dead/removed" sentinel value, so this doesn't fully answer the "kill" question, but it's a solid, low-risk documentation/rename opportunity (API[33], API[43]) independent of the bigger API[14]/[368] reconciliation decision. |
| **API[173] is the real `spawn_enemy`** — separate dedicated system from generic `FUN_8c09934a` objects | ℹ️ | Traced API[173] (`FUN_8c0240c4`, pops 9 args) → `FUN_8c0571f4` (497 lines). This is a genuinely separate, dedicated enemy-spawning subsystem, not just another `FUN_8c09934a` wrapper: enemies live in their own fixed slot table (`DAT_8c14b0cc`/`DAT_8c14b0c8` current/max count — "Too many enemies! Allocate more enemies" hard error — base `DAT_8c14b0bc`, stride **0x4d3c = 19772 bytes per enemy**, far bigger than the generic 0x204-byte object record), and enemies have their own type table (`local_10 * 0x8644 + _DAT_8c235734` — stride 0x8644, distinct from the generic object-type table `_DAT_8c24dab8` used by `FUN_8c09934a`/API[88]). One of the 9 args (`param_3`, checked non-zero — "Enemy's parent object has id 0" error) is used as the type index into *both* the enemy type table *and* passed straight to `FUN_8c09934a(...,local_14,1,1,0xffffffff,...)` — so a spawned enemy is *also* a generic object underneath, just with a parallel, much larger AI/state record layered on top. A 10th argument (`param_10`, values 0–6) selects one of **7 distinct behavior/AI classes**, each wiring up a different pair of update/render function pointers (e.g. case 0 → `FUN_8c065d74`/`FUN_8c068ca4`, case 1 → `FUN_8c069f84`/`FUN_8c06bd10`, ... case 6 → `FUN_8c06205c`/`FUN_8c06307c`) — likely corresponding to the named enemy types found earlier (`Sewer_Rat`, `Spider`, `PUBERTBIKER`, etc., API 186/499/537). Also loads a named **patrol path** by string (`FUN_8c0a1c68`/`FUN_8c0a1ce4`, "Pathname not found: %s" error — ties directly to API[574]'s "Too many patrol paths"/"Too many halt points" strings found in the earlier corpus scan) and sets up weapon-effect particles (`"flame"`, `"Shell_Particle"`, `"Particle_System01"`). Not implemented on the PC port; `asb_api.c`'s `api_173` doesn't exist yet as a real implementation. This is a strong, well-understood target for real enemy spawning, complementary to (not a replacement for) the generic `FUN_8c09934a`/API[14]/[133] object-spawn work already flagged above. |
| **Correction needed**: `api_162`/`fire_event`'s current PC implementation over-broadcasts | ⚠️ | Ground-truthed `FUN_8c023d80` (API[162], already correctly named `fire_event` in `asb_api.c`) fully: it pops `target, event_type, arg0, arg1` and dispatches via `FUN_8c0dc278(script_ptr, event_type, arg0, arg1, sender)` where `script_ptr` depends on `target`: **`-1`** → `DAT_8c151dec` (a specific "current script" slot — same one API[163]/`set_current_script` writes), **`-2`** → `DAT_8c151de8` (a second such slot, setter not yet identified), **`-3`** → `DAT_8c151de4` (a third slot, set by **API[161]**, `FUN_8c023d48` — pops a value, stores it here, and immediately self-fires event `4` at it), **`0`** → the calling script itself (self-notify), **`-4`** → **the only real broadcast** (loops `DAT_8c151d3c` entries of a global script-pointer array `&DAT_8c295eac`), any other value → dispatch directly to that value as a script pointer/handle. The current `asb_api.c` implementation (`api_162`) treats **every negative target as a broadcast** via `asb_manager_dispatch_all` — this is measurably wrong for `-1`/`-2`/`-3`, which should notify one specific "current X" script slot, not every running script. `api_161` is currently a bare stub (should set the `-3` slot + self-fire event 4, matching `api_163`'s existing `set_current_script` pattern for the `-1` slot). Concrete, scoped fix once someone picks it up: add the three "current script" slot globals (mirroring `g_asb_player_slot`'s existing pattern), implement `api_161` to set the third one, and change `api_162` to look up the right slot instead of always broadcasting for negative targets. |
| Enemy behavior-class 0's init registers positional sound emitters directly from C, confirming a 5th sound-emitter sibling | ℹ️ | Traced `FUN_8c068ca4` (the "init" half of enemy behavior class 0, wired up by API[173]'s spawn dispatch — see above). It registers **6 positional sound-emitter handles** into the enemy's own record (offsets `+0x2e0`.._0x2f8`) via `FUN_8c0d5884`, storing the resulting handle from each call. Confirmed `FUN_8c0d5884` writes into the *exact same* fixed-stride sound-emitter table (`_DAT_8c2c1898`, stride `0x5c`) as APIs 368/370/371/372 from the earlier sound-emitter investigation — a **5th sibling** of that family, called directly from AI init C code rather than exposed to ASB scripts. Likely registers footstep/alert/attack/hit/death sound zones for this enemy type (not individually distinguished — the parameter blocks passed in, at `DAT_8c068d80`/`8c068d8c`/`8c068dbc`, are raw float pairs, not name strings, so the specific sound each maps to isn't labeled). Also calls `FUN_8c0741b8(0/1/3/5)` at the very start of init, purpose not traced. Confirms the sound-emitter system (already documented) is pervasively used by AI code, not just script-facing. |
| API[396] launches the "PuzzleColorCode" hacking minigame | ℹ️ | `FUN_8c027af4` → `FUN_8c0a8b7a`: `param_1` is a **string of decimal-digit characters** (the secret code, up to 10 digits, converted from ASCII by subtracting `'0'`) and `param_2` is a difficulty/guess-limit value (clamped to `code_length/2` if larger). Loads a dedicated archive, `AHFDATA_PuzzleColorCode.ahf`, and several named UI element resources through it (`ColorCodeColorBar`, `ColorCodeOutOfSync`, `ColorCodeSwitchLeft`/`Right`, `ColorCodeSwitchBar`, `ColorCodeInterface`, `ColorCodeCursor` — via the same `FUN_8c0bfd46`/`_DAT_8c24dab8` animation-resource-loading pattern already documented for API[88]). This is a genuine Mastermind-style code-breaking hacking puzzle, confirming the earlier string-literal scan's puzzle hits are real, self-contained minigames each with their own AHF archive — not traced individually, but the same call shape (`api_pops(code_string, difficulty)` → `load "AHFDATA_Puzzle<Name>.ahf"` → load named UI resources) almost certainly applies to the sibling puzzles found earlier (`Puzzle_Bankhack_`/API[397], `Puzzle_Ship_`/API[399], `Puzzle_Camera_`/`Puzzle_Safe_`/API[402], `Interface_elevator_`/API[471], `Interface_tendigit_`/API[473], `Interface_punch_`/API[476], `Interface_Redwood_`/API[582]). None implemented on the PC port. |
| API[613] is the equipped-weapon visibility switcher | ℹ️ | `FUN_8c02ad24`: pops a handle+bool, then for a fixed list of weapon submesh names (`Wp_Gun`, `DesertEagle01`, `MainWeapon`, `Black_Guardian`, `Wp_Flame`, `Flame`, `Wp_Gun_Flame`, `Wp_Spas`, `Wp_Spas02`, `Wp_Spas_Flame`, `Wp_Mp5`, `Wp_Mp5_Flame` — matching the actual `Wp_*` surface names already seen on JACKHALFACTION.AOB, see `AGENTS.md`) looks each up by name (`FUN_8c0ca38c`, surface-by-name lookup) and hides it (`FUN_8c0fb3c0(model, surf_idx, 0)` — sets surface alpha/visibility to 0, same mechanism as `surf_argb`/`surf_has_alpha` already in `aob_loader.c`). Then shows exactly one submesh — the currently-equipped weapon, read from the object's own state (`*(int*)(obj+0x20)+0x168`) — at full alpha (`0xff`) or hidden (`0`) depending on the popped bool. In short: **this is "hide every holstered weapon mesh, show only the equipped one" on Jack's body model** — confirms the multi-weapon AOB (with all weapon submeshes always present, toggled by visibility) hypothesis directly from real script-facing code. Not implemented on the PC port. |
| Full-corpus API scan: `FUN_8c09934a`/sound/script/entity reach 52 APIs total, not just 14/133/368/370-372 | ℹ️ | Now that all 619 API targets are decompiled, did a 2-hop call-graph scan of every one against the key functions found so far (`FUN_8c09934a` spawn, `FUN_8c02da5c` sound-trigger, `FUN_8c0dc278` script-dispatch, the `FUN_8c0bcf24`-family anim loaders, the `FUN_8c0567f8`-family entity lookups, `FUN_8c0c0d4c` GameData loader). 52 of 619 APIs reach at least one of these. Spot-checked two of the newly-found `FUN_8c09934a` reachers (API[108] → `FUN_8c049270`, API[290] → ... → `FUN_8c08aad0`) and both are clean, small wrappers: build a type index via `FUN_8c0a1914(dir_name, resource_name)` (e.g. `"IngameMenu\MapIndicatorJack"`, `"...counter_skillpoint"`) then call `FUN_8c09934a(0,0,0,...,type_idx,...)` at the origin — **these two are HUD/UI-widget spawners** (skill-point counter, map indicator icon), not world objects — same shape as API[133]'s hardcoded-type spawn, just with a name-driven type lookup instead. The full 52-API breakdown (indices only, not yet individually verified beyond the two above): **spawn-reaching** — 14, 88 (via anim, not spawn — see below), 108, 133, 173, 225, 290, 292, 348, 399, 402, 412, 431, 439, 444, 469, 471, 473, 476, 487, 488, 511, 530, 537, 554, 582, 589, 591, 603; **script-dispatch-reaching** — 14, 44, 133, 161, 162, 232, 436, 452, 454, 538, 542, 543 (likely inter-script event/trigger APIs — a promising lead for the "trigger" part of "spawn/kill/trigger" that's separate from spawning); **entity-lookup-reaching** — 28, 29, 31, 261, 431, 434, 457, 581, 590 (already partly known: 28/29/31 are the existing get_object/get_object_ref/lookup-by-id APIs); **anim-loader-reaching** — 82, 88, 133, 225, 242, 431 (88 already implemented this session). Not individually verified beyond the spot-checks — treat as a prioritized worklist, not confirmed ground truth, for whoever picks up API[14]/[133]/spawn-family implementation next. |
| **FOUND the real spawn function: `FUN_8c09934a`, and API[14] calls it directly** | ⚠️ | Traced the "GameData" level-init loader (`FUN_8c0c0d4c`, reached from API 225): after parsing a `GameData\<name>.gda`-style tagged resource file, it loops the door table, the item table, and — critically — the same 12-byte-stride live-entity table already found via `FUN_8c0567f8`/`FUN_8c056848`/`FUN_8c0568d8` (`DAT_8c14b0ac`.._DAT_8c23556c`), and for each entry calls `FUN_8c09934a(pos_x,pos_y,pos_z, 0,0,0, type_idx, ...)`. `FUN_8c09934a` itself (404 lines) is unambiguously **the real actor/GameObject constructor**: allocates a 0x204-byte object record from the engine's pool, resolves `type_idx` through `_DAT_8c24dab8[type_idx]` (the *same* object-type table API[88] preloads animation clips into), loads its animation via the *same* `FUN_8c0bcf24`/`FUN_8c0bd5f8` calls as API[88], sets up bone/skin weight buffers, and — at the very end — for each script attached to the type descriptor, loads it (`FUN_8c0ceab8`) and dispatches it via `FUN_8c0dc278` with `event=1` (init) — i.e. **this is where a spawned object's ASB script actually starts running**, matching this port's own `asb_vm.h`/`level_reload_scripts` event=1-init convention exactly. Only 2 functions in the whole binary call `FUN_8c09934a` directly: `FUN_8c021508` (**API[14]**, currently implemented in `asb_api.c` as `api_014`/"get_player_object" — it pops 6 real args (position + 3 more) and just discards all of them, returning `g_asb_player_slot` unconditionally) and `FUN_8c023518` (**API[133]**, not yet given a real implementation) which spawns a hardcoded `type=0x22` object at the origin, confirming the same call shape independently. **This means API[14] is very likely mislabeled the same way 88/601/41 were** — a generic `spawn_object(x,y,z,...,type) → handle` call being treated as a player-getter that ignores its real arguments. Flagging for a decision before touching `api_014` given how central "get the player" sounds like it could still legitimately be used elsewhere for that purpose incidentally (needs checking which scripts actually call API[14] and with what args before assuming every call site wants a generic spawn). |
| Sound-emitter table detail | ⚠️ | Traced `FUN_8c0d3798`'s per-new-entry dispatcher, `FUN_8c0d2a70` (431 lines): every field it touches on the 0x5c-byte record is audio-specific — a 16-voice priority-based channel allocator (loops `< 0x10`, evicts the lowest-priority active voice when full, calls `FUN_8c04ca44(s_Internal_error_in_sound_engine__n_...)`, literal string "Internal error in sound engine!\n", on overflow), with distance/priority fields at the same byte offsets (0x3e type, 0x4a distance-short, 0x54 priority) referenced across `FUN_8c0d4294`/`FUN_8c0d707c`, and `FUN_8c0d707c` (volume/pan smoothing, early-returns for kind 9/10) feeding straight into the confirmed real sound-play function `FUN_8c02da5c`. So APIs 368/370/371/372 register a positional **sound emitter** (kind/bank index, priority, position), not a GameObject — also explains why `FUN_8c0d3798` is one of only two callers of `FUN_8c02da5c` (see audio row below). **Not yet reconciled with the PC port's existing `api_368`/`spawn_npc_at`** (treats it as an NPC spawn, empirically produces sane enemy placement in `./headhunter`). Do not change that code without further confirmation — either (a) the DC bundles a sound emitter with every NPC spawn and the real visual-spawn call is a still-unfound sibling, or (b) `api_368`'s PC-side behavior is a happy-accident approximation worth reconsidering. Flagging for a decision, not acting unilaterally given the size of the implication. |
| Script ↔ animation bindings | ✅ mostly | `play_animation` (API[25]) already wired to `obj_blend_to_clip` and works. Confirmed API[601] is unrelated (HUD index, not anim) — no further anim binding work identified right now |
| Script ↔ audio bindings | ⚠️ mostly resolved | `FUN_8c02da5c` is a confirmed real sound-trigger function (calls `r10_libaudio64_a__acDigiSetPan`/`r10_libaudio64_a__acDigiRequestEvent`, real libaudio64 SDK calls). Per the sound-emitter-table row above, it's reached via `FUN_8c0d3798` (the same table consumer) — meaning **APIs 368/370/371/372 themselves are very likely the real script→audio bindings** (registering a positional sound emitter), not a separate dedicated "play_sound" API. Exact kind-byte → emitter-vs-other-use split not fully pinned down. A shallower call-graph search (APIs → `FUN_8c04efe0` → `FUN_8c09f72a` → `FUN_8c02da5c`) was a false lead: `FUN_8c04efe0` is a generic frame-pump/wait helper reachable from almost anywhere, not a semantic audio trigger — don't reuse that specific path as evidence. API[41] confirmed not this (generic job-queue cancel, unrelated table). |
| Wire VM into game loop (load+dispatch per ASW/AHF) | ✅ | `level_reload_scripts()` in game_main.c:1103; per-frame dispatch at line 1508; `g_level_scripts` asb_manager_t at line 957 |
| Script scheduler / coroutines | ~50% | YIELD + resume implemented; resume-on-specific-event (non-0/1 event types) needs event-type corpus analysis + trigger wiring |

**Start Ghidra analysis of the ASB dispatcher in parallel with Phase 1.**

### Phase 5 — Physics & Collision

| Task | Done |
|------|------|
| BSPG tree traversal | ❌ | **New lead, separate from ASW's inline BSPG/GBSP, now with a confirmed query function**: discovered a whole undocumented standalone file format, `.ACT` (`COLL`/`VERS 0002` header, recursive BSP tree, 340 files across the asset corpus, one+ per level in `COLLISIONS`/`MAPS`/`TRIGGERS` subfolders) — see `docs/formats.md`'s new "ACT" section for the full byte layout (load, node/leaf/polygon format, and now the real query path too). Load: `FUN_8c043124`/`FUN_8c0433bc`/`FUN_8c043330`. Per-polygon normal/plane-D precompute: `FUN_8c04370c`. **Real spatial query: `FUN_8c045f7c`** — a genuinely recursive segment/ray-vs-tree test (confirmed via two line-of-sight-shaped callers, `FUN_8c01e384`/`FUN_8c01e3fc` → `FUN_8c046e96`/`FUN_8c0476e0`), matching the documented node layout exactly (leaf-flag bit, child `-1` sentinels) but not transcribed line-by-line (991 lines of FPU-heavy arithmetic). Already confirmed used by the sound-emitter system for occlusion queries too (`DAT_8c148cb8` handle). No PC-side `.act` loader exists yet — this is now a well-understood, strong candidate for real character/world collision response, not just a lead. |
| Character ↔ world collision (ray/BSP) | ❌ |
| Character controller (gravity, step, slope) | ❌ |
| Object ↔ object (grenades, bullets, pickups) | ❌ |
| Trigger zones → script events | ❌ |

### Phase 6 — Game Systems

| Task | Done | Notes |
|------|------|-------|
| Script-driven entity spawn/despawn | ❌ | Needs Phase 4 |
| Third-person follow camera with smoothing | ❌ | Replace debug auto-frame cam. **New ground truth**: API[124] (`FUN_8c023250` → `FUN_8c0326fc`) is the real camera constructor — a slot-pooled `0x178`-byte struct (`&DAT_8c2051d0`, "Can't create any more cameras!" when full; "There are two cameras with the same [slot]!" if requesting an already-used explicit slot), with a `param_1` **camera-mode enum (0–14)** that sets combinations of behavior flag bits at struct offset `+0xa8` (e.g. mode 13 sets both bit 0 and bit 10; mode 14 sets bit 0 and bit 11; several modes share bit 0, suggesting a common base behavior). Flag *values* are confirmed exactly; flag *meanings* (follow/fixed/first-person/cutscene/collision-aware/etc.) are not — would need tracing wherever `+0xa8` is read during the per-frame camera update to label them. Still a solid structural reference for implementing multiple named camera modes instead of the current single debug auto-frame camera. |
| Scripted cinematic camera paths | ❌ | |
| Player controller (walk/run/crouch/dodge) | ❌ | |
| Gadget / weapon use | ❌ | |
| Enemy AI navigation (waypoints from ASW) | ❌ | |
| Enemy combat FSM (patrol → alert → attack) | ❌ | |
| Alert propagation between enemies | ❌ | |

### Phase 7 — UI & HUD

| Task | Done |
|------|------|
| Main menu (New Game / Load / Options) | ❌ |
| Pause menu | ❌ |
| HUD (health, ammo, radar) | ❌ |
| Inventory / gadget wheel | ❌ |
| License system (A/B/AA/BB plates) | ❌ |
| Localization / subtitles (`ANGELA_F1.CSV`) | ❌ |
| Font / 2D overlay rendering | ❌ |
| Puzzle minigames (ColorCode/Bankhack/Ship/Camera/Safe/Elevator/TenDigit/Punch/Redwood — see below) | ❌ |

### Phase 8 — Save / Load

| Task | Done |
|------|------|
| Parse DC VMU save block format | ❌ |
| Map VMU state → PC save file | ❌ |
| Checkpoint / autosave | ❌ |

### Phase 9 — Polish

- ~~Gamepad support~~ ✅ SDL_GameController: analog sticks, triggers, buttons wired in both scenes (level + browser)
- ~~Settings file~~ ✅ `headhunter.cfg` key=value: window_width/height, fov_degrees, vsync, ahf_index, starting_scene — loaded on startup, saved on exit
- ~~Frame-rate independence~~ ✅ `camera_update(cam, dt)`: g_time accumulates real dt; FOV lerp uses `1-exp(-6.32*dt)` instead of fixed 10%/frame; dt already used everywhere else (pan, orbit, zoom, animation)
- ~~Widescreen + aspect correction~~ ✅ SDL_WINDOWEVENT_SIZE_CHANGED updates `display_w/h` + `glViewport`; CTX_LIST ortho rebuilt in `kmRender`; `camera_apply` recomputes `cam->aspect` + projection from live window size each frame
- Debug overlay (entity inspector, script trace, draw-call stats)

### Biggest unknowns (require Ghidra)

| Unknown | Why it blocks |
|---------|--------------|
| ASB bytecode — opcode table, calling convention, scheduler | Game cannot advance past first frame of logic |
| DYNA UV-seam position mapping — SIND indices ≥ POIN count | AOB meshes with UV seams have visible holes |
| ~~BSPG dispatch payloads — 27 sub-section parsers at `FUN_8c0bdd40`~~ STALE — real format found, see Phase 1c | Collision *rendering* is solved (`bspg_parse`/`FUN_8c0bbaa0` + BSPT/GBSP); collision *response* (BSP tree queries for gameplay) is the actual remaining gap, tracked in Phase 5 |
| Sofdec video — proprietary Sega codec | Cutscenes and intro cannot play |
| VMU save format — save block structure | Save/load impossible |

### Execution order

```
Phase 0 (tooling)
    ↓
Phase 1 (rendering: AOB + PVR + ASW)       Phase 4 (ASB script RE — start early)
    ↓                                              ↓
Phase 2 (animation)                        Phase 5 (collision)
    ↓                                              ↓
Phase 3 (audio)                                    ↓
    ↓______________________________________________↓
                    Phase 6 (game systems)
                           ↓
              Phase 7 (UI) + Phase 8 (save)
                           ↓
                    Phase 9 (polish)
```

---

## Known Issues

- POIN count may appear as 65535 for mode-0-unfriendly headers; subtag parser now handles modes 1-4 but edge cases may remain in rare format variants
- ~~TEXA texture name atlas implemented: parsed in `parse_surf_subtags` (null-terminated strings), assigned to surfaces inside IND\x04 via `texa_idx` and to main-loop surfaces via post-IND\x04 step~~
- Animation data parsing done in aoa_loader.c (AOA/AIA/IANI). AOB browser viewer auto-loads matching AOA. Level scene: M toggle, N cycle clips.
- BONE tag is a section marker (0 bytes payload). BWGT (tag 0x11) is the real per-vertex bone weight data.
- TREE first u16 is a CHILD COUNT, NOT a slot value. Fixed: TREE now reads 2 bytes (count), no node creation. The flat parser finds embedded CHLD/3DTM sub-tags naturally. Previously, `offset += 6` skipped the first CHLD sub-tag, losing its slot value (slot[0]=1). The resulting `slot_to_node` for used slots {0,1,3} was unchanged due to last-write-wins behavior.
- LINK bone slots must be resolved through `slot_to_node[]`, NOT used as direct node indices. Both `aob_render_skinned` and `obj_render_opaque_skinned` now use `slot_to_node[bone]` instead of `nodes[bone]`. Bug caused unweighted vertices (984/1228 in JACKHALFACTION) to use the wrong node's world matrix, producing garbled geometry.
