## AHF — Asset Archive

| Offset | Size | Field | Description |
|---|---|---|---|---|
| +0 | `char[4]` | Magic | `"AHFF"` |
| +4 | `uint32 LE` | Version | Archive version (2) |
| +8 | `uint32 LE` | Entry count | Number of entries |
| +12 | `uint32 LE` | Names size | Total byte size of name table |
| +16 | (variable) | Name table | Entry records concatenated (see below) |
| after name table | `count × uint32 LE` | Offset table | Relative offsets into name table per entry |

Each entry record in the name table:

| Offset | Size | Description |
|---|---|---|
| +0 | `uint32 LE` | Data offset (absolute file offset where entry data begins) |
| +4 | `uint32 LE` | Stored size (byte count of entry data) |
| +8 | `uint32 LE` | Padding / unused (always 0 on disk; overwritten at runtime with path pointer) |
| +12 | (variable) | Path string, null-terminated, padded to 4‑byte boundary |

Data is stored uncompressed (stored\_size is the actual data size). Path format: `HEADHUNTER\<category>\<name>`, e.g. `HEADHUNTER\MODEL\WNDMENU_GLOW01.AOB`.

### Decoding
```
ahf_entry_t entries[count];
off = 16;  // name table starts after 16-byte header
for i in 0..count:
    data_offset  = read_u32(archive, off + 0)
    stored_size  = read_u32(archive, off + 4)
    // +8 is padding, always 0
    path         = read_cstring(archive, off + 12)
    entry_len    = ((path_end + 1 - off + 3) & ~3)
    entries[i]   = { path, data_offset, stored_size, &archive[data_offset] }
    off         += entry_len
```

The game also reads an offset table at `+16 + names_size` containing `entry_count` × `uint32 LE` relative offsets into the name table. Entries can be accessed as `name_table_base + offset_table[i]`.

Reference: `sdk/impl/ahf_archive.c`, `tools/unpack_ahf.py`

---

## DOWM — Container Resource Index

Many `.AOB` files (and possibly other extensions) begin with a `DOWM` header — a generic container/index resource format. The name likely derives from **D**reamcast **O**bject **W**rapper / **M**odel or similar.

| Offset | Size | Description |
|---|---|---|
| +0 | `char[4]` | Magic: `"DOWM"` |
| +4 | `uint32 LE` | Number of entries |
| +8 | (per entry) | Variable‑length entry records |

Each entry record:

| Offset | Size | Description |
|---|---|---|
| +0 | `uint32 LE` | Data offset (relative to end of DOWM header? absolute?) |
| +4 | `uint32 LE` | Data size |
| +8 | (variable) | Null‑terminated path/name string |

After the entry table, referenced data blobs follow sequentially. The first entry typically references a model name/ID; subsequent entries may contain geometry, texture references, or other resources.

---

## DOWMAP01 — Skeletal Animation Pack

A variant of the DOWM family used for character/skeletal `.AOB` files. Identified by a 16-byte extended magic string. Confirmed in `JACK.AOB`.

### Header

| Offset | Size | Description |
|---|---|---|
| +0 | `char[16]` | Magic: `"DOWMAP01.PVR\0\0\0\0"` — Animation Pack v01, PVR texture refs |
| +16 | `363 × uint32 LE` | Offset table (1452 bytes) — absolute file offsets into the bone-transform stream |
| +0x5BC | (variable) | AOB tag stream (starts with `VERS`) |

The `AP01` suffix indicates **Animation Pack version 01**; `.PVR` signals that texture references inside use PowerVR (PVR) format names.

### Offset Table

363 `uint32 LE` entries at `0x0010–0x05BB`. Each non-zero entry is an absolute file offset pointing into a `3DTM` bone-transform block inside the tag stream. Two entries are zero (padding/unused). The table provides direct random access to individual bone transforms, likely used by the animation system at runtime.

| Entry type | Count | Description |
|---|---|---|
| Zero (padding) | 2 | Unused slots |
| Small (`< 0x600`) | 28 | Relative offsets within the offset table itself (cross-references) |
| Large (`≥ 0x600`) | 333 | Absolute file offsets into the tag-stream data |

### Tag Stream (`0x05BC` onward)

Standard AOB tag stream (see AOB section below). Notable contents for `JACK.AOB`:

- `RADI` = 101.62 — bounding sphere radius
- `PSLI` — 15 point-strip-list entries
- 23 `CHLD` + 24 `3DTM` entries → 23-bone skeleton with transform matrices
- 2 named mesh objects: `Goggles` (texture: `nightvision`), `Wp_Spas_Second` (SPAS-12 shotgun)
- 344 UV coordinates, 688 strip indices

### Loader Notes

The AOB loader **must** skip the full 16-byte magic plus the 1452-byte offset table (`0x0010–0x05BB`) before scanning for FourCC tags. The tag stream begins at `0x05BC` with `VERS`.

---

## AOB — 3D/2D Object Model

`.AOB` files use one of three header variants before the tag stream:

| Variant | Magic | Header size | Tag stream starts at | Examples |
|---|---|---|---|---|
| No header | — | 0 | `+0` | `WNDMENU_GLOW01.AOB`, `JACKHALFACTION.AOB` |
| Standard DOWM | `"DOWM"` | variable | after entry table | `BACK_RING.AOB`, `ANGELAATBAR.AOB` |
| Animation Pack | `"DOWMAP01.PVR\0\0\0\0"` | 0x5BC | `+0x5BC` | `JACK.AOB` |

**The loader must handle all three variants.** The safest strategy is: after skipping any header bytes, scan forward for the first known FourCC tag (`VERS`, `RADI`, `NAME`, `SURF`, etc.).

> **Correction:** Earlier documentation stated that `JACK.AOB` starts directly with model tags (no DOWM header). This is incorrect. `JACK.AOB` uses the `DOWMAP01.PVR` Animation Pack header; the AOB tag stream begins at file offset `0x05BC`.

Binary tag‑stream format. Each tag is a 4‑byte FourCC, followed by tag‑specific payload. Tags appear sequentially; unknown tags are fast‑forwarded past by scanning for the next known tag.

### Header tags (global, once per file)

| Tag | Payload | Description |
|---|---|---|
| `VERS` | `uint32 LE` | Version |
| `NAME` | `uint16 LE` len + UTF‑8 string | Model name |
| `RADI` | `float32 LE` | Bounding sphere radius |
| `2DOB` | `uint32 LE` | 2D object flag |
| `ALPA` | `uint8` | Alpha mode |
| `TREE` | `uint32 LE` + `uint32 LE` | Scene‑tree transform |
| `3DTM` | 48 bytes | 3D transform matrix (3×4 float32, row-major) |
| `PSLI` / `COLI` / `LGLI` | `uint16 LE` count + `count` × `uint32 LE` | Point/color/light lists |
| `LINK` | `uint16 LE` count + `count` × `uint32 LE` | Child links |
| `DYN_A` / `OBJ_` / `OBJS` / `CHLD` / `3DND` / `2DND` / `4OBJ` / `EOA_` / `AOA_` / `ADDI` / `FILT` / `BILI` / `USRC` | (no payload) | Section markers/boundaries |

### Surface mesh tags (may repeat per surface)

| Tag | Payload | Description |
|---|---|---|
| `SURF` | `uint16 LE` count + `count` × 12‑byte descriptor | Begins a surface group |
| `SURS` / `SURE` | (none) | Surface section markers |
| `TEXT` | `uint16 LE` len + UTF‑8 name | Texture name (without extension) |
| `TEXA` | `uint16 LE` len + name + (names follow) | Texture atlas — fallback names for surfaces without `TEXT` |
| `SLEN` | 3 × `uint16 LE` | Strip length info |
| `SIND` | `uint16 LE` count + `count` × `uint16 LE` | Triangle‑strip indices |
| `UVVE` | `uint16 LE` count + `count` × (`float32 LE` u, `float32 LE` v) | UV coordinates |
| `ARGB` | `uint16 LE` count + `count` × `uint32 LE` | Per‑vertex color |
| `POIN` | mode + vertex data | Vertex positions |

**POIN vertex data mode:**

| Mode | Header | Vertex format |
|---|---|---|
| 0 | (none) | Raw `float xyz` (12 bytes/vert) – used inside `IND\x04` |
| 1–3 | format-flag bytes + `uint16` vert\_count + `uint16` comp\_count | XYZ floats, `comp_count` components |
| 4 | byte skip + mode=3 read | Same as mode 3 |

