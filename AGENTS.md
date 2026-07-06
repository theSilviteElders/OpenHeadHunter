# Headhunter PC Port — Agent Guide

## Build & Run

```sh
make -j$(nproc) && ./headhunter
make -j$(nproc) && ./aob_viewer "/home/robino/Coding/Reverse Engineering/Headhunter/pc_port/dump/analyse/JACK.AOB"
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
- **On-disk stride is always 12 bytes (3 floats x,y,z), unconditionally — there is no simple-vs-complex mode branching at all.** Ground truth: decompiled `FUN_8c0bdd40` case `0xf` reads one plain `u16` vertex count, then calls the shared reader `FUN_8c0b8a06(stream, count)`, which itself just reads `count * 0xc` (12) bytes, full stop. The two bytes immediately after the `POIN` tag are that plain `u16` count — **not** a `vc_byte`/`cc_byte` mode-selector pair. `FUN_8c0b8a06` is reused verbatim for `NVER` (normals), `BPNT` (bone points), and the ASW-side `VERT` (collision-hull vertices) tags — all four share this exact "count + count*12" shape.
- Earlier revisions of this doc (and a matching "fix" in `sdk/external/aob_viewer/aob_parser.c`) assumed a `vc_byte`/`cc_byte` mode header requiring stride 16 whenever the vertex count exceeded 255 (`cc_byte != 0`). That parser change was itself the bug: it happened to reproduce the right answer whenever a vertex count fit in one byte (the common case for small props), then silently corrupted every block whose count was ≥ 256 by misreading unrelated bytes as a second "mode" header. Confirmed by hand-decoding `JACKHALFACTION.AOB`'s 491-vertex body block byte-for-byte against the file and cross-checking the landing position against the next real tag (`NVER`) — stride-12, no mode header, matched exactly; the old stride-16/mode-header theory did not.
- The in-*memory* vertex representation the renderer indexes via SIND's `vertex_idx` (see below, `<<4` = ×16) is a separate, padded 16-byte struct built after loading — that's a runtime expansion, not the on-disk format, and the two aren't in conflict.
- **SIND vertex_idx is LOCAL to the current object's own POIN range, not a global absolute index** (this contradicts an earlier version of this doc — corrected after empirically observing, in `aob_viewer`, a SIND block with `vi_range=[0,3]` at a point in the file where the owning object's own POIN hadn't been parsed yet, i.e. before any of its vertices existed in a global buffer at all). SIND (and BWGT, see below) commonly appear *before* their own object's POIN in the tag stream. A correct parser must defer resolving these local indices into global ones until each object's vertex range (`vert_base`) is known — see `sdk/external/aob_viewer/aob_parser.c`'s post-parse rebase pass for a working reference implementation. Each SIND "point" is also a 3-tuple `(vertex_idx, uv_idx, argb_idx)`, not a single flat index — confirmed against the real SURF reader (decompiled `FUN_8c0b935c`): it reads a u16 count then `count*3` u16s, left-shifting each by the byte-stride of the table it indexes (POIN=16→`<<4`, UVVE=8→`<<3`, ARGB=4→`<<2`).
- **OBJS without POIN** share vertices from the last POIN in the same file. Only 2 POINs in JACK.AOB (121+106=227 verts total); Casio surfaces have no POIN and reference Wp_Spas vertices.

### Bone hierarchy & Skinning

**Node creation** — TREE reads u16 slot and creates a root node; CHLD reads u16 slot and creates a sibling. Payload: u16 slot + 6 bytes pad (total 8 bytes, despite Ghidra showing 28-byte blocks).

**Slot architecture** — Each node gets a `bone_slot` from the TREE/CHLD payload. Multiple nodes may share the same slot (JACKHALFACTION.AOB: 14 nodes share slot 0, 15 share slot 1, 2 share slot 3, 1 has slot 23). `slot_to_node[]` provides a deterministic 1:1 mapping — the last CHLD/TREE with a given slot wins. Matrices from 3DTM tags are stored in node `local_matrix` (48 bytes, row-major 3×4, no transpose needed — direct memcpy).

**Bone table** (`AOBModel.bone_table[512][12]`) — initialized to identity during load. Populated from node world matrices. Because multiple nodes share slots, bone_table entries are "last-write-wins". The renderer uses `slot_to_node → node.world_matrix` for BWGT skinning (bypassing bone_table slot collisions).

**BWGT (tag 0x11) is NOT a skeleton bone-weight table — it blends between another vertex's own rigid POIN position and one or more BPNT ("bone point") positions**, both independently rigid-transformed via their own LINK/BLNK run tables. Ground truth traced through the actual render path: `FUN_8c0bdd40` case 0x11 stores, per BWGT entry, a "primary" `(bone_ptr, weight)` plus 0+ "child" `(bone_ptr, weight)` pairs, where each `bone_ptr` is `&DAT_8c25f3a0 + idx*0x10` — `DAT_8c25f3a0` is a **transient per-object scratch buffer**, not a persistent global joint table (confirmed: ~15 unrelated call sites reuse the same address for PVR/TA polygon-header scratch space). At render time, the SubObject renderer family (`FUN_8c0c3fa4` etc.) first rigidly transforms the object's whole POIN buffer into this scratch area via `FUN_8c0105ac`→`FUN_8c010080` (one 4x4 matrix per LINK run, see the LINK entry above), then does the SAME for the BPNT buffer (`+0x4c`, transformed via its own BLNK run table) **appended right after** the POIN vertices in the same scratch array. Only then does `FUN_8c0102d0` walk the BWGT table: primary `idx` indexes the just-computed POIN-transformed cache (i.e. some OTHER vertex's rigidly-transformed position — **not necessarily the vertex's own index**, despite that pattern holding for the first ~40 entries checked in an earlier pass; a full sweep of JACKHALFACTION.AOB's `HalfAction_Body` found only 44/219 BWGT-weighted vertices self-reference, the other 175 reference a different, often distant vertex), and each child `idx` = `vertex_count + child_idx`, landing in the BPNT-transformed region.

**Implemented in `aob_viewer` (parse_bwgt_block, BPNT/BLNK storage, `transform_bpnt_points`, `apply_bwgt_blend`) but NOT applied by default** — gate with env var `AOB_APPLY_BWGT=1` to test. Applying the blend to JACKHALFACTION.AOB's static bind pose makes the render WORSE: 161/219 weighted vertices on `HalfAction_Body` shift by >20 units, bridging unrelated parts of the mesh into long degenerate triangles, even though the indexing mechanism matches the decompiled ground truth exactly. This strongly suggests BWGT is a pose-space corrective effect (muscle bulge / cloth-style secondary motion) meant to apply relative to an ANIMATED/bent skeleton — cancelling out at the bind pose in the original tool — not something safe to apply unconditionally to a static rest pose. Confirming this needs animation support (posing the skeleton away from bind pose and checking whether BWGT's contribution becomes small/corrective rather than a large arbitrary jump) — see todo.md.

~~**BWGT (Bone Weights, tag 0x11)** — u16 count, then per-vertex entries of uint16 bone-slot indices + float weights (16 bytes each). Max 4 influences per vertex. Weight sums = 1.0. JACKHALFACTION.AOB: 244/1228 vertices weighted, max 4 influences. **Vertex index is `local_i` (the loop counter, 0..cnt-1) relative to the CURRENT object's own vertex range — not an absolute/global index** (same local-vs-global caveat as SIND above; confirmed against the decompiled SubObject reader, `FUN_8c0bdd40` case 0x11: the loop index is added to nothing). BWGT bone slots not in `slot_to_node` (e.g. 71, 43, 64, …) fall back to **the vertex's owning surface's rigid bone matrix, not identity** — confirmed in `aob_render_skinned`'s actual code (`const float *bm = (ni >= 0 ...) ? nodes[ni].world_matrix : m;` where `m` is the surface's bone, not an identity constant) — they act as "blend targets" for smooth skin deformation where no explicit 3DTM matrix exists, blended against the rigid base pose rather than world origin.~~

**LINK bone slots vs. node indices** — LINK entries' low 16 bits are BONE SLOTS (matching CHLD/3DTM pair indices), NOT node array indices. The non-skinned surface fallback in `aob_render_skinned` and `obj_render_opaque_skinned` must use `slot_to_node[bone]` to find the correct node, never `nodes[bone]` directly. Using `nodes[bone]` caused garbled geometry for unweighted vertices (984 out of 1228 in JACKHALFACTION) because bone slot 0 maps to node 22 (not node 0), etc.

**LINK tag is a run-length-encoded PER-VERTEX bone table, not "one entry per SURF"** — this corrects the previous entry below (kept struck through for history). Ground truth: the real engine's skin-transform code (`FUN_8c0105ac`, called from the SubObject renderer family `FUN_8c0c3fa4`/`FUN_8c0c503c`/`FUN_8c0c57ec`/`FUN_8c0c5d5a`) reads each raw LINK u32 as **two packed u16 halves — bone_slot (low 16 bits), run_length (high 16 bits)** — meaning "the next `run_length` consecutive vertices (in POIN order) use this bone slot", walked sequentially across the object's *entire* vertex range regardless of surface boundaries. Confirmed empirically against JACKHALFACTION.AOB's `HalfAction_Body`: its 20 LINK entries' `run_length`s sum to exactly 491 (its full vertex count), walking sequentially through skeleton slots 1→21 (e.g. entry `0x002c0001` = slot 1, run 44; entry `0x0045000a` = slot 10 (a hand), run 69 — matching a glove/wrist region). Treating LINK as "one bone consumed per SURF" (the previous assumption) happened to coincidentally work for simple rigid single-bone props (where LINK has exactly one entry whose run covers the whole object) but produced a shattered, non-human mesh for real multi-bone skinned characters, since a surface like `Jack_Body_New` spans dozens of different bone runs, not one bone for its whole vertex range. Fixed in `sdk/external/aob_viewer/aob_parser.c`: LINK's raw run table is stored per-object at parse time (`aob_object_t.link_runs[]`, since LINK precedes its own object's POIN so `vert_base` isn't final yet) and resolved into per-vertex `vert_owner_bone[]` in the post-parse pass, overriding the old per-surface fallback.

**Ported to `src/aob_loader.c` (the main game loader)**: same run-length-per-vertex fix, plus the POIN stride fix and the missing 27-dispatch-tag additions (both also ground-truthed in `aob_viewer` first). `AOBModel` gained `link_block_base[]`/`link_block_runs[]`/`n_link_blocks` (captures each LINK's raw run table plus the `vertex_count` at parse time, since LINK precedes its own object's POIN here too) and `vert_owner_bone[]`, resolved in a post-parse pass in `aob_load()`. A new shared helper, `aob_resolve_vertex_matrix()` (declared in `aob_loader.h`), replaces the per-surface bone lookup in **both** `aob_render_skinned` (aob_loader.c, used by the J-key AHF browser inspector) **and** `obj_render_opaque_skinned` (object.c, used for actual spawned/animated GameObjects — the one that matters for real gameplay) — these two functions had drifted into exact duplicates of the same per-surface/BWGT-blend logic (per the "keep both in sync" note that used to guard `mul_3x4`); sharing one resolver instead of copy-pasting a third implementation avoids that risk going forward. `AOB_MAX_BONES` bumped 32→256 for the same reason as `aob_viewer`'s `AOB_MAX_OBJECTS`/`AOB_MAX_BONES` bumps: a complex multi-object file creates one node per `OBJS` occurrence (up to ~53) plus the full skeleton, silently overflowing the old cap. BWGT is parsed (byte-consumption only, to stay aligned) but not applied to the transform, matching `aob_viewer`'s finding that the blend regresses static bind-pose rendering.

**SIND triple-format fix also ported to `src/aob_loader.c`** (this had lagged behind the LINK/POIN-stride port above until now): both SIND call sites — the top-level tag loop and the `IND\x04` sub-tag path in `parse_surf_subtags` — were still reading SIND as a flat `cnt`×u16 vertex-index list (2 bytes/point), not the ground-truth `cnt`×(vertex_idx, uv_idx, argb_idx) triple (6 bytes/point, see `FUN_8c0b935c` above). Under-consuming by up to 4 bytes/point desyncs every tag parsed after it — the exact "spiky star" corruption already diagnosed and fixed in `aob_viewer`. Fixed via a new shared `parse_sind_points()` helper (used by both call sites, avoiding the kind of duplication drift the `mul_3x4` note above warns about). `uv_idx` is written straight into the previously-declared-but-never-populated `AOBModel.uv_indices[]` — no rebase needed there, since `aob_render_with_matrix`/`aob_render_skinned` already compose `surf_uv_start[si] + uv_indices[idx]` at draw time and `surf_uv_start[si]` is already correctly local-to-that-surface. `vertex_idx` is local to the owning object's own POIN range (same caveat as LINK) and is deferred-rebased via new `sind_block_idx_start[]`/`sind_block_count[]`/`sind_block_vert_base[]`/`n_sind_blocks` fields, resolved in the same `done:` post-parse section as the LINK run table, using the identical "snapshot vertex_count at parse time" assumption LINK already relies on. `argb_idx` has no renderer consumer yet and is only parsed to keep the byte stream aligned. Not yet ported: `aob_viewer`'s NAME-tag-scoped object list, so the rarer "object has no own POIN and shares an earlier object's vertices" case (e.g. Casio sharing Wp_Spas's vertices in JACK.AOB) isn't specially handled here either — same limitation the existing LINK port already accepted, not a new gap introduced by this fix. Load-time vertex/index/uv/surface/bone counts are unchanged by this fix (expected — it corrects *values*, not counts). Visually confirmed in `./headhunter`'s level scene (S22_GS, via SIGUSR1 screenshot): textures map correctly (US flag, wall graffiti, vending machines) and the PUBERTBIKER enemy model renders as a coherent humanoid, not a shattered/spiky mesh.

~~**LINK tag** — u16 cnt + cnt × u32 entries. LINK stores all entries in `link_values[64]`. SURF tags consume one LINK entry via `link_index`, assigning the bone index (low 16 bits) to all surfaces in that group. JACKHALFACTION.AOB: LINK cnt=20 for HalfAction_Body skinned geometry. Goggles uses LINK 0x00790006 (bone 6), Wp_Spas uses 0x006a000a (bone 10), All_CasioWatch uses 0x006b0009 (bone 9).~~

**Animation** — `obj_update_anim()` writes keyframe data to `AOBNode.local_matrix`. World matrices are recomputed in `object.c` and `game_main.c` (browser), then `aob_bone_table_sync()` is called to keep bone_table in sync.

### JACK.AOB vs JACKHALFACTION.AOB
- **JACK.AOB** (22KB) is ONLY accessories (Goggles, Wp_Spas_Second, All_CasioWatch). Not a standalone model.
- **JACKHALFACTION.AOB** (212KB) has the full body mesh: HalfAction_Body (skinned, 20 LINK entries, 45 surfaces, 1228 vertices), All_Head, All_Shoe_Left/Right, All_CheapShadow, Goggles_Head, All_Shades, Action_Belt, Action_Holster, plus weapons (Wp_Spas, Wp_Mp5, Wp_BlackGuardian, etc.).
- The browser viewer loads JACKHALFACTION.AOB via J key (from HERO.AHF) — full body mesh with multi-bone skinning.

## BSPG/BSPT/GBSP Collision Format — SOLVED, implemented, rendering

**Correction (2026-07-06): the two-part "BSPG header + 27-tag dispatch" description that used to be here was wrong/stale.** It described an earlier, abandoned hypothesis. The real format (found 2026-06-16, ground-truthed against `FUN_8c0bbaa0`/`FUN_8c0bc1ac`/`FUN_8c0bc3c0`, already implemented in `asw_loader.c` and rendering solid + wireframe collision geometry with lighting):

- **`BSPG`** (`FUN_8c0bbaa0`, → `bspg_parse()`): `u16 poly_count` directly — no sub-header — then per polygon: `u16 n_obj` + refs, `u16 n_shad` + refs, `u16 n_dyn` + refs, `u16 n_sub_polys`, then per sub-polygon `u32 vert_count` + `vert_count × 12` bytes (3×f32 world-space XYZ), then `n_sub_polys × u16` extra data. Byte-exact on `E1_ANGELA_INDOOR.ASW`: 235 polygons, 472 verts, 10134 bytes consumed.
- **`BSPT`** (`FUN_8c0bc1ac`): `u16 plane_count` then `plane_count × 22` bytes (5×`u32` + `u16` on disk; expanded to 24-byte runtime structs). Exact field meaning of the 5 `u32`s (normal? distance? child refs?) not fully decoded.
- **`GBSP`** (`FUN_8c0bc3c0`+`FUN_8c0bc294`): a **DFS-serialized BSP tree**, not `FFFF`-terminated records (that was also a wrong earlier guess). `u16 node_count`, then depth-first: each node starts with `u16` flag — `0xFFFF` = internal node (3×`u32` + `u16 left` + `u16 right`, 16 bytes), anything else = leaf (flag = polygon count in this leaf, then that many `u16` refs into the `BSPG` polygon array). After the DFS walk: `u16 count2` + `count2 × 10` bytes (purpose undecoded). Byte-exact on `E1_ANGELA_INDOOR.ASW`: 1700 nodes (938 internal + 761 leaves) + tail, lands exactly on `EOF_`.
- A stray `XUXK` FourCC some earlier session flagged as a possible section tag is not one — it's incidental data bytes inside the GBSP tree; the outer ASW section parser has no `XUXK` case.

Implemented in `asw_loader.c`: `bspg_parse()`, the `TAG_BSPT`/`TAG_GBSP` handlers, `render_bspg_geometry()` / `render_bspg_collision()` (solid fill + wireframe, called from the level post-render hook), `BSPGGeometry`/`BspgCollPoly`/`BspgSubPoly` in `asw_loader.h`. **Not yet done**: using the parsed tree for actual collision *response* (character/world queries) — parsing and rendering are solved, physics isn't (see `todo.md` Phase 5, "BSPG tree traversal").

### `FUN_8c0bdd40`'s 27-tag SubObject dispatch — dead code, not used by the real format above

The function `bspg_parse_subobj_stream()` in `asw_loader.c` implements a **completely different**, older hypothesis for the BSPG payload — a generic 27-entry FourCC tag dispatch (shared with AOB's own SubObject reader, see the AOB sections above) ending in an `OBJE` tag. **It is defined but never called from anywhere in `asw_loader.c`** — fully superseded by the `FUN_8c0bbaa0`-based format above once that was found. It's kept here only because the tag table and a few cases (COLA in particular) were fully ground-truthed via Ghidra on 2026-07-06 and might be relevant if some rarer ASW variant ever turns out to need it — not confirmed to exist in the corpus. Do not treat this as blocking anything; the real collision pipeline doesn't touch it.

### 27 Dispatch Tags (FUN_8c0bdd40, unused — see above)

Extracted from the Dreamcast binary string pool at 0x8C13DBEC (108 bytes of pointers + strings):

|Idx|Tag|Case |Description|
|---|-----|------|-----------|
| 0 |NAME | 0x00 | Object name string |
| 1 |OBLI | 0x01 | Oblique/transform data |
| 2 |ALPA | 0x02 | Alpha/transparency (1 byte) |
| 3 |SHAD | 0x03 | Shadow data (u16 + conditional u16) |
| 4 |2DOB | 0x04 | 2D object |
| 5 |3DND | 0x05 | 3D node flag clear |
| 6 |2DND | 0x06 | 2D node flag set |
| 7 |2DPS | 0x07 | 2D polygon strip (12 bytes) |
| 8 |LINK | 0x08 | Surface/bone index list (u16 count + u32[]) |
| 9 |UVVE | 0x09 | UV vertex data (8-byte entries) |
|10 |UVAN | 0x0A | UV animation |
|11 |ARGB | 0x0B | Alpha RGB color (u16 count + u32[]) |
|12 |NVER | 0x0C | Normal vectors (u16 count + float[][3]) |
|13 |NLNK | 0x0D | Normal link (u16 count + u32[]) |
|14 |NOLK | 0x0E | Normal lookup (u16 count + u32[]) |
|15 |POIN | 0x0F | Vertex positions (u16 count + float[][3]) |
|16 |BPNT | 0x10 | Bone point positions |
|17 |BWGT | 0x11 | Bone weights (16-byte bone-weight entries) |
|18 |BLNK | 0x12 | Bone link (u16 count + u32[]) |
|19 |SURF | 0x13 | Surface descriptors (16-byte entries) |
|20 |SURS | 0x14 | Surface sub-data |
|21 |MIXS | 0x15 | Mix surface |
|22 |C2NI | 0x16 | C2 normal index (unsupported) |
|23 |N2CI | 0x17 | Normal→C2 index (unsupported) |
|24 |OBJE | 0x18 | Object entry marker (terminator) |
|25 |COLA | 0x19 | Collision data (0xf8-byte struct) |
|26 |VALP | 0x1A | Value palette (no-op) |

The dispatch is implemented in `asw_loader.c` via `bspg_parse_subobj_stream()` and the `bspg_sub_tags[27]` array.

**Full ground truth for `FUN_8c0bdd40` now obtained** (previously only the tag table above was known; the dispatch function itself wasn't in the Ghidra export — Ghidra's auto-analysis never discovers function-pointer-table targets on its own, same issue as the ASB `CALL_API` table; fixed the same way, see `scripts/ForceAsbApiFunctions.java`, and now covers `FUN_8c0bdd40` too since it decompiled once regular auto-analysis found the many other `FUN_8c0bXXXX` neighbors that DO get called directly elsewhere). Confirmed exactly, byte-for-byte, from the decompiled switch:

- **C2NI (case 0x16) / N2CI (case 0x17)** are not just "unsupported" — they hard-error via `FUN_8c04ca44("ARGB copy lists no longer supported"/"Normal copy lists no longer supported")`. These are dead/deprecated tags the original game itself refuses to load; they cannot appear in valid retail data, so there is nothing to implement for them (the existing "unsupported" skip is correct and final, not a placeholder).
- **VALP (case 0x1A)** is a confirmed true no-op: `break;` with zero payload consumption, exactly as already assumed.
- **SHAD (case 3)**: confirmed exactly as documented — `u16`, then a second `u16` only if the first was non-zero.
- **COLA (case 0x19)** — the collision-data struct, previously only known as "0xf8 bytes" — now has a confirmed field layout: allocates 0xf8 (248) bytes, zeroed, with a flag at `+0xd4` set to 1. Reads, in order: `u16` at `+4`, `u16` at `+0` (the record **count**, call it `n`), `u16` at `+0xdc`, `u16` at `+0xc8`, `u16` at `+0xcc`, `u16` at `+0xd0`, `u16` at `+0xec`, and a `u16` into a temporary (used afterward, see below). Then, `n` times, reads one `u16` into each of three **parallel arrays** at `+8`, `+0x48`, `+0x88` (each spaced exactly `0x40` bytes apart → up to 16 `u16` entries per array, stored at a 4-byte stride — the high 2 bytes of each slot are left zeroed from the initial memset, not packed data). After the loop, allocates and reads a variable-size trailing block into `+0xf4`, sized `(n+1) * field_at(+4) * 4` bytes (a flat `u32` array — likely per-plane or per-polygon float/index data, `field_at(+4)` being a per-entry stride count). Finally calls `FUN_8c114a14(struct_ptr)` — which sums `arr2[i] + arr3[i]` for `i` in `[0,n)` into a running total at `+0xe4` and copies a running frame-counter (`DAT_8c14a218`) into `+0xe0` — and, if the earlier temporary `u16` was non-zero, `FUN_8c114954(struct_ptr, temp_u16 - 9)`. The exact semantic meaning of the three parallel arrays and the trailing block (plane equations? BSP node children? polygon-fan index runs?) is not yet decoded — but the byte-level shape is now fully known, which is enough to write a correct (if not yet semantically-labeled) parser.

**Traced `FUN_8c114954` too — it's LOD/complexity bookkeeping, not geometry.** Both it and `FUN_8c114a14` only ever touch `+0xe0`/`+0xe4`/`+0xd8`/`+0xf0` — small integer counters, no floats, no vertex/index data. `FUN_8c114a14` sums `arr2[i]+arr3[i]` (the `+0x48`/`+0x88` parallel arrays) over all `n` entries into `+0xe4`, and stamps `+0xe0` with a running frame counter (`DAT_8c14a218`). `FUN_8c114954` recomputes `+0xe0` as `DAT_8c14a218 − sum(arr2[i]+arr3[i])` over only the *first* `param_2` entries (`param_2` = the COLA header's trailing `u16` minus 9 — an odd, specific constant, unexplained), then derives `+0xd8 = (+0xe0) + (+0xe4)`, conditionally adding `+0xe4` again if header flag `+0xcc` is set, and zeroing `+0xd8` outright if header flag `+0xc8` (`200`) equals `1`. This reads like a **per-frame collision-detail/activity budget** (how many of the `n` sub-elements are "in scope" this frame) rather than plane equations or a BSP node structure — so the actual collision *geometry* likely lives in the trailing `+0xf4` block (still unlabeled) or possibly outside COLA entirely (in the separately-documented GBSP records — see `session-ses_*` notes / `tools/inspect_asw.py`'s GBSP stats). Implementing a byte-correct COLA parser (count + 3 arrays + trailing block, all now known) is still worthwhile for keeping the tag stream aligned and for later study, but don't expect it alone to yield renderable collision geometry.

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
- **Vertex stride**: always 3 floats (xyz, 12 bytes), unconditionally — see "Vertex format (POIN)" above for the ground-truth confirmation (`FUN_8c0b8a06`) that there is no separate "complex mode" with a different `comp_count`; the vertex count is a single plain `u16`, not a `vc_byte`/`cc_byte` pair. See `docs/formats.md#aob--3d2d-object-model` (may still describe the disproven mode-header theory — check against this section first).
- **JACK.AOB is accessories only** (22KB, goggles+gun+watch). Full body mesh is in JACKHALFACTION.AOB (212KB) with 32 nodes, `HalfAction_Body` (skinned, 20 LINK entries, 1228 vertices, 244 weighted), `All_Head`, `All_Shades`, `Action_Belt`, weapons, etc.
- **J key loads JACKHALFACTION.AOB** from HERO.AHF (line 597), not JACK.AOB. Uses `aob_render_skinned` with BWGT per-vertex weights.
- **Post-render hook** (`kmySetPostRenderHook` in kamui2) runs after `render_contexts()` but before swap. Used for bone overlay (B key) and AOB wireframe thumbnails in Combined mode (R key). Both use immediate GL — safe because contexts are already flushed.
- **Animation parser** (`src/aoa_loader.c`): `MANI`, `ANIM`, `LOOP` tags belong to `.AOA`/`.AIA` format, not AOB. `aoa_parse_iani()` handles IANI container (`.AIA` files); `aoa_parse()` handles AOA_ container (`.AOA` files with multiple ANIM clips). DATA sections contain tagged records: `ANGL` (bone rotation + translation as quaternion), `POS2` (position), `HGT_` (height). Added to `SRC_OBJS` in Makefile.
- **Animation wire-up** (`object.c`): `obj_play_anim()` loads AOA/AIA via `aoa_parse`/`aoa_parse_iani` and caches in `GameObject.anim`. `obj_update_anim()` advances time, interpolates keyframes with SLERP, and writes to `AOBNode.local_matrix`. `objman_update_all()` calls it per-frame for non-static objects, then recomputes world matrices via parent chain. Auto-load: `objman_create_from_aob()` tries matching `.AOA`/`.AIA` (same basename as `.AOB`).
- **Browser animation** (`game_main.c`): single-AOB viewer mode auto-loads matching AOA for the current entry and advances per-frame. `M` toggles play/pause (level scene), `N` cycles clips.
- **BSPG format** (`src/asw_loader.c`): BSPG header is two u16s (`sub_obj_count`, `type_count`) followed by `type_count * u16` type indices and per-object data. The 27-entry sub-type dispatch table from `FUN_8c0bdd40` is needed for full parsing. The BSPG → BSPT → GBSP hierarchy forms the collision geometry. `bspg_parse()` reads the header; the payload is still skipped until the dispatch table is extracted from the Dreamcast binary.

## Controls (runtime)

| Key | Action |
|---|---|
| SPACE | Cycle AHF archives |
| TAB / LEFT / RIGHT | Texture pages (browser) |
| R | Toggle PVR grid / AOB viewer / combined |
| L | Switch browser ↔ level scene |
| A | Load first .ASW from current archive |
| J | Load JACKHALFACTION.AOB (browser: inspect bone hierarchy; level: place at scene center) |
| B | Toggle bone hierarchy overlay (AOB viewer) |
| S / UP / DOWN | Play / cycle .ADP sounds |
| M | Toggle animation play/pause (level scene) |
| N | Cycle animation clip on first animated object (level scene) |
| Mouse drag / Scroll | Orbit / dolly zoom |