### IND\x04 — Embedded sub‑tag container

`IND\x04` is **not** an index array. It contains surface sub‑tags (`FILT`, `BILI`, `TEXT`, `SURE`, `SLEN`, `SIND`, `UVVE`, `ARGB`, `POIN`, `EEOF`) inline. Two formats:

1. **Idiom `02 00`** (e.g. `WNDMENU_GLOW01`, `HUD_AMMO`): sub‑tags follow immediately in standard order: `FILT` → `BILI` → `TEXT` → `SIND` → `UVVE` → `ARGB` → `POIN` → `EEOF`.

2. **Idiom `00 03`** (e.g. `INDICATORITEM`): starts with a texture atlas (`TEXA` tag), then falls through to shared `UVVE` → `ARGB` → `POIN` → `EEOF` at the end of the data block. Surfaces without an inline `TEXT` tag get their texture name from the TEXA table (sequential index by surface creation order).

### TEXA — Texture Atlas Name Table

Appears inside `IND\x04` containers. Provides texture names for surfaces that lack an inline `TEXT` tag. Each name is a null-terminated string prefixed by a `uint16 LE` length (including the null byte).

Layout:
```
TEXA          (4‑byte tag)
  uint16 LE   name_length (including null terminator) — e.g. 0x0009 for "InvItems\0"
  char[]      name (name_length bytes, null‑terminated)
  ...         additional entries, each: uint16 LE len + char[len] name
  unknown     4‑byte padding after first entry in some files (e.g. 43 00 10 00)
```

The count field after the tag (`09 00` = 9 in INDICATORITEM) equals the first name's length — its meaning is ambiguous.

The loader stores all entries in `model->texa_names[]` and assigns them sequentially to surfaces still missing a texture name after all `TEXT` tags have been processed.

Reference: `src/aob_loader.c` (`parse_surf_subtags` TEXA handler, post-IND\x04 assignment loop)

Reference: `src/aob_loader.c`, `src/aob_loader.h`

## ACT — Collision/Spatial BSP-Tree Resource (newly discovered, 2026-07-06)

A **previously undocumented, standalone file format** — not an AHF-embedded tag, a whole separate resource file with its own `.ACT` extension. Found via Ghidra (`FUN_8c043124` load, `FUN_8c0433bc`/`FUN_8c043330` field readers, `FUN_8c04366c` — a genuinely **recursive** tree-walk, confirming this is a real binary space-partitioning tree, not just a flat list). 340 `.ACT` files exist across the extracted assets, at least a handful per level (`assets/<LEVEL>/{COLLISIONS,MAPS,TRIGGERS,CAM,DEC}/...`), so this is a core, universally-used per-level resource, not a rarity.

Confirmed byte layout — the loader (`FUN_8c0433bc`, recursive, one call per node in DFS order matching the file's own layout) makes the on-disk shape unambiguous, cross-checked against a real file (`assets/LICENCE_AA03/COLLISIONS/LEILA/VRRANGE02_COL.ACT`):

```
COLL          (4-byte container tag)
VERS          (4-byte tag)
  char[4]     "0002" (version string, checked exactly by the loader — load aborts on mismatch)
uint32 LE     node_count      (max 0xFFFE, else "Too many nodes in CollisionTree" hard error)

Nodes are read recursively, depth-first, one at a time (`FUN_8c0433bc`) — the file's node order
*is* the DFS order, so a node's stored child indices are plain, already-correct indices into the
resulting flat 32-byte-stride node array (no relinking needed, unlike GBSP's implicit-order tree):

  uint8       is_internal    1 = internal node, anything else = leaf
  --- internal node (is_internal == 1) ---
  int16 LE    left_child     index into the node array, -1 = no child
  int16 LE    right_child    index into the node array, -1 = no child
  float32 LE[4]  split_plane (Nx, Ny, Nz, D) — read as 4 raw uint32 LE, almost certainly a plane
                              equation used to pick a traversal side (exact query logic not traced)
  --- leaf node (is_internal != 1) ---
  uint8       flag_a         if non-zero, sets node flag bit 1 (`|2`) — meaning unknown
  uint8       flag_b         if non-zero, sets node flag bit 0 (`|1`) — meaning unknown
  uint16 LE   material_id?   unlabeled — offset +0x18 in the runtime record
  uint8       flag_c         combined with a caller-supplied "force" parameter (always 0 from the
                              one traced call site, `FUN_8c024e30`/API[218]) to set flag bit 3 (`|8`)
  uint8       item_count     leaf polygon count; 0 = no items, array below omitted
  item_count × polygon:
    uint8         vert_count    ≥ 3 required (polygons with fewer are silently skipped downstream)
    vert_count × uint16 LE      indices into the point pool below

  Runtime-only node flags byte (+0x1b, not on disk): bit 2 (`|4`) unconditionally set for every
  leaf (the actual is-leaf test used everywhere else, e.g. `FUN_8c04366c`'s traversal) — the
  is_internal on-disk byte is consumed once at load and not kept verbatim.

uint32 LE     point_count     (max 0x10000, else "Too many points in CollisionTree" hard error)
point_count × 12 bytes         (3 × float32 LE — a shared XYZ vertex/point pool, indexed by the
                                per-polygon vert_count/index lists above)
```

Post-load, each polygon additionally gets a **computed** (not stored) normal + plane distance written into its runtime record (`FUN_8c04370c`): scans vertex triples for the first non-degenerate cross product (`FUN_8c0a7968` = cross product, `FUN_8c011508` = normalize) to get the normal, then derives `D` from the normal and the polygon's first vertex.

Traversal (`FUN_8c04366c`, recursive): starting at node 0, if the node's leaf flag is clear, recurse into `left`/`right` child indices when not `-1`; if set, iterate the leaf's polygon records. Node array base + `child_index * 0x20` gives the child node's address — a flat array, not pointer-linked.

**The overall picture is now complete end-to-end**: load (`FUN_8c043124`/`FUN_8c0433bc`) → static-mesh collision BSP (shared point pool, polygons of `n` points each, grouped into leaves, split-plane internal nodes) → real spatial query (`FUN_8c045f7c`, segment/ray-vs-tree, recursive, pruned by child presence — see below). Remaining open detail: the exact plane-side pruning arithmetic and per-polygon ray-intersection math inside `FUN_8c045f7c` weren't transcribed (991 lines of FPU-heavy code), and the two unlabeled leaf flag bits / material-id field are still unlabeled — cosmetic gaps, not structural ones.

**Dead end, noted to save future re-tracing**: `FUN_8c0470da` (reached from the sound-emitter dispatcher, `FUN_8c0d2a70`, with the `.ACT` tree handle `DAT_8c148cb8` as its first argument) is *not* a tree query — it's a generic shape-vs-shape collision test (dispatches on a shape-type nibble to sphere/capsule/box test functions like `FUN_8c045f7c`/`FUN_8c046664`/`FUN_8c116800`/`FUN_8c116980`). The tree handle is only consulted as an optional extra distance-refinement reference at the very end (`if (*(int*)(handle) != 0) { switch on the shape test's result, refine via FUN_8c01155a distance checks }`), not traversed.

**Found it: `FUN_8c045f7c` is the real segment/ray-vs-tree query function.** Traced from two small line-of-sight-shaped callers (`FUN_8c01e384`/`FUN_8c01e3fc`, each building a `{point, point}` pair plus a `0x200`-tagged options struct and calling `FUN_8c046e96`/`FUN_8c0476e0`, which both bottom out in `FUN_8c045f7c(tree_handle, point_a, point_b, node_ptr)`). Confirmed genuinely recursive (calls itself), and its branching matches this doc's node layout exactly: checks the leaf-flag bit (`node[+0x1b] & 4`) to pick internal-vs-leaf handling, and for internal nodes checks `left_child`/`right_child` (`node[+0x14]`/`node[+0x16]`) against `-1` before recursing (`FUN_8c045f7c(handle, point_a, point_b, node_array_base + child_idx*0x20)` for whichever side isn't `-1`). A second flag bit (`node[+0x1b] & 2`) is also consulted for a leaf-specific branch. At 991 lines of heavily FPU-obfuscated arithmetic, the exact plane-side pruning test and per-polygon ray intersection math weren't transcribed line-by-line, but the traversal *shape* (segment test, prune by child presence, leaf-level per-polygon test) is now confirmed — enough to implement a reasonable "does this segment/ray hit anything in the tree" query without needing every arithmetic detail, by falling back to testing both children whenever the exact plane-side logic isn't replicated (correct but not optimally pruned).

Confirmed used by the sound-emitter system for occlusion/line-of-sight queries (see `AGENTS.md`'s BWGT/BSPG... section — `FUN_8c0d2a70` calls `FUN_8c0470da(DAT_8c148cb8, ...)` where `DAT_8c148cb8` is exactly the handle `FUN_8c043124` returns) — likely also the intended backing data for general character-vs-world collision response, i.e. a strong candidate for closing `todo.md` Phase 5's "BSPG tree traversal" gap, **separate from and in addition to** the already-implemented ASW-inline `BSPG`/`BSPT`/`GBSP` mesh (see the BSPG/BSPT/GBSP section above) — the two are not the same system.

**PC-side loader implemented** (`src/act_loader.h`/`.c`, `act_load`/`act_free`/`act_load_file`): parses the layout above into a malloc'd `ActTree` (flat node array, growable polygon list with computed normal/plane-D, point pool). Validated against all 335 real `.ACT` files in `assets/` — every one loads successfully with every internal node's `left_child`/`right_child` and every leaf's `poly_start`+`poly_count` in range (a standalone test harness, not part of the Makefile/binaries, ran `act_load` over the full corpus; not kept in the repo per this project's "no test framework" convention). Also implemented `act_classify_point` — the simple BSP point-classification query (`FUN_8c045818`'s exact logic: evaluate the split plane, recurse into whichever child the point is on the positive/negative side of, missing child or leaf both terminate).

**Real ray/segment-vs-tree query implemented** (`act_query_segment`, not a byte-exact port of `FUN_8c045f7c` — see that function's own note above on why line-by-line transcription wasn't attempted). Instead implements a standard, correct recursive segment-vs-BSP-tree query using the confirmed traversal *shape*: classify both segment endpoints against each internal node's split plane (mirroring `act_classify_point`'s `side>0 → left_child` convention); if both endpoints agree, prune to that child only; if they straddle the plane, visit both children (correct, not optimally pruned, matching the plan above). At each leaf, every polygon is treated as a triangle fan around `indices[0]` (an assumption — the on-disk format doesn't specify fan vs. strip, and industry convention for arbitrary-length collision *polygons*, as opposed to render *strips*, favors fan) and tested via standard Möller–Trumbore ray-triangle intersection; the nearest hit along the segment (by parametric `t`) wins. Returns an `ActHit` (world-space point, the polygon's precomputed normal, `t`, and polygon index).

**Also found and implemented the main world-collision resource loader**: grepped every decompiled function referencing `DAT_8c148cb8` (the "physical collision mesh" handle already known from the sound-occlusion note above) for a *writer* and found `FUN_8c024e30` — a third sibling of `FUN_8c02503c`/API[226] and `FUN_8c0266ac`/API[295] (same pop-2-strings-and-load-via-`FUN_8c043124` shape), now `API[218]` `load_collision_resource(arg1, arg2)`, storing into a new `g_collision_tree` global via the same `act_resolve_and_load()` resolver the other two use. **Confirmed working end-to-end in a live run**: `S22_GS`'s level-init script calls `API[218]` with a concatenated arg string ending in a trailing separator (`"GasStation\"`-shaped); the resolver initially failed on this because taking the text after the *last* path separator landed on an empty string when the whole path ends in one — fixed by stripping trailing separators before extracting the search basename. After the fix, a real `.ACT` tree loads. A self-test wired into `API[218]` (casts a segment through one of the freshly-loaded tree's own polygons, ±1000 units along that polygon's normal from one of its own vertices) confirmed a real hit — validating the BSP traversal and Möller–Trumbore math against real game geometry, not synthetic test data.

**String-resolution gap closed** (see `todo.md`'s "Follow-up 6"): the short, fragment-looking strings popped by `API[218]`/`[226]`/`[295]` ("Station", "tation\", etc.) turned out not to be a truncation bug at all — a raw memory dump confirmed they're genuine, separately-compiled, correctly `NUL`-terminated short resource identifiers baked into each script (e.g. two API calls in the same `S22_GS.ASB` script share the exact same pointer for an empty-string argument — the script's single interned `""` constant — while their other, non-empty argument each point to distinct, real string constants). Since the real ambiguity is the still-unrecovered DC-side path prefix/suffix literals (not this port's string reading), `act_resolve_and_load()` now takes a `preferred_subfolder` hint (`"COLLISIONS"` for `API[218]`, `"TRIGGERS"` for `API[226]`/`[295]`, matching each API's ground-truthed `.ACT` category) and searches that subfolder first before falling back to the whole level tree. Confirmed as a genuine accuracy improvement, not just a different arbitrary match: `API[218]` on `S22_GS` now resolves a much larger COLLISIONS-specific tree (2034 nodes, up from 295), and Jack's ground-snap (see below) needs no correction at all against it — his AOB spawn height already agrees with the real floor to within 1 unit, versus a ~395-unit mismatch against the previous, wrong-subfolder tree.

**Now wired into gameplay (API[226] `load_act_resource`)**: ground-truthed `FUN_8c02503c` (pops 2 script strings, concatenates them, loads the named `.ACT` into `DAT_8c148cbc` — the "ambience zone" grid `FUN_8c04ec14` consults every frame) and traced its path-building helper (`FUN_8c043124`/`FUN_8c124784`) far enough to confirm the two popped strings are concatenated in call order between an unidentified fixed prefix/suffix. Since the exact DC path literals aren't recovered, `src/asb_api.c`'s `act_resolve_and_load()` instead resolves against the extracted `assets/<level>/` tree by basename (current level = current AHF's base name, stripped of the `AHFDATA_`/`.AHF` wrapping) — an exact case-insensitive match first, falling back to a substring match (confirmed necessary in practice: a real in-game call with concatenated args `"Station"` only matched by substring, against `assets/S22_GS/{TRIGGERS,MAPS}/GASSTATION/*GASSTATION*.ACT`). Confirmed working end-to-end in a live run (`./headhunter`, S22_GS/gas-station level) — API[226] now actually loads a real `.ACT` tree instead of no-op'ing. `asb_ambience_zone_classify(pos)` (declared in `asb_vm.h`) exposes `act_classify_point` against the loaded tree for future callers. **Still not wired**: nothing calls `asb_ambience_zone_classify` yet — the per-frame driver (`FUN_8c04ec14`: classify player position each frame, fire script events `9`/`10`/`0x17` on zone change) isn't ported, since the exact event/arg semantics for that specific call site aren't confirmed. The room-trigger grid array (`DAT_8c148cc0[]`, a *separate* set of `.ACT` handles populated via `register_room_trigger_point`/API[565], not API[226]) also remains unimplemented — see `todo.md`'s room/zone-system rows.

Reference: `FUN_8c043124`/`FUN_8c0433bc`/`FUN_8c043330`/`FUN_8c04366c` (Ghidra, `1ST_READ.BIN`); PC-port loader: `src/act_loader.h`/`.c`.

## APT — ActionPoint Resource (newly discovered, 2026-07-09)

A standalone, previously undocumented file format (own `.apt` extension, not an AHF-embedded tag), found under `assets/<LEVEL>/ACTIONPOINTS/*.apt` (confirmed via the AHF-internal path `HEADHUNTER\ACTIONPOINTS\<name>.APT`, e.g. `GASSTATION.APT` inside `S22_GS.AHF`). 14 real files exist across the currently-extracted asset corpus. Ground-truthed by reading `FUN_8c018920` (API[468]'s real body) in full and validated **byte-exact** (zero leftover bytes after parsing) against all 14 real samples via a standalone Python decoder before writing the C loader — see `todo.md`'s "Follow-up 9" for the discovery trail (found while implementing the wider ActionPoint API cluster, API[461]-[466]/[468]).

```
uint32 LE   magic            = 0x29a (666) — version check; DC hard-errors
                                "Wrong version of action point file" otherwise
uint32 LE   reserved_count    — always 1 in every real sample; the pool is
                                allocated with reserved_count+entry_count+1
                                slots and the live count is set to
                                reserved_count *before* appending entries,
                                so index 0 is left a zeroed, never-explicitly-
                                registered placeholder (a reserved-index-0
                                convention)
uint32 LE   entry_count
entry_count × 28-byte record:
  int32 LE[6]   raw            NOT reinterpreted as float bits — the DC casts
                                each with a plain int→float conversion
                                ((float)value) before storing. Real values
                                (tens of thousands) match the scale of other
                                in-level world coordinates, confirming these
                                are two 3-float groups (position + a second
                                vec3 — exact semantic split unconfirmed, see
                                below)
  int32 LE      type_id
uint32 LE   reserved_count2   — always equals reserved_count in every sample
uint32 LE   zone_count         — independent of entry_count (not the same value)
zone_count × variable-length record:
  uint32 LE     index_count
  index_count × int32 LE   entry indices (1-based, matching the reserved-
                            index-0 convention above) belonging to this zone
```

The zone-list section is the DC's `DAT_8c147b58`/`DAT_8c147b5c` table: per-frame, `FUN_8c018c60` indexes it with a zone id and bulk-marks every listed ActionPoint "active" (via the same `FUN_8c018564` primitive the direct script API — `API[463]`/`mark_actionpoint_valid` — also calls). That zone id, however, comes from `_DAT_8c2e1e34`, which `FUN_8c04ec14` sets from the **room-trigger** grid's classification (the `API[295]`/`asb_trigger_grid_classify` system), *not* from this format's own sibling `.ACT` zone tree (`API[464]`/`asb_actionpoint_zone_classify`) — an unexpected cross-wire between two otherwise-separate zone systems, not confirmed precisely enough to wire up on this port yet.

One field genuinely isn't ground-truthed: `FUN_8c018480`'s copy of the 6 registration floats into the live pool record's first 24 bytes happens via two `FUN_8c123e20()` calls the decompiler couldn't resolve arguments for (an FPU-register-passing artifact seen elsewhere in this codebase too) — so the `pos[3]`/`dir[3]` field split in the loader below is a best-effort label, not confirmed byte-for-byte. This doesn't affect correctness: nothing on this port reads these fields back yet (no waypoint/cover-point/AI-navigation consumer exists), so only the pop count/order and the file's own byte layout (both confirmed) are load-bearing.

**PC-side loader implemented** (`src/apt_loader.h`/`.c`, `apt_load`/`apt_free`/`apt_load_file`): parses the layout above into a malloc'd `AptFile` (entries array + variable-length zone-list array). Validated two ways: (1) a standalone Python decoder consumed all 14 real `.apt` files with exactly zero leftover bytes each; (2) the C loader, built and run standalone against the real `GASSTATION.APT`, produced byte-identical output to the Python reference (`entry_count=48 zone_count=31`, `entry[0].pos=(23473,624,14308)`, `zone[0]=[2,32,36,46]`, etc.).

**Wired into gameplay (`API[468]` `load_actionpoint_resource`)**: resolves the 2 popped script strings against `assets/<level>/ACTIONPOINTS/` by basename (same exact-then-substring convention as `act_resolve_and_load`), then copies every parsed entry into the same `AsbActionPoint` pool the direct script API (`API[461]`-`[463]`/`[465]`/`[466]`, see `todo.md`'s Follow-up 9) reads and writes, and stores the zone-list table as a hook for a future pass (see the cross-wire note above). Confirmed crash-free in a live run (`S22_GS`): this level's own script call doesn't resolve to a real file here (an unrecovered-path-literal miss, same known pattern as other `.ACT`-family resolvers), so the load gracefully no-ops and logs — exercising the failure path, not the success path, in that particular run; the success path was separately verified via the standalone loader test above against the real file this level *should* reference.

Reference: `FUN_8c018920` (loader, API[468]'s real function), `FUN_8c0183ec`/`FUN_8c018480`/`FUN_8c018564`/`FUN_8c018864`/`FUN_8c018888` (pool init/register/mark-valid/disable/set-field, API[461]-[466]) — Ghidra, `1ST_READ.BIN`. PC-port loader: `src/apt_loader.h`/`.c`; API wiring: `src/asb_api.c`.

## PPF — Enemy AI Behavior Profile (newly discovered, 2026-07-16)

A standalone, previously undocumented **plain-text** format (own `.ppf` extension, not an AHF-embedded tag), loaded from `HeadHunter\EnemyProfiles\<ProfileName>.ppf`. Real files already exist, pre-extracted, throughout `assets/*/ENEMYPROFILES/*.ppf` (e.g. `assets/S22_GS/ENEMYPROFILES/DEFAULTBIKER.PPF`) — no further extraction needed to study real data. Unlike every other format in this doc, it's mostly human-readable ASCII, not a binary layout — no fixed byte offsets to reverse, just a whitespace-delimited tag grammar.

Configures a per-enemy-type record (`0x8644` bytes, pool at `_DAT_8c235734`) consumed at runtime by the already-documented enemy-AI condition/priority behavior selector (`FUN_8c059bc8`, see `todo.md`'s "Enemy combat FSM" row) — this file *is* that selector's data source, closing what was previously an open "where does this table come from on disk" gap.

Grammar (parsed by `FUN_8c06c05c`'s tag-dispatch loop):
- `1 <Name>` — profile name.
- `<tag> <value>` flat pairs writing directly into the type record — confirmed `2`→turn-speed (`record+0x18`), `10`→`Reaction`-subgoal duration in frames (`record+0x34`, difficulty-scaled at load), plus `4`/`9`/others seen in real files but not individually mapped.
- `5 <flags[|flags2...]>,<priority>,<state_id>,<Name>` ... `6` — a behavior-script candidate block. `flags` are OR-able power-of-two bitmasks, confirmed identical to the bits `FUN_8c059bc8` compares against the live `enemy+0x110` word at runtime; `Name` reuses the exact state-name vocabulary already recovered from `set_enemy_ai_state`/`FUN_8c05ba96` (`Alerted`, `Stumble`, `Died`, `Danger`, etc.) — two independently-reverse-engineered systems cross-validating each other. **Body instruction tags fully confirmed**: `7`/`8`/`22` each parse up to 10 comma-separated integers (floats hard-error) then call the same appender `FUN_8c054f54(record, opcode, args...)` with opcode `0`/`1`/`2` respectively — exactly the 3 opcodes `FUN_8c098fc8` executes per-frame at runtime (state-set/subgoal-push/category-overwrite), and the appender writes into the exact already-documented runtime table shape (`record+0x44 + count*0x2c`, count at `+0x3c`).
- `19` — a zero-argument directive (`record+0x40 = record+0x3c`), not seen in sampled real files.
- `0` alone — end of file.

**Not implemented**: most flat numeric tags outside the now-fully-mapped `5`/`6`/`7`/`8`/`22` block machinery weren't tied to exact fields this pass. Full writeup: `AGENTS.md`'s "Enemy Profile Format (`.PPF`)" section.

Reference: `FUN_8c06bec8` (pool alloc), `FUN_8c06bf28` (per-profile record init, hardcodes several field defaults e.g. `record+0x34=100`), `FUN_8c06c05c` (path-build + load + tag dispatch), `FUN_8c06c508` (behavior-block header parser), `FUN_8c06c8aa`/`FUN_8c06cb40`/`FUN_8c06c9fc` (instruction-line parsers for tags `7`/`8`/`22`), `FUN_8c054f54` (instruction-record appender), `FUN_8c06c702`/`FUN_8c06c740`/`FUN_8c12435c` (whitespace-skip/tokenizer/number-parse helpers) — Ghidra, `1ST_READ.BIN`. No PC-port loader implemented yet.


Traversal (`FUN_8c04366c`, recursive): starting at node 0, if the node's leaf flag is clear, recurse into `left`/`right` child indices when not `-1`; if set, iterate the leaf's polygon records. Node array base + `child_index * 0x20` gives the child node's address — a flat array, not pointer-linked.

**The overall picture is now complete end-to-end**: load (`FUN_8c043124`/`FUN_8c0433bc`) → static-mesh collision BSP (shared point pool, polygons of `n` points each, grouped into leaves, split-plane internal nodes) → real spatial query (`FUN_8c045f7c`, segment/ray-vs-tree, recursive, pruned by child presence — see below). Remaining open detail: the exact plane-side pruning arithmetic and per-polygon ray-intersection math inside `FUN_8c045f7c` weren't transcribed (991 lines of FPU-heavy code), and the two unlabeled leaf flag bits / material-id field are still unlabeled — cosmetic gaps, not structural ones.

**Dead end, noted to save future re-tracing**: `FUN_8c0470da` (reached from the sound-emitter dispatcher, `FUN_8c0d2a70`, with the `.ACT` tree handle `DAT_8c148cb8` as its first argument) is *not* a tree query — it's a generic shape-vs-shape collision test (dispatches on a shape-type nibble to sphere/capsule/box test functions like `FUN_8c045f7c`/`FUN_8c046664`/`FUN_8c116800`/`FUN_8c116980`). The tree handle is only consulted as an optional extra distance-refinement reference at the very end (`if (*(int*)(handle) != 0) { switch on the shape test's result, refine via FUN_8c01155a distance checks }`), not traversed.

**Found it: `FUN_8c045f7c` is the real segment/ray-vs-tree query function.** Traced from two small line-of-sight-shaped callers (`FUN_8c01e384`/`FUN_8c01e3fc`, each building a `{point, point}` pair plus a `0x200`-tagged options struct and calling `FUN_8c046e96`/`FUN_8c0476e0`, which both bottom out in `FUN_8c045f7c(tree_handle, point_a, point_b, node_ptr)`). Confirmed genuinely recursive (calls itself), and its branching matches this doc's node layout exactly: checks the leaf-flag bit (`node[+0x1b] & 4`) to pick internal-vs-leaf handling, and for internal nodes checks `left_child`/`right_child` (`node[+0x14]`/`node[+0x16]`) against `-1` before recursing (`FUN_8c045f7c(handle, point_a, point_b, node_array_base + child_idx*0x20)` for whichever side isn't `-1`). A second flag bit (`node[+0x1b] & 2`) is also consulted for a leaf-specific branch. At 991 lines of heavily FPU-obfuscated arithmetic, the exact plane-side pruning test and per-polygon ray intersection math weren't transcribed line-by-line, but the traversal *shape* (segment test, prune by child presence, leaf-level per-polygon test) is now confirmed — enough to implement a reasonable "does this segment/ray hit anything in the tree" query without needing every arithmetic detail, by falling back to testing both children whenever the exact plane-side logic isn't replicated (correct but not optimally pruned).

Confirmed used by the sound-emitter system for occlusion/line-of-sight queries (see `AGENTS.md`'s BWGT/BSPG... section — `FUN_8c0d2a70` calls `FUN_8c0470da(DAT_8c148cb8, ...)` where `DAT_8c148cb8` is exactly the handle `FUN_8c043124` returns) — likely also the intended backing data for general character-vs-world collision response, i.e. a strong candidate for closing `todo.md` Phase 5's "BSPG tree traversal" gap, **separate from and in addition to** the already-implemented ASW-inline `BSPG`/`BSPT`/`GBSP` mesh (see the BSPG/BSPT/GBSP section above) — the two are not the same system.

**PC-side loader implemented** (`src/act_loader.h`/`.c`, `act_load`/`act_free`/`act_load_file`): parses the layout above into a malloc'd `ActTree` (flat node array, growable polygon list with computed normal/plane-D, point pool). Validated against all 335 real `.ACT` files in `assets/` — every one loads successfully with every internal node's `left_child`/`right_child` and every leaf's `poly_start`+`poly_count` in range (a standalone test harness, not part of the Makefile/binaries, ran `act_load` over the full corpus; not kept in the repo per this project's "no test framework" convention). Also implemented `act_classify_point` — the simple BSP point-classification query (`FUN_8c045818`'s exact logic: evaluate the split plane, recurse into whichever child the point is on the positive/negative side of, missing child or leaf both terminate).

**Real ray/segment-vs-tree query implemented** (`act_query_segment`, not a byte-exact port of `FUN_8c045f7c` — see that function's own note above on why line-by-line transcription wasn't attempted). Instead implements a standard, correct recursive segment-vs-BSP-tree query using the confirmed traversal *shape*: classify both segment endpoints against each internal node's split plane (mirroring `act_classify_point`'s `side>0 → left_child` convention); if both endpoints agree, prune to that child only; if they straddle the plane, visit both children (correct, not optimally pruned, matching the plan above). At each leaf, every polygon is treated as a triangle fan around `indices[0]` (an assumption — the on-disk format doesn't specify fan vs. strip, and industry convention for arbitrary-length collision *polygons*, as opposed to render *strips*, favors fan) and tested via standard Möller–Trumbore ray-triangle intersection; the nearest hit along the segment (by parametric `t`) wins. Returns an `ActHit` (world-space point, the polygon's precomputed normal, `t`, and polygon index).

**Also found and implemented the main world-collision resource loader**: grepped every decompiled function referencing `DAT_8c148cb8` (the "physical collision mesh" handle already known from the sound-occlusion note above) for a *writer* and found `FUN_8c024e30` — a third sibling of `FUN_8c02503c`/API[226] and `FUN_8c0266ac`/API[295] (same pop-2-strings-and-load-via-`FUN_8c043124` shape), now `API[218]` `load_collision_resource(arg1, arg2)`, storing into a new `g_collision_tree` global via the same `act_resolve_and_load()` resolver the other two use. **Confirmed working end-to-end in a live run**: `S22_GS`'s level-init script calls `API[218]` with a concatenated arg string ending in a trailing separator (`"GasStation\"`-shaped); the resolver initially failed on this because taking the text after the *last* path separator landed on an empty string when the whole path ends in one — fixed by stripping trailing separators before extracting the search basename. After the fix, a real `.ACT` tree loads. A self-test wired into `API[218]` (casts a segment through one of the freshly-loaded tree's own polygons, ±1000 units along that polygon's normal from one of its own vertices) confirmed a real hit — validating the BSP traversal and Möller–Trumbore math against real game geometry, not synthetic test data.

**String-resolution gap closed** (see `todo.md`'s "Follow-up 6"): the short, fragment-looking strings popped by `API[218]`/`[226]`/`[295]` ("Station", "tation\", etc.) turned out not to be a truncation bug at all — a raw memory dump confirmed they're genuine, separately-compiled, correctly `NUL`-terminated short resource identifiers baked into each script (e.g. two API calls in the same `S22_GS.ASB` script share the exact same pointer for an empty-string argument — the script's single interned `""` constant — while their other, non-empty argument each point to distinct, real string constants). Since the real ambiguity is the still-unrecovered DC-side path prefix/suffix literals (not this port's string reading), `act_resolve_and_load()` now takes a `preferred_subfolder` hint (`"COLLISIONS"` for `API[218]`, `"TRIGGERS"` for `API[226]`/`[295]`, matching each API's ground-truthed `.ACT` category) and searches that subfolder first before falling back to the whole level tree. Confirmed as a genuine accuracy improvement, not just a different arbitrary match: `API[218]` on `S22_GS` now resolves a much larger COLLISIONS-specific tree (2034 nodes, up from 295), and Jack's ground-snap (see below) needs no correction at all against it — his AOB spawn height already agrees with the real floor to within 1 unit, versus a ~395-unit mismatch against the previous, wrong-subfolder tree.

**Now wired into gameplay (API[226] `load_act_resource`)**: ground-truthed `FUN_8c02503c` (pops 2 script strings, concatenates them, loads the named `.ACT` into `DAT_8c148cbc` — the "ambience zone" grid `FUN_8c04ec14` consults every frame) and traced its path-building helper (`FUN_8c043124`/`FUN_8c124784`) far enough to confirm the two popped strings are concatenated in call order between an unidentified fixed prefix/suffix. Since the exact DC path literals aren't recovered, `src/asb_api.c`'s `act_resolve_and_load()` instead resolves against the extracted `assets/<level>/` tree by basename (current level = current AHF's base name, stripped of the `AHFDATA_`/`.AHF` wrapping) — an exact case-insensitive match first, falling back to a substring match (confirmed necessary in practice: a real in-game call with concatenated args `"Station"` only matched by substring, against `assets/S22_GS/{TRIGGERS,MAPS}/GASSTATION/*GASSTATION*.ACT`). Confirmed working end-to-end in a live run (`./headhunter`, S22_GS/gas-station level) — API[226] now actually loads a real `.ACT` tree instead of no-op'ing. `asb_ambience_zone_classify(pos)` (declared in `asb_vm.h`) exposes `act_classify_point` against the loaded tree for future callers. **Still not wired**: nothing calls `asb_ambience_zone_classify` yet — the per-frame driver (`FUN_8c04ec14`: classify player position each frame, fire script events `9`/`10`/`0x17` on zone change) isn't ported, since the exact event/arg semantics for that specific call site aren't confirmed. The room-trigger grid array (`DAT_8c148cc0[]`, a *separate* set of `.ACT` handles populated via `register_room_trigger_point`/API[565], not API[226]) also remains unimplemented — see `todo.md`'s room/zone-system rows.

Reference: `FUN_8c043124`/`FUN_8c0433bc`/`FUN_8c043330`/`FUN_8c04366c` (Ghidra, `1ST_READ.BIN`); PC-port loader: `src/act_loader.h`/`.c`.

## APT — ActionPoint Resource (newly discovered, 2026-07-09)

A standalone, previously undocumented file format (own `.apt` extension, not an AHF-embedded tag), found under `assets/<LEVEL>/ACTIONPOINTS/*.apt` (confirmed via the AHF-internal path `HEADHUNTER\ACTIONPOINTS\<name>.APT`, e.g. `GASSTATION.APT` inside `S22_GS.AHF`). 14 real files exist across the currently-extracted asset corpus. Ground-truthed by reading `FUN_8c018920` (API[468]'s real body) in full and validated **byte-exact** (zero leftover bytes after parsing) against all 14 real samples via a standalone Python decoder before writing the C loader — see `todo.md`'s "Follow-up 9" for the discovery trail (found while implementing the wider ActionPoint API cluster, API[461]-[466]/[468]).

```
uint32 LE   magic            = 0x29a (666) — version check; DC hard-errors
                                "Wrong version of action point file" otherwise
uint32 LE   reserved_count    — always 1 in every real sample; the pool is
                                allocated with reserved_count+entry_count+1
                                slots and the live count is set to
                                reserved_count *before* appending entries,
                                so index 0 is left a zeroed, never-explicitly-
                                registered placeholder (a reserved-index-0
                                convention)
uint32 LE   entry_count
entry_count × 28-byte record:
  int32 LE[6]   raw            NOT reinterpreted as float bits — the DC casts
                                each with a plain int→float conversion
                                ((float)value) before storing. Real values
                                (tens of thousands) match the scale of other
                                in-level world coordinates, confirming these
                                are two 3-float groups (position + a second
                                vec3 — exact semantic split unconfirmed, see
                                below)
  int32 LE      type_id
uint32 LE   reserved_count2   — always equals reserved_count in every sample
uint32 LE   zone_count         — independent of entry_count (not the same value)
zone_count × variable-length record:
  uint32 LE     index_count
  index_count × int32 LE   entry indices (1-based, matching the reserved-
                            index-0 convention above) belonging to this zone
```

The zone-list section is the DC's `DAT_8c147b58`/`DAT_8c147b5c` table: per-frame, `FUN_8c018c60` indexes it with a zone id and bulk-marks every listed ActionPoint "active" (via the same `FUN_8c018564` primitive the direct script API — `API[463]`/`mark_actionpoint_valid` — also calls). That zone id, however, comes from `_DAT_8c2e1e34`, which `FUN_8c04ec14` sets from the **room-trigger** grid's classification (the `API[295]`/`asb_trigger_grid_classify` system), *not* from this format's own sibling `.ACT` zone tree (`API[464]`/`asb_actionpoint_zone_classify`) — an unexpected cross-wire between two otherwise-separate zone systems, not confirmed precisely enough to wire up on this port yet.

One field genuinely isn't ground-truthed: `FUN_8c018480`'s copy of the 6 registration floats into the live pool record's first 24 bytes happens via two `FUN_8c123e20()` calls the decompiler couldn't resolve arguments for (an FPU-register-passing artifact seen elsewhere in this codebase too) — so the `pos[3]`/`dir[3]` field split in the loader below is a best-effort label, not confirmed byte-for-byte. This doesn't affect correctness: nothing on this port reads these fields back yet (no waypoint/cover-point/AI-navigation consumer exists), so only the pop count/order and the file's own byte layout (both confirmed) are load-bearing.

**PC-side loader implemented** (`src/apt_loader.h`/`.c`, `apt_load`/`apt_free`/`apt_load_file`): parses the layout above into a malloc'd `AptFile` (entries array + variable-length zone-list array). Validated two ways: (1) a standalone Python decoder consumed all 14 real `.apt` files with exactly zero leftover bytes each; (2) the C loader, built and run standalone against the real `GASSTATION.APT`, produced byte-identical output to the Python reference (`entry_count=48 zone_count=31`, `entry[0].pos=(23473,624,14308)`, `zone[0]=[2,32,36,46]`, etc.).

**Wired into gameplay (`API[468]` `load_actionpoint_resource`)**: resolves the 2 popped script strings against `assets/<level>/ACTIONPOINTS/` by basename (same exact-then-substring convention as `act_resolve_and_load`), then copies every parsed entry into the same `AsbActionPoint` pool the direct script API (`API[461]`-`[463]`/`[465]`/`[466]`, see `todo.md`'s Follow-up 9) reads and writes, and stores the zone-list table as a hook for a future pass (see the cross-wire note above). Confirmed crash-free in a live run (`S22_GS`): this level's own script call doesn't resolve to a real file here (an unrecovered-path-literal miss, same known pattern as other `.ACT`-family resolvers), so the load gracefully no-ops and logs — exercising the failure path, not the success path, in that particular run; the success path was separately verified via the standalone loader test above against the real file this level *should* reference.

Reference: `FUN_8c018920` (loader, API[468]'s real function), `FUN_8c0183ec`/`FUN_8c018480`/`FUN_8c018564`/`FUN_8c018864`/`FUN_8c018888` (pool init/register/mark-valid/disable/set-field, API[461]-[466]) — Ghidra, `1ST_READ.BIN`. PC-port loader: `src/apt_loader.h`/`.c`; API wiring: `src/asb_api.c`.

## PPF — Enemy AI Behavior Profile (newly discovered, 2026-07-16)

A standalone, previously undocumented **plain-text** format (own `.ppf` extension, not an AHF-embedded tag), loaded from `HeadHunter\EnemyProfiles\<ProfileName>.ppf`. Real files already exist, pre-extracted, throughout `assets/*/ENEMYPROFILES/*.ppf` (e.g. `assets/S22_GS/ENEMYPROFILES/DEFAULTBIKER.PPF`) — no further extraction needed to study real data. Unlike every other format in this doc, it's mostly human-readable ASCII, not a binary layout — no fixed byte offsets to reverse, just a whitespace-delimited tag grammar.

Configures a per-enemy-type record (`0x8644` bytes, pool at `_DAT_8c235734`) consumed at runtime by the already-documented enemy-AI condition/priority behavior selector (`FUN_8c059bc8`, see `todo.md`'s "Enemy combat FSM" row) — this file *is* that selector's data source, closing what was previously an open "where does this table come from on disk" gap.

Grammar (parsed by `FUN_8c06c05c`'s tag-dispatch loop):
- `1 <Name>` — profile name.
- `<tag> <value>` flat pairs writing directly into the type record — confirmed `2`→turn-speed (`record+0x18`), `10`→`Reaction`-subgoal duration in frames (`record+0x34`, difficulty-scaled at load), plus `4`/`9`/others seen in real files but not individually mapped.
- `5 <flags[|flags2...]>,<priority>,<state_id>,<Name>` ... `6` — a behavior-script candidate block. `flags` are OR-able power-of-two bitmasks, confirmed identical to the bits `FUN_8c059bc8` compares against the live `enemy+0x110` word at runtime; `Name` reuses the exact state-name vocabulary already recovered from `set_enemy_ai_state`/`FUN_8c05ba96` (`Alerted`, `Stumble`, `Died`, `Danger`, etc.) — two independently-reverse-engineered systems cross-validating each other. **Body instruction tags fully confirmed**: `7`/`8`/`22` each parse up to 10 comma-separated integers (floats hard-error) then call the same appender `FUN_8c054f54(record, opcode, args...)` with opcode `0`/`1`/`2` respectively — exactly the 3 opcodes `FUN_8c098fc8` executes per-frame at runtime (state-set/subgoal-push/category-overwrite), and the appender writes into the exact already-documented runtime table shape (`record+0x44 + count*0x2c`, count at `+0x3c`).
- `19` — a zero-argument directive (`record+0x40 = record+0x3c`), not seen in sampled real files.
- `0` alone — end of file.

**Not implemented**: most flat numeric tags outside the now-fully-mapped `5`/`6`/`7`/`8`/`22` block machinery weren't tied to exact fields this pass. Full writeup: `AGENTS.md`'s "Enemy Profile Format (`.PPF`)" section.

Reference: `FUN_8c06bec8` (pool alloc), `FUN_8c06bf28` (per-profile record init, hardcodes several field defaults e.g. `record+0x34=100`), `FUN_8c06c05c` (path-build + load + tag dispatch), `FUN_8c06c508` (behavior-block header parser), `FUN_8c06c8aa`/`FUN_8c06cb40`/`FUN_8c06c9fc` (instruction-line parsers for tags `7`/`8`/`22`), `FUN_8c054f54` (instruction-record appender), `FUN_8c06c702`/`FUN_8c06c740`/`FUN_8c12435c` (whitespace-skip/tokenizer/number-parse helpers) — Ghidra, `1ST_READ.BIN`. No PC-port loader implemented yet.

## AGD — GameData (level entity placement: paths, doors, dynamic-object spawns, cameras, items) (newly discovered, 2026-07-16)

A standalone binary **container** format (own `.agd` extension), loaded from `HeadHunter\GameData\<name><suffix>.agd`. Real files exist, pre-extracted, throughout `assets/*/GAMEDATA/*/*.AGD` (e.g. `assets/S05_LAB/GAMEDATA/LAB/E4_LAB_CORRIDOR_STRAIGHT.AGD`) — found via a corpus-wide string search for `Patrol`/`Path`/`Nav` (there's no `"waypoint"` string anywhere in the game at all). Initially found via just its `PATH` sub-section (patrol paths); a follow-up pass resolved the container's full tag table and turned out to be much bigger — this is the **central per-room level-entity placement file**: doors, item spawns, dynamic-object (very likely enemy/NPC) spawns, and cameras all live here alongside patrol paths, each as an independently-versioned sub-section.

**Container structure**, dispatched by `FUN_8c0c0d4c`: `char[4] "GADA"` magic, then a sequence of `char[4] <sub-tag>` markers, each routing to its own sub-parser, until `"EOF_"`. The full 8-entry tag table (recovered via raw SH4 disassembly of the trampoline call `FUN_8c0c0d4c` makes at `+0xe0`/`0x8c0c0d88`, since Ghidra's decompile hid the argument the same way it does elsewhere in this codebase — the table itself lives at `0x8c13df78`):

| Tag | Sub-parser | Status |
|-----|-----------|--------|
| `GADA` | (container magic itself) | n/a |
| `PATH` | `FUN_8c0c25a8` | **Fully decoded** — patrol-path navigation graph, see below |
| `CAMS` | `FUN_8c0c2006` | **Traced — structurally decoded, major cross-thread finding, see below** |
| `DOOR` | `FUN_8c0c1c10` | **Fully decoded** — see below |
| `ITEM` | `FUN_8c0c19d0` | **Fully decoded** — see below |
| `LOAT` | `FUN_8c0c1864` | **Fully decoded** — "look-at" points, see below (real tag name confirmed via its own `"ERROR: Version mismatch of lookat format!"` string) |
| `DYNO` | `FUN_8c0c1de8` | **Fully decoded** — see below |
| `EOF_` | (loop terminator) | n/a |

Each of `PATH`/`DOOR`/`DYNO` (and, by the shared shape, likely `CAMS`/`ITEM`/`LOAT` too) starts with its own independent `char[4] "VERS"` + `char[4] "0002"` version pair, hard-erroring (`"Gamedata version mismatch..."` for `DOOR`/`DYNO`, `"Version mismatch of path format!"` for `PATH`) if it doesn't match exactly — each sub-section is independently versioned, not just the container as a whole.

### `PATH` — patrol-path navigation graph

```
char[4]     "VERS"
char[4]     "0002"
uint16 LE   entry_count
entry_count × {
  uint16 LE   name_len
  char[name_len]   name          (not always null-padded to a fixed width; e.g. "Path_Search\0"
                                    is 12 bytes for an 11-char name)
  if name == "Path_SearchPoints" (exact match via FUN_8c0dd3a4):
    uint16 LE   point_count
    point_count × {
      float32 LE[3]  pos
      uint32 LE      field        (unidentified -- id/flag/radius)
      uint16 LE      skip_count
      skip_count × uint16 LE      (read but discarded, not stored -- FUN_8c0a25e4 just seeks
                                    past skip_count*2 bytes; content unknown)
    }
  else (a regular named patrol path):
    uint16 LE   point_count
    point_count × 24-byte record {
      float32 LE[3]  pos            (+0x0)
      uint32 LE      field          (+0xc, unidentified)
      uint16 LE      link_count     (+0x10)
      uint16 LE[link_count]  links  (+0x14, own heap allocation -- NOT inline; strongly suspected
                                      to be indices into this same path's point array, i.e. a real
                                      navigation GRAPH with branching, not just an ordered polyline,
                                      but the link target's exact addressing scheme -- same-path
                                      index vs. global point id -- is not confirmed)
    }
}
```

Registered path records are appended to a global named-lookup list (`&DAT_8c24fa04`), resolved by name via `FUN_8c0a1c68` — confirmed **live and script-facing**: an ASB API stub (`FUN_8c0242d8`) pops a string, looks it up in this same list, and stores the resolved path pointer into a per-object field — i.e. a real `assign_patrol_path(enemy, "PathName")`-shaped API exists, tying this format directly to the already-documented `Patrol` enemy AI state (`set_enemy_ai_state`/`FUN_8c05ba96`) and real named paths seen in the wild (e.g. `Spiders_Path`, a string found during the initial corpus search). 13 total functions reference the registered-path list, including the already-known enemy-spawn function `FUN_8c0571f4`.

### `DOOR` — interactive door placement (`FUN_8c0c1c10`)

```
char[4]     "VERS"
char[4]     "0002"
uint16 LE   group_count
group_count × {
  uint16 LE   name_len
  char[name_len]  mesh_name     -- resolved as a resource name (FUN_8c070b68), likely the door's
                                    .AOB model
  uint16 LE   instance_count
  instance_count × 44-byte (0x2c) record {
    +0x0  uint16 LE   field0
    +0x2  uint8       field1
    +0x3  uint8       is_first_in_group   -- 1 for the group's first instance, 0 otherwise
    +0x4  uint8       field3              -- promoted to a uint16 at +0x1e in the live record
                                              (possibly a linked/paired-door id)
    +0x6  uint16 LE[2] extra              -- only present if field1 != 1 (conditional field,
                                              likely a target-room/level transition pair)
    +0xa  uint16 LE   field5
    +0x10 float32 LE[3]  pos
  }
}
```

Confirmed live: the container-level consumer (`FUN_8c0c0d4c`, right after the whole file is parsed) iterates the registered door-record list (`DAT_8c14b0a0`.._DAT_8c233ea8`, stride `0x2c`, matching this layout exactly) and, for each group's first instance, resolves a `"Doors"`-prefixed resource path and spawns a real render object at the stored position via `FUN_8c09934a`.

### `DYNO` — dynamic-object spawn placement, likely enemy/NPC spawns (`FUN_8c0c1de8`)

```
char[4]     "VERS"
char[4]     "0002"
uint16 LE   group_count
group_count × {
  uint16 LE   name_len
  char[name_len]  type_name     -- resolved via FUN_8c070b68, same resource-name convention as
                                    DOOR's mesh_name -- very likely an enemy TYPE / .PPF profile name
  uint16 LE   instance_count
  instance_count × 36-byte (0x24) record {
    +0x0  uint16 LE   field0
    +0x2  uint8       is_first_in_group   -- same first-in-group convention as DOOR
    +0xc  float32 LE[3]  block_a          -- transformed via FUN_8c0a79e4 (angle/vector math also
                                              seen in the boss-melee knockback code this session)
    +0x18 float32 LE[3]  block_b
  }
}
```

Writes into a dedicated global table (`DAT_8c14b0ac`/`_DAT_8c23556c`, stride `0xc` for the group-header array plus a separate `0x18`-stride per-instance array) distinct from both the `DOOR` table and the main enemy-record table (`DAT_8c14b0bc`/`DAT_8c14b0cc`, stride `0x4d3c`, documented in the "Enemy combat FSM" investigation in `todo.md`) — i.e. this is spawn-*placement* data (where/what to spawn), consumed separately from the live enemy-instance table it presumably feeds. The two 12-byte float blocks per instance are unconfirmed but the shape (position + a second vec3, transformed through the same angle/vector helper used elsewhere for orientation) strongly suggests **position + rotation**, matching `APT`'s own unconfirmed `pos`/`dir` split.

**Follow-up (2026-07-16, same pass): consumer-side evidence strengthens the enemy-spawn hypothesis further.** Found 4 more small utility functions over this same table: two id/pointer resolvers (`FUN_8c0567f8`/`FUN_8c0568d8`, straight linear-scan lookups by the group's `field0` id), and critically **`FUN_8c056848`**, which linear-scans every group and, for each, string-compares (`FUN_8c0dd3a4`, the same exact-match helper used for `Path_SearchPoints`) a nested per-group name list against a caller-supplied name — i.e. **DYNO groups are looked up by type name at runtime**, not just by index. An ASB-facing entry point also exists: `FUN_8c027bd0` (API stub shape: pops 2 ints) resolves a specific group record and calls `FUN_8c0ac5c0`, which iterates a fixed 9-slot sub-list off that group, flags each as active, and dispatches a per-slot handler — consistent with "activate/spawn the enemies in this named placement group." Not a byte-for-byte proof, but the name-keyed lookup plus script-triggerable activation is strong, converging evidence for the enemy/NPC-spawn-placement reading.

### `ITEM` — pickup/item placement, license-gated visibility (`FUN_8c0c19d0`)

```
char[4]     "VERS"
char[4]     "0002"
uint16 LE   group_count
group_count × {
  uint16 LE   name_len
  char[name_len]  item_name    -- resolved via FUN_8c070b68 (item resource name)
  uint16 LE   instance_count
  instance_count × {
    // two PARALLEL arrays, same running index, NOT one combined struct:
    // array A (id/flags), 12-byte (0xc) stride:
    uint16→u32  item_type_id    (+0x0, widened from a u16 file field)
    uint16 LE   field1          (+0x4, unidentified)
    uint8       field2          (+0x6, unidentified)
    uint8       placement_class (+0x7, NOT read from the file -- computed at load time, see below)
    // array B (position), 12-byte (0xc) stride, separate allocation:
    float32 LE[3]  pos
  }
}
```

`placement_class` (values `0`/`3`/`4`/`7`) is derived per-instance via `FUN_8c094db6(index)` → `FUN_8c07100c(0x50, result)` — a **license/progress-flag check** (constant `0x50`), the same generic counter-check primitive (`FUN_8c07100c`) already documented elsewhere this session for achievement-style unlock checks. This strongly suggests item pickups can be conditionally hidden/revealed based on the player's License progression (the already-known, unimplemented "License system (A/B/AA/BB plates)" feature) — the first unlock-eligible instance in a group gets class `7`, subsequent ones `4`, a not-yet-unlocked trailing instance gets `3`, everything else defaults to `0`; the exact meaning of each class value (visible/hidden/highlighted?) isn't confirmed.

### `LOAT` — "look-at" trigger points (`FUN_8c0c1864`)

```
char[4]     "VERS"
char[4]     "0002"
uint16 LE   point_count
point_count × 12-byte record read directly from file, plus per-point load-time processing {
  uint16 LE   radius_or_id     -- squared at load time (matches the detect_radius-squaring
                                   pattern already seen in set_enemy_ai_state)
  uint8       flag
  float32 LE[3]  pos
}
```

Real tag name confirmed via its own error string (`"ERROR: Version mismatch of lookat format!"`), not guessed from context. Per-point load-time processing mirrors `ITEM`'s license-check pattern but against different flag-id constants (`0x40` then `0x30`, vs. `ITEM`'s `0x50`) via the same `FUN_8c07100c`/`FUN_8c070f98` check/set primitives — likely marking each look-at point's own unlock or already-seen state rather than gating visibility. Each point is registered into a live per-point table via `FUN_8c07b9e8`, not traced further. Purpose (camera focus targets? NPC gaze cues?) not confirmed.

### `CAMS` — scripted camera placement (`FUN_8c0c2006`) — closes a previously-open mystery from the "Third-person follow camera" investigation

```
char[4]     "VERS"
char[4]     "0003"        -- note: version "0003", not "0002" like every other GADA sub-tag
                              (hard error: "Version mismatch of camera format!")
uint16 LE   camera_count
camera_count × 120-byte (30×4) fixed record, read in this exact order:
  block A: 3× float32 LE   (likely pos, based on being paired with block B into a setter call)
  block B: 3× float32 LE   (likely target/look-at, same reasoning)
  int32 LE    mode          -- passed straight into FUN_8c0326fc(slot, mode): the ALREADY-DOCUMENTED
                                 real camera constructor (`API[124]`/create_camera, 15-mode 0-14
                                 enum, see todo.md's "Third-person follow camera" row)
  int32 LE    slot_id       -- read from file, incremented by 1 and passed as FUN_8c0326fc's slot arg
  22 more int32/float32 LE fields -- read but not decoded; mode-specific parameters consumed by the
                                 already-documented FUN_8c033xxx mode-handler cluster (FUN_8c033104
                                 pos/target setter, FUN_8c033244/FUN_8c0336c4/FUN_8c0338dc/FUN_8c033660/
                                 FUN_8c03377c/FUN_8c0337e8/FUN_8c033844/FUN_8c033724, all already named
                                 in todo.md's camera Follow-ups 1-3) plus 2 direct writes into the
                                 camera struct's own FOV-related fields (+0x16c/+0x170/+0x174, matching
                                 the already-documented active-camera parameter cache block)
```

**This closes a real, previously-flagged mystery from earlier in this session's camera investigation.** `todo.md`'s "Third-person follow camera" row (Follow-up 1) had established that `API[124]`/`create_camera` (`FUN_8c0326fc`) — a rich 15-mode camera constructor — is **never called by any of the 297 real `.ASB` scripts** in the asset corpus, and concluded the mode system "has no confirmed live user in the available data." **That conclusion was correct but incomplete**: `FUN_8c0326fc` isn't ASB-script-driven at all — it's driven directly by this `CAMS` level-data file, loaded once per room alongside `PATH`/`DOOR`/`ITEM`/`LOAT`/`DYNO`. The mode-branching logic (checks against `slot_id == 2/4/7/8`, gating extra setup including a `"Hero must be created before cameras are loaded!"` hard error for player-relative modes) reuses the exact `FUN_8c033xxx` handler cluster already reverse-engineered in that investigation's Follow-ups. This makes the 15-mode camera system a real, live, data-driven feature after all — just fed by level data rather than scripts, and still not ported (same blocker as before: the big mode handlers are hundreds of lines each of FPU-mangled decompile).

**Not implemented, not fully decoded**: the 22 undecoded per-record fields, `DOOR`'s conditional field and `DYNO`'s two vec3 blocks, the `PATH` per-point `link` array's addressing scheme, `ITEM`'s exact `placement_class` semantics, and `LOAT`'s exact purpose are all unconfirmed. No PC-port loader exists yet for any sub-section. Reference: `FUN_8c0c0d4c` (container dispatch + `DOOR`/`ITEM` post-parse consumers), `FUN_8c0c25a8` (`PATH`), `FUN_8c0c2006` (`CAMS`), `FUN_8c0c1c10` (`DOOR`), `FUN_8c0c19d0` (`ITEM`), `FUN_8c0c1864` (`LOAT`), `FUN_8c0c1de8` (`DYNO`), `FUN_8c0242d8` (ASB API path-assignment stub), `FUN_8c0a1c68` (name-lookup), `FUN_8c0cf0b0`/`FUN_8c0cf10e` (`Path_SearchPoints` variant handlers, untraced), `FUN_8c07100c`/`FUN_8c070f98` (generic unlock-flag check/set primitives) — Ghidra, `1ST_READ.BIN`.
