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
| `TREE` | `uint16 LE` slot + 6 bytes padding (8 bytes total) | Creates the skeleton's root node at the given bone slot — **not** a 2-field transform (see `AGENTS.md`'s "Bone hierarchy & Skinning" section; byte count unchanged at 8, but the old "2×uint32 transform" field breakdown was never ground-truthed and doesn't match the real reader) |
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
| `SIND` | `uint16 LE` count + `count` × 3×`uint16 LE` | Triangle‑strip corners — **see correction below**, this is not a flat index array |
| `UVVE` | `uint16 LE` count + `count` × (`float32 LE` u, `float32 LE` v) | UV coordinates |
| `ARGB` | `uint16 LE` count + `count` × `uint32 LE` | Per‑vertex color |
| `POIN` | `uint16 LE` count + `count`×12 bytes | Vertex positions |

**CORRECTED (this table used to describe a `vc_byte`/`cc_byte` mode-header scheme requiring stride 16 whenever the vertex count exceeded 255 — that was itself the bug, not a real format variant, and has been retracted.** Ground truth, decompiled from the shared reader `FUN_8c0b8a06` (the exact function `FUN_8c0bdd40`'s `POIN` case calls): **on-disk stride is always 12 bytes (3×`float32` xyz), unconditionally, for every vertex count — no mode branching, no format-flag bytes, no `comp_count` field exist at all.** The 2 bytes immediately after the `POIN` tag are a plain `u16` vertex count, then `count*12` raw bytes follow, full stop. `FUN_8c0b8a06` is reused verbatim for `NVER` (normals), `BPNT` (bone points), and the ASW-side `VERT` (collision-hull vertices) tags — all four share this exact "count + count×12" shape. The old mode-header theory happened to reproduce the right answer for small props (count fits in one byte) but silently corrupted every block with ≥256 vertices by misreading unrelated bytes as a bogus "mode" header — confirmed the root cause of a real shattered/degenerate render bug, byte-verified by hand-decoding `JACKHALFACTION.AOB`'s 491-vertex body block against the file. `src/aob_loader.c`'s `POIN` parser and `sdk/external/aob_viewer/aob_parser.c` both already implement the correct stride-12-always version; this table was simply never updated to match.

**CORRECTED: `SIND` is a triple stream, not a flat index list.** Ground truth, decompiled from the real reader `FUN_8c0b935c`: each `SIND` "point" (one triangle-strip corner) is an independent `(vertex_idx, uv_idx, argb_idx)` `u16` triple, not a single vertex index — the tag reads a `u16` count then `count×3` `u16`s, each shifted by the byte-stride of the table it indexes (`POIN`=16→`<<4` at runtime after vertex expansion, `UVVE`=8→`<<3`, `ARGB`=4→`<<2`). `vertex_idx` is **local to the owning object's own `POIN` range**, not a global absolute index — `SIND` (and `BWGT`) commonly appear *before* their own object's `POIN` in the tag stream, so a correct parser must defer resolving these local indices into global ones until each object's vertex range is known (see `sdk/external/aob_viewer/aob_parser.c`'s post-parse rebase pass, or `src/aob_loader.c`'s equivalent). A "UV seam" vertex simply gets its own `SIND` triple with a different `uv_idx` — no separate seam-duplication mechanism exists.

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

> **Superseded.** The description above ("texture atlas name table", "the count
> field's meaning is ambiguous") predates the ground-truthed `TEXA` layout in
> the `.ASW` surface-grammar table further down this file: `u16 len` + animation
> name, `u16 frame_count`, one `u16 len` + name per frame, then `u16 k` + 1 byte
> + `(k+1)*2` bytes of **sequence**. `TEXA` is a texture *animation*, and the
> trailing array is a playlist of frame indices.
>
> **2026-08-22, and this settles what an "Indicator" is.**
> `INGAMEMENU/INDICATORITEM.AOB`'s block is named `InvItems` and measures
> **67 frames with a 117-entry sequence** -- and 117 is exactly the id range
> `FUN_8c0822cc` accepts (`id < 118`). The sequence list is therefore the
> indicator-id -> icon map, read straight out of the asset:
>
> | id | frame |
> |----|-------|
> | 0 | `noitem_Inactive` (fully transparent) |
> | 1 | `decoy_icon` |
> | 2 | `blackguardian_icon` |
> | 3 | `blackguardian_upgrade_icon` |
> | 4 | `neurostunner_icon` |
> | 5 | `missile_launcher_icon` |
> | 6 | `mine_icon` |
> | 115 (`0x73`) | `moreinfo` |
>
> Slot `0x73` is the one `API[352]` shows behind its message box, and its icon
> is literally `moreinfo` -- so the "reserved slot repurposed as a background
> panel" reading recorded earlier was wrong in kind: it is not a panel, it is
> the *more-information* icon. See `src/indicator.c`.

### Bone hierarchy & Skinning

**This section was promised twice above ("see below") but never actually existed in this file — the content lived only in `AGENTS.md`, an already-established broken cross-reference now fixed by adding it here.**

**Node creation**: `TREE` reads a `u16` bone slot and creates the skeleton's root node; `CHLD` reads a `u16` bone slot and creates a sibling node. Payload for both is `u16` slot + 6 bytes padding (8 bytes total, despite Ghidra's decompile showing misleading 28-byte block boundaries). Matrices from `3DTM` tags are stored in the node's `local_matrix` (48 bytes, row-major 3×4, direct memcpy, no transpose).

**Slot architecture**: each node gets a `bone_slot` from its `TREE`/`CHLD` payload. Multiple nodes may share the same slot (`JACKHALFACTION.AOB`: 14 nodes share slot 0, 15 share slot 1, 2 share slot 3, 1 has slot 23). `slot_to_node[]` provides the deterministic 1:1 mapping actually needed at runtime — the last `CHLD`/`TREE` with a given slot wins.

**`LINK` bone slots are bone SLOTS, not node array indices.** `LINK` entries' low 16 bits match `CHLD`/`3DTM` pair indices — always resolve via `slot_to_node[bone]`, never `nodes[bone]` directly. Using `nodes[bone]` caused real garbled geometry for unweighted vertices (984/1228 on `JACKHALFACTION`) because bone slot 0 maps to node 22, not node 0, etc.

**`BWGT` (tag `0x11`) is NOT a simple skeleton bone-weight table — it blends between another vertex's own rigid `POIN` position and one or more `BPNT` ("bone point") positions**, each independently rigid-transformed via its own `LINK`/`BLNK` run tables. Ground-truthed through the real render path (`FUN_8c0bdd40` case `0x11` / `FUN_8c0102d0`): per `BWGT` entry, a "primary" `(bone_ptr, weight)` plus 0+ "child" `(bone_ptr, weight)` pairs. At render time the object's whole `POIN` buffer is rigidly transformed into a scratch area (one matrix per `LINK` run), then the `BPNT` buffer is transformed the same way and appended right after — `BWGT`'s primary index then points into the transformed-`POIN` cache (often a *different* vertex, not necessarily the entry's own — a full sweep of `JACKHALFACTION.AOB`'s body mesh found only 44/219 BWGT-weighted vertices self-reference), and each child index lands in the transformed-`BPNT` region.

**Implemented but NOT applied by default** (`aob_viewer`'s `parse_bwgt_block`/`transform_bpnt_points`/`apply_bwgt_blend`, gate with `AOB_APPLY_BWGT=1`): applying the blend to a static bind pose makes the render measurably *worse* (161/219 weighted vertices shift by >20 units into degenerate triangles) even though the indexing mechanism matches the decompiled ground truth exactly — strongly suggests `BWGT` is a pose-space corrective effect (muscle bulge / secondary motion) meant to apply relative to an *animated* skeleton, cancelling out at bind pose in the original tool, not something safe to apply unconditionally to a rest pose. See `AGENTS.md`'s own "Bone hierarchy & Skinning" section for the fuller investigation trail if this is picked up again.

## AOA / AIA — Skeletal Animation Clips (ground-truthed 2026-07-15)

Two related, separately-loaded formats that supply keyframe data for an `.AOB` model's skeleton (see "Bone hierarchy & Skinning" below): `.AOA` (one or more named clips in a container) and `.AIA` (always exactly one clip, no container). Both were re-derived from scratch this session — the versions of this format previously implemented across this project (a 48-byte-fixed-record `ANGL` layout, and a multi-branch byte-count-guessing `IANI` heuristic) were **never Ghidra-derived** (confirmed via `git log`: their origin commits cite zero `FUN_` addresses) and turned out to be structurally wrong, not just imprecise. Found via the same method that worked for `ACT`/`APT` above — but note *how* it worked here specifically: a first attempt to find the tag constants (`ANGL`, `IANI`, etc.) as literal strings/hex across all 8320 decompiled functions in `ghidra_output/` found **zero hits** (the real loaders were never auto-discovered by Ghidra's analysis, the same class of gap the ASB `CALL_API` table had before it was force-disassembled). The breakthrough was searching for the **file-extension strings** `.aoa`/`.aia` instead (present in the binary next to `"ERROR: Animation file not found"`/`"ERROR: IAnimation file not found"`), then cross-referencing those string addresses to the (Ghidra-undiscovered) functions that reference them.

### `.AOA` — real loader `FUN_8c0bcf24` (@8c0bcf24)

Builds the path `"Object\<name><suffix>.aoa"`, opens it, and dispatches tags via a 23-entry table found as a literal pointer array at vaddr `0x8c13da54` (right next to the `.aoa` extension string) — found by the same "small run of pointers to short strings" search used for `ACT`'s recursive-loader confirmation, then verified by dereferencing each entry: `AOA_ ANIM MANI DYNA RADI EXPL OBJ_ BONE VERS APOS LOOP LOCL NUM_ ALLI ALPA COMP ANGL POSI POS2 HGT_ DATA EOA_ EOF_`.

```
AOA_          (4-byte magic, optional -- some real files skip it and start directly at ANIM, e.g.
                CROUCH_STAND_ROTATE.AOA/STRAFE_RIGHT.AOA; a correct reader must tolerate both)
  uint32 LE   PAL skip distance (4 bytes, only present when AOA_ magic is) -- NOT padding.
                See "Two rate takes in character clips too" below (437).
ANIM          (bare marker; every real file observed so far has exactly one ANIM block)
  ... any of MANI/DYNA/EXPL/OBJ_/BONE/COMP  bare markers, no payload
  ... VERS    char[4]     ASCII version string, e.g. "0201"
  ... RADI    float32 LE  bounding radius, unused here
  ... LOCL    uint32 LE   unidentified 4-byte field
  ... APOS    char[4]     "YES_" or "NO__" -- selects the POSI/POS2 track shape, see (438) below
  ... LOOP    char[4]     nested sub-tag marker, e.g. "NONE"/"END_", always 4 bytes
  ... ALLI    uint16 LE len, then len bytes  (name/alias list, unidentified use)
  ... ALPA    uint8       single flag byte
  NUM_
    uint16 LE   frame_count
    uint16 LE   bone_count   -- NOT fps; nothing in this format encodes fps at all (defaulted to
                                a constant 30 by every loader below, playback-speed-only effect)
  DATA        (bare marker immediately preceding ANGL)
  ANGL        bone_count × 4 run-length-encoded channels, see below
  POSI/POS2/HGT_  root motion, see below (not applied by any loader below, byte layout only)
EOA_ / EOF_   end of clip / end of file
```

**`ANGL` — per-bone, per-quaternion-component run-length keyframe stream.** Real record reader: `FUN_8c0bcdd0` (@8c0bcdd0), called as `FUN_8c0bcdd0(dest, count, channels, file)` — the SAME function backs `ANGL` (`count=bone_count, channels=4`) and root motion (see below, different `count`/`channels`). For each of `bone_count` bones, exactly 4 channels (quaternion components, order assumed `qx,qy,qz,qw` to match existing struct field order — unverified since normalization holds for any permutation, but confirmed correct visually). **There is no per-bone translation channel at all** — child-bone translation must stay at the AOB's own bind-pose `3DTM` value; a reader that writes decoded "tx/ty/tz" into a bone's local matrix will destroy bone-length offsets (this was the actual root cause of the old 48-byte-record format's catastrophic pose distortion).

Each channel:
```
uint32 LE   n_entries
n_entries × {
  uint16 LE   header       (bit 15 = mode, bits 0-14 = start_frame)
  uint16 LE   end_or_unused
  payload:
    mode 0 (bit 15 clear, "RANGE"):   (end - start + 1) raw float32 LE values,
                                       one per frame in [start, end] inclusive
    mode 1 (bit 15 set, "COMPACT"):   exactly 4 float32 LE cubic-polynomial coefficients
                                       a0..a3; value(frame) = a0 + a1·dt + a2·dt² + a3·dt³,
                                       dt = frame - start, valid for frame in [start, end]
}
```

Validated byte-exact: decoding all bones × 4 channels of `WALK.AOA`/`STAND.AOA` lands exactly on the next real tag with zero misalignment; reconstructed quaternion `norm² ≈ 1.0000` at every sampled (bone, frame); a boundary-continuity check across ~140 RLE segment pairs matched within 0.05 for 93.5%, the remainder exactly explained by quaternion double-cover sign flips (`q`/`-q`, harmless under standard shortest-path SLERP). Broadened to the entire real corpus via `AOA_DEBUG=1`/`AOB_ANIM_DEBUG=1`: 904 clips parsed live in a real level (Jack + `ENEMIES.AHF` characters), 100% with a consistent `bone_count=23` across every character type — not coincidentally correct for one file.

**Root motion (`POSI`/`POS2`/`HGT_`)** — reading `FUN_8c0bcf24`'s own case bodies for these three tags found each one calls the identical `FUN_8c0bcdd0` decoder as `ANGL`, just with a different `(slot_count, channels)` shape instead of `ANGL`'s `(bone_count, 4)`: `POSI` → `(1, 3)`, `POS2` → `(2, 3)`, `HGT_` → `(1, 1)`. Byte layout confirmed (all 904 clips in the corpus sweep above show `pos_slots=2, height=yes` with zero exceptions); semantic meaning of the data (what `POS2`'s two 3-channel slots represent — world position? heading?) is **not** established, and no loader in this project applies it to gameplay/rendering yet, only parses it correctly enough to keep the tag stream aligned. (One real bug found and fixed in every implementation here: `POSI` — rare, only 2 occurrences project-wide — was originally mis-treated as a bare 0-byte marker, silently desyncing the tag stream in the rare clip that has one.)

#### `APOS` decides the `POSI`/`POS2` shape — and the paragraph above under-measured twice (2026-08-30, entry 438)

Two numbers in the paragraph above come from a corpus that was all one kind of clip (Jack + `ENEMIES.AHF`
characters), and both are wrong for the whole corpus:

* "`POSI` — rare, only 2 occurrences project-wide" — **171** files carry a `POSI` track.
* "all 904 clips show `pos_slots=2` with zero exceptions" — **89** files do not, and the shape is not a
  property of the tag at all.

`FUN_8c0bcf24`'s `POSI`/`POS2` cases (table indices `0x11`/`0x12`) are the only two in the whole switch
that `break` instead of `goto`-ing back to the tag loop, so they fall into the code *after* the switch:

```c
case 0x11: *rec = '\x01'; break;              /* POSI -> 1 slot  */
case 0x12: *rec = '\x02'; break;              /* POS2 -> 2 slots */
}                                             /* end of switch   */
if (apos_flag != '\0')
    *rec = (char)bone_count;                  /* <-- the override */
track = alloc((int)*rec << 5);
FUN_8c0bcdd0(track, (int)*rec, 3, file);      /* slots × 3 channels */
```

`apos_flag` comes from table index `9` (`APOS`), whose handler `FUN_8c0b88a8` reads the next 4 bytes and
compares them against a 2-entry string table, returning `1` only for the first entry. The two values that
occur in real files are `YES_` and `NO__`. So:

| `APOS` | `POSI` | `POS2` |
|---|---|---|
| `NO__` | 1 slot × 3 channels | 2 slots × 3 channels |
| `YES_` | `bone_count` slots × 3 channels | `bone_count` slots × 3 channels |

Corpus distribution over the 1158 character clips: `NO__`+`POS2` **898**, `NO__`+`POSI` **171**,
`YES_`+`POS2` **89**, and no `YES_`+`POSI` at all.

**Verified two ways.** Byte-exact: `DSO_HQ2_WINDOW_EXPLOSION_01.AOA` (`YES_`, 82 bones) decodes
`82 × 3 = 246` channels and lands exactly on its `HGT_` tag, while `ANGELAATBAR.AOA` (`NO__`, 22 bones)
decodes exactly `2 × 3 = 6`. Corpus-wide: `aoa_walk` over all `assets/**/*.AOA` went from **76 files
resyncing, 969 024 of 10 405 302 B unread (9.3 %)** to **0 files, 0 B** — every character clip now reads
end-to-end in both the 60 Hz and the 50 Hz block. The 89 `YES_` files split exactly as the arithmetic
predicts: 76 desynced, 5 have `bone_count == 2` (the old hardcoded 2 happened to be right), and 8 have
`bone_count == 1`, where the old reader asked for 6 channels, ran into the clamp at the next tag after 3,
and stayed aligned while silently leaving slot 2 zeroed.

A content check independent of alignment: `aoa_walk --norms` reconstructs every quaternion in the read
block and checks `norm² ≈ 1` — 2 807 872 keyframes, 99.95 % within 0.01, worst error 0.75 in
`GREY_STUMBLE_BACK.AOA`. Identical before and after (438), confirming this change did not disturb `ANGL`;
the 1369 outliers are a pre-existing, separate observation, not a result of this entry.

#### The runtime side, and what a non-unit quaternion means (2026-08-30, entry 439)

`FUN_8c0201e2(clip, dest, frame)` is the bone evaluator, and it independently re-confirms the whole
write-side layout above: it takes the track from `clip + 0x18` (the field `FUN_8c0bcf24`'s `DATA` case
allocates), loops `*(u16*)(clip + 8)` times (the `NUM_` bone count), and per bone calls the shared
segment sampler `FUN_8c020158` four times on `track + {4, 0xc, 0x14, 0x1c}` before stepping the track
by `0x20` — i.e. exactly the `4 × {u32 n; segment *segs}` per-bone record `FUN_8c0bcdd0` writes.
Output stride is `0x10`: one raw quaternion per bone.

`FUN_8c020158(channel, frame)` walks the segment list until `seg->end >= frame`, then either indexes
`data[frame - start]` (RANGE) or evaluates the cubic at `dt = frame - (h0 & 0x7fff)` (COMPACT). **The
frame index is an integer and there is no interpolation between frames** — the console plays exactly
one stored keyframe per animation frame. This port expands the same data into a dense per-frame array
and additionally SLERPs between adjacent frames, which is a deliberate smoothing addition for higher
refresh rates, not a correction.

**Nothing in this chain renormalizes the quaternion.** Disassembling the full sampler/evaluator/blend
range (`0x8c020158`–`0x8c020296`, `0x8c07e924`–`0x8c07f500`) finds no `fsqrt`/`fsrra` at all; of the
75 square-root sites in the whole `1ST_READ.BIN`, none is in `0x8c02xxxx` or `0x8c07xxxx`. The value
sampled from the track is used as-is. Two consequences, and they are worth keeping apart:

* **Polynomial drift is expected and harmless.** COMPACT mode fits each of the four components with an
  independent cubic, so exact unit norm is not even representable. Measured over all 1158 clips
  (`aoa_walk --norms`): 553 of 2 807 872 keyframes (**0.0197 %**) exceed `|norm² − 1| > 0.01`, worst
  case 0.1818 in `FX_FLATSCREEN.AOA`. The console lives with the same drift.
* **One shipped asset is genuinely broken.** `GREY_STUMBLE_BACK.AOA` encodes the constant quaternion
  `(0.5, 0, 0, 0)` — norm² `0.25` — on 24 of its 53 bones, in two symmetric runs (14–25 and 33–44),
  for all 34 frames. It is the only such file in the corpus, and the other 11 clips of the same
  `GREYWOLF.AOB` animate those same bones with proper unit quaternions. Fed through the standard
  quaternion→matrix formula this yields `diag(1, 0.5, 0.5)`: not a rotation but a squash, halving those
  bones' subtrees along Y and Z. Since the console does not renormalize either, **the Dreamcast shows
  the same defect** — this port reproduces it faithfully rather than papering over it, and no loader
  change was made.

#### The frame rate, settled: 30 fps NTSC / 25 fps PAL (2026-08-30, entry 440)

`(437)` left this open and `(439)` narrowed it to one question: the two takes are in a 5:6 ratio, which
is `60:50` and `25:30` alike, so what is the rate of one "frame"? It is not the display refresh. The
game presents a new frame every **second** vblank:

```c
FUN_8c0cdf20(mode, 1, vsync_count) {          /* mode setup, called only from FUN_8c04e7de */
    ...
    _kmSetDisplayMode(mode, 1, 1, 0);
    _kmSetWaitVsyncCount(vsync_count);
    ...
}
FUN_8c04e7de:  FUN_8c0cdf20(0x38, 1, 2);      /* VGA   */
               FUN_8c0cdf20(0x7a, 1, 2);      /* PAL   */
               FUN_8c0cdf20(0x31, 1, 2);      /* NTSC  */
               ... FUN_8c04c4d8();            /* == _kmSetWaitVsyncCount(2) again */
```

Every path passes `2`. `60 / 2 = 30`, `50 / 2 = 25`. The **only** `_kmSetWaitVsyncCount(1)` anywhere in
`1ST_READ.BIN` is inside `FUN_8c09e904`, the `.4XM` movie player (it builds the path
`"Scene\%s.4xm"`), which also forces `DAT_8c149f5c = 1` for the duration and restores both on exit —
an explicit, temporary exception that confirms the rule for everything else.

Independently, `FUN_8c016cec` picks the literals **30.0** (`0x8c016d2c`) and **25.0** (`0x8c016d34`)
from the same `DAT_8c149f5c` flag that selects the `.AOA`/`CANI` block, and stores `fps / 30` into
`DAT_8c147b38` — the same 1.0 / 0.8333 pair `FUN_8c04e7de` writes directly.

So: **character `.AOA` clips and `CANI` camera paths both play at 30 fps (NTSC/VGA) or 25 fps (PAL)**,
one stored record per presented frame. `aob_anim.c`/`src/aoa_loader.c`'s long-standing `fps = 30` was
right all along and is now proven rather than assumed; the `CANI` section's bolded "the rates are
60/50, not 30/25" is retracted, and `src/cani_loader.c`'s matching 2026-08-07 change — which had made
every scripted camera move run at double speed — is reverted.

**A cross-check that did not work, recorded so it is not retried.** `.ACM` cutscene tracks carry
frame timestamps and the matching `SCENE*.TXT` subtitle tracks carry second timestamps, so scoring
`|stamp/fps − nearest subtitle second|` should in principle discriminate. It does not: only 4 of the
60 `.ACM` files have both a non-zero timestamp and a subtitle track, giving 8 events, and the mean
distance is **3.83 s at 30 fps against 3.85 s at 60 fps** — a tie. Camera cuts simply are not obliged
to land on dialogue lines. The one suggestive data point (`E2_HQ_CUT01`'s `CACK` at frame 750 →
exactly 25.00 s, and its last subtitle line starts at `;00:25;`) is a single coincidence, not evidence.

### `.AIA` — real loader `FUN_8c0bdaac` (@8c0bdaac)

Single-clip container, format `IANI`. 5-entry tag table found as an isolated literal pointer array at vaddr `0x8c13dba0` (right next to the `.aia` extension string): `IANI VERS NUM_ DATA EOF_`. Unconditional structure, no format branching at all — a much simpler shape than `.AOA`:

```
IANI          (4-byte magic)
VERS          char[4]     ASCII version string, e.g. "0100"
NUM_
  uint16 LE   bone_count
DATA
  float32 LE[3]           world XYZ preamble (clip-level, not per-bone)
  bone_count × {
    float32 LE[4]         raw quaternion {qx, qy, qz, qw}, already unit or near-unit
  }
EOF_
```

This supersedes an old multi-branch heuristic (a "Format A" 16-byte-preamble/axis-angle guess, a "Format B" 12-byte-preamble/quaternion guess selected by matching total byte count, plus two more record-size fallbacks) that predates this ground-truthing pass — only "Format B"'s shape turned out to be real; the others never corresponded to an actual `FUN_8c0bdaac` code path. Validated byte-exact on real files (`STRAIGHT.AIA`, `JUMP.AIA`, 23 bones each): parsing lands exactly on `EOF_` with 0 leftover bytes, every quaternion has `norm² ≈ 1.0000`.

### `.AOA` camera-path variant — `CANI` blocks (ground-truthed 2026-07-17)

Files under `HEADHUNTER\CAMERAANIMATION\` (45 real examples in the cd1 corpus, e.g. `CAM_GAS_CUT11.AOA`, `CAM_ANGELAS_BOOK.AOA`, `CAM_E2_HQ_CUT02_01.AOA`) are also `.AOA`-magic files, loaded by a completely different, dedicated reader — **`FUN_8c037828`** (reached from `API[497]`/`load_camera_animation`), *not* `FUN_8c0bcf24` above. They still start with the `AOA_` 4-byte magic, but the block tag right after it is **`CANI`** ("CAMera ANImation"), not `ANIM`, and the 4-byte field between them (**corrected 2026-08-30, see (437): it is *not* always `0` in character clips — 773 of them carry a real skip distance**) is non-zero here (`0x982`/2434 in `CAM_GAS_CUT11.AOA`) — meaning a byte-naive reader that assumes the character-clip layout will desync immediately. Confirmed by hand-parsing real file bytes against `FUN_8c037828`'s decompiled read loop:

```
AOA_          (4-byte magic)
uint32 LE     non-zero in camera files (meaning not established — possibly a byte length/offset)
loop:
  char[4]     tag, compared against a literal 4-entry table -- found at vaddr 0x8c133984, the exact
              same "small run of pointers to short strings" search already used for the character
              .AOA/.AIA tag tables above: { "AOA_", "CANI", "EOA_", "EOF_" } (Ghidra's decompile of
              FUN_8c037828 dropped this table's stack-copy, the same "hidden by FPSCR/register-init
              noise" class of gap as the `model_instance+0x180` camera-FOV trace elsewhere in this
              doc -- recovered instead by scanning the raw ROM for the pointer run directly)
  "AOA_"  (local_124==0): reads 4 more bytes and, gated on a debug/build flag, calls a side function --
    never observed triggered in real files (both CAM_GAS_CUT11.AOA's blocks go straight from the
    outer AOA_ header to CANI with no repeated inner AOA_ marker); plausibly dead code inherited from
    sharing this dispatch shape with the character-clip reader, which does re-encounter bare markers
  "CANI"  (local_124==1, CANI's own repeat marker, observed at file offsets 8 and 2442 in
    CAM_GAS_CUT11.AOA):
    uint16 LE   record_count
    record_count × {
      float32 LE[3]   camera position, stored (X, Z, Y) -- see correction below
      float32 LE[3]   camera ROTATION in radians, (roll, pitch, yaw) -- see correction below
    }
  "EOA_"  (local_124==2, observed ending each record block at file offsets 2438/4464):
    ends this block, loop restarts (a file can contain multiple CANI record blocks back to back --
    CAM_GAS_CUT11.AOA has exactly 2: a 101-record block then an 84-record block. Parsed both fully:
    they are the SAME camera move, not two different tracks -- first and last (position, target)
    pairs match almost exactly between the two blocks (e.g. first record's position
    (25528.30, 15910.46, 711.32) and target (-0.0178, -0.1707, 1.4981) agree to 4+ significant
    figures in both blocks), just resampled at a different record count. 101/84 = 1.202, extremely
    close to 30/25 = 1.2 -- i.e. this reads as an NTSC take + a PAL take of the same cutscene
    camera move. **CONFIRMED and refined 2026-08-07: the rates are 60/50, not 30/25, and the
    selection code path is now known -- see the "Region selection" subsection below.** The
    "30fps/25fps" wording here is retained only to show what the ratio alone could and could not
    settle: 101/84 is equally consistent with 60/50, and the corpus cannot tell the two apart)
  "EOF_"  (local_124==3): ends the whole file (confirmed at file offset 4468 in CAM_GAS_CUT11.AOA)
  else: fatal error "ERROR: In Camera Animation file..." -- a strict, validated format
USRN / USRC / FIGG   trailing tags found AFTER EOF_ in the same file -- not in the 4-entry table
                      above, read as literal ASCII bytes at fixed offsets right after EOF_; matches
                      the same authoring-tool dev-metadata pattern already confirmed for `.AGD`'s
                      trailing USRN/USRC tags (developer username/computer name), not gameplay data,
                      not traced into any reader function this pass
```

#### Region selection — the header `uint32` decoded, and the rates corrected (2026-08-07)

The outer header's `uint32` at offset 4 was documented above as "meaning not established — possibly a byte length/offset". It is the **PAL skip distance**, and it has exactly one use in the whole engine. `FUN_8c037828`'s `AOA_` case reads it and then:

```c
if (DAT_8c149f5c == 0)                       /* 0 == 50 Hz */
    FUN_8c0a25e4(file, header_u32, 1);       /* whence 1 == relative seek */
```

`FUN_8c0a25e4` with `whence == 1` is a relative seek over the engine's 100 KB sliding read window. So on a 50 Hz console the loader skips the first `CANI` block outright and parses the second; on 60 Hz it reads the first and the following `EOA_` terminates the loop. **Exactly one block ever reaches memory** — this is not an optimization but the selection mechanism itself, since the runtime record at `0x8c205618` (stride `0x10`: `count`@0, positions@4, rotations@8, cursor@0xc) is overwritten by each `CANI` tag.

Verified byte-exact against the corpus: **in all 64 files, `8 + header_u32` lands precisely on the second `CANI` tag**, and every file has exactly 2 blocks with a length ratio between 1.2002 and 1.2143.

**The flag's polarity is settled three independent ways**, which matters because everything above hangs on it:

1. `FUN_8c04e7de` and `FUN_8c0cde44` both set `DAT_8c149f5c` from the Katana SDK's `syCblCheckBroadcast()`: return values `{0 NTSC, 2 PAL-M}` → `1`, `{1 PAL, 3 PAL-N}` → `0`. That grouping is exactly the 60 Hz / 50 Hz split of the four broadcast constants — PAL-M (Brazil) is 60 Hz and lands with NTSC, PAL-N (Argentina) is 50 Hz and lands with PAL. `FUN_8c15df68() == 0` (VGA) also forces `1`.
2. The `.SEQ` sound-sequence ticker reloads its countdown as `duration × 5` when the same flag is `0` and `× 6` otherwise (see this document's SEQ section) — the two branches are in a 5:6 ratio, which fixes the ratio of the two rates but not their absolute value. (Written here as "10 steps/second" on the assumption of 60/50; at the real 30/25 — see (440) below — it is 5 steps/second. The argument for the flag's polarity is unaffected.)
3. Here: `0` selects the *shorter* of the two takes, which is what a lower field rate needs.

**~~The rates are 60/50, not 30/25.~~ RETRACTED — see (440) below; the rates are 30/25 after all.** The player `FUN_8c037afc` consumes exactly **one record per call** — no interpolation, no time parameter, just `cursor++` and an end check against `count - 1`. Its only caller is `FUN_8c036950` (the camera-mode driver, which short-circuits its entire normal logic when `DAT_8c1488d0 != -1`), whose caller `FUN_8c04dc12` is the once-per-frame body — a flat list of subsystem ticks ending in a frame-counter increment. One record per displayed frame. Across the corpus the two takes then agree on duration to within a single frame (worst case 20 ms): `301 @ 60 Hz = 5.017 s` against `250 @ 50 Hz = 5.000 s`, `691` against `575` = 11.5 s.

#### Two rate takes in character clips too — the "pad" corrected (2026-08-30, entry 437)

The section above decoded the header `uint32` for the `CANI` camera variant and said it "has exactly
one use in the whole engine". It has two. The character-clip loader `FUN_8c0bcf24` does the same
thing, in case `0` of its own 23-entry tag table (`AOA_`):

```c
FUN_8c0a2388(&len, 4, 1, file);              /* the u32 right after AOA_ */
if (DAT_8c149f5c == 0)                       /* 0 == 50 Hz, same flag, same polarity */
    FUN_8c0a25e4(file, len, 1);              /* relative seek past take 1 */
```

So the same statement that was true of `.AOA` camera paths is true of `.AOA` character clips, and
this document's claim that the field is "always `0` in every character clip observed" was wrong —
it was read from too few files. Measured over all 1222 `.AOA` under `assets/`:

| shape | files | header `uint32` | blocks |
|---|---|---|---|
| `AOA_` + `ANIM` takes | 773 | non-zero | 2 (`…EOA_`, `…EOF_`) |
| `AOA_` + `ANIM`, single take | 123 | **0** | 1 (skip of 0 bytes — both rates read the same stream) |
| `AOA_` + `CANI` (camera paths) | 64 | non-zero | 2 |
| headerless, starts at `ANIM` | 262 | — | 1 (`1×ANIM, 0×EOA_, 1×EOF_` in all 262) |

`8 + header_u32` lands on a tag in **960 of 960** files carrying the magic.

**What the ratio does and does not settle.** Parsing every file twice (`aoa_walk --rates`) gives
770 pairs where take 2 has `round(frames × 25/30)` frames ±1 and **0** further off; the 388 pairs
with identical counts are exactly the 123 zero-length headers + 262 headerless files + 3 two-frame
clips where the rounding is a no-op. That pins the ratio at 5:6 — which is 60:50 *and* 25:30, so it
does not choose between them. `FUN_8c037afc`'s one-record-per-frame argument above settles 60/50 for
`CANI`; no equivalent has been read for the character-clip player, so `aob_anim.c`/`src/aoa_loader.c`
keep `fps = 30` unchanged rather than guess. If the character player also runs one keyframe per
displayed frame, every ported clip currently plays at half speed — that is the open question, not a
claim.

**Consequence for the port's completeness figures.** Entry (436) measured "5.5 % of all `.AOA` bytes
never read" against whole-file sizes, i.e. against a denominator that included the take nobody reads.
Bounded to the selected take the real figure is **9.3 %** (969 024 of 10 405 302 B). The same entry
recorded 913 files as having data after `EOA_` and labelled it "normal, no finding" — it was the
second take, and the label was a guess dressed as a result.

Worth being precise about what proved what: the **corpus cannot distinguish 60/50 from 30/25** — the ratio is scale-invariant, and reading the same files as 30/25 gives matching durations too, just doubled. Only the code settles it. A "the numbers fit" argument that fits two hypotheses equally well has not chosen between them.

**Port impact (fixed the same day)**: `src/cani_loader.c` divided the chosen block's key count by 30 or 25 to get the playback length, which would have run every cutscene camera move at exactly half speed. Now 60/50, and `cani_pick_block`/`cani_play_start`'s parameter is renamed `fps` → `hz` to match what it actually means. Latent rather than visible — nothing calls `cani_play_start()` yet.

#### Corrections and additions (2026-07-25, from implementing the parser)

Writing `src/cani_loader.c` and validating it against **all 41** real `CAMERAANIMATION` `.AOA` assets under `assets/` (41/41 parse byte-exact, landing on `EOF_` with only the trailing USRN/USRC/FIGG metadata left over) settled three things the writeup above had left open or wrong:

1. **The second Vec3 is a rotation, not an aim point.** The original text read it as "camera target/aim point (or second track)". Measured over all **60483 records** in all 41 files, the three components span `[-0.032, 0.125]`, `[-1.004, 0.550]` and `[-3.140, 3.140]`: roll is exactly `0.0` in 74.5% of records, pitch lies inside `[-π/2, +π/2]` in 100% of them, and yaw lies inside `[-π, +π]` in 100% of them — hitting `±3.140` exactly at the extremes, the signature of an angle wrapped to `[-π, π]`. An aim *point* would share the position's world-unit magnitude; these are four orders of magnitude smaller. So: **`(roll, pitch, yaw)` in radians**.

2. **The position triple is stored `(X, Z, Y)`, not `(X, Y, Z)`** — component 2 is height. Established by cross-referencing a camera file against the level it belongs to: `CAM_GAS_CUT01.AOA` starts at raw `(25867.84, 14348.43, 928.00)`, while live `API[18]`/`set_object_position` calls captured by instrumenting an actual run of that same gas-station level (`S22_GS`) place objects at `x≈24946..24962`, `y≈0..811`, `z≈15461..17732`. Component 1 matches the level's Z range and component 2 its Y range. Independently re-confirmed end-to-end: playing `CAM_GAS_CUT11.AOA` through the finished loader puts the camera at height `711.3`, inside that same measured Y range.

3. **The unknown 4-byte header field is a byte offset.** The original text recorded it as "meaning not established — possibly a byte length/offset". It is the offset of the `EOA_` tag terminating the **first** CANI block, minus 4 — equivalently `10 + first_block_key_count * 24`, a byte count measured from just past the magic. Verified by reading the tag actually sitting at `header_field + 4` in every file: `EOA_` in **41 of 41**.

Also strengthened: the NTSC/PAL two-take reading was originally supported by a single file (`CAM_GAS_CUT11`). It now holds across the whole corpus — **every one of the 41 files carries exactly 2 blocks**, with length ratios clustered tightly on 1.200–1.204 (i.e. 30/25).

**Now implemented** — `src/cani_loader.c` / `src/cani_loader.h`: parser, engine-convention conversion, shortest-arc angle interpolation, and a playback driver that walks the active camera along a path (installed via `camera_set_path_hook()`, so it runs inside `camera_update`'s `CAMERA_CINEMATIC` case without needing a new main-loop call site). `API[497]`/`load_camera_animation` resolves a path by name out of the current AHF into a 0x31-entry registry, matching the DC's own cap.

**Reachability caveat, stated plainly**: a corpus-wide scan found **zero `CALL_API 497` sites in all 297 real `.ASB` scripts**, so nothing in the shipped game currently triggers this through the script VM. That is consistent with — and is fresh evidence for — the existing hypothesis that the real trigger is the `.ACM` cutscene sequencer rather than an ASB call. The loader and playback driver are verified standalone (see above), but are not yet reachable in normal gameplay.

Note the earlier statement that `src/aoa_loader.c`/`sdk/external/aob_viewer/aob_anim.c` would silently fail or desync on a `CANI` file still stands — they are untouched and still assume the character-clip layout; `.AOA` files under `CAMERAANIMATION\` must go through `cani_loader.c` instead. Resolves `todo.md`'s "Scripted cinematic camera paths" row: the pre-authored cutscene camera system is real, has 45 ready-to-use real assets in the corpus, and its file format is now fully understood at the byte level, including the tag table and the 2-block (NTSC/PAL take) relationship — closing what was previously just a bare, unstarted row.

### Implementations

Ground-truthed independently three times over in this project, all now consistent:
- `sdk/external/aob_viewer/aob_anim.c` (`aob_aoa_parse`/`aob_aoa_parse_iani`) — the original ground-truthing pass, standalone `aob_viewer` tool.
- `src/aoa_loader.c` (`aoa_parse`/`aoa_parse_iani`) + `src/object.c` (`kf_to_matrix`, no longer writes bone translation) — the real game.
- `tools/blender_import/aoa_reader.py` (pure Python, no `bpy` dependency, reused by `tools/dump_aoa.py`) — the Blender importer.

### Not yet resolved

`fps` is not encoded anywhere in either format (every loader above defaults it to a constant 30 — affects playback speed only, not pose correctness). Root motion's semantic meaning (see `POSI`/`POS2`/`HGT_` above) is parsed but unapplied everywhere. `bone_count` from `NUM_` is always the *complete* skeleton for the bones that get keyframe data — a model's total node count can be larger (e.g. `JACKHALFACTION.AOB` has 56 nodes, `bone_count=23`), but the extra nodes are independent sub-objects (weapon/prop submeshes with `parent=-1` in the node hierarchy), not un-animated skeleton bones; this was briefly misdiagnosed as a coverage gap and corrected the same session.

Reference: `FUN_8c0bcf24`/`FUN_8c0bcdd0`/`FUN_8c0bdaac` (Ghidra, `1ST_READ.BIN`); PC-port loaders as listed above; `AGENTS.md`'s "`aob_viewer`: weapon visibility toggle (H) + live skeletal animation (M)" section for the full investigation narrative.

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
  uint16 LE   surface_mask   NOT an id — a packed word, see "The leaf surface_mask" below.
                              Lands at offset +0x18 in the runtime record (and +0x2a in the
                              projectile-impact record, same layout).
  uint8       zone_id        the leaf's zone (what FUN_8c045818 returns at +0x1c; events 9/10/0x17/
                              0x1a/0x1b/0x23 carry it). CORRECTED (705): this used to read "flag_c,
                              combined with a caller-supplied force parameter (always 0 from the one
                              traced call site)". The force parameter is real but not always 0:
                              `FUN_8c0433bc` does `if (force) { if (zone == 0) zone = 1; flags |= 8; }`,
                              and of the six `FUN_8c043124` callers API[226] (`FUN_8c02503c`, trigger
                              tree) and API[464] (`FUN_8c02894c`, AI trigger tree) pass 1 -- so an
                              unnumbered box in a TRIGGERS tree IS zone 1 (every LICENCE_* exit).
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

#### The layout above is byte-exact over the whole corpus (2026-08-31, entry 468)

`tools/act_probe.py` re-reads a `.ACT` from this spec alone, independently of `src/act_loader.c`,
and prints bytes consumed against file size. Over **all 564 `.ACT` files: 564 read to the last
byte, 0 with a remainder, 0 parse errors** — every node count matches its declared header value.
So there is no unread tail, no undiscovered section, and a "the loader dropped something" answer
can be ruled out without starting the game. The tool also takes `--at X Y Z` and lists every
polygon whose XZ outline contains that point, with its Y and material — sharper than the runtime's
`nearest_walkable_centroid()`, which is XZ-only and will return a polygon from another storey.

#### The leaf `surface_mask` — material index + collision category mask

The field this doc used to call `material_id?` is two fields in one u16:

```
bits 0..5    material index      (reads use & 0x3f; one write site uses & 0xf)
bits 4,5     never set in any real file — see the measurement below
bits 6..15   collision category mask  (& 0xffc0 everywhere)
```

**The ROM writes it in exactly that shape.** `FUN_8c07a23c` registers a dynamic object's collision
record with `*(u16*)(rec + 0x2a) = source_material & 0xf | 0xffc0` — material in the low nibble,
*every* category enabled. And the query is a mask intersection, not an equality:

```c
(surface_mask & query_mask & 0xffc0) != 0      /* FUN_8c11658c, FUN_8c1166ac,
                                                  FUN_8c116800, FUN_8c116980,
                                                  FUN_8c042304, FUN_8c0428c4 */
```

The caller supplies `query_mask` in its result struct at **+0x28**; `FUN_8c0988c0` passes `0xffc0`
("hit anything"), and the raycast dispatcher `FUN_8c046e96` **forces `0x100`** for its mode 5, the
mode both blast-damage line-of-sight probes use (`FUN_8c06f978`, `FUN_8c06fb7c`).

> **Narrowed (2026-08-12, `todo.md` (194))**: that `0x100` store is on mode 5's **miss** path only —
> the static tree is queried with the caller's own mask first, and only the dynamic-object fallback
> runs with `Hero` alone. The whole `+0x28`/`+0x2a` pair, and the rest of the `0x2c`-byte hit record
> they live in, is laid out under "The two query dispatchers, and the 0x2c-byte hit record" below.

**Corpus measurement**, 564 `.ACT` files, 239 684 leaves:

| | |
|---|---|
| bits 4 and 5 | set in **0** leaves — a hard boundary, so the material really is a small enum |
| material values seen | 0, 1, 2, 3, 5, 6, 7, 8, 9, 11, 12 (0 and 2 dominate, ~69 k each) |
| bits 6..13 | 34 k – 164 k leaves each — all eight in normal use |
| bits 14, 15 | 444 and 391 leaves — real but rare |

Eight commonly-used bits is exactly the number of **collision categories the developers' own debug
menu lists** (`COLLISION OPTIONS MENU`, `0x8c13595d`): `Hero`, `Enemies`, `Sound`, `Shot`,
`Visibility`, `Decal`, `Camera`, `Ground` (plus a `Mute Sound` row that is a global, not a
category).

#### The eight category bits, assigned

Every raycast site fixes its query mask a few instructions before the call. Collecting all of them
across the decompiled corpus gives one constant per caller, and the callers are already identified
work — that is what names the bits:

| bit | mask | category | evidence |
|---|---|---|---|
| 6 | `0x40` | **Sound** | `FUN_8c0d5c20`, inside the 0x5c-stride positional-audio emitter pool at `0x8c2c1928` (the pool `FUN_8c0d5de8` plays from): distance + occlusion raycast + radius compare. **Fully decoded 2026-08-26** — it returns an *audibility score* for one emitter at one listener: `0` if a `0x40` surface blocks the segment (`FUN_8c046e96`, mode 1) or if `d >= inst+0x20`, else `gain × (1 − d / max_dist)` (`0x8c0d5ca0`–`0x8c0d5cb6`). Its one caller `FUN_8c0d5cec` picks the highest-scoring emitter **owned by the player** (`_DAT_8c25abac`) and returns its position; `FUN_8c01e494` thresholds that at `0.33`. That whole chain is **dead code in the shipped build** — `FUN_8c01e494`'s address occurs nowhere in the ROM as a 4-aligned literal and no `bsr`/`bra` in range targets it (control: the same scan finds 4 real `bsr` sites for `FUN_8c0d2a3a`). So the live hearing mechanism is only the event-driven one below. Also `FUN_8c05cbbe`/`FUN_8c05cd38`, i.e. an enemy asking whether it can *hear* something — **byte-confirmed 2026-08-14** (`todo.md` (228)): both write the literal `0x40` into their query record at `+0x28` (`0x8c05cc4c`, `0x8c05cd98`) right before calling `FUN_8c046e96`, so this row no longer rests on behaviour alone. |
| 7 | `0x80` | **Camera** | set on **100 % of the leaves in all 81 `_cam` files**, minimum 1.00 — no other bit is universal in any layer. |
| 8 | `0x100` | **Hero** | `FUN_8c1114dc` (player-controller range) queries `_col` with it. Also what raycast mode 5 falls back to for blast line-of-sight. |
| 9 | `0x200` | **Enemies** | `FUN_8c01e384` queries `_col` with it and is called from `FUN_8c059384`, in the enemy-manager module. |
| 10 | `0x400` | **Visibility** | six enemy sight checks against `_dec` (`FUN_8c019598`, `8c01bce0`, `8c01dfe8`, `8c01f6b8`, `8c07ba44`, `8c0b4d9c`). |
| 11 | `0x800` | **Ground** (name by elimination) | **Corrected 2026-08-26 — there IS a direct call site.** `FUN_8c0d2a70`, the positional-audio spatialiser, writes the literal `0x800` into `+0x28` of *both* occlusion hit records (`0x8c0d2cfc` and `0x8c0d2d26`) before its two `FUN_8c0470da` calls. The bit is therefore what sound occlusion asks for — measured as selective, not universal: 311 of 790 leaves in `E2_HQ_2`, 141 of 2615 in `E2_HQ_3`. That leaves the *name* "Ground" resting on elimination alone, and now with evidence pointing elsewhere. Note this is **not** the same query as row 6: the audio module uses two different masks for two different questions — `0x40` in `FUN_8c0d5c20` (mode 1, first-hit `FUN_8c046e96`, a boolean "anything in the way") and `0x800` here (mode `0x8002`, nearest-hit `FUN_8c0470da`, twice, to measure thickness). See `todo.md` (385)/(387). |
| 12 | `0x1000` | **Shot** | eight sites, all projectile: weapon fire `FUN_8c10ee2c` (the confirmed fire-button path) and both blast-damage probes `FUN_8c06f978`/`FUN_8c06fb7c`. |
| 13 | `0x2000` | **Decal** | `FUN_8c0d8410` (projectile impact) only spawns a bullet hole when it is set, and picks the decal type from `surface_mask & 0xf` (material 2/12 → `_DAT_8c2ce9a4`, 9 → `_DAT_8c2ce99c`, 7/11 → `_DAT_8c2ce9a0`, 6 → `_DAT_8c2ce9a8`, 8 → `_DAT_8c2ce9ac`, else no decal). `FUN_8c10ee2c`'s second query asks for `0x3000` = Shot|Decal in one go. |

**Bit 14 (`0x4000`) = "notify my scripts when something hits me".** It is not one of the menu's eight
categories, it is a callback flag, and it is set on only 444 leaves corpus-wide — the right order of
magnitude for a handful of scriptable surfaces per level. `FUN_8c116800`/`FUN_8c116980` require it in
**both** the query mask and the hit surface's mask, and then dispatch script event `0x12` — not to
the global broadcast array, but to the script list attached to the **hit object** (`obj + 0x18c`,
count `obj + 0x1e0`, the per-object `MAX_SCRIPTS` array from `Script.h`). `arg0` is the hit object,
`arg1` is the surface's own material index (0 when the object has no material record).

Bit 15 (`0x8000`, 391 leaves) is still unexplained.

#### The material index, partly named

The low nibble reaches script code as event `0x12`'s `arg1`, and two real scripts switch on it.
`DECOY.ASB` (the thrown decoy, shipped into 68 level directories) resolves three sounds at init —
`Weapons\ShellWood` → slot 68, `Weapons\ShellConcrete` → 72, `Weapons\ShellMetal` → 76 — and its
`0x12` handler picks between them purely by material:

```
if (speed(arg0) > 5.5) {
    if      (arg1 == 6)  play slot 68   /* ShellWood     */
    else if (arg1 == 7)  play slot 76   /* ShellMetal    */
    else                 play slot 72   /* ShellConcrete */
}
```

So **material 6 = Wood, material 7 = Metal**, and Concrete is the catch-all. `DSO_GRENADE.ASB` tests
the same two values. This is corroborated from a second direction by the bullet-decal selector in
`FUN_8c0d8410`, which gives 7 and 11 the same decal (a metal and a metal variant) while 6 gets its
own. Material 2 is the second most common value in the whole corpus (69 255 leaves, just behind 0's
69 095) and shares its decal with 12 — consistent with Concrete, not confirmed. The menu lists five
materials (`No Material`, `Concrete`, `Wood`, `Metal`, `Glass`); as with the category bits, the menu
order is **not** the enum order.

This closes the chain end to end: `.ACT` leaf `surface_mask` bits 0..3 → event `0x12` `arg1` → the
per-material impact sound the script plays.

#### The material index, now five values named and the enum's own writer found (2026-08-11)

The paragraph above closed at "material 6 = Wood, 7 = Metal, Concrete is the catch-all", with
material 2 "consistent with Concrete, not confirmed". Two more directions closed it further.

**Direction 1 — the engine's own per-material impact sound.** `FUN_8c0d8410` does not only pick a
decal; further down the same body it plays a specific slot of sound group `0x21`
(`0x8c240108`, registered as `Misc\PunchGun`, `PunchGun2`, `Weapons\ConcreteImpact1`,
`MetalImpact1`, `FleshImpact1`, `GlassImpact1` — see this document's sound-group-cache section),
through `FUN_8c0d6462(pool, slot, …)`, which takes an **explicit** slot rather than the random pick
`FUN_8c0d6228` does:

| material | slot | sample | extra |
|---|---|---|---|
| `2` | 2 | `Weapons\ConcreteImpact1` | cooldown +5 frames |
| `7` | 3 | `Weapons\MetalImpact1` | cooldown +5 |
| `11` | 3 | `Weapons\MetalImpact1` | **plus** a looping `.SEQ` from `_DAT_8c240164`, if set |
| `9` | 5 | `Weapons\GlassImpact1` | cooldown +5 |

Slot 4 (`FleshImpact1`) is played from two other sites in the same function, gated on a hit-object
test rather than on the material — bodies are not surfaces.

So **material 2 = Concrete** is now named by the engine, not inferred, and **material 9 = Glass** has
a number.

**Direction 1b — and the hit-FX selector does exist after all.** `FUN_8c0d82ee(obj, material)` is a
plain if-chain returning one instance out of the five 15-slot pools the same loader preallocates
(`FUN_8c0d7d3c`), advancing that pool's own round-robin cursor via `FUN_8c123c94(cursor, 15)`:

| material | pool | asset |
|---|---|---|
| `7` | `0x8c2ce870` | `ParticleSystem\Metal_Hit_FX` |
| `2` | `0x8c2ce8ac` | `ParticleSystem\Concrete_Hit_FX` |
| `6` | `0x8c2ce8e8` | `ParticleSystem\Wood_Hit_FX` |
| `9` | `0x8c2ce924` | `ParticleSystem\Glass_Hit_FX` |
| `11` | `0x8c2ce960` | `ParticleSystem\SmokeBurst` |

This is the strongest of the three sources, because it names the material with an **asset name**
rather than a slot number: `9` → `Glass_Hit_FX` directly. It also separates `11` from `7` for the
first time — they share a decal and an impact sound, but `11` emits smoke rather than sparks, which
together with its `Lab\LBCold2` loop and its lab/ship/sewer-corridor distribution reads as venting or
cold pipework rather than plain metal.

> **Retracting a claim made in this same section earlier the same day.** It said the site indexing
> the five FX pools "was not found" and that the pools "have exactly one accessor, a round-robin
> cursor bump, which selects nothing". That accessor *is* the selector. The mistake was mechanical:
> the pools' only non-init reference is a literal pool at `0x8c0d83ec`, so the window disassembled
> started at `0x8c0d8340` and showed only the chain's tail — the `cmp/eq #7` / `#2` / `#6` / `#9` /
> `#0xb` tests all sit before it, and the function actually begins at `0x8c0d82ee`, which Ghidra had
> decompiled and named all along. **Pick the disassembly window from the function start, not from the
> literal that led you there** — a literal pool sits *after* the code that uses it, so working
> backwards from a literal lands mid-function by construction.

**A systematic sweep for further material dispatches came up empty, and that is a result.** Scanning
the whole image for a compact window containing `cmp/eq #imm,r0` against ≥3 of the *distinctive*
material values `{6,7,9,11,12}` (the low values 0-3 are the commonest integers in any code and swamp
the signal) gives 15 candidates in game code. Three are the real ones — `FUN_8c0d82ee` and the two
chains inside `FUN_8c0d8410`. The other twelve were each identified and rejected by name: camera
creation (`FUN_8c0326fc`, its own "Can't create any more cameras" error), the disc-check screen
(`FUN_8c04e48a`), animation registration (`FUN_8c0bd5f8`, "Unknown ID"), the AOB face-tag parser
(`FUN_8c0b8f2e` — a 15-entry tag table, the compared value is a tag index), weapon ID at
`obj + 0x1ac` (`FUN_8c1022c8`, `FUN_8c10ee2c`, both grouping `{5,6}` and `{7,8,9}`), a state byte
(`FUN_8c030d58`) and the transition mode (`FUN_8c0b5738`, via the confirmed `FUN_8c073980` getter).
So materials `1`, `3` and `8` are not distinguished anywhere in the engine — `8` gets a decal and
nothing else, `1` and `3` get nothing — which is why no behaviour can name them.

> The `and #0xf`-nearby test that suggested itself as a filter is worthless: **all three known
> dispatches fail it**, because they receive the material as a parameter that the caller has already
> masked. Worth stating because the failure was caught only by keeping the known cases in the
> candidate list.

**Direction 2 — the enum has a writer, and it is an ASB API.** The footstep banks are gated by a
13-slot `uint32` block at `0x8c240168`, cleared per level by `FUN_8c074160` (`API[374]`) with
`memset(0x8c240168, 0, 0x34)`. **13 slots is exactly the observed material range 0..12.** Its only
writer is `FUN_8c076fc4(index, value)` — four instructions, `*(0x8c240168 + index*4) = value` — whose
only caller is `API[378]`, i.e. **level scripts choose which materials this level has**:

```
API[378](material, tier)     tier 1 = the full 7-variant sample set
                             tier 2 = the cheap 2-variant set
```

Because the store is indexed, **no individual slot has a literal reference anywhere in the image**,
which is why earlier passes that grepped for consumers of `_DAT_8c240170`/`0x8c240180`/… found only
the readers and concluded the flags were never written.

Scanning the 456 shipped `.ASB` files (duplicates included, so a level's call appears once per
level) gives 119 call sites, and **every count matches the sample files that level actually ships**,
measured independently from the asset tree:

| call | sites | matching shipped assets |
|---|---|---|
| `(2, 1)` | 68 | all 68 levels with a `SAMPLES/WALKSOUNDS/JACK/` dir ship 7 concrete samples |
| `(7, 2)` | 28 | 28 levels ship 2 metal samples |
| `(6, 2)` | 16 | 16 levels ship 2 wood samples |
| `(5, 1)` | 3 | `S37_39_MALL_SEWER`, `S37_39_MALL_SEWER_B`, `SXX_MALL_SEWER` — the only 3 levels with water samples, 4 each |
| `(7, 1)` | 1 | `SXX_LAB_DOME_BOSS` — the only level with 7 metal samples and no concrete |
| `(11, 1)` | 3 | `S27_HQ_3`, `S48_HQ_3`, `SXX_LAB_FOYER` — registers `Lab\LBCold2` |

Five independent exact agreements between script argument and shipped asset. **Material 5 = Water**,
and the slot positions of the already-known concrete/wood/metal flags (2, 6, 7) are their own
material values, so the block is material-indexed rather than merely parallel.

The enum as it now stands:

| value | leaves | name | evidence |
|---|---|---|---|
| `0` | 69 095 | No Material | most common value; no decal, no sound |
| `1` | 161 | — | no decal, no sound |
| `2` | 69 255 | **Concrete** | `API[378](2,1)` in all 68 levels; `ConcreteImpact1`; decal shared with 12 |
| `3` | 8 | — | no decal, no sound |
| `5` | 143 | **Water** | `API[378](5,1)` in exactly the 3 levels with water footsteps |
| `6` | 27 123 | **Wood** | `DECOY.ASB`; `API[378](6,2)` ×16; own decal |
| `7` | 64 628 | **Metal** | `DECOY.ASB`; `API[378](7,·)` ×29; `MetalImpact1`; own decal |
| `8` | 4 218 | — | own decal, no sound |
| `9` | 2 059 | **Glass** | `ParticleSystem\Glass_Hit_FX` by name; `GlassImpact1`; corpus distribution |
| `11` | 2 992 | metal variant, venting | shares 7's decal + impact but emits `SmokeBurst`, not `Metal_Hit_FX`; `Lab\LBCold2` loop in 3 levels |
| `12` | 2 | concrete variant | shares 2's decal, no sound |

**Glass corroborated a third way, from geometry.** Counting leaves per level over all 564 `.ACT`
files, material 9's top levels are `SXX_LAB_FOYER` (281), `SXX_LAB_CORRIDOR` (171), `SXX_LAB_DOME`
(168), `S41_46_BANK` (168), `SXX_LAB_OUTDOOR` (167), `S37_39_MALL_SHOP` (141) — glazed foyers, a
bank, a shop window. Material 11's are `SXX_LAB_CORRIDOR` (864), `SXX_SHIP_MAIN_F4` (733),
`SXX_LAB_FOYER` (290), `SXX_LAB_ELEVATOR` (289) and the two sewers, consistent with `Lab\LBCold2`'s
own name and with the earlier measurement that 31.4 % of material-11 leaves carry `flag_b`.

Water is the interesting outlier: only 143 leaves corpus-wide, 142 of them in `S28_30_HQ_4` and none
at all in the three sewer levels that enable the water footstep bank. So a level's material set is
**not** derived from its collision geometry — the script declares it, which is exactly why water,
a surface you walk through rather than into, needs no `_col` leaves to have footsteps.

#### There are FIVE `.ACT` trees per level, not three

`todo.md` entry 22 documented three (`_col`/`_dec`/`_cam`). Two more are loaded from a different
directory, and the debug menu names all the kinds — `Render Triggers`, `Render AI Triggers`,
`Render Map Triggers` (`TRIGGER MENU`, `0x8c135304`) next to `Render Static Collisions` /
`Render Dynamic Collisions` (`COLLISION OPTIONS MENU`).

| API | path prefix | handle | on disc | script args |
|---|---|---|---|---|
| 218 | `Collisions\` | `DAT_8c148cb8` | `COLLISIONS/*_COL.ACT` | `"<Level>_col"` |
| 220 | `Collisions\` | `DAT_8c148ce0` | `COLLISIONS/*_DEC.ACT` | `"<Level>_dec"` |
| 221 | `Collisions\` | `DAT_8c148ce4` | `COLLISIONS/*_CAM.ACT` | `"<Level>_cam"` |
| **226** | `Triggers\` | `DAT_8c148cbc` | `TRIGGERS/*.ACT` (73 files) | 83 sites, plain names |
| **464** | `Triggers\` | `DAT_8c148ce8` | `TRIGGERS/*_AI.ACT` (37 files) | 38 sites, **every resolved name ends `_AI`** |

The `Collisions\` prefix appears three times in the ROM and `Triggers\` twice — one literal per
loader, which is how the pair was found. Both trigger loaders pass `1` as `FUN_8c043124`'s third
argument where the collision loaders pass `0`. A sixth kind, the per-floor **map** trees under
`MAPS/*.ACT`, is an *array* — `(&DAT_8c148cc0)[DAT_8c14d790]`, loaded by API[295]/API[565].

#### The trigger driver `FUN_8c04ec14` and its six events

Called once per frame from the main loop `FUN_8c04efe0`, this is the whole trigger system. Every
event goes to every script in the global broadcast array (`DAT_8c295eac`, count `DAT_8c151d3c`) via
`FUN_8c0dc278(script, event, arg0, arg1)`.

| event | fires | arg0 | arg1 |
|---|---|---|---|
| `9` | player's zone in the **trigger** tree is non-zero — **every frame** | zone id | 0 |
| `10` | player's trigger zone changed away from a non-zero one | *old* zone id | 0 |
| `0x17` (23) | player's zone in the **AI trigger** tree is non-zero, every frame, gated on `DAT_8c14b498 & 0x20` | zone id | 0 |
| `0x1a` (26) | an **enemy** is in a non-zero trigger zone — every frame, per enemy | zone id | enemy record |
| `0x1b` (27) | an enemy left its trigger zone | *old* zone id | 0 |
| `0x23` (35) | the active **map** tree's zone changed | zone id | 0 — sent to broadcast target `-4`, not the array |

The enemy half walks all `DAT_8c14b0cc` slots of the `0x4d3c`-stride enemy array at `DAT_8c14b0bc`,
classifies each live one's position (`enemy + 0x5c`) against the **same** tree the player uses, and
keeps the previous zone per slot in a parallel array at `_DAT_8c23054c`. Zone id `0xff` is reserved:
the player entering it sets `_DAT_8c2e1d6c`, the same flag API[245] sets directly.

**Not ported**: events `0x1a`/`0x1b`. The port dispatches 9/10/0x17 but has no enemy-side trigger
pass at all, so scripts that react to an enemy walking into a zone never fire.

#### Cross-check: the assignment predicts each layer's contents

The three `.ACT` layers are queried by disjoint mask sets — `_col` only ever with `0x40`/`0x100`/
`0x200`, `_dec` only ever with `0x400`/`0x1000`/`0x3000`, never mixed. If the bits above are right,
each layer's leaves should carry the bits its own queries ask for. Median share per file:

| bit | category | `_col` | `_dec` | `_cam` |
|---|---|---|---|---|
| 7 | Camera | 0.79 | 0.40 | **1.00** (min 1.00) |
| 8 | Hero | **1.00** | 0.55 | 0.82 |
| 9 | Enemies | **0.99** | 0.54 | 0.77 |
| 10 | Visibility | 0.44 | **0.83** | 0.25 |
| 12 | Shot | 0.62 | **0.95** | 0.34 |
| 13 | Decal | 0.28 | **0.94** | 0.22 |

The prediction holds on every row. **This also names `_dec`**, which
`todo.md` entry 22 deliberately left unnamed for want of a traced consumer: it is the
**visibility / shot / decal surface tree** — the fine, render-accurate geometry a ray tests against —
as opposed to `_col`'s coarse character-movement hull. Three further facts agree without being
derived from this one: `_dec` has 1.49× `_col`'s polygon count at the median (up to 10.6×), its
handle `DAT_8c148ce0` is the tree 16 of 22 raycast sites use, and the 14 levels that load no `_dec`
at all are exactly the pure bike-riding levels — the ones with no shooting, no enemy sight cones and
no bullet holes.

Open question, deliberately left as a question: `flag_a` is `1` on all but a handful of leaves
per level (a few dozen across a whole corpus) and `flag_b` is set on 0–10 % of leaves depending on
the level. Neither correlates obviously with the layer. Not named.

Post-load, each polygon additionally gets a **computed** (not stored) normal + plane distance written into its runtime record (`FUN_8c04370c`): scans vertex triples for the first non-degenerate cross product (`FUN_8c0a7968`, `FUN_8c011508` = normalize) to get the normal, then derives `D` from the normal and the polygon's first vertex.

**Correction (2026-08-12, `todo.md` (191)): `FUN_8c0a7968` is not the cross product** — read from the opcodes it is 39 instructions with **zero** `fmul` and three `fsub` pairs, i.e. a vec3 **in-place subtract** (`dst -= src`), the sibling of the already-documented `FUN_8c0a78f0` (`dst += src`). The cross product in this chain is **`FUN_8c0a7a78(out, a, b)`**, which computes `out = a × b` in standard order. Note the engine carries a *second* cross-product helper with a different convention: `FUN_8c096814(a, b, c, out)` computes `out = (c − b) × (a − b)` — three points with `b` as the apex, and in `v × u` order, not `u × v`. Plane normals come from `FUN_8c0a7a78`, the polygon-containment edge test from `FUN_8c096814`; they are never compared with each other, so the differing conventions do not conflict. Also resolved along the way: `FUN_8c0114ac(a, b)` is a Vec3 dot product implemented with the SH-4 `fipr` instruction (result in `fr7`).

Traversal (`FUN_8c04366c`, recursive): starting at node 0, if the node's leaf flag is clear, recurse into `left`/`right` child indices when not `-1`; if set, iterate the leaf's polygon records. Node array base + `child_index * 0x20` gives the child node's address — a flat array, not pointer-linked.

**The overall picture is now complete end-to-end**: load (`FUN_8c043124`/`FUN_8c0433bc`) → static-mesh collision BSP (shared point pool, polygons of `n` points each, grouped into leaves, split-plane internal nodes) → real spatial query (`FUN_8c045f7c`, segment/ray-vs-tree, recursive, pruned by child presence — see below). Remaining open detail: the exact plane-side pruning arithmetic and per-polygon ray-intersection math inside `FUN_8c045f7c` weren't transcribed (991 lines of FPU-heavy code), and the two unlabeled leaf flag bits / material-id field are still unlabeled — cosmetic gaps, not structural ones.

**Dead end, noted to save future re-tracing**: `FUN_8c0470da` (reached from the sound-emitter dispatcher, `FUN_8c0d2a70`, with the `.ACT` tree handle `DAT_8c148cb8` as its first argument) is *not* a tree query — it's a generic shape-vs-shape collision test (dispatches on a shape-type nibble to sphere/capsule/box test functions like `FUN_8c045f7c`/`FUN_8c046664`/`FUN_8c116800`/`FUN_8c116980`). The tree handle is only consulted as an optional extra distance-refinement reference at the very end (`if (*(int*)(handle) != 0) { switch on the shape test's result, refine via FUN_8c01155a distance checks }`), not traversed.

> **RETRACTED in full (2026-08-12, `todo.md` (194)).** Every clause of that paragraph is wrong.
> `FUN_8c0470da` **is** a tree query — the *second* query dispatcher, sibling of `FUN_8c046e96`,
> with the identical signature `(tree, start, end, mode, out_record)` and the identical mode word
> (`mode & 0xffff7fff`, bit 15 as a separate flag). It passes its `tree` argument straight into
> `FUN_8c045f7c`/`FUN_8c046664` as *their* tree argument, together with `*(u32*)(tree + 0xc)` as
> the stack-passed root node — exactly as `FUN_8c046e96` does, two paragraphs below. There is no
> "shape-type nibble": that was the mode word. `FUN_8c045f7c`/`FUN_8c046664` are not
> "sphere/capsule/box test functions": they are the two tree walkers this very page documents.
> The `FUN_8c01155a` distance work at the end is real, but it is the **nearest-hit arbitration**
> (see below), not a refinement of a shape test; and `if (*(int *)(puVar4 + 0xc) == 0)` tests the
> **out-record pointer** for `NULL`, not a dereference of the tree handle. The whole reading came
> from mistaking a stack-passed 5th argument for `param_1`.

#### The two query dispatchers, and the 0x2c-byte hit record

Both dispatchers take `(tree, start, end, mode, out_record)` — five arguments, the fifth
stack-passed, which is why Ghidra shows only four. `mode & 0xffff7fff` selects a geometry source
combination; bit 15 is an independent flag (see below). Any other mode value returns 0 without
touching anything.

| | `FUN_8c046e96` (24 call sites) | `FUN_8c0470da` (8 call sites) |
|---|---|---|
| policy | **first hit wins** — short-circuits | **nearest hit wins** — runs every phase, then arbitrates |
| return | `0`/`1` | a **bitmask**: `1` = static, `2` = dynamic, `4` = `FUN_8c07a23c` source, so `3`/`5`/`6`/`7` are multi-source hits |
| modes handled | 1, 2, 3, 5 | 1, 2, 3, 4 |
| static phase | mode 1 → `FUN_8c045f7c`; modes 2/3/5 → `FUN_8c046664` | mode 1/3 → `FUN_8c045f7c`; modes 2/4 → `FUN_8c046664` |
| dynamic phase | `FUN_8c11658c` (bit 15 clear) / `FUN_8c1166ac` (set) | `FUN_8c116800` / `FUN_8c116980` — the pair that also **fires event `0x12`** at the hit object's own script list |
| record use | writes the caller's record **directly** in every phase | gives each phase its **own** stack record (`-0x44`, `-0x70`), then block-copies the winner out |

`FUN_8c0470da`'s arbitration is the part worth having: with `hits == 3`/`5`/`6`/`7` it measures each
candidate's hit point against the segment **start** via `FUN_8c01155a` (point distance) and copies
the closest into `out_record`. With `out_record == NULL` it skips all of that and just returns the
raw bitmask — i.e. it doubles as a cheap "which categories of thing are in the way" probe.

**The hit record is `0x2c` bytes.** Confirmed by size (`FUN_8c0470da`'s two local records sit at
`-0x70` and `-0x44`, exactly `0x2c` apart) and by four independent writers agreeing on the offsets
while writing them in **different orders** — which is what rules out a coincidence of offset
arithmetic:

```
+0x00  float[3]  hit point            (written by a 12-byte block copy, FUN_8c123e20)
+0x0c  float     hit normal x
+0x10  float     hit normal y
+0x14  float     hit normal z
+0x18  float     the hit plane's D  (FUN_8c045f7c) / a distance (FUN_8c042304, FUN_8c07a23c)
+0x1c  int32     1 = geometry hit; 0 = object hit, in which case +0x20/+0x24 are meaningful
+0x20  ptr       IN: what to exclude (see bit 15)  ·  OUT: the object that was hit
+0x24  ptr       OUT: the hit object's collision sub-record (its +2 is that record's surface mask)
+0x28  uint16    IN: the caller's query category mask, tested as (leaf & query & 0xffc0) != 0
+0x2a  uint16    OUT: the hit surface's whole packed surface_mask (material + categories)
```

Writers: `FUN_8c045f7c` (`+0x00`,`+0x0c`..`+0x18`,`+0x1c`=1,`+0x2a`), `FUN_8c042304`
(`+0x1c`=0,`+0x20`,`+0x24`,`+0x2a`, then `+0x18`,`+0x0c`..`+0x14`), `FUN_8c07a23c`
(`+0x1c`=1, `+0x00`, `+0x18`, `+0x0c`, `+0x2a`).

**Mode bit 15 (`0x8000`) names itself in the dynamic phase.** `FUN_8c11658c` and `FUN_8c1166ac` are
otherwise line-for-line the same function — same broad phase (`FUN_8c1162e8` fills the candidate
array at `DAT_8c2e3518`, count in `DAT_8c15251c`), same `FUN_8c042304` narrow phase, same mask
intersection, same block copy out. The single difference is how they read `record + 0x20`:

```c
/* FUN_8c11658c, bit 15 clear: ONE object to skip          */  if (candidate != *(int*)(rec+0x20))
/* FUN_8c1166ac, bit 15 set:  a NULL-TERMINATED LIST       */  for (i = 0; list[i] != 0; i++)
                                                                   if (list[i] == candidate) skip;
```

So bit 15 = "**the exclusion field at `+0x20` is a list, not a single object**". `FUN_8c0470da`'s
`FUN_8c116800`/`FUN_8c116980` pair splits on the same bit the same way.

Both directions of `+0x20` are visible in one real caller. `FUN_8c01e0c4` (enemy line-of-fire) sets
`rec+0x28 = 0x1000` (the `Shot` category), sets `rec+0x20` to the address of a local array, calls
`FUN_8c046e96(tree, a, b, 0x8001, rec)` — mode 1 with bit 15 — and then reads `rec+0x20` **back** and
passes it to `FUN_8c05b92a` as the object that was hit. **Portability trap**: the output overwrites
the input, so a record cannot be reused for a second bit-15 query without re-seeding `+0x20`.

**Mode 5's `0x100` is narrower than this doc used to say** (see "The leaf `surface_mask`" above,
which claimed `FUN_8c046e96` "forces `0x100` for its mode 5"). The store
`*(u16*)(rec + 0x28) = 0x100` sits on the **miss** path only, after `FUN_8c046664` has already run
the static query with whatever mask the caller supplied, and immediately before the dynamic
fallback. So mode 5 queries static geometry with the caller's mask and dynamic objects with the
`Hero` category alone.

#### `FUN_8c045f7c` and `FUN_8c046664`: the arithmetic, transcribed

The note above said the plane-side pruning and per-polygon math "weren't transcribed (991 lines of
FPU-heavy code)". Read from the opcodes instead of the decompile, both walkers are short and share
one shape. Frame layout for `FUN_8c045f7c`: `r15+40` record, `r15+36` start, `r15+32` end, `r15+28`
tree, `r15+72` the stack-passed current node.

```
d_s = n·start + node.d ;  if (d_s >= 0) side |= 1        0x8c045fce..8c045fe8
d_e = n·end   + node.d ;  if (d_e >= 0) side |= 2        0x8c045ff2..8c04600c
side == 3  -> descend only into u16 @ node+0x14  (0xffff = none)   the POSITIVE-side child
side == 0  -> descend only into u16 @ node+0x16                    the NEGATIVE-side child
otherwise  -> STRADDLE: clip the segment at the plane, then descend both, with sub-segments
                t = -(n·start + node.d) / (n·(start - end))        0x8c046138, the only fdiv
                split = start + (start - end)·t                    0x8c046140..8c046166
```

That settles which child is which — the on-disk field this page calls `left_child` (`+0x14`) is the
**positive** side of the split plane, `right_child` (`+0x16`) the negative side.

At a leaf: `r13 = *(u32*)(node + 0x10)` is the polygon array, stride `0x18`, count `u8 @ node+0x1a`.
Before the loop, one gate: `((u16 @ node+0x18) & (u16 @ rec+0x28) & 0xffc0) == 0` → **return 0
immediately**, the leaf-level category filter. Then per polygon, for the sub-segment's start point
and (if that misses) its end point:

```
d = poly.n · p + poly.d          poly+0x00..0x08 normal, poly+0x0c plane D
if (d * d < 0.01f)               0x3c23d70a — i.e. |d| < 0.1 world units
    if (FUN_8c0a06f4(tree, poly, p))   -> fill the record, return 1 (FIRST hit, not nearest)
```

Three consequences a port has to decide about deliberately:

* The leaf test is **not** a ray-triangle intersection. It is "is this endpoint within 0.1 units of
  the polygon's plane, and inside the polygon" — a 0.1-unit-thick skin, applied to the endpoints of
  the segment *as clipped to that leaf's cell*. It works because the clip makes those endpoints the
  cell entry/exit points, but its tolerance is a tuning constant, not geometry.
* `FUN_8c045f7c` returns the **first** qualifying polygon in leaf order. `FUN_8c042304` (dynamic
  objects) keeps the **nearest** instead, and `FUN_8c0470da` arbitrates *between* sources by
  distance. So "nearest hit" is a property of the dispatcher, not of the tree walk.
* `FUN_8c046664` (the ray/`t`-based walker) has the same `side` classification and the same single
  division, at `0x8c046830`.

**`FUN_8c123e20` is the compiler's block-copy helper, not game logic.** Relevant here because four
of the record's fields are written through it. Body at `0x8c123e30`-`0x8c123e72`: a jump table at
`0x8c123e74` indexed by the **byte count in `r0`** dispatches into one descending fall-through chain
of `mov.l` pairs copying `r2` → `r1` a longword at a time, ending in `rts`. Non-standard ABI —
`r1` = dst, `r2` = src, `r0` = count — which is why Ghidra renders every call site as
`FUN_8c123e20()` with no arguments. `FUN_8c123e14` is the same entry with the delay-slot preload
going to `r0` instead of `r3`.

#### `FUN_8c097ffc`: the other chain's leaf primitive, transcribed (and a dead quad twin)

The `.ACT` walkers above are "chain B". **Chain A** — the `BSPT`/`BSPG` object query
(`FUN_8c1162e8` → `FUN_8c042304`/`FUN_8c0428c4`) — ends in a different leaf test, and this is it.
`0x8c097ffc`-`0x8c098346`, read from the opcodes.

**Signature, corrected.** Ghidra shows four arguments at all three call sites. There are **six**:

```c
int FUN_8c097ffc(float *out_hit, const float *seg_start, const float *seg_end,
                 const float *v0, const float *v1, const float *v2);
```

At `FUN_8c042304`'s call site (`0x8c0426bc`-`0x8c0426de`) two pointers are pushed with
`mov.l rX,@-r15` before the `jsr` and cleaned up with `add #8,r15` after it; the callee reads them
back at `r15+100`/`r15+104`. All six point at 12-byte `vec3`s, 12 bytes apart in the caller's frame.
The first argument is the **hit-point output**, not the "plane-normal buffer" this project's journal
recorded — the normal is a pure local at `r15+48` and is never returned.

```
n     = FUN_8c096814(v0, v1, v2, &n) ; FUN_8c011508(&n)     normal, then normalize
D     = -(n · v0)                                            0x8c09803c..8c098064
dir   = seg_end - seg_start                                  0x8c098066..8c0980a8
denom = n · dir                                              0x8c0980ae..8c0980c8
if (fabs(denom) < 1e-4f) return 0;                           0x8c0980cc, literal @0x8c098124
t     = -(n · seg_start + D) / denom                         0x8c098110, the only fdiv
if (t < 0 || t > 1) return 0;                                0x8c098112..8c09811c
*out_hit = seg_start + dir * t                               0x8c098128..8c098162
drop the axis with the largest |n| component, keep the other two
  as (+0, +8) of three 12-byte slots: v0@r15+24, v1@r15+12, v2@r15+0, P@r15+36
s = FUN_8c0977c2(v0, v1, P)
return (FUN_8c0977c2(v1, v2, P) == s && FUN_8c0977c2(v2, v0, P) == s)
```

Two details that matter for a port:

* **The parallel guard is explicit here**, `|n·dir| < 1e-4f` → reject, unlike chain B where the
  division is protected by the straddle classification instead (see the retraction under
  `FUN_8c046664` above). Two chains, two different idioms for the same hazard.
* **`*out_hit` is written before the containment test**, so it is clobbered with the
  ray/plane intersection point even on the `return 0` path. Only the epsilon and `t`-range rejects
  return without touching it.

**A dead segment-vs-quad twin sits immediately after it**, `0x8c098348`-`0x8c098756`, ~410
instructions. Ghidra never made it a function, and it is unreferenced: its address appears as a
32-bit literal **nowhere** in `1ST_READ.BIN`, and no `bsr`/`bra` anywhere within ±32 KB targets it
(`bsr`'s reach is ±4 KB). Same prologue, same `FUN_8c096814`+`FUN_8c011508`, same epsilon, same
`t` range, same dominant-axis projection — but seven arguments (`out, start, end, v0, v1, v2, v3`)
and **five** `FUN_8c0977c2` calls, because it splits the quad on the diagonal `v0`-`v2` and tests
only the half the point falls in:

```
s = FUN_8c0977c2(v0, v2, P)                       /* which side of the diagonal */
if (s != 0) inside = (edge(v2,v1,P) == s && edge(v1,v0,P) == s)   /* triangle v0,v2,v1 */
else        inside = (edge(v2,v3,P) == s && edge(v3,v0,P) == s)   /* triangle v0,v2,v3 */
```

So the engine once had a quad collision primitive and it was compiled but never called — consistent
with every shipped `.ACT`/`BSPG` leaf being triangles.

**And it is not alone.** `tools/find_hidden_functions.py` turns up five more never-called leaf helpers
in the game region that Ghidra never made functions of. Read from the opcodes, they are all collision
math, and four of the five work in **two dimensions**:

| address | what it computes | its live relative |
|---|---|---|
| `0x8c096ba8` | XZ ray-vs-circle: `A=\|u\|²`, `B=2·u·(P−C)`, `C=\|P−C\|²−r²`, `t=(−B−√(B²−4AC))/(2A)`, then moves `P` onto the near root. Early-out `0` unless the segment's far end is inside `r²` | — |
| `0x8c097b0c` | closest point on the line `A→B` to `P`, **XY** plane, written back into `A` | `FUN_8c097a9a` returns the same `t` for **XZ** and writes nothing |
| `0x8c097c40` | the same, **XZ** plane, third argument a 3×4 **matrix** (`+0x0c`/`+0x2c`) | as above |
| `0x8c09b38c` | squared distance between a matrix's translation and a point | `FUN_8c09b338` is instruction-identical **plus one `fsqrt`** |
| `0x8c03061c` | intersection test between two bitsets | `FUN_8c0305e6` is `bitset_test(set, index)` and names the struct `{u8 *bytes; u32 count;}` |

`0x8c096ba8`'s shape — "the end of this step is inside the circle, so back the start up to where it
crossed the boundary" — is character-vs-cylinder collision *response*, and a projection-onto-line
helper is what you pair with it to slide along a wall. The shipped collision system is 3D
triangle-based throughout; this reads as an abandoned 2D character-controller layer. That last step is
an inference from shape and adjacency, not from a caller — there are none.

Two details worth carrying into a port: none of these divisions is guarded (`2A` and `|d|²` can both
be zero), and `0x8c03061c` guards `a->count == b->count` but then reads `b->bytes[2]` with a constant
index while indexing `a->bytes[i]` — the length guard only makes sense if both sides are indexed
together, which is evidence, though not proof, of an index typo in the original source. It never
shipped as behaviour, because nothing calls it.

One more duplicate, found the same way: **`0x8c097cb4`-`0x8c097ffa` is a second compilation of
`FUN_8c097ffc`** — same call sequence, same `1e-4f` epsilon at its own pool copy `0x8c097d88`, same
three `FUN_8c0977c2` edge tests, identical `fsub`/`fmul`/`fmac`/`fdiv`/`fabs`/`fcmp` counts, differing
only in register allocation and one extra `bra`/`nop`. Also uncalled.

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

**Confirmed a second time, directly, 2026-09-10 (todo.md (613)).** The structural argument below no longer has to carry the claim on its own. `FUN_8c123e20` is a **block copy of `r0` bytes** (todo.md (611)), and `FUN_8c018480`'s two calls both pass `r0 = 0xc`:

```
0x8c0184b8: r0=0xc      0x8c0184d8: r0=0xc
```

Twice 12 bytes — two Vec3s, read off the call sites instead of inferred from parameter usage. Two independent routes, same answer; the size still says nothing about *which* Vec3 is position and which is direction.

**Follow-up (2026-07-23, new session): structural (not full-disassembly) confirmation that the split really is 2 separate Vec3s, one per pointer parameter.** Hand-decoded `FUN_8c018480`'s raw SH4 opcodes directly from `1ST_READ.BIN` (no Capstone available in this sandbox) far enough to confirm the function's 3 parameters are stored to its stack frame in the standard `R4`/`R5`/`R6`→`param_1`/`param_2`/`param_3` order, and that the record base-address arithmetic (`count*0x30 + pool_base`) matches the decompile exactly — validating the manual decode is accurate before drawing any conclusion from it. The key finding doesn't require resolving `FUN_8c123e20`'s own opaque selector/register arguments at all: **`param_2` and `param_3` are never dereferenced anywhere in the visible decompiled body** — the only 4 explicit field writes shown (`+0x18`=`-1`, `+0x1c`=`param_1`, `+0x28`=`0`, `+0x2c`=`0`) leave the record's bytes `0x0`-`0x18` (**exactly 24 bytes — two 12-byte `Vec3`s**) completely unaccounted for by any visible store, and the only place they *can* be consumed is inside the 2 back-to-back opaque `FUN_8c123e20()` calls. Since `param_2`/`param_3` are the function's only 2 remaining unused inputs and there are exactly 2 opaque calls, each most plausibly consumes one pointer parameter to fill one of the two 12-byte gaps — strong structural evidence (not a full trace of `FUN_8c123e20`'s own internals) that the `pos[3]`/`dir[3]` split is correct: `param_2` (interpreted as a `Vec3*`) fills bytes `0x0`-`0xc`, `param_3` fills `0xc`-`0x18`. Still not confirmed which parameter maps to which semantic name ("position" vs. "direction") or the exact field order within each `Vec3` — that would need `FUN_8c123e20`'s own R1/R2 register values at this specific call site, which requires the full hand-disassembly `project_fun_8c123e20_dispatcher` flagged as the concrete next step for any specific call site, not attempted this pass.

**PC-side loader implemented** (`src/apt_loader.h`/`.c`, `apt_load`/`apt_free`/`apt_load_file`): parses the layout above into a malloc'd `AptFile` (entries array + variable-length zone-list array). Validated two ways: (1) a standalone Python decoder consumed all 14 real `.apt` files with exactly zero leftover bytes each; (2) the C loader, built and run standalone against the real `GASSTATION.APT`, produced byte-identical output to the Python reference (`entry_count=48 zone_count=31`, `entry[0].pos=(23473,624,14308)`, `zone[0]=[2,32,36,46]`, etc.).

**Wired into gameplay (`API[468]` `load_actionpoint_resource`)**: resolves the 2 popped script strings against `assets/<level>/ACTIONPOINTS/` by basename (same exact-then-substring convention as `act_resolve_and_load`), then copies every parsed entry into the same `AsbActionPoint` pool the direct script API (`API[461]`-`[463]`/`[465]`/`[466]`, see `todo.md`'s Follow-up 9) reads and writes, and stores the zone-list table as a hook for a future pass (see the cross-wire note above). Confirmed crash-free in a live run (`S22_GS`): this level's own script call doesn't resolve to a real file here (an unrecovered-path-literal miss, same known pattern as other `.ACT`-family resolvers), so the load gracefully no-ops and logs — exercising the failure path, not the success path, in that particular run; the success path was separately verified via the standalone loader test above against the real file this level *should* reference.

Reference: `FUN_8c018920` (loader, API[468]'s real function), `FUN_8c0183ec`/`FUN_8c018480`/`FUN_8c018564`/`FUN_8c018864`/`FUN_8c018888` (pool init/register/mark-valid/disable/set-field, API[461]-[466]) — Ghidra, `1ST_READ.BIN`. PC-port loader: `src/apt_loader.h`/`.c`; API wiring: `src/asb_api.c`.

## PPF — Enemy AI Behavior Profile (newly discovered, 2026-07-16)

A standalone, previously undocumented **plain-text** format (own `.ppf` extension, not an AHF-embedded tag), loaded from `HeadHunter\EnemyProfiles\<ProfileName>.ppf`. Real files already exist, pre-extracted, throughout `assets/*/ENEMYPROFILES/*.ppf` (e.g. `assets/S22_GS/ENEMYPROFILES/DEFAULTBIKER.PPF`) — no further extraction needed to study real data. Unlike every other format in this doc, it's mostly human-readable ASCII, not a binary layout — no fixed byte offsets to reverse, just a whitespace-delimited tag grammar.

Configures a per-enemy-type record (`0x8644` bytes, pool at `_DAT_8c235734`) consumed at runtime by the already-documented enemy-AI condition/priority behavior selector (`FUN_8c059bc8`, see `todo.md`'s "Enemy combat FSM" row) — this file *is* that selector's data source, closing what was previously an open "where does this table come from on disk" gap.

Grammar (parsed by `FUN_8c06c05c`'s tag-dispatch loop):
- `1 <Name>` — profile name.
- `<tag> <value>` flat pairs writing directly into the type record — **all mapped**: `2`→turn-speed (`record+0x18`), `3`→`record+0x20` (u16, unconfirmed meaning), `4`→`record+0x1c` (ratio field), `9`→`record+0x8640`, `10`→`Reaction`-subgoal duration in frames (`record+0x34`, difficulty-scaled at load), `11`-`15`→u16 fields at `record+0x28`/`0x2a`/`0x2e`/`0x30`/`0x2c` respectively, `16`/`17`/`18`→2-float pairs at `record+0x38,0x3c`/`0x40,0x44`/`0x48,0x4c`, `20`/`21`→boolean flags at `record+0x50`/`0x54` (no value token consumed — just set to `1` if the tag is present at all; these resolve two fields this session's original HP/damage investigation left as unidentified "raw config values" on `FUN_8c024a3c`'s record). Full per-tag table with a real sample's values: `AGENTS.md`.
- `5 <flags[|flags2...]>,<priority>,<state_id>,<Name>` ... `6` — a behavior-script candidate block. `flags` are OR-able power-of-two bitmasks, confirmed identical to the bits `FUN_8c059bc8` compares against the live `enemy+0x110` word at runtime; `Name` reuses the exact state-name vocabulary already recovered from `set_enemy_ai_state`/`FUN_8c05ba96` (`Alerted`, `Stumble`, `Died`, `Danger`, etc.) — two independently-reverse-engineered systems cross-validating each other. **Body instruction tags fully confirmed**: `7`/`8`/`22` each parse up to 10 comma-separated integers (floats hard-error) then call the same appender `FUN_8c054f54(record, opcode, args...)` with opcode `0`/`1`/`2` respectively — exactly the 3 opcodes `FUN_8c098fc8` executes per-frame at runtime (state-set/subgoal-push/category-overwrite), and the appender writes into the exact already-documented runtime table shape (`record+0x44 + count*0x2c`, count at `+0x3c`).
- `19` — a zero-argument directive (`record+0x40 = record+0x3c`), not seen in sampled real files.
- `0` alone — end of file.

**Not implemented**: the flat-tag grammar and the `5`/`6`/`7`/`8`/`22` block machinery are now fully mapped structurally; several fields' exact gameplay *meaning* (e.g. `record+0x20`, the `16`-`18` float pairs) remain unconfirmed. Full writeup: `AGENTS.md`'s "Enemy Profile Format (`.PPF`)" section.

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

Each of `PATH`/`CAMS`/`DOOR`/`ITEM`/`LOAT`/`DYNO` starts with its own independent `char[4] "VERS"` + 4-byte version-string pair, hard-erroring if it doesn't match exactly — each sub-section is independently versioned, not just the container as a whole, and **the versions genuinely differ per sub-tag** (byte-verified against a real file, `E2_GASSTATION.AGD`): `PATH`="0002", `CAMS`="0003", `DOOR`/`ITEM`/`LOAT`/`DYNO`="0001" — not a single shared value as an earlier draft of this doc assumed.

### `PATH` — patrol-path navigation graph

```
char[4]     "VERS"
char[4]     "0002"
uint16 LE   entry_count
entry_count × {
  uint16 LE   name_len
  char[name_len]   name          (not always null-padded to a fixed width; e.g. "Path_Search\0"
                                    is 12 bytes for an 11-char name)
  if name == "Path_SearchPoints" (CASE-INSENSITIVE match via FUN_8c0dd3a4 -- corrected 2026-08-12,
                                    todo.md (185); this line previously said "exact match", and
                                    src/agd_loader.c implemented that description with strcmp(),
                                    which silently emptied the search-point pool of the seven levels
                                    that spell the group "Path_Searchpoints"):
    uint16 LE   point_count
    point_count × {
      float32 LE[3]  pos
      uint32 LE      field        (unidentified -- id/flag/radius)
      uint16 LE      skip_count
      skip_count × uint16 LE      (read but discarded, not stored -- FUN_8c0a25e4 just seeks
                                    past skip_count*2 bytes; content unknown. Almost certainly the
                                    same link array a regular path point carries: search points are
                                    authored as an ordinary path in the level tool and the engine
                                    simply strips the graph edges, keeping only the positions)
    }
  else (a regular named patrol path):
    uint16 LE   point_count
    point_count × 24-byte record {
      float32 LE[3]  pos            (+0x0)
      uint32 LE      field          (+0xc, unidentified)
      uint16 LE      link_count     (+0x10)
      uint16 LE[link_count]  links  (+0x14, own heap allocation -- NOT inline; **CONFIRMED** same-path
                                      point-array indices, byte-verified against a real 198-point path
                                      (`E4_LAB_CORRIDOR_STRAIGHT.AGD`'s "Path_Search" entry): every
                                      link value is in range [0, point_count), and the graph is
                                      mutually consistent -- point A links to B iff B links back to A,
                                      in every sampled case -- confirming a real, bidirectional
                                      navigation graph, not just an ordered polyline. `field` is `0` in
                                      **all 6615 points of all 66 distinct .AGD files** in assets/,
                                      not just in the 198-point sample this line used to cite
                                      (counted 2026-08-12, todo.md (185)) -- real but uninformative
                                      data, still unidentified, and at 6615/6615 more likely an
                                      authoring-tool leftover than a runtime value)
    }
}
```

Registered path records are appended to a global named-lookup list (`&DAT_8c24fa04`), resolved by name via `FUN_8c0a1c68` — confirmed **live and script-facing**: an ASB API stub (`FUN_8c0242d8`) pops a string, looks it up in this same list, and stores the resolved path pointer into a per-object field — i.e. a real `assign_patrol_path(enemy, "PathName")`-shaped API exists, tying this format directly to the already-documented `Patrol` enemy AI state (`set_enemy_ai_state`/`FUN_8c05ba96`) and real named paths seen in the wild (e.g. `Spiders_Path`, a string found during the initial corpus search). 13 total functions reference the registered-path list, including the already-known enemy-spawn function `FUN_8c0571f4`.

#### Runtime side of `Path_SearchPoints` — the AI search-point pool

Previously listed below as "variant handlers, untraced". `Path_SearchPoints` is **not** a path at all;
it is the level's set of *places an enemy goes to look when it has lost the player*. The whole module
is four functions plus three globals, `1ST_READ.BIN`:

| | |
|---|---|
| `FUN_8c0cf0b0(n)` | allocate `n × 0x18` from pool `DAT_8c24a50c`; `DAT_8c151d44`=array, `DAT_8c151d48`=capacity, `DAT_8c151d4c`=fill cursor. Called once per `Path_SearchPoints` section by `FUN_8c0c25a8`. |
| `FUN_8c0cf10e(kind, pos)` | append one point; hard error `"Not enough AI points allocated"` on overflow. `FUN_8c0c25a8` always passes `kind = 1`. |
| `FUN_8c0cf1b2()` | clear `+0x10`/`+0x14` on every point — "start a fresh search round". |
| `FUN_8c0cf0f8()` | zero all three globals (level teardown). |

Runtime record, `0x18` bytes:

```
+0x00  float32[3]  pos          (copied verbatim from the file)
+0x0c  uint32      kind/flags   (bit 0 = usable; the file loader always writes 1)
+0x10  uint32      visited      (runtime, 0 at load)
+0x14  uint32      claimed      (runtime, 0 at load)
```

`FUN_8c0cf210(enemy)` is the allocator: it walks the pool, keeps only points with `bit0 && !visited
&& !claimed`, scores each with `FUN_8c01e5d2(nav, nearest_node, enemy+0x4bb0, point, 1)` (a graph
distance that returns `-1` for *unreachable*, so unreachable points are skipped rather than merely
ranked last), starts the running minimum at `1e10` (`0x8c0cf28c`), then sets `claimed = 1` on the
winner and returns its address — or `0` if nothing qualifies. `FUN_8c0a1d7c(container, pos)` (nearest
node by index, used both here and once every 8 frames in the enemy master loop to refresh
`enemy+0x2c`) reads the same `{u16 count @ +4, array @ +8}` shape a registered `PATH` record has.

**The consumer is enemy Goal 1, `FindHero`** (`FUN_8c064938`, dispatched from `FUN_8c059f84` on
`enemy+0x11c`), and it has two phases:

1. If `enemy+0x4bd8 == 0` **and** the hero's last-known position is valid, push the subgoal chain
   that walks there and set `enemy+0x4bd8 = 1` — the "go to where I last saw him" move, once.
   Validity is a **`-666.0f` sentinel** in `_DAT_8c14b0d4` (compared with `fcmp/eq`, same literal in
   `FUN_8c064938`, `FUN_8c0571f4`'s neighbourhood and `0x8c06f43c`/`0x8c06f504`) sitting inside the
   last-seen-position vector at `0x8c14b0d0`.
2. Otherwise claim a search point via `FUN_8c0cf210` into `enemy+0x58` and walk to that instead.

If nothing can be claimed, `FUN_8c064938` rewinds `enemy+0x4b78` and raises the global flag
`DAT_8c14b0ec`; the enemy master loop `FUN_8c0582f4` tests that flag at the top of the next frame and
calls `FUN_8c0cf1b2`, releasing every claim. So the search never terminates by exhaustion — it
**cycles**, and `claimed` is a per-round mutual exclusion between enemies (one point, one searcher)
rather than a permanent consumption.

The pool is also why the developer debug menu has a `RENDER PATHS MENU` (`0x8c135c76`, built at
`0x8c0509e6`): it enumerates `DAT_8c24fa04` by name with a per-entry checkbox whose state array is
`0x8c14ad58`, i.e. a live per-path draw toggle for exactly the graph described above.

#### The A\* that consumes these graphs — `FUN_8c01e5d2`

Read from the opcodes (Ghidra's decompile of this function is FPU-mangled and loses both the frame
layout and the 5th argument); full writeup in `todo.md` (184)/(185).

```
int FUN_8c01e5d2(PathRecord *graph,      /* {u16 node_count @ +4, node array @ +8}, stride 0x18   */
                 int   start_node,       /* index into that array (enemy+0x2c or +0x30)          */
                 vec3 *fine_pos,         /* the actor's real position, off-graph (enemy+0x5c)    */
                 vec3 *goal_pos,         /* target; the nearest node to it becomes the goal node */
                 int   add_first_leg)    /* 5th arg, STACK-passed -- all 14 ROM call sites pass 1 */
```

Returns the **next waypoint index** (not a path), or `-1`. Total length lands in the global
`_DAT_8c189ed4`. Frame is ~20 KB: open list at `r15+4` (flat `u32[0x400]`), node records at
`r15+0x1004` (`0x400 × 0x10`). Node record: `+0` f, `+4` g, `+8` h, `+0xc` `u16` parent+1,
`+0xe` `u8` state (0 unvisited / 1 open / 2 closed).

Genuine A\*: `f = g + h` (`0x8c01eade`), with `g` accumulating **3D** edge lengths (`FUN_8c01e580`,
one caller only — this function's private metric) and `h` the 3D straight line to the goal *node*, so
`h` is admissible and consistent. Closed nodes are reopened on a better `g`. Two per-edge filters: no
step back to `parent`, and the blocked-edge pair list (`0x8c189ed8`, stride `0x208`) matched with an
unordered-pair trick — `(a==cur)+(a==nb)+(b==cur)+(b==nb) == 2`.

Three implementation properties worth knowing before porting it:

* **No early exit.** Popping the goal only sets a flag and closes it (`0x8c01e922` branches to the
  loop condition, not out of it); the loop drains the whole open list, so every call expands the
  entire reachable component regardless of how short the answer is.
* **Min-extraction is a linear scan** over the open array, not a heap — so cost is ~O(n²) in the
  graph's node count. Measured against real data: `Path_Patrol_*` graphs have a median of 3 nodes,
  but the `Path_Search*` graphs that actually feed this are median 63 / max 300 nodes, and the
  function is called per enemy for a single step at a time.
* The `0x400` node cap (error string `"Increase maximum number of A* nodes"`) is never approached —
  3.4× headroom over the biggest shipped graph.

`FUN_8c011542` is **not** part of the cost model (an earlier note claimed it was): it is a general 2D
XZ distance helper with 14 unrelated callers, used here exactly once, after the search, to add the
off-graph first leg `dist2D(node[start_node], fine_pos)` onto the reported total when
`add_first_leg != 0`.

**Who consumes the reported total** (2026-08-14, `todo.md` (229)). The total length lands in the
scratch global `_DAT_8c189ed4` — five `fmov` writers image-wide, *all* inside `FUN_8c01e5d2`
itself, so nothing else produces it. Its main consumer is the per-frame enemy update
`FUN_8c058dcc`, which round-robins one enemy per 8 frames (gate: `((enemy[0x8] + 4) mod 8) ==
(*0x8c14b62c & 7)`; the counter is zeroed at `0x8c04c2f8` and incremented at `0x8c0f1c78`), calls
`FUN_8c01e5d2(enemy[0x24], enemy[0x2c], enemy+0x5c, &_DAT_8c2e1a64 /* hero position */, 1)` and
stores the result into **`enemy+0xd4`** — `9999999.0f` when the A\* returns `-1`. So `enemy+0xd4`
is the enemy's **walking distance to the player**, refreshed 8× less often than the frame rate.

Caveat for anyone porting the alert election `FUN_8c058044`: it compares `enemy[0xd4]` but assigns
its running minimum from `*0x8c189ed4` (opcodes `0x8c0580aa`–`0x8c0580bc`; Ghidra prints
`uStack_14 = _DAT_8c189ed4;` where `piVar1[0x35]` was meant). That is an original-game defect —
the election is not an argmin. Implement the argmin, not the ROM.

The distance primitives this AI code draws on are four adjacent leaves, easy to confuse:

| Address | Metric | Square-rooted |
|---|---|---|
| `FUN_8c011526` | 3D (`fipr fv0,fv0` with `fldi0 fr3`, i.e. `w = 0`) | yes (`fsqrt` in the `rts` delay slot) |
| `FUN_8c011542` | 2D, XZ only | yes |
| `FUN_8c01155a` | 3D | **no** — squared |
| `FUN_8c011574` | 2D, XZ only | **no** — squared |

Likewise, the angle normalisation to `(-π, π]` exists **twice**, instruction for instruction:
`FUN_8c056bfc` and `FUN_8c06f62c` (in-place, `void`, literals `2π` / `-π` / `+π`).

#### The enemy's sight test: a forward-shifted sphere plus one ray (2026-08-15, `todo.md` (231))

`FUN_8c058dcc` also fills three more fields in the same per-frame block, and they are what the rest
of the enemy AI means by "I can see Jack":

| Field | Content | Cadence |
|---|---|---|
| `enemy+0xe4` | `!( \|wrap(aiobj[0x74] − *0x8c2e1c60 + π)\| > π/2 )` | every frame — but `0x8c2e1c60` has **exactly one** reference image-wide (this read), lives above `0x8c189340`, so it is a permanent `0.0f` and the comparison has no counterpart |
| `enemy+0xe8` | **clear line of sight to the hero** (`FUN_8c01dfe8`) | phase `enemy[0x8]` of the 8-frame round-robin |
| `enemy+0xec` | **hero inside the view sphere** (`FUN_8c01df60`) | phase `enemy[0x8]` |

Three different phases share the same 8-frame cycle: `enemy[0x8]` for sight, `+2` for the block at
`0x8c059956`, `+4` for the A\*. The staggering slot is a **schedule**, not a gate.

**Line of sight** (`FUN_8c01dfe8`, hero; `FUN_8c01f6b8`, another enemy — instruction-for-instruction
the same shape). Origin is the observer's position with `y += 70`; the target point is `y += 50` for
another enemy, `y += 80` for the hero (`60` when `_DAT_8c2e1c10 != 0` — a global with four readers
and **no writer anywhere in the image**, so that branch is dead). Then the standard raycast:
`rec+0x28 = 0x400` (the `Visibility` category), `rec+0x20 = observer[0x1c]` (exclude self),
`FUN_8c046e96(*0x8c148ce0, origin, target, 1, rec)`, and finally *"a hit is only blocking if
`rec+0x20` came back as something other than the target's own object"* — i.e. hitting the target
itself proves the line is clear. This is the `+0x20` IN/OUT duality documented under the `0x2c`-byte
hit record above, used in one function.

**The view sphere** (`FUN_8c01df60(enemy, point)`):

```
r  = 0.5f * (float)enemy[0x4cb4]                 /* .PPF flat tag 11, type record +0x28 */
d2 = FUN_8c01155a(enemy+0x4cf4, point)           /* squared 3D distance from the SENSOR point */
if (*0x8c235594 == 0 && |enemy[0x60].y - point.y| > 250.0f) return 0;   /* calm level only */
return r*r > d2;
```

`enemy+0x4cf4` is not the enemy's position. `FUN_8c05d6ec(enemy)` — called once per frame from
`FUN_8c058dcc` itself (`0x8c058ee4`) — rebuilds it as

```
enemy+0x4cf4 = enemy+0x5c + facing * (0.5f*R + 50.0f)
```

where `facing` is `aiobj+0x2b8`: pulled out of a bone matrix by `FUN_8c09ae84`, **Y forced to zero**
(`aiobj+0x2bc`), then normalised (`FUN_8c011508`), all at `0x8c0fd6d4`. So the visible region is a
single ball of radius `0.5*R` whose centre sits `0.5*R + 50` ahead — reaching from 50 to `R + 50`
units in front and `0.5*R` wide. A cone approximated by one sphere test, no angle arithmetic at all.
With `.PPF` tag 11's real sample value `1200` that is 50…1250 units of sight.

The `±250` height window only applies while the global alert level `_DAT_8c235594` is `0`; once an
alarm is up, enemies see across floors.

**Consumers of `+0xe8`/`+0xec`** — five, all verified to use the enemy record as their base:
`FUN_8c059384` bails out of the rest of the enemy update when `+0xe8 == 0` (`0x8c05945a`) and
branches on `+0xec`, and gates a second block on both plus `+0xd0` (`0x8c059936`); `FUN_8c05cf60`
(`0x8c05d036`) scores a target `0` unless `+0xe8`, `+0xec` *and* a clear line of fire
(`FUN_8c01e0c4`) all hold; `FUN_8c05d12c` (`0x8c05d136`) and `FUN_8c065324` (`0x8c06532c`) require
both before acting. *(Corrected 2026-08-15, `todo.md` (233): `0x8c06b3fa` and `0x8c06dfce` were
listed here too and do not belong — they read `something[0x98][0xec]` off a different base register
and feed `FUN_8c1146e6`, an unrelated struct.)* This port implements the `+0xe8` half
(`objman_check_los_to_player()`); the `+0xec` half — the forward-shifted sphere — is not ported yet.

**The `ENEMY OPTIONS MENU` toggles, mapped to their globals.** The display builder `0x8c05118a`
emits `strcat(label)` and — only for real toggles — `strcat(value)` from a two-word ON/OFF table
copied into `r15+4` at `0x8c0511a2`; the three submenu rows (`RENDER PATHS`, `RESET ENEMIES`,
`SHOW ENEMY INFO`) carry no value, and from `DISABLE ENEMIES` on, label and value strictly
alternate. The toggle handlers at `0x8c05150a`–`0x8c051660` run in the same order, so two
independent orderings agree:

| Global | Row | Live consumer in retail |
|---|---|---|
| `0x8c14ae38` | `DISABLE ENEMIES` | `0x8c01856a` |
| `0x8c14b0e8` | `DISABLE ACTION POINTS` | `0x8c028e60`, `0x8c058316`, `0x8c058390`; the toggle writes `999999`/`0` |
| `0x8c14ad94` | `DISABLE ALL ENEMIES` | — |
| `0x8c14ad9c` | `RENDER IMPORTANT POSITIONS` | `0x8c059036` — forces `+0xe8`/`+0xec` every frame instead of every eighth |
| `0x8c14ad98` | `RENDER HERO VISIBLE LINE` | — |
| `0x8c14ada0` | `RENDER VIEW CIRCLE` | — |
| `0x8c14ade0` | `RENDER ACTIONPOINTS` | — |
| `0x8c14adcc` | `RENDER SEARCHPOINTS` | `0x8c05944e` — skips the whole enemy decision block |
| `0x8c14add0` | `HERO INVISIBLE` | `0x8c0faff0` (inside the AI-object module) |

Four rows have no reader left — the draw code was compiled out of retail, the menu rows were not.
For the two surviving `RENDER *` flags it is not the drawing that survived but the side effect
(fresher data; frozen AI). `RENDER VIEW CIRCLE` is nevertheless useful corroboration: the
developers called the thing described above a *circle*.

#### The seven enemy behavior classes, named (2026-08-15, `todo.md` (232))

`API[173]`/`spawn_enemy` → `FUN_8c0571f4` picks one of 7 behavior classes and stores it at
`aiobj+0x28`. **They are the generic foot soldier plus the six named bosses** — each class module
names itself, because it loads its own animation set through `FUN_8c0bdaac` (the `.AIA`/`IANI`
loader) with a hardcoded path prefix sitting a few instructions before that class's own second init
function:

| class | init 1 | init 2 | per-frame | path prefix (address of the load) |
|---|---|---|---|---|
| 0 | `FUN_8c065d74` | `FUN_8c068ca4` | `FUN_8c06877c` | *none* — generic guard; the module carries `Wp_Gun` / `Wp_Spas` / `Wp_Mp5` / `Wp_Flame` / `DesertEagle01` / `Black_Guardian` instead |
| 1 | `FUN_8c069f84` | `FUN_8c06bd10` | `FUN_8c06bb00` | `Enemies\Greywolf\` + `Hold_Gun` (`0x8c06bcda`) |
| 2 | `FUN_8c06cf3c` | `FUN_8c06e5b0` | `FUN_8c06e448` | `Enemies\Ramirez\` + `Face_Forward` (`0x8c06e57a`) |
| 3 | `FUN_8c068e7c` | `FUN_8c069dbc` | — | `Enemies\Gladiator\` (`0x8c069d9c`) |
| 4 | `FUN_8c05de9c` | `FUN_8c05edc8` | — | `Enemies\Adam1\` (`0x8c05eda8`) |
| 5 | `FUN_8c05ef98` | `FUN_8c06135c` | `FUN_8c061114` | `Enemies\Adam2\` + `Hold_Gun` (`0x8c061326`) |
| 6 | `FUN_8c06205c` | `FUN_8c06307c` | — | `Enemies\Adam3\` (`0x8c063046`) |

The names match, word for word, the boss clusters already recovered independently from the Goal
dispatcher (`Adam1_Die`, `Gladiator_Stumble`, `Adam2`, `Adam3`, `Greywolf`, `Ramirez_Falldown`).
**These are not enemy *types***: `Sewer_Rat`/`Spider`/`PUBERTBIKER` and friends are `.PPF` profiles,
a separate axis.

`FUN_8c0fb6f0` reads the class back at `0x8c0fb7ba` and dispatches only `0`/`1`/`2`/`5` — classes 3,
4 and 6 have **no per-frame class handler at all**. Immediately after that comes a second switch, on
`aiobj+0x70`, whose cases are reached by `jmp` (`0x8c0fca84`, `0x8c0fcd80`, `0x8c0fd0f0`). Those
three targets have no prologue and still index `@(0x25a8,r15)`, so they are the **rest of
`FUN_8c0fb6f0`**, not separate functions — Ghidra truncates the function at the indirect jump and
exports none of them.

**Corrected 2026-08-15 (`todo.md` (233)): `0x8c0fd0f0` is not a third case, it is the common tail.**
Both state blocks end by branching into it (`0x8c0fcd62` and `0x8c0fd0d6`, each `bra 0x8c0fd0f0`),
so the real shape is:

```
switch (aiobj[0x70]) {
   0 -> falls through inline at 0x8c0fb850   (~4.6 KB)
   1 -> jmp 0x8c0fca84 (764 B)  -> bra tail
   2 -> jmp 0x8c0fcd80 (880 B)  -> bra tail
   default -> jmp tail
}
tail 0x8c0fd0f0 .. ~0x8c0fda3e : locomotion, facing direction, SECOND class dispatch
```

This matters for the sight sphere above: `aiobj+0x2b8` has exactly two writers image-wide
(`0x8c0fd6d4`, `0x8c0fd70a`), both in the tail, and one reader (`FUN_8c05d6ec`). Under the wrong
reading the tail would have been a `default` arm that `aiobj+0x70` — which provably only ever holds
`0`, `1` or `2` — can never select, leaving the facing direction permanently `(0,0,0)` and
collapsing the view sphere onto the enemy itself. The tail in fact runs every frame for every enemy.

`aiobj+0x70` is the **attack-cycle state**. Image-wide it has only two kinds of writer: a literal `0`
(`0x8c0fabca` in the constructor, `0x8c0fb4a2`, `0x8c0fb6b8`, `0x8c0fcd22`, `0x8c0fd050`,
`0x8c0fd0b4`, `0x8c0fda84`) and one copy from `aiobj+0x120` (`0x8c0fc1b2`), which itself only ever
gets `0`/`1`/`2`. The copy is guarded by a phase test:

```
fr1 = 1.0; fr0 = aiobj[0x108];
if (fr0 >= 1.0) { aiobj[0x108] = 1.0; aiobj[0x70] = aiobj[0x120]; }
```

so `+0x108` is a 0..1 normalised cycle phase, `+0x10c` its per-frame step (`FUN_8c0fb652` sets it to
`-(+0x110)`, i.e. running backwards), `+0x120` the state to enter on completion. `+0x120 = 1` is the
"active" flag set by `FUN_8c0fb460` -- which is **Play_Other_Anim, the full-body clip starter**, not an
"attack cycle" configuration (correction, `todo.md` (1576); `API[192]` = `enemy_play_body_clip`, unused on cd1).
`+0x138` is its play mode: 1 = loop (`FUN_8c0fab18` wraps `+0x114`), 2 = once, hold the last frame and set `+0x12c`.
Both state blocks share a frame counter `+0x114` (advanced by `FUN_8c0fab18`, "increment and wrap at
`limit`") and a sign field `+0x118` (`+1`/`-1`). What states 1 and 2 mean individually is open.

The tail carries a **second class dispatch** (`0x8c0fd9ae`) over the same four classes, gated on
`aiobj+0xd4` — the overlay-animation gate from `todo.md`'s in-animation-event-marker row:

```
if (aiobj[0xd4]) switch (aiobj[0x28]) {
    0 -> FUN_8c067c94   1 -> FUN_8c06b388   2 -> FUN_8c06df60   5 -> FUN_8c060018
}
```

All four take one argument (`r4` = the aiobj; Ghidra's 3-parameter signature is the usual float-bank
count) and touch only offsets below `0x344`. It also indexes the enemy roster as
`aiobj[0x24] * 0x4d3c + *0x8c14b0bc` (`0x8c0fd11a`), confirming from the other direction that
`aiobj+0x24` is the roster index the spawner sets.

`FUN_8c030592(bitset, n)` — used by the state-1 block on `gameobject[0x1b4]` — is a plain
clear-bit-`n` helper: `*(u8*)(*p + n/8) &= ~(1 << (n & 7))`.

Which script argument carries the class: `FUN_8c0571f4` loads it from `@(0x13c,r15)` (`0x8c0576de`),
i.e. the 5th stack argument = `arg9`, and `arg9` is the value `FUN_8c0240c4` pops **first** (the
push order reverses). So in `spawn_enemy`'s pop sequence, `pop1` is the behavior class and
`pop3`/`pop4` are the two patrol-path names.

Each per-frame class handler is the same shape — a stance-change latch that shows the matching
weapon submesh:

```
if (aiobj[0x1b0]) {                                     /* stance changed */
    aiobj[0x1b0] = 0;
    aiobj[0x164] = *(s16*)(aiobj[0x160]*0x1c + aiobj[0x1ac]);   /* per-class clip table */
    <class-specific helper>(aiobj);
    switch (aiobj[0x160]) { FUN_8c0fb3c0(aiobj[0x2c], aiobj[0x168], 0xff);
                            aiobj[0x1b4] = 0 / 2 / 3; }
}
```

`FUN_8c0fb3c0(gameobject, index, value)` is `if (index != -1) *(u8*)(gameobject[0x1a4] + index) =
value`. `gameobject+0x1a4` is cross-confirmed as the **per-submesh visibility byte array**: `API[39]`
(`set_submeshes_visible_by_tag`, `FUN_8c021be0`) and `API[23]` (`FUN_8c021802`) write the same array.
So `0xff` means "show this submesh" and `-1` means "this class has no submesh for that stance".

### `DOOR` — interactive door placement (`FUN_8c0c1c10`)

**Byte-verified against a real file** (`assets/S22_GS/GAMEDATA/GASSTATION/E2_GASSTATION.AGD`, all 7 door groups, parse lands exactly on the following `ITEM` tag with 0 slack). Correcting an earlier draft of this section: the on-disk per-instance record is **variable-length** (18 or 22 bytes depending on the conditional field), NOT a fixed 44-byte block — the `0x2c`/44-byte figure is the *in-memory* struct's array stride (most of those 44 bytes are runtime-only fields never touched by the file parse, e.g. a resolved mesh pointer), not the file's own record size. Also corrected: the version string is **`"0001"`**, not `"0002"` — each `GADA` sub-tag turns out to independently version itself (`PATH`="0002", `CAMS`="0003", `DOOR`="0001"), not a single shared value as originally assumed.

```
char[4]     "VERS"
char[4]     "0001"
uint16 LE   group_count
group_count × {
  uint16 LE   name_len
  char[name_len]  mesh_name     -- resolved as a resource name (FUN_8c070b68); real sample names
                                    e.g. "DOOR_E2_GASST_06", "Door_E2_GasST_01" -- likely the
                                    door's .AOB model
  uint16 LE   instance_count
  instance_count × variable-length record (on-disk, sequential, NOT struct-order) {
    uint8       field2          -- 0 in every real sample seen; gates the conditional field below
    uint16 LE   field0          -- real samples are 0..6, sequential per group in file order --
                                    likely a door/group id, not raw file content coincidence
    uint8       fieldX          -- real samples: mostly 1, occasionally 2
    if field2 != 1:                -- true for every real sample (field2 is always 0)
      uint16 LE, uint16 LE  extra  -- real samples: (0, small-to-large ushort e.g. 45/90/100/175/
                                       65446/65491/65495/65511 -- the large values are consistent
                                       with negative int16s reinterpreted unsigned, e.g. 65511=-25 --
                                       meaning unconfirmed, possibly a signed angle/rotation)
    uint16 LE   field_a          -- real samples: small values (45/64/100) and large/negative-looking
                                     ones (65491/65495), same ambiguous-sign pattern as `extra`
    float32 LE[3]  pos           -- real-world coordinates, e.g. (24312.3, 634.8, 15336.5) --
                                     matches the scale of other in-level positions seen this session
  }
}
```

Confirmed live: the container-level consumer (`FUN_8c0c0d4c`, right after the whole file is parsed) iterates the registered door-record list (`DAT_8c14b0a0`.._DAT_8c233ea8`, in-memory stride `0x2c` — this is a memory-array stride, not a file-record size, see above) and, for each group's first instance, resolves a `"Doors"`-prefixed resource path and spawns a real render object at the stored position via `FUN_8c09934a`.

### `DYNO` — dynamic prop/interactive-object placement (`FUN_8c0c1de8`)

**Byte-verified against a real file** (`E2_GASSTATION.AGD`, all 39 named groups / 41 total instances, lands exactly on the following `EOF_` tag with 0 slack). Correcting an earlier draft: same class of error as `DOOR` (in-memory stride conflated with on-disk record size — the real per-instance file record is a fixed **27 bytes**, not 36), plus the outer count field and the "likely enemy/NPC spawn" hypothesis were both wrong — see the retraction below.

```
char[4]     "VERS"
char[4]     "0001"
uint16 LE   total_instance_count   -- NOT a group count: it's the cumulative instance count across
                                       all groups, confirmed by a real group with 3 instances under
                                       one name while every other group has exactly 1 -- the loop
                                       reads new named groups until this many total instances have
                                       been consumed, however many distinct names that takes
(repeat until total_instance_count instances have been read) {
  uint16 LE   name_len
  char[name_len]  object_name   -- resolved via FUN_8c070b68; REAL SAMPLE NAMES (see below)
  uint16 LE   instance_count    -- this group's own instance count (usually 1)
  instance_count × 27-byte record {
    uint16 LE      id            -- real samples: small ints (0-40ish), roughly sequential in file
                                     order but not a pure per-group counter (repeats, e.g. multiple
                                     "item_grenade..." siblings in ITEM share the analogous field)
    uint8          field1        -- FLAGS, fully decoded 2026-07-31 (see the update below):
                                     bit 0 = initial visibility (FUN_8c056770 -> obj+3),
                                     bit 1 = link the level script (FUN_8c056798).
                                     Values across all 610 shipped records: 0, 1, 2, 3
    float32 LE[3]  pos           -- world position, matches other in-level coordinate scales
    float32 LE[3]  rot           -- CONFIRMED rotation, RADIANS on disk. First inferred from real
                                     samples (mostly (0,0,0), non-zero ones exactly -π or other
                                     plausible small radian values, not a second position vector);
                                     since confirmed from the loader itself, which is stronger:
                                     FUN_8c0c1de8 hands the triple straight to FUN_8c0a79e4
                                     (scale-vec3-by-scalar) with the literal at 0x8c0c1fec, byte
                                     value 0x42652ee1 = 57.29578 = 180/π. A field multiplied by
                                     180/π at load time is radians converted to degrees, so the
                                     engine's own in-memory rotation unit is degrees
  }
}
```

**Retraction (2026-07-16, byte-verification pass): the "likely enemy/NPC spawn placement" hypothesis is WRONG — real data shows this is general dynamic PROP/interactive-scenery placement, not enemy spawning.** A full real sample (`E2_GASSTATION.AGD`'s `DYNO` section, all 39 groups) lists names like `Gasstation\Store_fan01`, `Cranehandler`, `POWERCENTRAL_cord`, `GarageDoor_Part01`-`05`, `DSO_Fuelpump_01`-`04`, `DSO_Woodbox01`-`05`, `Burning_car`, `wooden_plank`, `engine`, `Dummy\ActionObject` (×3 instances) — every single one is a physical prop, breakable/animatable scenery piece, or interaction point (matching the `ActionObject` subgoal name from the `PATH`-adjacent AI vocabulary, `todo.md`'s "Enemy combat FSM" row), not a single enemy-type name (which would look like the real `.PPF` profile names, e.g. `DefaultBiker`/`PUBERTBIKER`). The consumer-side "evidence" from the previous pass (`FUN_8c056848`'s name-keyed lookup, `FUN_8c027bd0`'s ASB-triggered activation) is still accurate as *mechanism* — DYNO groups really are looked up by name and script-activated — just not for enemy spawning specifically; more likely "activate/animate this named interactive prop" (e.g. trigger the crane handler's animation, break the wooden plank, ignite the burning car). The genuine open question of "where do this level's enemy spawns come from on disk" is **still unresolved** — this was the wrong answer to that question, not a partial one. **ANSWERED 2026-08-16, `todo.md` (256): they are in the enemy's own `.PPF`.** A `.PPF` behaviour block's tag-`8` rows are *subgoal pushes* — `values[0]` indexes the AI's 68-entry subgoal-name table (ROM `0x8c13f5b0`–`0x8c13f9bc`) and the rest are that subgoal's arguments. Subgoal `1` (`Get To`) and `2` (`Get Within Firing Range`) carry a world position as `(mode, x, y, z, …)`, e.g. `8 1 , 0 , 25100 , 0 , 17400 , 100 , 99999999 , 150` in `S22_GS_OUTSIDE1.PPF` — which is exactly where the enemy spawns. 19 of the 100 shipped profiles carry such a row; the rest are shared behaviour templates with no placement. `src/ppf_loader.c`'s `ppf_find_spawn()` returns it.

Writes into a dedicated global table (`DAT_8c14b0ac`/`_DAT_8c23556c`) distinct from the main enemy-record table (`DAT_8c14b0bc`/`DAT_8c14b0cc`, stride `0x4d3c`, documented in the "Enemy combat FSM" investigation in `todo.md`) — confirming structurally, not just by name evidence, that this was never the same system as live enemy instances.

**Update (2026-07-31): `id` and `field1` are both resolved, and the runtime table is now fully mapped.** The 12-byte record between those two bounds is:

```
+0x00  uint16   id               straight from the file
+0x02  uint8    flags            straight from the file (the old "field1")
+0x04  ptr      object           NULL until the instance is spawned
+0x08  uint8    first_of_group   1 for the first instance under each name
```

`FUN_8c0c1de8` allocates it and fills everything except `+0x04`; `FUN_8c0c0d4c`'s third post-parse spawn loop fills that, resolving `Object\<Dir>\<Base>` (splitting `object_name` on its last `\`) and calling `FUN_8c09934a(pos, rot, type, ...)`; `FUN_8c094e6c` zeroes both bounds on level teardown. Three readers, and no others: `FUN_8c0567f8` (id → object, behind `API[28]`), `FUN_8c0568d8` (object → id, behind `API[31]`), `FUN_8c056848` (node name → object, not reachable from script).

- **`id` is the script-facing handle for the instance.** `API[28]`/`get_object_by_gamedata_id` takes exactly this value. Tested corpus-wide rather than asserted: across the 41 levels whose scripts call it with a literal, **not one ever pushes an id at or above its own room's DYNO instance count**, and in 25 of them the largest literal is exactly `count - 1` (BANK 51 records / max literal 50, GASSTATION 41 / 40, MALL_SHOPPINGAREA 32 / 31). Ids are dense `0..n-1` in all 52 files that have any, so the *match* would be weak evidence on its own; the *ceiling* is the real signal.
- **`field1` is a two-bit flags byte, not an enum, and both bits are identified.**
  - **Bit 1 — link the level script.** `FUN_8c056798` walks the whole table and, for every record with `flags & 2`, appends the level script to that object's linked-script array (`obj+0x18c`/`obj+0x1e0`) and stamps `0x35` into `obj+0x1ea` — byte-for-byte what `API[15]`/`link_script` does. The bit-1 records are the interactive props (`Dummy\ActionObject`, `LEILA\Checkpoint`, `Manhole_lid`, `Dispenser`, `DISMOUNT_*`), the rest inert scenery (`DSO_*`, `PALM`, `GATEBOM_BA`).
  - **Bit 0 — initial visibility.** `FUN_8c056770`, called on every record right after its spawn, does `*(byte *)(record->object + 3) = record->flags & 1` — `obj+3` being the visibility byte `API[21]`/`API[22]` toggle and `API[27]` reads back. `FUN_8c09934a` leaves it at 1, so the line only ever hides, and the data agrees: the bit-0-clear records are exactly the markers (`AngelasPlace\Dummy` ×14, `Factoryarea\Dummy` ×4, `Dummy\ActionObject` ×6), never a real prop. Its second line binds every DYNO object to the named light `"SunLight"` at weight 1.0 via `FUN_8c0c69dc` — a third independent confirmation of that function's identity as `API[24]`'s named-light bind.
  - Together the two bits account for **all four values the byte takes across the 610 shipped records**.

That auto-link has a sibling per placement table, all three called from level init (`FUN_8c095274`) rather than from the AGD load: `FUN_8c0558a0` links the level script to **every** DOOR object (`DAT_8c14b0a0`, stride 0x2c, object at `+0xc`), `FUN_8c090010` to every ITEM that got an object (`DAT_8c150dec`, stride 0xc, at `+8`), and `FUN_8c056798` to the `& 2` DYNOs only — the only one of the three that also writes `0x35`. This is how per-prop scripts reach their object without an explicit `link_script` call.

### `ITEM` — pickup/item placement, license-gated visibility (`FUN_8c0c19d0`)

**Byte-verified against a real file** (`E2_GASSTATION.AGD`, all 15 items, lands exactly on the following `LOAT` tag with 0 slack). Same correction class as `DOOR`/`DYNO`: the real per-instance file record is a fixed **17 bytes** (not two parallel 12-byte arrays), and the outer count is a total-instance count, not a group count (matches every real sample here having `instance_count=1`, so the distinction happens not to matter for this particular file, but the loop shape is confirmed identical to `DOOR`/`DYNO`).

```
char[4]     "VERS"
char[4]     "0001"
uint16 LE   total_instance_count
(repeat until total_instance_count instances have been read) {
  uint16 LE   name_len
  char[name_len]  item_name    -- resolved via FUN_8c070b68; REAL SAMPLE NAMES (see below)
  uint16 LE   instance_count
  instance_count × 17-byte record {
    uint16 LE   item_type_id    -- real samples: 7 (repeated for every "item_grenade_gas_NN"), 13
                                    (med kit), 14 (keycard), 28-33/56 (tools/misc) -- a real
                                    per-item-name type-id table, not yet cross-referenced
    uint8       field1          -- 0 in every real sample seen
    uint16 LE   field2          -- 1 in every real sample seen
    float32 LE[3]  pos          -- world position
    uint8       placement_class -- NOT read from the file -- computed at load time, see below
  }
}
```

**Real sample item names, confirming this is genuinely pickups/gameplay items, not decoration**: `carwashtoken`, `FIREEXTINGUISHER`, `Spare_Part_Key`, `Battery`, `Electric_cord`, `crowbar`, `Amco_keycard`, `item_grenade_gas_00` through `_05` (six real grenade pickups — direct on-disk confirmation that the already-documented grenade subsystem, `todo.md`'s "Object ↔ object" row, is stocked from world pickups, not infinite), `ITEM_ADRENALINE_GAS_01`, and **`ITEM_MED_KIT_GAS`** — a real, on-disk healing-item name. This is a new, concrete data point for the ongoing "does Headhunter have any health/healing mechanic" investigation (`todo.md`'s HUD/damage-system rows, which found no HP-decrement code anywhere but couldn't fully rule out `hud_ah`'s data source): a med-kit pickup existing on disk doesn't by itself prove a numeric HP system exists, but it's real evidence worth keeping in mind if that investigation resumes.

`placement_class` (values `0`/`3`/`4`/`7`, not present in the byte-verified sample above since it's computed, not stored) is derived per-instance via `FUN_8c094db6(index)` → `FUN_8c07100c(0x50, result)` — a **license/progress-flag check** (constant `0x50`), the same generic counter-check primitive (`FUN_8c07100c`) already documented elsewhere this session for achievement-style unlock checks. This strongly suggests item pickups can be conditionally hidden/revealed based on the player's License progression (the already-known, unimplemented "License system (A/B/AA/BB plates)" feature); the exact meaning of each class value (visible/hidden/highlighted?) isn't confirmed.

### `LOAT` — "look-at" trigger points (`FUN_8c0c1864`)

**Byte-verified against a real file** (`E2_GASSTATION.AGD`, all 23 points, lands exactly on the following `DYNO` tag with 0 slack) — the per-point record itself was already correctly documented (a flat, non-grouped list, no group/instance nesting to get wrong), just mislabeled as "12-byte" when the true per-point size (including the leading `radius_or_id`/`flag` fields) is 15 bytes:

```
char[4]     "VERS"
char[4]     "0001"
uint16 LE   point_count
point_count × 15-byte record {
  uint16 LE   radius_or_id     -- real samples: 200/300/500 -- squared at load time (matches the
                                   detect_radius-squaring pattern already seen in set_enemy_ai_state)
  uint8       flag             -- 1 in every real sample seen
  float32 LE[3]  pos
}
```

**Purpose narrowed via cross-referencing real coordinates**: several `LOAT` points in this same file sit at *exactly* the same world position as specific `DYNO`/`ITEM` entries parsed from the same file (`pos[0]` = `Cranehandler`'s `DYNO` position; `pos[1]` = `carlift_controller`'s; `pos[3]` = `FIREEXTINGUISHER`'s `ITEM` position; etc.) — strong evidence `LOAT` points are **camera focus targets tied to specific interactive objects/pickups** (e.g. "look at the crane handler when the player approaches it"), not a generic NPC-gaze system. Real tag name confirmed via its own error string (`"ERROR: Version mismatch of lookat format!"`). Per-point load-time processing (unchanged from the earlier pass) mirrors `ITEM`'s license-check pattern but against different flag-id constants (`0x40` then `0x30`, vs. `ITEM`'s `0x50`) via the same `FUN_8c07100c`/`FUN_8c070f98` check/set primitives. Each point is registered into a live per-point table via `FUN_8c07b9e8` -> `FUN_8c123e20` at **`0x8C242200`**, stride `0x14`: 3 floats world position (`+0x00`), the file's `u16` radius **squared** (`+0x0c`), and one per-frame runtime float (`+0x10`). Count at `_DAT_8c2421fc`. **Traced 2026-08-21** and now ported (`agd_loat_register_all` in `src/agd_loader.c`). Two live consumers: `FUN_8c082e68` walks the table every frame, tests bank `0x30` per point and writes `1.0f` into `+0x10` for every disabled one (the on-screen marker renderer -- **traced and ported 2026-08-22**, see below); and `FUN_8c025e34` = **`API[269]`**, which scans the whole ITEM runtime table for a live object whose position is **byte-identically equal** to `point[idx]` and, finding none, clears bank `0x30` bit `idx` -- i.e. "switch this look-at point off once the thing standing there is gone". That is what the coordinate coincidence noted above is *for*; it is the mechanism, not a curiosity. Measured on `E2_HQ_3`: 21 LOAT points, exactly 1 (`point 9`) coinciding with a live ITEM (`NOTE_EMBLEM`), all radii 200 (`r2 = 40000`).

**The draw side, `FUN_8c082e68`** (hand-decoded SH-4 -- Ghidra renders this function as pure `CONCAT44`/`in_FPSCR_SZ` noise and none of its constants survive). Once per frame, before the loop, a global blink oscillator at `0x8c14b728` (phase) / `0x8c14b72c` (step) ping-pongs: `phase += step; if (phase > 0.9) step = -0.1; else if (0.09 > phase) step = 0.09`. Then, per point:

| Test | Constant | On failure |
|------|----------|-----------|
| bank `0x30` flag clear | — | `+0x10 = 1.0`, skip |
| `lengthsq(hero - point) > 250000` | literal at `0x8c082f60`, i.e. a 500-unit radius | `+0x10 = 1.0`, skip |
| off a literal 640x480 screen | `0x8c083008` / `0x8c08300c` | `+0x10 = 1.0`, skip |

Surviving points are nudged **10.0 units toward the view object** (`FUN_8c0a792c` = vec3 `a -= b`, `FUN_8c0114e0` = normalise to the length in `fr4`, `FUN_8c0a78f0` = `a += b`) before projecting through `FUN_8c082dbc`, then offset by `0x8c23fca8`/`0x8c23fcac`.

`+0x10` is a **fade state, not a timer**: `_DAT_8c2e1b10 > 0` ramps it *up* by `0.05`/frame and stops drawing once it reaches `1.0`; otherwise it ramps back *down* to `0` and the marker keeps drawing. So that global **suppresses** the markers rather than enabling them -- `FUN_8c09e178` reads the same float as `game_mode() == 5 && gate > 0`, i.e. the gadget wheel.

Two cosine curves shape the result: `FUN_8c082ca0(x) = 0.5*(1-cos(pi*x))` (alpha byte `= 95*wave + 160`, i.e. 160..255, and a size wobble `0.1*wave + 0.7`) and `FUN_8c082cce(x) = 1-cos(pi/2*x)` (the fade divisor, `size /= 4*fade + 1`). Both go through `FUN_8c1243b8`, the errno-checking `cos` wrapper. The final `FUN_8c0c57ec(template, &screen_xy, size)` call draws a sprite template reached via `*(*(*(0x8c2443f4)+4)+8)`; the template's own geometry was **not** chased, so `src/loat_marker.c` reproduces every rule above but substitutes its own marker artwork.

### `CAMS` — scripted camera placement (`FUN_8c0c2006`) — closes a previously-open mystery from the "Third-person follow camera" investigation

```
char[4]     "VERS"
char[4]     "0003"        -- note: version "0003", not "0002" like every other GADA sub-tag
                              (hard error: "Version mismatch of camera format!")
uint16 LE   camera_count
camera_count × 120-byte (30×4) fixed record, read in this exact order:
  block A: 3× float32 LE   (CONFIRMED position vec3 -- real sample values match world-coordinate
                             scale, e.g. (23820.6, 844.9, 15873.0))
  block B: 3× float32 LE   (contains genuine radian angle values in real samples, e.g. exact -π/4,
                             -π/2 -- an orientation/rotation component, exact axis order unconfirmed)
  int32 LE    mode          -- per the decompile, passed into FUN_8c0326fc(slot, mode): the
                                 ALREADY-DOCUMENTED real camera constructor (`API[124]`/create_camera,
                                 15-mode 0-14 enum, see todo.md's "Third-person follow camera" row) --
                                 **this exact field INDEX is unconfirmed against real data** (see the
                                 observations below the byte layout)
  int32 LE    slot_id       -- read from file, incremented by 1 and passed as FUN_8c0326fc's slot arg
                                 (same index-uncertainty caveat as `mode`, immediately above)
  22 more int32/float32 LE fields -- read but not decoded; mode-specific parameters consumed by the
                                 already-documented FUN_8c033xxx mode-handler cluster (FUN_8c033104
                                 pos/target setter, FUN_8c033244/FUN_8c0336c4/FUN_8c0338dc/FUN_8c033660/
                                 FUN_8c03377c/FUN_8c0337e8/FUN_8c033844/FUN_8c033724, all already named
                                 in todo.md's camera Follow-ups 1-3) plus 2 direct writes into the
                                 camera struct's own FOV-related fields (+0x16c/+0x170/+0x174, matching
                                 the already-documented active-camera parameter cache block)
```

**Preliminary real-data observations (2026-07-16, not a full re-verification)**: read 3 real `CAMS` records from `E2_GASSTATION.AGD` as raw int32/float32 arrays without re-deriving the exact stack-offset-to-read-order mapping via disassembly (the DOOR/ITEM/DYNO section above found that kind of manual mapping is error-prone, so treat this as directional, not confirmed). Field index `[0:3]` is unambiguously a position vec3 (values like `(23820.6, 844.9, 15873.0)`, matching world coordinate scale). Somewhere in `[3:6]` are genuine angle values in radians — exact `-π/4` and `-π/2` appear in real samples, confirming an orientation/rotation component exists (consistent with the documented "block B" hypothesis, though which of the 3 sub-fields is yaw/pitch/roll isn't determined). Field index `[25]` is `1.29`-`1.40` radians (≈74°-80°) across all 3 samples — a very plausible camera FOV angle. Fields `[14,15,16]`=`100,100,100` and `[17]`=`300`, `[18]`=`6`, `[24]`=`300` are constant across all 3 samples (default/shared parameters); fields `[19-23]` and `[26-29]` are all zero in every sample (unused in this mode, or generic zero-default). The `mode`/`slot_id` field-index assignment documented above (index 6/7) could not be confirmed against this real data — real values at those positions (`12/21/22` and `1/0/0`) don't cleanly fit either a 0-14 mode enum or an obviously-sequential slot-id scheme, so that specific mapping should be treated as unconfirmed pending a proper disassembly-based re-derivation, not taken at face value.

**This closes a real, previously-flagged mystery from earlier in this session's camera investigation.** `todo.md`'s "Third-person follow camera" row (Follow-up 1) had established that `API[124]`/`create_camera` (`FUN_8c0326fc`) — a rich 15-mode camera constructor — is **never called by any of the 297 real `.ASB` scripts** in the asset corpus, and concluded the mode system "has no confirmed live user in the available data." **That conclusion was correct but incomplete**: `FUN_8c0326fc` isn't ASB-script-driven at all — it's driven directly by this `CAMS` level-data file, loaded once per room alongside `PATH`/`DOOR`/`ITEM`/`LOAT`/`DYNO`. The mode-branching logic (checks against `slot_id == 2/4/7/8`, gating extra setup including a `"Hero must be created before cameras are loaded!"` hard error for player-relative modes) reuses the exact `FUN_8c033xxx` handler cluster already reverse-engineered in that investigation's Follow-ups. This makes the 15-mode camera system a real, live, data-driven feature after all — just fed by level data rather than scripts, and still not ported (same blocker as before: the big mode handlers are hundreds of lines each of FPU-mangled decompile).

**Not implemented, not fully decoded**: `CAMS`'s 22 undecoded per-record fields, `DOOR`'s `field2`/`extra`/`field_a` value semantics (byte layout itself now byte-verified), ~~`DYNO`'s `id`/`field1` semantics~~ (**both resolved 2026-07-31** — `id` is the script-facing instance handle `API[28]` takes, `field1` is a two-bit flags byte; see the DYNO section's update block), `PATH`'s per-point `field` (confirmed always `0` in the one sampled path but not otherwise decoded), and `ITEM`'s exact `placement_class` semantics are all unconfirmed. (`PATH`'s `link` array addressing scheme, previously listed here as unconfirmed, is now resolved — see above.)

**PC-side loader implemented** (`src/agd_loader.h`/`.c`, `agd_load`/`agd_load_file`/`agd_free`): parses `PATH`/`DOOR`/`ITEM`/`LOAT`/`DYNO` per the layouts above into a malloc'd `AgdFile`. `CAMS` is deliberately skipped structurally (header + fixed 120-byte-per-record stride, both confirmed) rather than parsed field-by-field, since its per-record semantics beyond position/rotation remain unconfirmed (see above). Validated against **all 54 real `.AGD` files** currently in `assets/` via a standalone recursive test harness (not part of the Makefile/binaries, per this project's "no test framework" convention) — every file loads successfully with no crashes or leftover-byte errors. Found one harmless surprise along the way: real files carry trailing `USRN`/`USRC` tags *after* `EOF_` (e.g. `"DanielW"`/`"DANIEL_NT4"` in `E2_GASSTATION.AGD`) — level-authoring-tool metadata (developer username/computer name) the game itself never reads (matches the decompiled loop, which just stops at `EOF_`); the loader correctly ignores it by design, not by accident. **Not yet wired into gameplay** *on this port*: no ASB API integration (e.g. an `assign_patrol_path`-shaped entry point mirroring the real `FUN_8c0242d8`) or object-spawning consumer exists yet — this pass delivers a tested, standalone parser only, matching how `.ACT`/`.APT` were first introduced before later gameplay-wiring passes.

**Correction (2026-08-12, todo.md (181)): on the DC, `PATH` most certainly IS consumed, and the consumer was in front of us the whole time.** `FUN_8c0c25a8` appends every non-`Path_SearchPoints` group to a named-list registry at `DAT_8c24fa04` (created with capacity `0x14` by the boot init `FUN_8c04c00c`, cleared by `FUN_8c04cdc0`), and nine functions read it back through `FUN_8c0a1c68(&DAT_8c24fa04, name)`. The important one is **`FUN_8c0571f4` — `API[173]`/`spawn_enemy`**, which takes *two* path names among its 9 arguments and hard-errors with `"Pathname not found: '%s'"` if either misses. The corpus names split cleanly into a patrol route (`Path_Patrol_01`…`06`, `Patrol_Path_06`) and a search/alert route (`Path_Search_01`…`06`, `Path_Search`, `Path_Alert`, `Path_Gladiator`). Others: `FUN_8c0b5380` (`"Spiders_Path"`), `FUN_8c0242d8` and five more ASB entry points, plus `FUN_8c09baec`/`FUN_8c09bbfc`, which save and restore the registry count in the checkpoint snapshot.

The earlier claim that the consumer was `FUN_8c0204e8` (via `API[81]`/`API[515]`) was a **misattribution** — that function walks the `.AAD` manifest's `STAT` per-clip adjacency graph at `object_type+0x44` (16-byte records, two link lists), an animation blend graph, not this 24-byte single-list waypoint graph. The supposed "unfound on-disk→runtime conversion function" therefore never existed; the two formats were simply different formats. See the AAD section.

**Follow-up (2026-07-22, new session): found the real ASB API entry point this gap above was waiting on — `API[225]`/`load_room_gamedata` (`FUN_8c02500c`).** Found via the corpus-usage ranking sweep (62 real corpus call sites across 62 different scripts, 1:1 — one call per room). Pops 2 refs (name parts) and forwards straight into the already-confirmed container dispatcher, `FUN_8c0c0d4c` — i.e. this is literally "load `HeadHunter\GameData\<name1><name2>.agd` and process it," called once per level/room. **Also newly found: `FUN_8c0c0d4c`'s own post-parse tail runs 3 spawn loops that turn the parsed placement data into live objects via the confirmed generic spawn primitive (`FUN_8c09934a`)** — not previously documented in this section: (1) a `0x2c`-byte-stride table (`DAT_8c14b0a0`/`_DAT_8c233ea8`, matching `DOOR`'s already-noted in-memory stride exactly) resolves each door's `Doors\<name>` model and spawns it; (2) the confirmed `ITEM` runtime table (`DAT_8c150dec`/`DAT_8c150df0`) resolves `Items\<name>` and spawns each pickup; (3) a 3rd `0xc`-byte-stride table (`DAT_8c14b0ac`/`_DAT_8c23556c`) resolves object names directly (no prefix) and spawns them too — plausibly the actual `DYNO` instantiation call, previously only connected to a name-keyed *lookup* (`FUN_8c056848`) rather than a spawn. This closes the "no object-spawning consumer exists yet" gap on the native-code reference side (this port's own `src/agd_loader.c` still isn't wired to spawn anything from the parsed data — that PC-side work remains open, but the real DC-side spawn mechanism is now fully identified). Not implemented on this port; `asb_api.c`'s `api_225` label-only fix, pop shape already correct.

**Follow-up (2026-07-31): the DYNO third of that spawn work is implemented on this port.** `api_225` now finds the mounted archive's `.AGD`, parses it, and calls `agd_dyno_spawn_all()` (`src/agd_loader.c`), which spawns one `GameObject` per DYNO instance and keeps the id → object registry the three lookups above read. Measured in-game: BANK 51/51 instances spawned with 0 models missing, MALL_MAINFLOOR 21/21, HQ_1 9/9; `API[28]` returns a real handle where it previously returned "no object" at all 718 corpus sites. Three deliberate deviations, each for a stated reason: the miss value is `-1` rather than `FUN_8c0567f8`'s `0` (handles here are objman slots and slot 0 is Jack); no animation is started on spawn (`objman_create_from_aob()` would auto-play clip 0, but a prop's clip is its *reaction* — `GATEBOM_BA_OPEN`, a barrel bursting — and the DC's spawn loop starts nothing); and each record remembers its object's name so a lookup can reject a stale slot, which the DC does not need because `FUN_8c094e6c` empties the table from level init and not every level script here calls `API[225]` (FACTORYAREA has 42 DYNO records and never loads them). **Still not implemented: the DOOR and ITEM spawn loops**, and the `flags & 2` script auto-link described in the DYNO section above.

Reference: `FUN_8c0c0d4c` (container dispatch + `DOOR`/`ITEM` post-parse consumers), `FUN_8c0c25a8` (`PATH`), `FUN_8c0c2006` (`CAMS`), `FUN_8c0c1c10` (`DOOR`), `FUN_8c0c19d0` (`ITEM`), `FUN_8c0c1864` (`LOAT`), `FUN_8c0c1de8` (`DYNO`), `FUN_8c0242d8` (ASB API path-assignment stub), `FUN_8c0a1c68` (name-lookup), `FUN_8c0cf0b0`/`FUN_8c0cf10e`/`FUN_8c0cf1b2`/`FUN_8c0cf0f8`/`FUN_8c0cf210` (`Path_SearchPoints` runtime module — **traced**, see the subsection above), `FUN_8c07100c`/`FUN_8c070f98` (generic unlock-flag check/set primitives) — Ghidra, `1ST_READ.BIN`.

## MOVIES — Cutscene/FMV format is `.4XM`, not Sofdec (ground-truthed 2026-07-17)

`dump_v2/cd{1,2}/MOVIES/*.4XM` (26 files on cd1 alone, ~600 MB, including a stray `UNFINISHED.4XM`) are the game's real cutscenes — `todo.md`'s "Sofdec `.SFD` video+audio demux" row had assumed these were Sega/CRI's proprietary Sofdec codec (there is no `.SFD` file anywhere in the dump; that assumption predates this pass and was never verified against real data). They are not Sofdec at all.

**Real format: RIFF container, `4XMV` FourCC** — the "4X Movie" format (named for its RIFF list tag), a public, long-documented format with existing open-source support:

```
"RIFF"        (4-byte magic)
uint32 LE     file size - 8
"4XMV"        (4-byte form type)
"LIST" "HEAD" ...   header chunks, including an "HNFO"/"name" sub-chunk carrying a literal
                    original build-machine path, e.g. "D:\Headhunter\Scene0..." (authoring-tool
                    metadata, harmless — same class of trailing dev-metadata already seen in this
                    project's `.AGD` USRN/USRC tags and the `.AOA` CANI variant's USRN/USRC/FIGG tags)
... standard RIFF video/audio frame chunks (LIST "movi", "ifrm"/"vfrm" video packets using a
    proprietary 4X DCT-based codec, "snd_" audio packets using 4-bit ADPCM) ...
```

**Already fully supported by stock FFmpeg** — confirmed directly, no custom decoding needed:
```
ffprobe MOVIES/SCENE0.4XM
  Video: 4xm, rgb565le, 640x480, 30 tbr        Audio: adpcm_4xm, 44100 Hz, 2 channels, s16p
ffprobe MOVIES/SCENE01_06.4XM   (the game's real intro cutscene, a "Crime Crackdown" news broadcast)
  Video: 4xm, rgb565le, 640x368, 29.97 tbr     Audio: adpcm_4xm, 44100 Hz, 2 channels, s16p
```
`ffmpeg -i ... -vframes 1 out.png` produces a correct, undistorted real frame for both files (visually confirmed, not just probed) — `libavformat/4xm.c` (demuxer) and `libavcodec/4xm.c`/`adpcm_4xm` (decoders) handle the entire format already, since FFmpeg has shipped 4XM support for other games using this format for over two decades.

**What `libsofdec.a` actually contains**: every symbol-matched function under that library name in `ghidra_output/` (`ADXT_*`/`ADXB_*`/`ADXSTM_*`/`ADXF_*`/`ADXSJD_*`, already stubbed in `sdk/impl/sofdec.c`) is CRI's **ADX audio codec** API, not a video decoder — no distinct Sofdec video-decoder symbol group exists anywhere in the corpus. CRI historically bundled ADX (audio) and Sofdec (video) as one "Sofdec" branded AV middleware product, which is almost certainly why this build's audio library retained the `libsofdec.a` archive name even though its actual cutscene video uses the unrelated 4XM format instead.

**Practical result**: FMV/cutscene playback needs no codec reverse-engineering at all — linking `libavformat`/`libavcodec` (or shelling out to `ffmpeg`) is sufficient to decode every real cutscene in this dump today. Not implemented on the PC port yet (no movie-player scaffold exists); `MOVIES/*.4XM` files live directly in the GD-ROM filesystem (like `1ST_READ.BIN`/`AUDIO64.DRV`), not inside an `.AHF` archive, so the PC port's asset loader would need a new direct-filesystem read path for them, distinct from `ahf_manager.c`'s archive-relative lookups.

**Follow-up (2026-07-23, new session): found the real DC-side movie-playback driver, `FUN_8c11eca4` (866 lines) — the runtime counterpart to the file-format finding above, not previously traced.** Found via a large-function sweep; its own caller, `FUN_8c09e904`, builds the path via a real recovered format string, `"Scene_%s.4xm"`, confirming the connection directly rather than by address proximity. `FUN_8c11eca4` itself calls real `libkamui2` renderer functions — `kmChangeStripTextureSurface`/`kmContinuePass`/`kmRender`/`kmSetStrideWidth` — i.e. it decodes video frames and uploads them as a strip-textured surface each frame, the expected shape for streaming FMV playback on PowerVR-style tile-based hardware; also calls the confirmed per-frame delta-time updater (`FUN_8c016df8`) for its own timing. Takes a completion callback (`code *param_2`, the caller passes `&LAB_8c09e896`) — a real "play this movie, call me back when done" API. Not traced further (the actual DCT/ADPCM codec math, if inlined here rather than in a separate library region, wasn't identified this pass) — not needed anyway, since `libavcodec`'s own 4XM support already handles decoding for this port. Documentation only, no code changes.

## VMU Save Block — real byte layout (ground-truthed 2026-07-18)

The VMU save *chain* (real `buSaveFile` call, reachable from the in-game Save menu) was already traced in an earlier pass (`todo.md`'s "Parse DC VMU save block format" row). This pass opens the actual **save data buffer** built before that call and identifies what it contains, byte-for-byte, by reading the snapshot builder (`FUN_8c09c5ec`, called from the real save path `FUN_8c1178c0`) and its exact inverse, the load-side restore function (`FUN_8c0dc9a8`/`FUN_8c0dcb04`/`FUN_8c0dcc50` — copy the same addresses in the opposite direction, confirming the boundaries byte-exact).

The buffer is `0x2c68` (11368) bytes total, built at a fixed staging address (`&DAT_8c24a780`):

```
offset 0x00  uint32 LE    active character selector (Jack/Angela) -- _DAT_8c2e1a3c
offset 0x15  char[50]     current/pending scene name (direct copy from 0x8c24766c, the same
                          scene-name buffer FUN_8c095444's real scene-transition-request function
                          reads/clears elsewhere in this codebase)
offset 0x48  uint32 LE    the current GD-ROM disc number (DAT_8c15174c via FUN_8c09ec68) -- traced
                          the writer, FUN_8c09ebc4: probes for a "DISCn"-style marker path for
                          n=1..3 (`FUN_8c124748` builds the path, `FUN_8c0a1ff8` checks existence)
                          and stores whichever n is found. Makes sense for a 2-disc game (this dump
                          is cd1+cd2) -- almost certainly here so a save made after the disc-swap
                          point can prompt "please insert disc 2" on load. Two other writers
                          (`FUN_8c02a974`, and `FUN_8c0866a4` -- the save menu itself) hardcode `= 2`
                          in specific contexts (plausibly forcing/confirming a disc-2 state at a
                          disc-swap trigger), not traced further
                          -- TRACED 2026-08-09, see "The INSERT DISC 2 prompt" below; the guess in
                          this entry ("so a save made after the disc-swap point can prompt on load")
                          is confirmed by the shipped localization, which carries "Load from Disc 1"
                          and "Load from Disc 2" as load-menu entries
offset 0x4c  char[50]     a second scene-name-like string (staged via 0x8c24d444, itself filled
                          from 0x8c2476ac elsewhere -- a DIFFERENT scene-name global from the one
                          above)
                          -- CORRECTED 2026-08-16, todo.md (253): this entry used to claim "up to
                          3 extra digit characters appended if a sub-index global (_DAT_8c238738)
                          is nonzero (chapter/sub-level variant?)". BOTH halves were wrong. The
                          suffix is appended to offset 0x15, NOT here (FUN_8c09c5ec's order is
                          strncpy(base+0x4c,...) -> strncpy(base+0x15,...) -> strncat(base+0x15,
                          ...); `add #21` is 0x15, while 0x8c24a7cc - 0x8c24a780 is 0x4c). And it
                          is not digits/a chapter index: the format string at 0x8c13c298 is
                          " V%d", fed with _DAT_8c238738 + 1 -- the NEW GAME PLUS playthrough
                          number, so a save from the 2nd run displays "<scene> V2". FUN_8c1247f8
                          is strncat (walks r4 to its NUL first), ROM-verified, so the name really
                          is extended rather than overwritten
offset 0x80  bytes[0x2be4] the bulk of the save -- a live copy of a second, separate fixed
                          global staging region (0x8c2cf04c), itself broken into 6 named
                          sub-blocks (all confirmed via the load-side restore function's own
                          memcpy address pairs, which are the exact mirror image):

    +0x000  bytes[0x1840] (6208B)  the numbered bank/bit FLAG STORAGE array itself --
                          confirmed byte-exact: this is literally `FUN_8c07100c`/`FUN_8c070f98`'s
                          real backing store (their base address, decoded from the two's-complement
                          literal in the decompile, is exactly this offset's live address,
                          0x8c235958) -- i.e. this single block IS every numbered unlock/story/
                          progression flag in the whole game (License unlocks, VRMenu first-boot
                          gate, pause-menu early-game gate, Extras/gallery tiers, driving-test
                          progress, etc. -- all confirmed elsewhere in this doc/`todo.md` to go
                          through this exact primitive)
    +0x1840 bytes[0x40]   (64B)    the single-ID flag BYTE array -- same technique confirms this
                          is `FUN_8c07107e`/`FUN_8c071064`'s real backing store (base address
                          0x8c237198), one byte per numbered ID (e.g. the `0xbd`-ID gate already
                          ground-truthed for the Pause Menu/VRMenu one-time-substitution mechanic)
    +0x1880 bytes[0x14]   (20B)    small inventory-adjacent state, reset together with the
                          inventory banks below by the same function (`FUN_8c08f13c`) -- plausibly
                          per-character equipped-item-slot selection, not confirmed further
    +0x1894 bytes[0x318]  (792B)   larger inventory-adjacent state, same reset function --
                          plausibly per-item extra data (e.g. ammo counts), not confirmed further
    +0x1bac bytes[0x800]  (2048B)  **Jack's full 256-slot inventory bank**, confirmed identical
                          to the already-ground-truthed live address `0x8c246344` from the item/
                          gadget-wheel and HP investigations elsewhere in this doc
    +0x23ac bytes[0x800]  (2048B)  **Angela's full 256-slot inventory bank**, same confirmation,
                          live address `0x8c246b44`
```

**Confidence**: the overall block boundaries and byte counts are exact (confirmed via matching `memcpy`/`memset` sizes between the save-side snapshot builder and the load-side restore function, which must agree byte-for-byte or save/load would desync — they do). The two largest identified sub-blocks (the bank/bit flag array and the two character inventory banks, together `0x1840+0x800+0x800` = 8256 of the 11368 total bytes, ~73%) are **fully confirmed**, not guessed, via literal base-address arithmetic matching already-ground-truthed primitives from unrelated earlier investigations in this project. The remaining ~27% (two scene-name strings, one single subsystem value, and the two small inventory-adjacent blocks) is understood at the "what kind of data, what size" level but not decoded field-by-field.

**Not implemented on the PC port** — no VMU/save-file emulation exists in `sdk/impl/`. If ever implemented, this is now a complete enough spec to build a real save file writer/reader: the flag-storage blocks alone (which cover nearly every "has the player unlocked X" check in the whole game) are the highest-value target, since they're both exactly located and already have working accessor primitives (`FUN_8c07100c`/`FUN_8c070f98`/`FUN_8c07107e`/`FUN_8c071064`) that a PC-side implementation could reuse directly.

**Correction (2026-07-17): the sub-block ORDER/OFFSETS in the table above were wrong — sizes were right, positions weren't.** The previous pass inferred offsets from a plausible-sounding cumulative story rather than direct address arithmetic. Re-derived the real layout by computing `dest_address - 0x8c2cf04c` for every individual field write in the three functions that actually touch this buffer field-by-field: `FUN_8c0dc9a8` (gathers live state → bulk, called on every scene-transition completion from `FUN_8c0954b4`, *not* only at VMU-save time as previously assumed), `FUN_8c0dcb04` (light restore: bulk → live, ends by requesting a scene transition via `FUN_8c095444`), and `FUN_8c0dcc50` (heavy restore: bulk → live, additionally resets the enemy table and several more subsystems — a previously-undocumented distinction between the two restore paths; which callers pick the light vs. heavy path wasn't traced this pass). Real offsets, confirmed exact because consecutive fields land back-to-back with zero gap:

```
+0x0C  (8B)   position-like pair, source _DAT_8c248364/_DAT_8c248374 -- IDENTIFIED this pass,
              see below (player's saved world position)
+0x14  (8B)   pair, source _DAT_8c2e1ab0/_DAT_8c2e1ab4/_DAT_8c2e1ab8 (inside the confirmed
              player-context struct at 0x8c2e1a14, field +0x9c) -- not decoded further
+0x18  (0x14B, 20B)   still unidentified, live address 0x8c247344, reset alongside the
              inventory banks by FUN_8c08f13c -- no consumer found beyond gather/restore
+0x2C  (0x318B, 792B) still unidentified, live address 0x8c2e1e3c, same reset function --
              no consumer found beyond gather/restore
+0x344 (0x800B)  Jack's inventory bank (0x8c246344) -- as before
+0xB44 (0x800B)  Angela's inventory bank (0x8c246b44) -- as before
+0x1344 (4B)  equipped weapon/gadget category index, source _DAT_8c2e1bc0 -- confirmed via
              FUN_8c0dcb04/cc50 both feeding it straight into FUN_8c08feb4 (the equip-weapon
              primitive) as `&DAT_8c152140 + value*0x1c`, the same 11-entry weapon-category
              table from the Gadget/weapon-use investigation
+0x1348 (4B)  source DAT_8c15143c -- likely current chapter/scene-group index, not confirmed
+0x134C (0x14B, 20B)  populated by FUN_8c073f28(ptr), not decoded
+0x1360 (0x1840B)  the numbered bank/bit FLAG STORAGE array (0x8c235958) -- as before, just at
              the correct real offset now
+0x2BA0 (0x40B)    the single-ID flag BYTE array (0x8c237198) -- as before, correct real offset
+0x2BE0 (8B)  final field, source 0x8c149f38/0x8c149f3c cluster, not decoded
```

**The last 4 bytes of the buffer, offset `0x2c64`, were never documented** (the layout above stops at `0x80 + 0x2be4 = 0x2c64`, but the buffer is `0x2c68`). Found 2026-08-16, `todo.md` (253):

```
offset 0x2c64  uint32 LE   NUMBER OF GAMES CLEARED -- the New Game Plus playthrough counter
                           (_DAT_8c238738). Writer 0x8c09c664 (`*0x8c24d3e4 = *0x8c238738`, and
                           0x8c24d3e4 - 0x8c24a780 = 0x2c64); reader FUN_8c09c6c2, which restores
                           the global from it before calling the documented FUN_8c0dcebe/
                           FUN_8c0dcb04 restore paths. Named by the game itself via debug-menu
                           entry 27, "INCREASE NUMBER OF GAMES CLEARED - %d:" (todo.md (117)).
                           It scales real gameplay: .PPF tag 4 += 0.15*N (enemies take cover more
                           often), .PPF tag 10 -= 5*N (enemies react faster), and room+0x444
                           += 2*N (API[563]'s aux_int, the room-clear quota). Distinct from the
                           flag-0xc progression tier -- see memory/project_difficulty_tier_
                           correction.md; that correction does not apply to this counter
```

This accounts for the full `0x2be4` bulk (`0x2BE0+8 = 0x2BE8`, a few bytes past the nominal end, consistent with double-word alignment padding — not investigated further). **A 5th block exists in the same source functions but is NOT part of the persisted save**: `FUN_8c0dcc50` also memcpy's a `0x1400`-byte block (source `0x8c242200`) to/from staging offset `0x2BE4` — exactly the first byte *after* the `0x2be4`-byte region `FUN_8c09c5ec` actually copies into the save blob. It's real, live, per-scene-transition-synced data sharing the same base staging buffer, but never reaches the VMU file — a trap for anyone re-deriving this layout from the gather/restore functions alone without cross-checking against `FUN_8c09c5ec`'s literal `0x2be4` copy size.

**New identification, this pass**: the `+0x0C` field (`_DAT_8c248364`/`_DAT_8c248374`) is the **player's saved world position**, restored by `FUN_8c09568c` (called right after `FUN_8c0dcb04`/`FUN_8c0dcc50` set the `DAT_8c248360` "restore just happened" flag, from `FUN_8c0954b4`'s post-scene-load handler). Depending on the current game mode (`FUN_8c073980()`, values `5`/`6`), it either repositions the camera (`_DAT_8c2e1570`, mode 6) or the actual player object (`FUN_8c0ff994(0x8c2e1a14, ...)`, mode 5) to this stored position, then calls `FUN_8c037520` (a camera-position setter). This is the concrete mechanism that puts Jack back where a save was made after a VMU load — a real, if minor, piece of evidence for `todo.md`'s "Checkpoint / autosave" row (already resolved as "manual-save-only, no autosave") and "Map VMU state → PC save file" row.

**`+0x2C`/792B block IDENTIFIED (2026-07-17, same day, second pass)**: it's the per-weapon-type submesh-visibility/foley-keyframe table, an 11-entry array (one record per weapon/gadget type) with `0x48`-byte stride — `11 × 0x48 = 0x318`, matching the block size exactly. The table's real base (`0x8c2e1e40`, per its consumer `FUN_8c101f9c`) sits 4 bytes inside the block's own base (`0x8c2e1e3c`); the 4-byte lead-in wasn't resolved further, but the size/consumer match is otherwise exact. Each entry holds (at least) 7 submesh-index fields (entry offsets `+0x00`/`+0x08`/`+0x0c`/`+0x14`/`+0x18`/`+0x1c`/`+0x20`, consumed by a one-line visibility setter `FUN_8c0ffe74`) plus 2 more fields (`+0x24`/`+0x28`) that seed the frame-accurate weapon-foley keyframe array documented in `todo.md`'s "Gadget / weapon use" row. Full writeup: that row's Follow-up. Being part of the save blob means per-weapon submesh/foley config is per-save-file — plausibly because it also encodes which submesh indices are valid for gadget types the player hasn't unlocked yet.

**All 11 slots NAMED (2026-08-15, `todo.md` (234)).** The table lives above the image boundary and
cannot be read statically — but its *initialiser* can. `FUN_8c100c7c(player_obj, 0x8c2e1a14)`
(`0x8c100c7c`–`0x8c101f86`, ~4.9 KB, never exported by Ghidra: its prologue starts on
`mov.l r8,@-r15`, two bytes before the `sts.l pr`, and the only call to it lives in a caller's
literal pool) fills every field by resolving a **submesh name** through `FUN_8c0ca38c(obj, name)` —
a linear name scan over `obj[4]`'s submesh list, `-1` on miss. Its single caller is `FUN_8c0caa44` =
`API[241]`/`possess_as_player`, gated on game mode `5` (on foot) or `FUN_8c07100c(0xbd, 3)`.

| type | `+0x00` weapon | `+0x0c` | `+0x14` muzzle flash | `+0x18`/`+0x1c`/`+0x20` | `+0x24` | `+0x28` |
|---|---|---|---|---|---|---|
| 0 | *(empty)* | | | | | |
| 1 | `Wp_BlackGuardian` | | `…_Flame` | | `…_P` | `…_Shell_P` |
| 2 | `Wp_BlackGuardian` | | `…_Flame` | `Wp_BlackGuardian_Upgrade` | `…_P` | `…_Shell_P` |
| 3 | `Wp_NeuroStunner` | | `…_Flame` | `WP_NeuroCharge_01`/`_02`/`_03` | `…_P` | `Wp_BlackGuardian_Shell_P` |
| 4 | `Wp_Mp5` | | `…_Flame` | | `…_P` | `…_Shell_P` |
| 5 | `Wp_Spas` | `Wp_Spas_Second` | `…_Flame` | | `…_P` | `…_Shell_P` |
| 6 | `Wp_MissileLauncher` | | `…_Flame` | | `…_P` | |
| 7 | `Wp_Grenade` | | | | | |
| 8 | *(empty)* | | | | | |
| 9 | `Wp_Mine` | | | | | |
| 10 | `Wp_Gun` | | `…_Flame` | | `…_P` | `…_Shell_P` |

Field roles follow from the names: `+0x00` the weapon mesh, `+0x0c` a second mesh (Spas only),
`+0x14` the muzzle flash, `+0x18`..`+0x20` upgrade / charge-level meshes, `+0x24` the muzzle
particle emitter, `+0x28` the shell-ejection emitter. The "empty" name is `0x8c140698`
(byte-checked), which resolves to `-1`; types 0 and 8 are entirely empty — unarmed, and an unused
slot. This refines the sentence above: `+0x24`/`+0x28` are *submesh indices resolved from
`…_P`/`…_Shell_P` names* exactly like the other seven; whether they additionally seed the foley
chain is untested either way.

This closes `todo.md` (228)'s open question about the per-weapon noise table and **disproves its
guess**: type 3 is not a silenced pistol, it is the **NeuroStunner** — an electric stun weapon,
hence genuinely silent, with the three `WP_NeuroCharge_0x` meshes as its charge levels. Type 10 is
the plain **pistol**, the one weapon with the small 500-unit noise radius instead of 2500. Types 7
and 9 are the grenade and the mine, silent *in that table* only because they raise their own noise
events elsewhere (`5000f`/`2500f` and `5000f`, `todo.md` (227)).

**`+0x18`/20B block IDENTIFIED (2026-07-17, third pass)**: it's the player's **current-ammo-count array**, one `int` per ammo category, 5 categories total (`20 / 4 = 5`). Found via `FUN_8c08f608` (the already-ground-truthed ammo/availability check called throughout the weapon-use system): given an `item_id`, it first checks whether that id matches one of 5 entries in a parallel, fixed const table at `&DAT_8c15229c` (stride `0x48`, via `FUN_8c08fbe6`) — if so, the id names an *ammo category* rather than a regular inventory item, and the matching slot's current count is read straight from this block (`*(int*)(slot*4 + 0x8c247344)`). If the id does *not* match (a regular item), it falls back to the normal 256-slot per-item inventory array (`_DAT_8c246340`) instead. So Headhunter tracks ammo two ways: individual pickup items in the normal inventory bank, and pooled ammo counts (shared across every weapon that consumes the same ammo type) in this separate 5-slot array — confirming the "handgun ammo shared between the pistol and silenced pistol" style design hinted at by the weapon-category table's own structure. Found while reading `FUN_8c07d808` (`hud_ah`)'s full body for an unrelated reason (checking gauge slots 0/3) — the ammo-HUD-number-drawing code there also reads this same block via `_DAT_8c2e1c0c*4 + 0x8c247344` (an ammo-category index selected elsewhere, not traced this pass) minus a per-weapon-type value from the neighboring weapon-submesh table, to compute the displayed "remaining ammo" figure. **This closes the VMU save investigation completely — both of the last 2 unidentified blocks are now identified.**

### The "INSERT DISC 2" prompt — both hardcoded disc writers traced (2026-08-09)

The `offset 0x48` entry above left the two writers that hardcode `DAT_8c15174c = 2` as "not traced
further". Both are now traced, and the first turns out not to set a flag but to **put the prompt on
screen**.

**`FUN_8c02a974` is `API[596]`** — `(0x8c1486a8 − 0x8c147d58) / 4 = 596`, i.e. it sits in the ASB
`CALL_API` dispatch table, and `asb_api.c` already carried it as `force_disc2_state (tentative)`
with `S65_MOVIE.ASB` as its only corpus caller. That entry described `FUN_8c123e20` and
`FUN_8c083534` as "2 untraced utility functions". They are not:

* `FUN_8c123e20` is the already-documented 17-entry jump table into one shared fallthrough chain.
* **`FUN_8c083534` builds the screen**: `FUN_8c073980()` / `FUN_8c073870(2)` / `FUN_8c08a434()`,
  then **two** text lines via `FUN_8c0e9e74(Font_menu, x=0x208, y=0x2f and y=0x3e, white,
  width 0x168)`, then `DAT_8c14da20 = 2` (a screen index) and `DAT_8c14b730 = 1`.

**Confirmed against the shipped assets, independently of the ROM.**
`assets/HEADHUNTER/LOCALE/STRING_COLLECTION.CSV` carries exactly one two-line disc-swap body under
its own heading:

```
"INSERT DISC 2;DISC 2 EINLEGEN;INSÉRER LE DISQUE 2;INSERTA EL DISCO 2;"
"and change the disc. After replacing Disc 1;…"
"with Disc 2, close the disc door.;…"
```

Two strings in the asset, two draw calls in the code. The **line count** is the check here, not the
wording.

**`FUN_8c0866a4`** (285 lines; `Font_menu` / `Font_Estile` / `font_small` / `font_options_big`)
drives that screen. In its confirm branch — after `FUN_8c09c34c(slot + 1)` — it sets
`DAT_8c15174c = 2`, starts a 20-frame counter and then calls `FUN_8c095444("MainMenu")`. So **the
disc-2 handover returns to the main menu rather than loading a level.** (One branch of a large menu
function was read, not the whole function — that is the reach of the claim.)

The same CSV also carries `"Load from Disc 1"` / `"Load from Disc 2"` as load-menu entries, which
turns the `offset 0x48` entry's guess about *why* the save records a disc number into a confirmed
fact.

**The `.ID` files.** `DISC/DISK1.ID` (cd1), `DISC/DISK2.ID` (cd2); the ROM's path pattern is
`DISC\disk%d.id` at `0x8c13c4e8`, and `FUN_8c09ebc4` probes **n = 1, 2, 3** — built for up to three
discs, two shipped. The probe is a pure existence check: `FUN_8c0a1ff8(path, …)` immediately
followed by `FUN_8c0a22ec(handle)`, with no read in between. The contents are therefore never
parsed — and they are an easter egg: cd1 holds Swedish song lyrics ("Vi äro musikanter ifrån
skaraborg"), cd2 a Swedish joke. Amuze was a Swedish studio. Worth recording only to close the
question of whether there is a format inside: there is not.

## ACM — CutScenes (in-engine scripted cutscene sequencer, newly discovered 2026-07-22)

A previously completely undocumented file format, own `.acm` extension, loaded from `HeadHunter\CutScenes\<name>.acm` (path prefix, loader error strings, and the `"rb"` open-mode string all read directly from the ROM's literal pool: `s_CutScenes__8c133e60`/`&DAT_8c133e6c`/`s3_8c133e74`). Real files exist, pre-extracted, throughout `assets/*/CUTSCENES/*.ACM` — **36 files total** across the corpus (e.g. `assets/S22_GS/CUTSCENES/GAS_CUT03.ACM`). Distinct from, and not to be confused with, 2 other already-documented cutscene-adjacent systems: the pre-rendered `.4XM` RIFF movies under `MOVIES/` (this doc's own "MOVIES" section), and the raw per-clip `CANI` camera-path keyframe format under `HEADHUNTER\CAMERAANIMATION\`. `.ACM` is the missing piece that actually **directs** a scene — it ties named actors (with position + pose-animation reference), a sound cue, and a camera-path reference together into one timed sequence — plausibly consuming `CANI` camera assets and character `.AOA` poses as its own sub-resources, though that link isn't proven byte-for-byte yet.

**Loader**: `FUN_8c049c4c(name, path)`, real ASB entry point **`API[430]`** (`FUN_8c028218`, previously a completely unlabeled generic stub — relabeled `load_cutscene_acm`) — pops `(path_ref, name_ref)`, returns a handle. **Exactly 36 real `CALL_API 430` sites exist across the whole 297-script corpus, matching the 36 real `.ACM` files 1:1** — strong confirmation this is the genuine load entry point, not a coincidental hit.

**Container structure**: no separate file-level magic — the format is a flat sequence of 4-byte-tag chunks (matched against an up-to-17-entry known-tag table via `memcmp`; hard errors — `"Invalid chunk in \"CutScene\" file"` — on an unrecognized tag), and the **first chunk, always `AMCT`, doubles as the file header**. Every chunk shares one small preamble: `char[4] tag`, then `uint32 LE sub_version` (read once per chunk, before the tag-specific dispatch — e.g. `3` for the sample file's `AMCT` chunk, `2` for its `CTCH`/`CHCK` chunks, `1` for the terminator-style chunks `CHEN`/`STEN`/`CAEN`/`CTEN`) — higher sub-versions unlock extra trailing fields in at least the `AMCT` case (see below), consistent with this being a real content-versioning field, not a random constant. Chunk types identified so far (byte-verified against `GAS_CUT03.ACM`, not yet individually verified against a 2nd file):

| Tag | Role | Fields (in file order, after `tag`+`sub_version`) |
|-----|------|----|
| `AMCT` | Header/master chunk (always first) | `uint32` (size-shaped, `0x2b2` in the sample — doesn't exactly match the 619-byte real file size, meaning either an unrelated field or measuring something else, e.g. an in-memory struct size), `uint32` (`0x1e`=30 in the sample, unidentified), Pascal string (`u8 len` + bytes, no null terminator) = room/level folder (`"gasstation\"` in the sample), Pascal string = room/level name (`"E2_Gasstation"`) — same two-part room-reference convention already used elsewhere in this project (e.g. `ASW`/`AGD` resource paths) — `uint32` track_count (`5` in the sample, matching the file's real track count: 3×`CTCH` + 1×`CTST` + 1×`CTCA`), then, gated on `sub_version >= 2`/`>= 3` respectively, 2 more trailing `uint32`s (`1`, `0` in the sample — purpose not identified) |
| `CTCH` | Character track (one per actor/prop in the scene) | Pascal string = actor label (`"Jack Dummy"`/`"Biker01"`/`"Biker02"` in the 1st sample; `"Jack"`/`"Biker"`/`"GARAGEDOOR_PART01"`-`"05"` in a 2nd, larger sample), **1st `uint32` = an actor-type tag, cross-sample-confirmed**: `1` for Jack (the player character) in both samples, `2` for the enemy/NPC biker in both, `4` for all 5 static `GARAGEDOOR_PART0N` props in the 2nd sample — a real type enum (player/enemy/prop), not noise, 4 more `uint32`s (`0` in every real instance seen so far — always-zero in both samples, purpose still unconfirmed), 2 Pascal strings = a category+name resource-path pair (`"Jack\"`+`"Jack"`, `"Enemies\"`+`"Magnusbiker"`, `"Gasstation\"`+`"GARAGEDOOR_PART01"` — the actor/prop's own `.AOB` model reference, same 2-part convention as `AMCT`'s room reference; for props this is just the prop's own name again, not a separate character model), trailing `uint32` (`0`). Contains one nested `CHCK` sub-chunk, closed by `CHEN` |
| `CHCK` | Character keyframe/pose (nested inside `CTCH`) | 5×`uint32` (`0,1,1,1,0` in the sample — not individually identified), 3×`float` world-space position (`(25147.5, 623.0, 13315.9)` for Jack in the sample — real, plausible level-scale coordinates), 2 Pascal strings = a category+name resource-path pair for a pose/animation reference (`"Cutscenes\"`+`"still_jack"`, `"Cutscenes\Gasstation\"`+`"cut01_biker01"`, `...cut01_biker02` — plausibly a per-cutscene baked pose or a dedicated cutscene-specific `.AOA` clip, not yet cross-checked against the real asset dump for a matching file), trailing padding |
| `CHEN` | End of one `CTCH` track | No body (`sub_version` only) |
| `CTST` | Sound track (one per scene, `"Sound track"` label seen in the sample) | Pascal string label (`"Sound track"`), `uint32` (`1`), Pascal string = the audio cue name (`"gs_cut03"` in the sample — matches the `.ACM` file's own base name, i.e. the accompanying dialogue/ambience clip is named after the cutscene itself). Contains one nested `STCK` sub-chunk, closed by `STEN` |
| `STCK` | Sound keyframe (nested inside `CTST`) — **can repeat, confirmed real multi-keyframe track** | 2×`uint32`: 1st field is very likely a **frame/timestamp** (observed `0`/`40` across a real 2-keyframe track in `E2_HQ_CUT10.ACM`, i.e. monotonically increasing — matches the same pattern independently seen in `CACK` below); 2nd field's role is less clear (`0xffffffff`/`100` across that same 2-keyframe pair — reads like "no value yet" vs. a real payload once the cue actually triggers, plausibly volume or an enable flag, not proven) |
| `STEN` | End of `CTST` | No body |
| `CTCA` | Camera track (one per scene, `"Cameras"` label seen in the sample) | Pascal string label (`"Cameras"`). Contains one nested `CACK` sub-chunk, closed by `CAEN` |
| `CACK` | Camera keyframe (nested inside `CTCA`) — **can repeat, confirmed real multi-keyframe track** | 4×`uint32`, Pascal string = a named camera-path reference (`"cam_gas_cut01"`/`"cam_gas_cutX"`/`"cam_e2_hq_cut01"` across samples) — plausibly resolves to a `CANI` camera-animation asset (this doc's own `CANI` section documents 45 real cutscene camera assets under `HEADHUNTER\CAMERAANIMATION\`, including a real `CAM_GAS_CUT*`/`CAM_E2_HQ_CUT*` family matching this exact naming), though the exact name-to-file resolution wasn't traced this pass — plus a trailing `uint32` after the name string, present at least in single-keyframe tracks. **Real 3-keyframe example found** (`E2_HQ_CUT01.ACM`, one `CTCA` containing 3 consecutive `CACK` entries, all referencing the *same* camera-clip name): the 1st of the 4 leading `uint32`s reads as a **frame/timestamp field, monotonically increasing across the 3 keyframes** (`0`, `750`, `999`) — the same pattern independently seen in `STCK` above; the trailing post-string `uint32` was `45` on keyframe 1 but `0` on keyframes 2 and 3 (not a fixed per-track "duration" as first guessed from a single-keyframe sample — its real role is still unclear, though it may be specific to the very first keyframe only, e.g. a lead-in blend time). The remaining 3 leading `uint32`s' exact roles (beyond "field 1 = time") aren't pinned down either. |
| `CAEN` | End of `CTCA` | No body |
| `CTFX` | Visual-effects track (2026-07-22, new — found via a corpus-wide unknown-4-byte-tag scan, not from the code) | Pascal string label (`"Fx track"` in the sample). Contains 1 or more nested `FXFK` sub-chunks, closed by `FXEN` |
| `FXFK` | Effect keyframe (nested inside `CTFX`, confirmed real multi-keyframe, up to 3 seen in one track) | `uint32` timestamp (same monotonically-increasing pattern as `CACK`/`STCK`), `uint32` (`1` in one real track, `0` in another — role unclear, possibly a track-sub-type), then **3 Pascal strings**: an attached-object name (`"Burning_car"`/`"brandslackare"` — Swedish for "fire extinguisher," a real leftover dev-team term), and 2 more strings read as an **(enable-list, disable-list)** pair — comma-separated effect-instance names to turn on/off at this keyframe (`"Fire_01,Fire_02,Firesmoke_01,Firesmoke_02"`), with an **empty (0-length) string meaning "nothing to toggle in that direction this keyframe."** Narratively verified end-to-end on a real file (see below) |
| `FXEN` | End of one `CTFX` track | No body |
| `CTEN` | End of the whole container | No body — terminates the loader's `while` loop |

**Pascal-string reader**: `FUN_8c049b74` — a single `u8` length prefix followed by that many raw bytes, no null terminator in the file itself (matches the 2-part room/resource-path convention seen throughout: a folder-with-trailing-backslash string immediately followed by a bare-name string).

**Cross-validated against a 2nd, larger real file (2026-07-22, same day)**: `assets/S22_GS/CUTSCENES/GAS_CUTX.ACM` (1301 bytes, `track_count=9`: 2 `CTCH` actors + 1 `CTCA` + 5 `CTCH` props + 1 `CTST`, matching its own real chunk count exactly, same as the 1st sample's `track_count=5` matching its own 5 chunks) — every field in the table above held stable in shape and type across both files, no format-breaking surprises. The real content is a garage-door-opening sequence: Jack + a biker actor, a camera cut (`"cam_gas_cutX"`), 5 separate `GARAGEDOOR_PART01`-`05` prop tracks (each its own `CTCH`/`CHCK`, animating a door segment open), and a sound cue (`"Gs_cutX"`) — a direct, concrete match for the `CarLift_Loop`/`ShopDoorOpen`/`garage_door_open` ambient-cue strings already found in `S22_GS_AS.ASB` during an earlier, unrelated session (`todo.md`'s "Item pickups are script-driven" investigation) — strong evidence this `.ACM` cutscene is exactly what plays when that gas-station garage door opens. **Multi-keyframe tracks CONFIRMED real (2026-07-22, 3rd pass, corpus-wide check)**: scanned all 36 real `.ACM` files' raw chunk-tag counts (a cheap `bytes.count()` pass, no full parse needed) for any file where a sub-chunk tag (`CHCK`/`STCK`/`CACK`) outnumbers its parent track tag (`CTCH`/`CTST`/`CTCA`) — found 5 real mismatches: `GAS_CUT09B.ACM`/`E3_HQ_CUT01.ACM` (2 `CTCA` tracks sharing 3 `CACK` keyframes between them), `E2_HQ_CUT01.ACM` (1 `CTCA` track containing 3 consecutive `CACK` keyframes — the cleanest single-track example, read byte-for-byte, see the `CACK` table row above for what it revealed), and `E2_HQ_CUT10.ACM`/`E3_MALL_CUT08.ACM` (a `CTST` track with 2 `STCK` keyframes, also read — see the `STCK` row above). So the earlier "only ever 1 keyframe per track" observation from the first 2 samples was a real but incomplete pattern, not the true rule — most `.ACM` files are single-keyframe, but a meaningful minority (5 of 36 checked this way, likely more once sound/camera-only mismatches from *shared*, cross-track keyframe counts are individually disambiguated) use real multi-keyframe timelines. **4th track type found (2026-07-22, same day, corpus-wide unknown-tag scan): `CTFX`/`FXFK`/`FXEN` — a real visual-effects track, narratively verified end-to-end on a real file.** A cheap regex scan of all 36 real files for any 4-uppercase-letter run not already in the known-tag set turned up `CTFX`/`FXFK`/`FXEN` (the rest of the scan's "new" hits were just substrings of longer Pascal-string content, e.g. fragments of `"GARAGEDOOR"`/`"Gasstation"`, not real tags). Found in `assets/S22_GS/CUTSCENES/GAS_CUT09A.ACM` (951 bytes) — read byte-for-byte, and the whole file turns out to be a fully coherent, narratively self-consistent scene: Jack (labeled `"cut09a_jack_firefighter"`, outfit `"black_guardian"` — Jack's own real default outfit item, `h_blackguardian`, per the already-ground-truthed `NEWGAME.ASB` starting-loadout trace) and a `"fire_extinguisher"` prop actor, 2 camera cuts (`"cam_gas_cut09a"`/`"...carclose"`), 2 `CTFX` tracks, and a sound cue — **a car-fire-extinguishing scene**. First `CTFX` track (2 `FXFK` keyframes) names object `"Burning_car"` and toggles 2 named effect-groups: at timestamp `0`, enables `"Fire_01,Fire_02,Firesmoke_01,Firesmoke_02"` (4 fire/smoke effect instances) while leaving `"Firesmoke_03"` untouched; at timestamp `111`, the 2 string slots swap content — enabling `"Firesmoke_03"` (a lone residual-smoke wisp) while the 4-item group moves to the "disable" slot — i.e. **full fire dies down to a smoke wisp partway through the cutscene**, exactly what "putting out a burning car" should look like. Second `CTFX` track (3 `FXFK` keyframes, object `"brandslackare"` — Swedish for "fire extinguisher," a real leftover dev-team term) toggles a single `"Extinguisher_Foam"` effect through the same enable/disable-slot-swap mechanism across 3 timestamps (`0`, `29`, `194`) — foam off → on → off, i.e. **the extinguisher spray starts partway in and stops once the fire's out**. This closes the "what do `FXFK`'s 2 trailing Pascal strings mean" question with high confidence: they're an **(enable-list, disable-list)** pair, comma-separated effect-instance names, with an empty (0-length) string meaning "nothing to toggle in that direction this keyframe" — not guessed, directly read off a real, internally-consistent example. **Revises the earlier "~9 of up to 17 tags still unknown" estimate**: 14 real tags are now confirmed (`AMCT`/`CTCH`/`CHCK`/`CHEN`/`CTST`/`STCK`/`STEN`/`CTCA`/`CACK`/`CAEN`/`CTFX`/`FXFK`/`FXEN`/`CTEN`), leaving at most ~3 of the code's own "up to 17" ceiling still unaccounted for — genuinely close to fully mapped now. **Still not yet decoded**: the handful of remaining unlabeled `uint32` fields in each chunk type beyond the now-confirmed "field 1 = timestamp" pattern (shared by `CACK`/`STCK`/`FXFK`); whether `CHCK` (character keyframes) can similarly repeat (not observed in any file read so far, but not exhaustively checked the way `CACK`/`STCK`/`FXFK` were); and the last ~3 unaccounted-for chunk tags, if they're real and not just slack in the code's own ceiling count. ~~**Not implemented anywhere**~~ **STALE, and so is the "whether `CHCK` can repeat" question and the "last ~3 unaccounted-for chunk tags" — all three are settled in (441) below**: the container is fully parsed by `src/acm_loader.c` and `API[430]` returns a real handle. Playback (placing actors, starting the camera path, firing the cue) is still absent; cutscene playback in the running port still means only the separate pre-rendered `.4XM` movies.

**Follow-up (2026-07-23, new session): read the loader's full `switch` statement directly (`FUN_8c049c4c`, 295 lines) — confirms the ceiling is EXACTLY 17 chunk tags (not just "up to"), and reveals a genuinely new, previously-unfound 5th track/keyframe pair.** The switch has cases `0`-`0x10` (17 total). Every allocated sub-chunk struct carries a runtime type-discriminator matching the already-confirmed 8 types 1:1 by allocation size/shape (`0`=`CTCH`, `1`=`CHCK`, `2`=`CTST`, `3`=`STCK`, `4`=`CTCA`, `5`=`CACK`, `6`=`CTFX`, `7`=`FXFK`), plus **2 more, previously unknown types** (`8`, `9`). Also confirms the 5 grouped "end-of-track" cases (`3`/`6`/`0xc`/`0xd`/`0xe`, sharing one trivial body) are genuinely **5 distinct end-tags**, not the 4 previously assumed (`CHEN`/`STEN`/`CAEN`/`FXEN` + a 5th, matching this newly-found 5th track type) — case `4` itself is the `CTEN` container terminator (ends the whole read loop).

| Case | Type tag | Shape | Notes |
|------|----------|-------|-------|
| `0xf` | `9` | 2×`uint32`, then an **unusual embedded loop**: reads a 4-byte token from the file and compares it via a confirmed real `strcmp` (`FUN_8c1247c0`→`FUN_8c124068`, hand-verified as a textbook optimized `strcmp`) against 3 stack-held candidate keyword strings, repeating until a token matches the *3rd* candidate (a terminator keyword) | A variable-length list of 4-character keyword tokens — structurally unlike every other keyframe type's fixed-field records |
| `0x10` | `8` | Allocates 8 bytes, reads one label Pascal string (`FUN_8c049bdc`), then waits for keyframe children | Shaped identically to the other minimal "track wrapper" chunks (`CTST`, `CTFX`) — a genuine 5th track category |

#### Tag table recovered, and the 5th track category closed (2026-08-07)

The "concrete next step" this section recorded — a raw-byte scan for the tag table — was run, and generalized into `tools/find_tag_tables.py`. Every one of this game's tag-dispatch tables is a run of consecutive 4-aligned pointers to NUL-terminated 4-character strings, so one scan of the whole image recovers all 21 of them at once instead of one per format per session.

**`.ACM`'s table is at `0x8c133e1c`, 17 entries in dispatch order:**

```
[ 0] AMCT  [ 1] CTCH  [ 2] CHCK  [ 3] CHEN  [ 4] CTEN  [ 5] CTCA
[ 6] CAEN  [ 7] CACK  [ 8] CTST  [ 9] STCK  [10] CTFX  [11] FXFK
[12] FXEN  [13] STEN  [14] RTEN  [15] RTRK  [16] CTRT
```

So the two previously-unnamed cases are **`RTRK` (case `0xf`)** and **`CTRT` (case `0x10`)**, and with `RTEN` at `[14]` the naming completes the format's own pattern: `CT<xx>` opens a track, `<xx>EN` ends it, and a third tag carries the per-keyframe record. `CTRT`/`RTRK`/`RTEN` is a genuine 5th track category alongside character (`CTCH`), camera (`CTCA`), `CTST` and FX (`CTFX`).

**The 3 candidate keywords inside case `0xf`'s inner loop are `RLSN`, `RLTX`, `RLEN`**, a 3-entry table at `0x8c133f14` immediately after the main one — short enough that a search tuned for "a tag table" would skip it, which is why the whole-image sweep found it and the per-format hunt had not. The loop reads a 4-byte token, compares it against all three, and stops when the match index is `2`, i.e. on **`RLEN`**.

**The category is not merely unused content — the code path is itself unfinished.** `RTRK` allocates a 28-byte node (type `9`) and stores two `uint32`s, but its token loop **stores nothing at all**: `RLSN` and `RLTX` are recognized and then discarded, with no payload read for either. A shipped format whose parser throws away everything between its opening and closing tags has not been finished. Combined with the corpus count below, that upgrades this section's earlier "may be leftover engine capability" from a guess to a well-supported reading.

### Read for real: the 17-tag table, the conditional fields, and 60/60 byte-exact (2026-08-30, entry 441)

Everything above was hand-decoded from a handful of files. `src/acm_loader.c` now implements the
format from `FUN_8c049c4c` itself, and `./acm_walk assets` reports **60 of 60 files read, 33 219 of
33 219 bytes (100.000 %), zero bytes left after `CTEN`, zero track-count mismatches**, with per-tag
totals matching a raw `bytes.count()` scan exactly (`CTCH` 149, `CHCK` 160, `CTCA` 67, `CACK` 73,
`CTST` 50, `STCK` 54, `CTFX` 2, `FXFK` 5).

**The tag table, recovered from the ROM** (`0x8c133e1c`, 17 pointers, dispatch order — the switch
indices in `FUN_8c049c4c` are these positions):

| # | tag | # | tag | # | tag |
|---|---|---|---|---|---|
| 0 | `AMCT` | 6 | `CAEN` | 12 | `FXEN` |
| 1 | `CTCH` | 7 | `CACK` | 13 | `STEN` |
| 2 | `CHCK` | 8 | `CTST` | 14 | `RTEN` |
| 3 | `CHEN` | 9 | `STCK` | 15 | `RTRK` |
| 4 | `CTEN` | 10 | `CTFX` | 16 | `CTRT` |
| 5 | `CTCA` | 11 | `FXFK` | | |

That closes the "at most ~3 of the code's own 17-entry ceiling still unaccounted for" note: they are
`RTEN`/`RTRK`/`CTRT`, and they occur **0 times** in all 60 files — the inert track this document
already suspected. `acm_loader.c` therefore refuses `RTRK` rather than guessing at its inner
tag-scanning sub-loop (whose 3-entry string table Ghidra also dropped); the corpus walk confirms
nothing ever reaches that branch.

**Corrections to the field tables above.** The prose gave fixed layouts; the real reader has
**conditional** fields, which is exactly what a fixed-stride reader would desync on:

* `CHCK`: `5×u32`, then — *only if field 3 (`[4]`) is non-zero* — the `3×float` position; then —
  *only if field 2 or field 5 is non-zero* — the category+name pair; then — *only if field 5 is
  non-zero* — one more `u32`; then, gated on `sub_version >= 2`, a `u32` **and two more Pascal
  strings**. The "trailing padding" this document guessed at is that sub-version-2 tail.
* `CACK`: `4×u32`, then `u32` only if field 2 is non-zero, then the camera-path name only if field 3
  or 4 is non-zero, then a `sub_version >= 2` `u32`.
* `CTST`: label (skipped, not kept), `2×u32`, then the cue name only if the first is non-zero and a
  trailing `u32` only if the second is.
* `CTCA`/`CTFX`/`CTRT` bodies are **just a skipped label** — `FUN_8c049bdc` reads the length byte and
  seeks past it, so the track label of everything except `CTCH` is discarded by the engine itself.
* `CTCH` carries `1 + 3 + 1` `u32`s around its label (the middle three are one 12-byte read), then
  the category+name pair, then a `sub_version >= 2` `u32`.

**`CHCK` does repeat.** This document recorded it as "not observed in any file read so far": there
are 160 `CHCK` against 149 `CTCH`, so 11 character tracks carry more than one pose keyframe.

**The actor-type enum has four values, not three.** Counted over the corpus: type `1` appears exactly
**60** times — once per file, the player — `2` 25×, `3` 38×, `4` 26×. The earlier "1 player, 2 enemy,
4 prop" reading came from two samples and missed type `3` entirely (e.g. `"brandslackare"`, the fire
extinguisher prop in `GAS_CUT09A`, is type 3 while the garage-door segments are type 4).

**New: `CHCK`'s sub-version-2 tail is a sub-object show/hide pair.** The two Pascal strings are the
same shape as `FXFK`'s confirmed (enable, disable) pair, but they name the *actor's own* sub-objects:

```
CHCK t=0 pos=(-70.4 100.0 -59851.6) s0='Cutscenes\docks\' s1='cut01_dockworker1'
                                    s2='wp_gun'  s3='wp_spas;wp_mp5'
CHCK t=0 pos=(25232.8 622.9 17709.2) s0='Cutscenes\gasstation\' s1='cut09a_jack_firefighter'
                                    s2=''       s3='black_guardian'
```

`wp_gun`, `wp_spas`, `wp_mp5`, `wp_neurostunner`, `wp_blackguardian`, `DesertEagle01`, `VR_handle` —
this is the `Wp_`/`WP_` surface namespace `aob_viewer`'s H key already toggles, i.e. the cutscene
directs which weapon or prop mesh an actor shows. 9 of the 160 `CHCK` fill the first slot, 18 the
second. **The separator is not consistent**: both `,` and `;` occur, so a consumer must accept either.

**Now implemented and reachable.** `API[430]` (`api_430` in `src/asb_api.c`) resolves the name out of
the mounted archive, parses it, and returns a handle into a small registry (`asb_get_cutscene()`).
Live control arm — the real game, headless on `S22_GS`, running the shipped scripts:

```
[asb] load_cutscene_acm: 'gas_cut03'  -> Kennung 0, Raum 'gasstation\E2_Gasstation', 5 Spuren
[asb] load_cutscene_acm: 'gas_cut09a' -> Kennung 3, Raum 'gasstation\E2_gasstation', 7 Spuren
[asb] load_cutscene_acm: 'gas_cutx'   -> Kennung 5, Raum 'Gasstation\E2_Gasstation', 9 Spuren
... 8 cutscenes in that one level
```

Playback is still not implemented — nothing places actors, starts a camera path, fires the sound cue
or toggles the effect lists yet. With `(440)`'s rate settled the timestamps are readable as seconds
(`frame / 30`), which is the prerequisite that was missing.

### The header's two numbers, the playback trio, and a fourth proof of 30 fps (2026-08-30, entry 442)

`AMCT`'s two leading `uint32`s were listed above as "size-shaped, `0x2b2` — doesn't exactly match the
619-byte real file size" and "`0x1e`=30, unidentified". Both are now named from the player itself.

`FUN_8c04b1bc` — `API[433]`, the cutscene player — reads `scene[5]` into `_DAT_8c238864` and, right
beside it, sets `_DAT_8c20cc74` to `0x1e` (30) on NTSC and `0x19` (25) on PAL:

```c
_DAT_8c238864 = scene[5];                       /* Laenge der Szene in Bildern */
if (DAT_8c149f5c == 0) { _DAT_8c238864 = __divls(); _DAT_8c20cc74 = 0x19; }  /* PAL: 25 */
else                   {                            _DAT_8c20cc74 = 0x1e; }  /* NTSC: 30 */
```

So field 1 is the **scene length in frames** and field 2 is the **authoring frame rate** — and it is
**30 in all 60 files**, i.e. the rate is stamped into the assets as well as the code. That is a third
and fourth independent confirmation of (440), the third from the cutscene player's own constant.

**And this time the subtitle cross-check works.** (440) tried scoring individual keyframe timestamps
against dialogue lines and got a tie (3.83 s vs 3.85 s over 8 events), because camera cuts need not
land on lines. The right quantity is the *declared scene length*, which must outlast the scene's last
subtitle. Over the 22 scenes that have both:

| | scene ends after its last subtitle line |
|---|---|
| at 30 fps | **20 of 22** |
| at 60 fps | **0 of 22** |

`GAS_CUT03` is 690 frames = 23.0 s against a last line at 21 s; at 60 fps it would end at 11.5 s,
nine seconds before the dialogue finishes. (The two 30 fps misses, `E2_HQ_CUT02` 32.0 s vs 36 s and
`E2_HQ_CUT08` 16.7 s vs 20 s, are real overruns of the declared length — the same shape as the two
files whose last `CACK` sits past `length_frames`, `E2_HQ_CUT01` 999 > 760 and `E3_HQ_CUT01` 154 >
150. So `length_frames` is the declared length, not a hard bound.)

**The playback trio, and what each step does.** `API[430]` loads; then:

* **`API[431]`** (`FUN_8c028258` → `FUN_8c04a6d4`) — resolves every `CTCH` track's actor and preloads
  its resources. The actor-type enum in the track's first `uint32` decodes as:
  `1` the player (`_DAT_8c2e1a38`, no name needed), `2` an enemy looked up by the track's **label**
  (`FUN_8c05ced6`), `3` a model looked up by the `(category, name)` pair (`FUN_8c0a1914` →
  `_DAT_8c24dab8`), `4` a **world object** looked up by label (`FUN_8c056848`, error string
  `"Error: World Object doesn't exist"`), which additionally gets a `bone_count × 0x30` array
  allocated at `+0x174`. It then drains the queue the loader filled while reading `CHCK`/`CACK`:
  each `CHCK` calls `FUN_8c0bcf24` — the `.AOA` loader — with the keyframe's own `(category, name)`
  pair, and each `CACK` calls `FUN_8c037828`, the `CANI` camera loader. So the pose and camera
  references in the file are genuinely resolved to real assets, byte-for-byte the link this document
  previously called "plausible ... though that link isn't proven".
* **`API[432]`** (`FUN_8c02826c` → `FUN_8c04b310`) — binds the scene (`_DAT_8c20ccd4 = scene`) and
  fires each `CTST` track's cue: `FUN_8c02e41c(3, cue_name)`, gated on the same field that gates the
  name's presence in the file. "Prepare" concretely means *bind and start the sound track*.
* **`API[433]`** (`FUN_8c028298` → `FUN_8c04b1bc`) — **blocking**. Sets game mode `0x17`, publishes the
  scene as `_DAT_8c20cc60`, resets its clock fields (`scene[0]=0, scene[1]=0, scene[3]=-1`) and calls
  `FUN_8c04efe0(0)` — the same function the boot routine `FUN_8c04e7de` ends with, i.e. the main
  loop. The cutscene runs inside its own turn of the main loop and returns only when it ends.

`tools/api_string_args.py` counts **58 `CALL_API 433` sites across 22 scripts**, so the trigger is
ordinary script code, heavily used — not the unknown this document's (441) entry called it.

### `API[431]` implemented — actors resolved, poses and camera paths preloaded (2026-08-30, entry 443)

`api_431` was `(void)s;`. It now does the two things `FUN_8c04a6d4` does, and only those two:
resolve each `CTCH` track to a concrete object (stored in the new port-side `AcmTrack.port_slot`,
mirroring the DC's `track[0x2c]`), and drain the load queue — each `CHCK`'s `(category, name)` pair
through the `.AOA` loader, each `CACK`'s name through the `CANI` loader (the same
`asb_cani_register()` that now backs `API[497]`, since the DC hands both to `FUN_8c037828`).
Deliberately **not** done: setting positions. The DC does not place actors in this step; the `CHCK`
world coordinates are applied during playback.

Live control arm — the real game, headless on `S22_GS`:

```
[asb]   Objektverwalter: 494 Objekte, davon 493 mit Namen
[asb] resolve_cutscene_actors: 8 Szenen, 22 Akteure
      (Spieler 8, Gegner 4, Modell 3, Weltobjekt 7), 9 aufgeloest;
      Posen 6 geladen, 13 ohne Akteur, 0 ohne Datei; Kamerapfade 11 von 11
```

**Camera paths: 11 of 11.** **Poses: 0 failed for a missing file** — every pose a resolved actor
references exists in the archive and parses; all 13 misses are downstream of an unresolved actor.
That split matters: one combined "6 of 19" number would have hidden which half is broken.

**Actors: 9 of 22, and the reason is precise.** The 8 type-1 (player) actors resolve, plus one more.
The rest fail because this port's object manager is not the registry the DC searches:

| type | DC lookup | why it misses here |
|---|---|---|
| 2 enemy | live enemy table `DAT_8c14b0bc` by label | `Biker01`/`Biker02` are script-spawned and not in the manager under that label |
| 3 model | type descriptors `_DAT_8c24dab8` by `(cat, name)` | resolves an object *type*, not a placed instance |
| 4 world object | `FUN_8c056848(label)` | `GARAGEDOOR_PART01` is a standalone `.AOB`, not an `.ASW` node — only `garagedoor_window` appears in `E2_GASSTATION.ASW`; the DC's world-object registry is the `.AGD` `DYNO` table, not the scene graph |

So the missing piece is not name matching — 493 of 494 objects do carry names — but that three of the
four actor types index registries this handler does not yet consult.

**Follow-up the same day (entry 444): 9 → 16 → 20 of 22.** Two of the three registries turned out to
be reachable, and both misses had a concrete, checkable cause rather than a missing feature.

*World objects (type 4).* `GARAGEDOOR_PART01` **is** in `E2_GASSTATION.AGD` — as
`Gasstation\GarageDoor_Part01`. `agd_dyno_spawn_all()` copies that name into the object verbatim,
prefix and all, while the DC hands `FUN_8c056848` the track's bare **label**; its world-object
registry is therefore keyed by the bare name. Comparing on the last path component, case-insensitively,
brings the two keyings into line — an alignment of differing keys, not a loosening into fuzzy
matching. All 7 type-4 actors resolve after that (9 → 16).

*Enemies (type 2).* They do not live in the object manager at all. The DC scans the live enemy table
`DAT_8c14b0bc` by label (`FUN_8c05ced6`, error `"Enemy name not found: >"`); the port's counterpart is
the `API[199]` name→handle registry, and a run shows `'Biker01'` entered **142 log lines before**
`API[431]` resolves it, so the ordering already holds. `g_enemy_spawns[handle − 0x40000000].object`
turns that into an object slot. All 4 enemies resolve (16 → 20).

*Models (type 3) stay unresolved, correctly.* The two that miss — `fire_extinguisher` and
`plank_bended` — have real `.AOB` files but **no placed instance** in the level, because type 3
resolves an object *type* (`_DAT_8c24dab8`) that the cutscene then instantiates. Resolving them to
some existing object would be wrong, not better.

Final measurement on `S22_GS`: **20 of 22 actors, 17 poses loaded, 0 poses missing a file, 11 of 11
camera paths.**

### Playback: mode `0x17`'s per-frame hook, a function Ghidra never found (2026-08-30, entry 445)

`API[433]` sets game mode `0x17` and blocks in `FUN_8c04efe0`. That loop calls two installable hooks,
`DAT_8c14b490`/`DAT_8c14b494`, and `FUN_8c073870(mode)` fills them from the **game-mode table at
`0x8c14b4a8`**, stride `0xc`: `{u32 flags, fn *pre, fn *post}`. Entry `0x17` reads
`flags=0x827, pre=0x8c04bb68, post=0`.

**`FUN_8c04bb68` has no `.c` file anywhere in the decompiled corpus** — reachable only through those
function pointers, the same blind spot the `CALL_API` table and modes 2/4's tick functions had. Read
with `tools/sh4_disasm.py`:

```c
scene = *0x8c20cc60;                         /* die laufende Szene */
if (scene[0x28]) FUN_8c04b9f8();
*0x8c238860 += 1;                            /* Bildzaehler */
FUN_8c04b51a();                              /* der Spurschritt */
if (*0x8c20ccd0) {                           /* installierter Abbruchhaken */
    seconds = (float)scene[4] / (float)*0x8c20cc74;    /* fps: 30 bzw. 25 */
    if ((*0x8c20ccd0)(seconds)) abort = 1;
} else if (FUN_8c08d910(*0x8c20cd44, 6)) abort = 1;    /* virtuelle Taste 6 */
```

Two things fall out. `_DAT_8c238860` is the frame counter (and `_DAT_8c238864` its limit — the same
generic pair the fade and text-screen modes `0x11`/`0x12` reuse through `FUN_8c073a3a`/`FUN_8c073a7c`,
each with the same "set counter, switch mode, call the main loop" shape). And the skip path is
virtual key `6`, or a callback a caller can install at `0x8c20ccd0` via `FUN_8c04b1a6`.

`FUN_8c04b51a` — also absent from Ghidra's output — is the track stepper: it loops `scene[0x24]`
tracks, branches on the track kind (`cmp/eq #0/#2/#4/#6/#8`, exactly the `CTCH`/`CTCA`/`CTST`/`CTFX`/
`CTRT` values), walks each keyframe's `next` chain, compares the keyframe's timestamp against the
frame counter with `cmp/ge`, then branches on the keyframe kind (`cmp/eq #1/#3/#5/#7/#9`). For a
`CHCK` it hands `key + 0x1c` — the position triple — to `FUN_8c0ff994(0x8c2e1a14, ...)`.

**Implemented** in `src/acm_play.c`: the frame counter, the end at `length_frames`, `CHCK` position
application, and starting the `CACK` camera path. The one deliberate divergence: `api_433` does not
block. The console runs the scene inside its own turn of the main loop; this port starts it and
`acm_play_tick()` advances it from `scene_update()` — chosen because that is the only unconditional
per-frame point outside `game_main.c`, and because on the console the step sits in the same main loop
as everything else. Sound cues and effect lists are counted, not executed.

Live control arm — the real game, headless on `S22_GS`, running the shipped scripts:

```
[acm] Start 'gasstation\E2_Gasstation': 690 Bilder = 23.0 s, 5 Spuren
[acm] Ende nach 690 Bildern (23.0 s): 3 Positionen gesetzt, 1 Kamerapfade gestartet,
      1 Tonrufe und 0 Effektschaltungen uebersprungen
```

3 positions is exactly that scene's 3 `CTCH` tracks (Jack and the two bikers), and it ends on frame
690, its declared length. A cutscene runs end to end for the first time on this port.

### Looking at it: the camera take drives the view, and 691 ≈ 690 (2026-08-30, entry 446)

`HH_ACM_SHOTS=<n>` makes `acm_play.c` drop a numbered screenshot every n frames of a running scene
(nothing happens without the variable). Six frames of `GAS_CUT03`, headless:

**Before**: six essentially identical frames. `cani_play_start()` installs `cani_camera_hook` and sets
`CAMERA_CINEMATIC`, but `level_frame_camera()` in `game_main.c` sets `CAMERA_FOLLOW` **every frame**,
and the hook is only consulted in the `CAMERA_CINEMATIC` branch of `camera_update()`. The take was
running and being thrown away. Fixed without touching `game_main.c` by adding
`cani_apply_to_camera(path, block, t, cam)` — a direct write, no timer of its own — and calling it
from `acm_play_tick()`, which runs after the level camera in the same `scene_update()`. That is also
the more faithful shape: `FUN_8c04b51a` steps every track off the one scene frame counter, and the
console has no second timer just for the camera.

**After**: six clearly different viewpoints sweeping the gas station.

**A sixth confirmation of 30 fps, and the cleanest one.** The scene declares `length_frames = 690`.
Its camera take `cam_gas_cut01` holds **691 records**. Two independently authored numbers, in two
different files, agreeing to one frame — and only if both count the same 30 Hz frames.

**What the numbers say.** Camera at frame 200 is `(25446, 690, 17622)`; the scene's two bikers sit at
`(25181, 626, 17540)` and `(25230, 627, 17673)`. The camera is among its actors at a sensible height,
so the position channel — including the `(X, Z, Y)` storage order — is right. Inspecting raw `CANI`
records confirms the second triple is **Euler angles in radians** (`roll ≈ 0`, `pitch`, `yaw`), e.g.
record 200 = `(-0.000, -0.057, 1.801)`, consistent with `rot_to_target()` rather than a look-at point.

**Not settled.** Whether the framing is right: the frames look up at the underside of the forecourt
canopy and no actor is unambiguously identifiable. That may be the real shot or a residual orientation
error. Also visible and unimplemented: the radar, the "DANGER" indicator and the debug overlay stay up
throughout, while the console's `FUN_8c04ad62` explicitly swaps HUD and audio state on scene enter and
leave.

### The camera orientation, decided by measurement (2026-08-30, entry 447)

(446) left "is the framing right?" open. Two defects, both settled without a taste judgement.

**The yaw sign was wrong.** Until (446) the orientation channel had no consumer at all —
`cani_play_start()` was never called — so only the position was ever verified. Test: for every scene
that has both a camera take and `CHCK` actor positions, measure the angle between the camera's forward
vector and the direction to its **nearest** actor, across the whole take.

| | median | within 30° |
|---|---|---|
| `yaw = rot[2]` (as built) | **86.8°** | 19.8 % |
| `yaw = -rot[2]` | **8.4°** | **88.7 %** |

47 scenes, **21 898 records**; the negated form is closer in **45 of 47**. A camera pointing at one of
its own actors 88.7 % of the time is the right one; one sitting 87° off in the median is looking past
them.

**And the view matrix has to be rebuilt.** `camera_update()` builds `cam->view` with `mat4_look_at`
from `pos`/`target` and has already run by the time `acm_play_tick()` fires. Writing `pos`/`target`
afterwards changes nothing that frame — and next frame those values are consumed as *input* by the
follow camera, which orbits them at follow distance. That is exactly what the pictures showed: the
view moved, but never sat where the take says. `cani_apply_to_camera()` now ends with
`camera_look_at(cam, cam->pos, cam->target, cam->up)`.

With both fixed, frames from the middle of `cam_gas_cut01` show a coherent forecourt shot — the shop
front, its signage, the road — instead of the underside of the canopy. Honest limit: the frames where
the take passes under the canopy still look odd, and with no reference footage this port cannot decide
whether that is the real shot. What is decided is the yaw sign and the stale-matrix bug, both by
measurement.

### The enter/leave swap: HUD off, captions on (2026-08-30, entry 448)

`FUN_8c04ad62(scene, on)` is what `FUN_8c04b1bc` calls immediately before and after its blocking loop.
It saves and restores the player's state block (`_memcpy` between `0x8c20cc7c` and `hero[0x1a4]`) and,
per `CTST` track, swaps four subsystems:

| | enter (`on = 1`) | leave (`on = 0`) |
|---|---|---|
| 2D layer | `FUN_8c0d7918(4)` | `FUN_8c0d7918(0)` |
| — | `FUN_8c0d3798()` | — |
| audio | `FUN_8c09ff7e()`, `FUN_8c02e43c(3, 0)` | `FUN_8c09ffa2()`, `FUN_8c02e400(3)` |
| captions | `FUN_8c0e3dd8()` (**on**) | `FUN_8c0e3fb8()` (off) |
| music | — | `if (track[0xc]) FUN_8c09f1dc(track[0x14])` |

`FUN_8c0d7918` just stores `_DAT_8c2ce854`, and the one function that reads it, `FUN_8c0d2a70`, uses it
as a **priority floor**: `if (widget->prio /* +0x4a */ < _DAT_8c2ce854) skip`. So "4 on enter, 0 on
leave" means *suppress every 2D widget below priority 4* — the HUD goes away, and the caption layer is
explicitly switched **on** at the same moment (`FUN_8c0e3dd8`, which also selects `Font_Big` and is the
same call the `.4XM` movie player makes).

**Implemented** as `kmySetOverlaySuppress()` in the SDK plus a one-line guard in each of the six HUD
modules the console hides — `hud_radar`, `indicator`, `map_hud`, `player_hp`, `use_prompt`,
`loat_marker`. `ui_text` (captions) and `screen_fade` deliberately do **not** consult it: the console
turns the caption layer on here and fades around the scene. This is a switch where the console has a
per-widget priority; the simplification is deliberate and documented at the declaration.

Frames from `cam_gas_cut01` after the change: radar and the "DANGER" indicator are gone, the subtitle
line remains. The only overlay left is this port's own FPS/draw-call counter, which is a development
tool and draws directly rather than through the hook list.

**A null result on the music field.** `CTST`'s second gated `uint32` is a music-track id — the leave
branch feeds it to `FUN_8c09f1dc`, this project's already-identified music-track function. Across all
60 files, **50 of 50 `CTST` tracks have the cue-name gate set and the music gate clear**, so that
branch never runs in shipped content — the same shape as the `CTRT`/`RTRK` track. The field is
identified; nothing uses it.

### The sound cue: ADX stream slot 3, loose `.ADP` files under `STREAMS/` (2026-08-30, entry 449)

`FUN_8c02e41c`/`FUN_8c02e43c`/`FUN_8c02e400` are one-line wrappers around a four-slot CRI ADX
streaming manager:

* `FUN_8c02b292(slot, name)` — **prepare**: destroy any handle in the slot, `ADXT_Create(2, buf, 0x1a84c)`,
  2 channels, gain 1.0, copy the name into the slot's own 0x80-byte path buffer and `strcat` the
  suffix at `DAT_8c133178`, which is **`".ADP"`**. State 1.
* `FUN_8c02b210(slot, x)` — **start**: `ADXT_StartFname(handle, path)`. State 2.
* `FUN_8c02b77c(slot)` — **stop**: `ADXT_Stop`. State 3.

The first argument is a **slot index, not a mode**, and the call sites fix the roles: slot **0** and
**1** music (`FUN_8c09f1dc`, `FUN_8c09f010`), slot **2** the alert percussion (`AlertModePercGML`),
slot **3** the cutscene cue. Music and cutscene dialogue therefore play *side by side* on the console.

`ADXT_StartFname` takes a **filename**, not an archive entry — and that is where the files are:
`dump_v2/cd1/STREAMS/GS_CUT03.ADP`, loose on the disc next to `AHFDATA/`.

**Corrected 2026-08-31 (entry 456).** This line first read "49 of the 50 `CTST` cue names have a
matching file there (the miss is `opengate`)". That counted **tracks**, not names, against a cd1-only
directory, and landed on a plausible number for the wrong reason. The real split over the **49
distinct** cue names:

| | |
|---|---|
| on cd1 only | 30 |
| on cd2 only | **17** |
| on both discs | 1 |
| on neither | **1** (`opengate`) |

The 17 are the docks, lab, ship and Redwood cues (`Do_*`, `Lb_*`, `Sh_*`, `rw_*`) — second-disc
levels, so their audio ships on the second disc. `acm_find_stream()` derives `STREAMS/` from every
configured AHF root, so a `discs=3` configuration resolves them and the default `discs=1` correctly
does not. Only `opengate` is absent from both discs.

**`STREAMS/` holds two formats, cleanly separated.** cd1: **21 CRI ADX** and **74 RIFF/WAVE**; cd2:
17 and 44. Every ADX file's name ends in `GML` — those are the music tracks `API[609]` plays through
`sdk/impl/adx.c`. Every cutscene cue is RIFF/WAVE ADPCM, like the in-archive sounds but at **44100 Hz**
rather than 22050, which is what `audio64_decode_adp_file()` reads. The two kinds never overlap, so
the cue path needs no format sniffing — but it would fail silently on an ADX file, and that is worth
knowing before someone points it at a `*GML` name.

**Implemented.** `audio64_decode_adp` only ever read from the mounted `.AHF`, so it failed on a
filesystem path; the decode body is now shared and `audio64_decode_adp_file()` reads a loose file and
returns the **sample rate from the `fmt ` chunk** — hardcoding either rate plays one of the two kinds
at double speed. The cue goes through a dedicated listener-relative OpenAL source
(`pos_audio_play_2d`) rather than `music.c`, because the console keeps it on its own slot and taking
over `music.c` would silence the level music.

**And a seventh confirmation of 30 fps, this one from the audio.** `GS_CUT03.ADP` decodes to
1 040 328 samples at 44100 Hz = **23.6 s**, against the scene's `length_frames = 690` = 23.0 s and its
camera take's 691 records = 23.0 s. Three independently authored assets — a script-driven scene
header, a camera path and a dialogue recording — agree on 23 seconds. At 60 fps the scene would run
11.5 s while its own dialogue ran 23.6.

### `FXFK` decoded from the player, and the separator question split in two (2026-08-30, entry 450)

`FUN_8c04b51a`'s branch for keyframe kind 7 (no `.c` file; read with `tools/sh4_disasm.py`):

```c
if (key[0xc]) {                              /* zweites u32 als Tor */
    name = key[0x10];                        /* s[0] */
    for (t : scene tracks)
        if (t[0] == 0 && strcmp_ci(t[8], name))   /* CTCH, verglichen mit der BESCHRIFTUNG */
            key[0x1c] = t[0x30];                  /* das aufgeloeste Objekt */
}
FUN_8c04b382(1, key[0x1c], key[0x14]);       /* s[1] EINschalten  */
FUN_8c04b382(0, key[0x1c], key[0x18]);       /* s[2] AUSschalten  */
```

So `FXFK`'s first string is **the label of a `CTCH` track in the same scene**, and the effect list is
applied to that actor's object. The (enable, disable) reading of the two remaining strings is now read
straight off the call, not inferred from one narrative example.

`FUN_8c04b382(on, object, list)` splits the list **on `,` only**, resolves each name with
`FUN_8c0ca314(object, name)` and toggles the record at `object[0x188] + index * 0xa4` through
`FUN_8c0cace2` (on) / `FUN_8c0cada8` (off).

**That corrects (441)'s "the separator is not consistent, both `,` and `;` occur".** It conflated two
different fields with two different appliers. All five real `FXFK` lists use commas only — matching the
ROM exactly. The semicolon appears solely in `CHCK`'s `s3` (`wp_spas;wp_mp5`, two files), and `CHCK`
goes through a *different* branch that never calls `FUN_8c04b382`; whether its applier accepts `;` has
not been read.

**Deliberately not implemented.** `object[0x188]`, stride `0xa4`, is exactly the sub-object table
`API[408]`/`API[409]` (`start`/`stop_named_subobject`) operate on, and that is live working-copy work
right now. Two implementations of one mechanism side by side would be the worse position. `acm_play.c`
therefore *reports* what each keyframe would toggle instead:

```
[acm] Bild   1: FX an 'Burning_car'   (keine CTCH-Spur dieses Namens)      ein: [Fire_01,Fire_02,Firesmoke_01,Firesmoke_02]  aus: [Firesmoke_03]
[acm] Bild   1: FX an 'brandslackare' (CTCH-Spur da, Akteur nicht aufgeloest) ein: [-]  aus: [Extinguisher_Foam]
[acm] Bild  29: FX an 'brandslackare' ...                                  ein: [Extinguisher_Foam]  aus: [-]
[acm] Bild 111: FX an 'Burning_car'   ...                                  ein: [Firesmoke_03]  aus: [Fire_01,...]
[acm] Bild 194: FX an 'brandslackare' ...                                  ein: [-]  aus: [Extinguisher_Foam]
```

All five fire at their authored frames, and the two failure reasons are kept apart: `brandslackare`
*is* a `CTCH` track whose type-3 actor has no placed instance (the case (444) closed as correct);
`Burning_car` is no `CTCH` track at all, so the console's own binding loop finds nothing for it either.

`HH_ACM_FORCE=<name>` starts a named, already-loaded scene once — the FX tracks live in
`GAS_CUT09A`, which a short test run never reaches on its own.

### The `CHCK` branch of the player, and what its string pair really does (2026-08-30, entry 451)

`FUN_8c04b51a`'s keyframe-kind-1 branch, disassembled:

```c
if (key[0x10]) {                       /* dasselbe Feld, das im Lader die Position ueberhaupt
                                          erst einliest -- Speichern und Anwenden am selben Tor */
    switch (track[0xc]) {              /* der Akteurstyp */
    case 1: FUN_8c0ff994(0x8c2e1a14, key + 0x1c);      break;   /* Spieler        */
    case 2: FUN_8c058cfc(track[0x34], key+0x1c als fr4..fr6); break;  /* Gegner   */
    case 3:
    case 4: FUN_8c011130(track[0x30] + 8, key + 0x1c); break;   /* Modell/Welt    */
    }
}
if (key[0xc]) FUN_8c04ab9c(track[0x30], key[0x40]);    /* die Pose starten */
else if (key[0x18]) FUN_8c04ac92(track[0x30], key[0x40], key[0x30]);
FUN_8c0ca810(track[0x30], key[0x3c], 0);               /* s[3] -> Alpha   0 */
FUN_8c0ca810(track[0x30], key[0x38], 0xff);            /* s[2] -> Alpha 255 */
```

Three things fall out.

**The position gate is the storage gate.** `key[0x10]` is `f[2]`, exactly the field the loader tests
before reading the three floats. So a `CHCK` applies a position iff it carries one — which is what
`acm_play.c` already did through `has_pos`, now confirmed rather than assumed.

**`key[0x40]` is the clip index.** It is not a file field at all: `FUN_8c04a6d4` writes it while
draining the load queue (`piVar2[0x10] = index`), and the player hands exactly that to
`FUN_8c04ab9c(object, index)`. The port now mirrors this with `AcmKey.port_clip`, filled by `api_431`
from `obj->anim->clip_count - 1` after the append, and the player starts that clip on the actor.

**The `CHCK` string pair sets an alpha, not a flag.** `(441)` read `s[2]`/`s[3]` as a (show, hide)
pair by analogy with `FXFK`. The call proves it and sharpens it: `s[3]` is passed with **`0`** and
`s[2]` with **`0xff`** to the same `FUN_8c0ca810(object, list, value)`. So it is a per-sub-object
**alpha** — and note this is a *different* applier from `FXFK`'s `FUN_8c04b382`, which is why the two
fields could differ in their separators (see (450)).

Live: `GAS_CUT03` now reports `3 Positionen gesetzt, 3 Posen gestartet` — one per `CTCH` track — and
the actor in frame is visibly different between the shots at frames 200 and 300, where it was static
before. Not implemented, deliberately: `FUN_8c0ca810`'s alpha lists, for the same reason as (450) —
they reach the sub-object table `API[408]`/`API[409]` are being built on.

### A second scene, with the predictions written down first (2026-08-30, entry 452)

`GAS_CUT03` was the only scene that had ever actually run. `E2_HQ_CUT01` (level `S27_HQ_1`, forced with
`HH_ACM_FORCE`) is a deliberately different shape: 3 `CTCH` tracks of which **one carries no position**,
and a `CTCA` track with **three** `CACK` keyframes at frames 0, 750 and 999 — while the scene declares
`length_frames = 760`.

Read off the file *before* the run, three predictions:

| | predicted | measured |
|---|---|---|
| positions set | **2** (Jack's `CHCK` has no position triple, so its `f[2]` gate is 0) | 2 |
| poses started | 3 (all three tracks name one) | 3 |
| camera paths started | **2** (the `CACK` at 999 lies past the scene's own end) | 2 |
| final frame | 760 | 760 |

All four hold. The `f[2]` gate and the "a keyframe past `length_frames` never fires" consequence are
both things the player was built to do from the ROM, not tuned to match; this is the first time they
were checked against a scene whose data makes them visible.

The rate agreement repeats on the new assets: `E2HQ01.ADP` decodes to 1 125 026 samples at 44100 Hz =
**25.5 s**, `length_frames = 760` = **25.3 s**, and the take `cam_e2_hq_cut01` holds **761** records =
**25.4 s**.

**The picture is inconclusive here, and that is worth saying.** `S27_HQ_1` renders as large flat grey
surfaces in these shots and no actor is identifiable, so the frames neither confirm nor refute the
framing. The objective check does not implicate the camera: this scene scored a **9.0° median** angle
to its nearest actor in (447)'s sweep, one of the best in the corpus.

**Corpus recount (2026-08-07): 60 `.ACM` files, all unique** — not the 36 this section was written against. Tag occurrences across all 60:

| Tag group | Files |
|---|---|
| `AMCT` / `CTCH` / `CHCK` / `CHEN` / `CTEN` | 60 of 60 |
| `CTCA` / `CAEN` / `CACK` | 60 of 60 |
| `CTST` / `STCK` / `STEN` | 50 of 60 |
| `CTFX` / `FXFK` / `FXEN` | **1** of 60 |
| `CTRT` / `RTRK` / `RTEN` | **0** of 60 |

**Correction to the "1:1" claim above**: this section states that "exactly 36 real `CALL_API 430` sites exist across the whole 297-script corpus, matching the 36 real `.ACM` files 1:1". Both numbers were measured on a smaller corpus. On the current one (456 `.ASB`, 217 unique; 60 `.ACM`) `tools/api_string_args.py 430` reports **57 sites across 22 scripts** — near-parity, but not the exact 1:1 the wording promises, and 40 of the 57 pass a runtime variable rather than a literal name, so an exact file↔site correspondence was never something this measurement could establish. The identification of `API[430]` as the load entry point rests on the path strings and the loader itself and is unaffected.

## SEQ — Sound Sequences (newly discovered 2026-07-22)

A previously undocumented file format, own `.seq` extension, loaded from `HeadHunter\Samples\<name>.seq` (all 3 relevant literal strings recovered directly from the ROM's literal pool, including a genuine engine-internal source-file/function name — real error strings: `"Missing sequence file.\r\n"` and `"[SoundEngine_SequenceLoad] Sequence file is corrupt."`). Real files exist, pre-extracted, throughout `assets/*/SAMPLES/*/*.SEQ` — **92 files across the corpus, 25 of them unique** (e.g. `assets/LEILA_OFFICE/SAMPLES/LEILA/LOPHONE.SEQ`) — the "78 files" this line originally claimed was a count taken before the corpus was complete. Found via the same "sweep this project's generic file-open primitive's callers" technique that found `.ACM` earlier the same session.

**Loader**: `FUN_8c0d4c90(index)` — takes a plain integer *index*, not a name ref, into a fixed table of up to `_DAT_8c2c1890` sequence names (stride `0x40`/64 bytes each). `FUN_8c0d5072`, a startup/init routine, loads every registered sequence in one pass by index, then separately pre-warms 32 sound-emitter slots via the already-confirmed `FUN_8c0d4294` (the real body behind the `register_sound_emitter_a`-`e` family above) — i.e. `.SEQ` loading and the sound-emitter pool are initialized together at boot, though checked and found **not otherwise directly cross-referenced** with the separately-documented adaptive combat-music engine (`FUN_8c09f72a`, `todo.md`'s "Streaming ambient / music loops" row) — a plausible but unconfirmed relationship, not asserted. **Follow-up (2026-07-22, closes the "populator not traced" gap): `API[367]`/`register_or_get_seq_name_index` (`FUN_8c0275a4`→`FUN_8c0d4c06`, 38 real corpus call sites across 27 scripts) is the real ASB-facing populator** — a "get-or-create string ID" registry: pops a name ref, linearly scans the same `0x40`-stride table for a match, and either returns the existing slot index or `strcpy`s the name into a fresh slot (bumping `_DAT_8c2c1890`) and returns that. So the table isn't a static compile-time array after all — it's built up at runtime by real ASB scripts registering named sequences, later loaded by index via `FUN_8c0d4c90`/`FUN_8c0d5072`.

**Byte format**, verified against a real file (`LEILA_OFFICE/SAMPLES/LEILA/LOPHONE.SEQ`, 104 bytes — decoded byte-for-byte, not guessed):
```
uint16 LE   entry_count
uint16 LE   loop_restart     -- 0-based entry index the sequence restarts at when it
                                loops. NOT a boolean (see the 2026-08-07 follow-up).
                                0 in all 25 unique real files.
entry_count × {
  uint8       name_len          -- length INCLUDES a trailing embedded null byte
                                    (a length-prefixed string that is ALSO
                                    null-terminated, redundant but real — e.g.
                                    len=14 for "Leila\LOPHONE\0", 13 real chars)
  char[name_len]  sample_name    -- resolved as a sound-ID via the already-confirmed
                                    FUN_8c02c58e resource-name resolver (the same
                                    one the 55-named-sound-group cache uses); a
                                    trailing ".wav" is stripped if present (see the
                                    2026-07-23 follow-up — the docs originally
                                    guessed "appended", it is a truncation)
  uint16 LE   duration           -- step length in TENTHS OF A SECOND
  float32 LE  volume             -- confirmed via the raw bytes `00 00 80 3F`, not
                                    guessed from the decompile's `undefined4` typing
  uint16 LE   sample_loop        -- nonzero ⇒ the sample loops for this whole step
  uint16 LE   pitch              -- pitch offset added to the instance's base pitch
}
```
The one real file read (`LOPHONE.SEQ`) has `entry_count=4`, all 4 entries identical (same name, same fields) — reads as "play the phone-ring sample 4 times," consistent with the filename (Leila's office phone ringing). *(2026-08-07: with the field names decoded, this file reads exactly as written — four 1.5-second rings, 6 seconds of phone.)* **Not implemented anywhere** (no `.SEQ`/sound-sequence system exists on this port).

**Follow-up (2026-07-23, new session): read `FUN_8c0d4c90` (the loader) fully — confirms the on-disk field order against the runtime layout, and traced the surrounding play-instance system, though the actual per-frame "advance a sequence" consumer wasn't found.** The loader's read order exactly matches the documented on-disk layout (`namelen+name`, `field_a` u16, `volume` f32, `field_b` u16, `field_c` u16), and it builds a runtime array (12 bytes/entry: `resolved_sound_id`@0, `field_a`@2, `field_b`@4, `field_c`@6, `volume`@8) via the confirmed generic resource-name resolver (`FUN_8c02c58e`). Also newly noticed: the loader checks each raw name for a trailing extension match (`FUN_8c0dd3a4` against `&DAT_8c13f364`) and **truncates** the string if it matches — i.e. strips a redundant extension before resolution, not appends one as the docs previously guessed (the resolver itself likely handles extension normalization).

Found a whole **family of ~10 near-identical "start playing a sequence" constructor functions** (`FUN_8c0d468a`/`FUN_8c0d4892`/`FUN_8c0d44c0`/`FUN_8c0d5de8`/`FUN_8c0d6020`/`FUN_8c0d6462`/`FUN_8c0d6698`/`FUN_8c0d686c`/`FUN_8c0d6eb4`/`FUN_8c0d6f98`/`FUN_8c0d7740`), each a variant for a different playback context (fixed world position vs. attached moving object vs. no position at all; looping vs. one-shot) — all writing into one shared, 32+-slot, `0x5c`-byte-stride play-instance pool (fields include a state byte taking values `1`/`2`/`5`/`6`/`9`/`10` depending on the position/attach/loop combination, a volume float defaulting to `1.0`, a position, and a pointer to the sequence's current entry). This is a real, sizeable playback-instance system, but the actual **per-frame "advance to the next sequence entry" ticker** — the function that would read `field_a`/`field_b`/`field_c` off the sequence definition during playback and thus resolve their meaning — wasn't identified this pass despite checking every function referencing the shared entry-pointer field (`DAT_8c2c1974`).

**Found a related-but-distinct sibling system instead**: `FUN_8c0d6228` (89 lines) doesn't consume the `.SEQ` sequence-definition format at all — it's a **random sound-variant picker** operating on a completely different data shape (an 8-byte-stride "sound group" table, `param_5*8`-indexed, holding an entry count; sub-entries are 12-byte records with volume@0, a pitch/rate-ish u16@4, and a pan-ish u16@6) — picks a uniformly-random sub-entry via the confirmed RNG (`FUN_8c0b6cc4`) and starts it through the same shared `0x5c`-stride play-instance pool. This is very likely the already-referenced "55-named-sound-group cache" system this section's own text mentions in passing (a group of interchangeable variant samples, e.g. footstep or impact sounds, played randomly) — a separate, sibling mechanism to `.SEQ`, not a rename of it. Its 12-byte-record shape (`volume`/`rate`/`pan`) is a plausible analogy for what `.SEQ`'s own still-unidentified `field_a`/`field_b`/`field_c` triple might represent, though this isn't proof — the 2 systems are confirmed distinct, not confirmed identical in field semantics.

### Follow-up (2026-08-07) — the per-frame ticker found, and every remaining field decoded

The two previous passes left three fields unnamed and the "advance a sequence" consumer unfound. Both are now closed, and two earlier statements in this section are corrected.

**The ticker is the tail of `FUN_8c0d3798`** (`0x8c0d4120`–`0x8c0d4278`), the sound engine's per-frame task body — invoked as task type `4` from the task dispatcher `FUN_8c04ad62`. The previous pass missed it for a structural reason worth remembering: it walks the play-instance pool with a **register-held cursor** (`inst += 0x5c` per iteration), so it accesses `+0x46`/`+0x48`/`+0x4c` as register displacements and **never emits a literal for any of those field addresses**. Grepping the decompiled corpus for `DAT_8c2c1974`/`DAT_8c2c196e`/`DAT_8c2c1970` — which is what the previous pass did — finds only the three constructors and the reset routine, all of which address the pool by absolute slot. A raw 4-aligned literal scan of the whole ROM confirms the same four functions and no others, i.e. the ticker was never a "function Ghidra missed"; it was a function no address-literal search can reach.

Per frame, for each active instance:

```c
if (inst->desc) {                                  /* +0x4c */
    if (inst->timer == 0) {                        /* +0x48 */
        if (++inst->cursor > desc->entry_count) {  /* +0x46, 1-based */
            if (!inst->repeat) { stop(); continue; }   /* +0x44 */
            inst->cursor = desc->loop_restart + 1;     /* desc+4 */
        }
        e = &desc->entries[inst->cursor - 1];      /* desc+8, 12B stride */
        inst->sound_id = e->sound_id;              /* +0x38 <- e+0  */
        inst->volume   = e->volume;                /* +0x24 <- e+8  */
        inst->timer    = e->duration * (DAT_8c151d7c ? 6 : 5);   /* e+2 */
        inst->state    = state_variant(inst->state, e->sample_loop); /* e+4 */
        inst->pitch_ofs = e->pitch;                /* +0x3a <- e+6  */
    }
    if (inst->timer != -1) inst->timer--;
}
```

- **`duration` (was `field_a`) is in tenths of a second.** The `× 5` / `× 6` branch is on the video-standard flag `DAT_8c151d7c` (set from `DAT_8c149f5c` in the sound-engine init `FUN_8c0d2814`), and 50 Hz ÷ 5 = 60 Hz ÷ 6 = 10 steps per second in both regions. Verified at byte level rather than trusting the decompiler — the two branches are literally shift-and-add:

  ```
  0x8c0d415a  mov r0,r3 ; shll r0 ; shll2 r3 ; add r3,r0    -> ×2 + ×4 = ×6
  0x8c0d4184  mov r0,r3 ; shll2 r0 ;           add r3,r0    -> ×4 + ×1 = ×5
  ```
- **`sample_loop` (was `field_b`) is a per-step "this sample loops" flag.** It re-picks the odd/even variant of the instance's playback state (`1↔2`, `5↔6`, `9↔10`), and states `1`/`5`/`10` are exactly the ones whose playback position gets wrapped modulo the sample length earlier in the same function. Corpus cross-check: of the 85 steps in the 25 unique files, **every one whose sample name contains "loop" has the flag set (3/3), and none of the other 81 do** — `Explosions\Carfire_loop`, `gasstation\garage_door_loop`, `Lab\LBCold2_Loop`, plus `Environment\NeonHum2`.
- **`pitch` (was `field_c`) is a pitch offset.** It lands at instance `+0x3a` and is summed with the instance's base pitch at `+0x3c`; the engine's own debug HUD (`FUN_8c0d3540`) formats that sum with the literal `" PIT %.3d"` at `0x8c13f28c` — the engine names the field itself. Nonzero in only 3 of 85 steps (`Leila\LETHROB` +1, `Mall\drip04` +3, `Mall\drip03` +2), i.e. subtle variation on repeated ambience, which is why the single-file pass never saw it.

**Correction 1 — the header's second `uint16` is not a boolean.** It was documented as `loop_flag` with "2 extra fields written elsewhere, not traced". The loader stores it at `desc+4` and sets a separate marker at `desc+2`; the ticker then uses `desc+4` as `cursor = desc->loop_restart + 1`, i.e. **the entry index a looping sequence restarts at**. Whether a sequence loops at all is the *caller's* repeat flag (`inst+0x44`, the constructors' `param_8`), not this field. `desc+2` is written by the loader and read by nothing — no literal reader exists, and the only pointer-based reader (the ticker) touches `desc+0`, `+4` and `+8` only. Both points are moot for shipped content anyway: the field is `0` in all 25 unique files.

**Correction 2 — the play-instance pool is 512 slots, not "32+".** `FUN_8c0d2814` clears it with `memset(0x8c2c1928, 0, 0xb800)`, and `0xb800 / 0x5c = 512` exactly, with `0x8c2c1928 + 0xb800 = 0x8c2cd128` landing precisely on the sequence-descriptor table base — the memset length independently confirms both the stride and where the pool ends. The "32" in the earlier note is just how many emitters `FUN_8c0d5072` pre-warms at boot. The descriptor table itself is 64 entries (`0x8c2cd128`, stride `0xc`: `entry_count`@0, restart-marker@2, `loop_restart`@4, entries pointer@8), and the name table is at `0x8c2cd768`, stride `0x40`.

**Tool**: `python3 tools/inspect_seq.py --corpus` — parses all 92 files (25 unique) with **zero leftover bytes** and prints each sequence as a timeline. Example, `S28_30_HQ_4/SAMPLES/HQ/THUNDERROOF2.SEQ`, 18.5 s total: distant thunder 4.0 s → rest 2.0 s → encroaching thunder 4.5 s → rest 1.5 s → distant 2.5 s → rest 1.5 s → distant 2.5 s. A step whose sample is `Misc\EmptySample` is a pure rest — its only content is its duration, which is what made the unit obvious once more than one file was in view.

## The named sound-group cache, indexed in full (2026-08-11)

**Not a new system** — `FUN_8c0741b8` is documented in `todo.md`'s own "Found the real sound-group
cache (55 named groups)" entry, and `FUN_8c0d6228` (its random-variant picker) in this document's
`SEQ` section above. What was missing is the **index**: the old write-up lists the names in prose but
never says which `group_id` holds which bank, so a call `FUN_8c0741b8(0x2b)` found anywhere in the
ROM could not be read. This section closes that.

### The mechanism, re-derived from bytes

```
FUN_8c0741b8(group_id):
    if (cache[group_id] != -1) return;          /* cache = 0x8c240084, u32[55]  */
    if (group_id >= 55)  goto epilogue;         /* cmp/hs #55  -- 8-bit imm, fits */
    braf  jumptable[group_id]                   /* u16 table at 0x8c0741fc       */
```

Each reached case does, per bank: `FUN_8c0d5118(n)` (allocate an `n`-slot group, handle → its cache
slot), then `n` × `FUN_8c02c58e(name)` (resolve a name to a sound ID) + `FUN_8c0d5180(group, slot,
id, loop)` (insert). Playback is `FUN_8c0d6228`/`FUN_8c0d5640(emitter, group, volume)` — pick a
uniformly-random member and start it in the 512-slot play-instance pool.

`cache[group_id]` sits at `0x8c240084 + group_id*4`, so **every one of these globals names its own
group ID by its address** — that is what makes the table below checkable rather than inferred from
registration order.

### The separator is a real directory path

The old write-up transcribes the names with underscores (`Weapons_Phat4_Shot`). The ROM byte is a
**backslash**: `Weapons\Phat4_Shot`. It is a path into the level's own sample tree, and the extracted
corpus mirrors it exactly — `WalkSounds\Jack\JackFootsWalkConcrete1` resolves to
`assets/<level>/SAMPLES/WALKSOUNDS/JACK/JACKFOOTSWALKCONCRETE1.ADP`, a real file. Every directory
component that appears in a name exists on disk (`WEAPONS`, `HERO`, `EXPLOSIONS`, `MENU`, `MISC`,
`BIKE`, `HQ`, `ENEMIES/ADAM`, `ENEMIES/GLADIATOR`, `ENEMIES/RAMIREZ`,
`PUZZLES/{BANK,CAMERA,CHEMICALS}`), so the chain name → group → file is complete end to end.

237 distinct names across 264 resolve calls (some names are registered into two banks).

### 20 of the 55 group IDs are inert

Their jump-table entries all point at `0x8c076f78` — the *same* address the out-of-range check jumps
to, and it is nothing but `add #4,r15; lds.l @r15+,pr; mov.l @r15+,r14; rts`. So `0x0d`-`0x1c`,
`0x20` and `0x2c`-`0x2e` cannot be loaded by calling `FUN_8c0741b8` with them.

Sixteen of them are nonetheless real, populated banks — the **character** cases fill them as a side
effect. Group `0x1d` (Jack) and `0x1e` (Angela) each register the whole footstep set in one pass,
writing 15-16 *other* groups' cache slots directly. So the footstep material banks are addressable
data with no addressable loader; the character bank is the only entry point. Five slots (`0x12`,
`0x13`, `0x2c`-`0x2e`) are never written by anything.

The material sub-banks are laid out as three parallel four-slot runs in one order —
Concrete, Wood, Metal, Water:

| | Concrete | Wood | Metal | Water |
|---|---|---|---|---|
| walk | `0x0d` | `0x0e` | `0x0f` | `0x10` |
| jump | `0x15` | `0x16` | `0x17` | `0x18` |
| crouch/stand | `0x19` | `0x1a` | `0x1b` | `0x1c` |

plus `0x11` = SCUFF (Concrete only) and `0x14` = a second Water crouch/stand pair, duplicating
`0x1c`'s two names.

**Completed 2026-08-26 — it is four parallel rows, not three plus two oddities.** The player
master tick `FUN_8c103168` selects a material once and caches *four* group ids in its stack frame,
one per row, at `@(100,r15)` / `@(96,r15)` / `@(92,r15)` / `@(88,r15)`. The four material branches
(`0x8c1033bc`, `0x8c1033d8`, `0x8c1033f4`, `0x8c103410`) write:

| | Concrete | Wood | Metal | Water | local |
|---|---|---|---|---|---|
| walk | `0x0d` | `0x0e` | `0x0f` | `0x10` | `@100` |
| scuff | `0x11` | `0x12` | `0x13` | `0x14` | `@96` |
| jump | `0x15` | `0x16` | `0x17` | `0x18` | `@92` |
| crouch/stand | `0x19` | `0x1a` | `0x1b` | `0x1c` | `@88` |

So `0x12`/`0x13` are not "never written by anything" in the sense of being unused id space — they
are the Wood and Metal cells of a **regular fourth row** that simply has no samples registered, and
`0x14` is that row's Water cell rather than a stray duplicate. Every one of the four locals is used
the same way throughout the tick: `cache[local]` → `FUN_8c0d6462`/`FUN_8c0d6228`, emitted at the
player context's own position mirror (`ctx+0x50`).

**What `API[380]`'s bit 0 gates**, decoded at `0x8c106a38`–`0x8c106a72`:

```
if (!FUN_8c0d741c(0)) return;              /* sound-group bit 0 clear -> nothing */
if (rand() % 10 >= 2) return;              /* 2 in 10 */
switch (rand() % 3) {
  case 0: FUN_8c0d6462(cache[@88], …);     /* crouch/stand bank of the current material */
  case 1:
  case 2: FUN_8c0d6228(cache[@96], …);     /* scuff bank */
}
```

i.e. bit 0 enables the player's occasional extra scuff/shuffle footstep, at a 20 % chance and a 1:2
split between the crouch/stand and scuff banks. That is what the four `API[380]` call sites in
`S27_HQ_1.ASB` turn on and off per ambience zone.

**Which material row is chosen**, from the switch at `0x8c103360`–`0x8c10337c`:

```
r2 = *(uint16_t *)0x8c240300;      /* the surface material under the player */
*(int *)0x8c2e2154 = r2;           /* mirrored */
switch (r2) {
  case 2: Concrete;  case 6: Wood;  case 7: Metal;  case 5: Water;
  default: Concrete;               /* literally `bra` to the Concrete branch */
}
```

All four values are already named elsewhere in this document (and in `src/act_loader.h`'s
`ActMaterial`), so this adds no material names — it confirms them from the *consumer* side and turns
the earlier prose "Concrete is the catch-all" into a literal default branch. What is new is the
global: **`0x8c240300` is the current surface material, a `uint16_t`**, with `0x8c2e2154` as its
mirror. Its writer is not yet identified.

> **This does *not* name the `.ACT` `surface_mask` material values.** That was the question this
> round set out to answer — eleven material values occur in the corpus and only two are named
> (`6` = Wood, `7` = Metal, see this document's shell-sound section). The answer is negative: no code
> anywhere indexes the contiguous pool block. Every consumer loads one slot by literal address, so
> nothing here maps a `.ACT` material number onto a bank. A 4-aligned literal scan of the whole image
> confirms it (7 references to the Concrete walk slot, 4 to Wood, 5 to Metal, 2 to Water — and all
> but four of those are inside the registration code itself).
>
> The likely reason the selector is invisible is a blind spot this project has now hit three times:
> code that walks a contiguous block with a **register-held cursor** emits no literal for any element
> (see the `.SEQ` ticker note above, which was missed for exactly this reason). Stated as the
> plausible explanation, not as a finding — the selector was not located.

### Named content the earlier prose does not have

- `0x23` `Weapons\GreywolfCannon_Shot`/`_Charge` and `0x24` `Weapons\RamirezGun` — two per-character
  boss weapons. `Greywolf` is an already-documented character; `RamirezGun` appears nowhere else in
  this project's notes, and `assets/*/SAMPLES/ENEMIES/RAMIREZ/` exists to match.
- `0x22` `Enemies\Hit{1..5}` and `0x20` `Hero\{Jack,Angela}Hit{1..5}` are **two separate banks**; the
  earlier prose lists only the enemy one.
- `0x33` holds **15** Adam vocals, not 17: `Adam1`-`Adam12`, `Adam15`, `Adam16`, `Adam17`.
  `Adam13`/`Adam14` occur nowhere in the image (checked as raw byte counts).
- `0x31` `Misc\CRATEWOOD_LOOP`/`CRATEWOODEND`, `0x2a` `Cars\CarEngine`/`CarHorn`, `0x27`
  `Misc\PickupItem`, `0x26` the four `Menu\Input*` entries.
- The footstep variant numbering skips 4 throughout: `1,2,3,5,6,7,8`.

### The two "quality tiers" are per-level shipped subsets — measured

Each material's walk bank is registered either as 7 samples or as a cheap 2-sample set, chosen by a
per-material global (`0x8c240180` is the Wood one; confirmed by disassembling the gate that precedes
its `FUN_8c0d5118` call, `cmp/eq #2` → the 2-sample path). Counting what the 68 levels with a
`SAMPLES/WALKSOUNDS/JACK/` directory actually ship:

| Concrete, Wood, Metal, Water | levels |
|---|---|
| 7, 0, 0, 0 | 24 |
| 7, 0, 2, 0 | 24 |
| 7, 2, 0, 0 | 15 |
| 7, 0, 2, 4 | 3 |
| 7, 2, 2, 0 | 1 |
| 0, 0, 7, 0 | 1 |

Concrete always ships its full 7. **Wood's 7-sample tier ships in no level at all**, and Metal's in
exactly one. Water only ever ships 4 — exactly the count its `FUN_8c0d5118(4)` allocates, i.e. Water
has no tier split in the code either. The outliers are narratively consistent: the only three levels
with water footsteps are `S37_39_MALL_SEWER`, `S37_39_MALL_SEWER_B` and `SXX_MALL_SEWER`, and the one
level with a full metal set and **no concrete at all** is `SXX_LAB_DOME_BOSS` — a metal-floored boss
arena.

### The complete table

`n` counts distinct names; `gefuellt von` is the group whose case body actually registers the bank.

| Gruppe | Cache-Slot | eigener Case | gefuellt von | n | Namen |
|---|---|---|---|---|---|
| `0x00` | `8c240084` | `8c07426a` | `0x00` | 7 | `Weapons\EmptyFire`, `Weapons\CockHammer`, `Weapons\RemoveClip`, `Weapons\InsertClip`, `Weapons\ShellWood`, `Weapons\ShellConcrete`, `Weapons\ShellMetal` |
| `0x01` | `8c240088` | `8c07435e` | `0x01` | 1 | `Weapons\Phat4_Shot` |
| `0x02` | `8c24008c` | `8c0743c6` | `0x02` | 4 | `Weapons\NeuroStunner_Shot`, `Weapons\NeuroStunner_Charge`, `Weapons\NeuroStunner_ChargeEnd`, `Weapons\NeuroStunner_Charged_Loop` |
| `0x03` | `8c240090` | `8c074458` | `0x03` | 3 | `Weapons\Mp5_Shot`, `Weapons\Mp5_Shot_Mec`, `Weapons\Mp5_Reload` |
| `0x04` | `8c240094` | `8c0744cc` | `0x04` | 2 | `Weapons\UziShot`, `Weapons\UziEndRingOutShot` |
| `0x05` | `8c240098` | `8c074590` | `0x05` | 2 | `Weapons\ShotGunShot`, `Weapons\ShotgunReload` |
| `0x06` | `8c24009c` | `8c0745e4` | `0x06` | 1 | `Weapons\MissileLauncherFire` |
| `0x07` | `8c2400a0` | `8c074618` | `0x07` | 2 | `Weapons\BombTick`, `Weapons\mine_adapt` |
| `0x08` | `8c2400a4` | `8c07466c` | `0x08` | 1 | `Explosions\ExplosionDynamiteFull` |
| `0x09` | `8c2400a8` | `8c074392` | `0x09` | 1 | `Weapons\GunSilenced_Shot` |
| `0x0a` | `8c2400ac` | `8c0746a0` | `0x0a` | 8 | `Weapons\BulletRicohet{1,2,3,4,5,6,7,8}` |
| `0x0b` | `8c2400b0` | `8c0747b4` | `0x0b` | 6 | `Weapons\BulletBy{1,2,3,4,5,6}` |
| `0x0c` | `8c2400b4` | `8c074900` | `0x0c` | 8 | `Weapons\EmptyShells{1,2,3,4,5,6,7,8}` |
| `0x0d` | `8c2400b8` | *default* | `0x1d`,`0x1e` | 14 | `WalkSounds\Jack\JackFootsWalkConcrete{1,2,3,5,6,7,8}`, `WalkSounds\Angela\AngelaFootsWalkConcrete{1,2,3,5,6,7,8}` |
| `0x0e` | `8c2400bc` | *default* | `0x1d`,`0x1e` | 14 | `WalkSounds\Jack\JackFootsWalkWOOD{1,2,3,5,6,7,8}`, `WalkSounds\Angela\AngelaFootsWalkWOOD{1,2,3,5,6,7,8}` |
| `0x0f` | `8c2400c0` | *default* | `0x1d`,`0x1e` | 14 | `WalkSounds\Jack\JackFootsWalkMETAL{1,2,3,5,6,7,8}`, `WalkSounds\Angela\AngelaFootsWalkMETAL{1,2,3,5,6,7,8}` |
| `0x10` | `8c2400c4` | *default* | `0x1d`,`0x1e` | 4 | `WalkSounds\Jack\JackFootsWalkWater{1,2,3,4}` |
| `0x11` | `8c2400c8` | *default* | `0x1d`,`0x1e` | 4 | `WalkSounds\Jack\JackFootsSCUFFConcrete{3,4}`, `WalkSounds\Angela\AngelaFootsSCUFFConcrete{1,2}` |
| `0x12` | `8c2400cc` | *default* | -- | 0 | **nie gefuellt** |
| `0x13` | `8c2400d0` | *default* | -- | 0 | **nie gefuellt** |
| `0x14` | `8c2400d4` | *default* | `0x1d` | 2 | `WalkSounds\Jack\JackWaterStandUp`, `WalkSounds\Jack\JackWaterCrouchDown` |
| `0x15` | `8c2400d8` | *default* | `0x1d`,`0x1e` | 2 | `WalkSounds\Jack\JackFootsJUMPConcrete1`, `WalkSounds\Angela\AngelaFootsJUMPConcrete1` |
| `0x16` | `8c2400dc` | *default* | `0x1d`,`0x1e` | 2 | `WalkSounds\Jack\JackFootsJUMPWOOD2`, `WalkSounds\Angela\AngelaFootsJUMPWOOD2` |
| `0x17` | `8c2400e0` | *default* | `0x1d`,`0x1e` | 2 | `WalkSounds\Jack\JackFootsJUMPMETAL2`, `WalkSounds\Angela\AngelaFootsJUMPMETAL1` |
| `0x18` | `8c2400e4` | *default* | `0x1d`,`0x1e` | 1 | `WalkSounds\Jack\JackFootsJumpWater1` |
| `0x19` | `8c2400e8` | *default* | `0x1d`,`0x1e` | 2 | `WalkSounds\Jack\JackConcreteCrouchDown`, `WalkSounds\Jack\JackConcreteStandUp` |
| `0x1a` | `8c2400ec` | *default* | `0x1d`,`0x1e` | 2 | `WalkSounds\Jack\JackWOODCrouchDown`, `WalkSounds\Jack\JackWOODStandUp` |
| `0x1b` | `8c2400f0` | *default* | `0x1d`,`0x1e` | 2 | `WalkSounds\Jack\JackMETALCrouchDown`, `WalkSounds\Jack\JackMETALStandUp` |
| `0x1c` | `8c2400f4` | *default* | `0x1d`,`0x1e` | 2 | `WalkSounds\Jack\JackWaterCrouchDown`, `WalkSounds\Jack\JackWaterStandUp` |
| `0x1d` | `8c2400f8` | `8c074a14` | -- | 0 | **nie gefuellt** |
| `0x1e` | `8c2400fc` | `8c075404` | -- | 0 | **nie gefuellt** |
| `0x1f` | `8c240100` | `8c075d5c` | `0x1f` | 5 | `WalkSounds\Jack\ArmWoosh`, `WalkSounds\BodyFall2`, `Menu\QuickMenuOpen`, `Menu\QuickMenuClose`, `Menu\QuickMenuScroll` |
| `0x20` | `8c240104` | *default* | `0x1d`,`0x1e` | 10 | `Hero\JackHit{1,2,3,4,5}`, `Hero\AngelaHit{1,2,3,4,5}` |
| `0x21` | `8c240108` | `8c0762de` | `0x21` | 6 | `Misc\PunchGun`, `Misc\PunchGun2`, `Weapons\ConcreteImpact1`, `Weapons\MetalImpact1`, `Weapons\FleshImpact1`, `Weapons\GlassImpact1` |
| `0x22` | `8c24010c` | `8c076420` | `0x22` | 5 | `Enemies\Hit{1,2,3,4,5}` |
| `0x23` | `8c240110` | `8c0764d2` | `0x23` | 2 | `Weapons\GreywolfCannon_Shot`, `Weapons\GreywolfCannon_Charge` |
| `0x24` | `8c240114` | `8c076524` | `0x24` | 1 | `Weapons\RamirezGun` |
| `0x25` | `8c240118` | `8c075e10` | `0x25` | 2 | `Menu\OptionAtmos_Loop`, `Menu\LR_Scroll_2` |
| `0x26` | `8c24011c` | `8c0766c8` | `0x26` | 4 | `Menu\InputHorizontal`, `Menu\InputVertical`, `Menu\InputOk`, `Menu\InputCancel` |
| `0x27` | `8c240120` | `8c076556` | `0x27` | 1 | `Misc\PickupItem` |
| `0x28` | `8c240124` | `8c075e60` | `0x28` | 15 | `Bike\Bike_Engine_1000_Loop`, `Bike\Bike_Engine_2000_Loop`, `Bike\Bike_Engine_4000_Loop`, `Bike\Bike_Engine_6000_Loop`, `Bike\Bike_Engine_8000_Loop`, `Bike\Bike_Engine_10000_Loop`, `Bike\Bike_Throttle_2000_Loop`, `Bike\Bike_Throttle_4000_Loop`, `Bike\Bike_Throttle_6000_Loop`, `Bike\Bike_Throttle_8000_Loop`, `Bike\Bike_Throttle_10000_Loop`, `Bike\Bike_Skid_Loop`, `Bike\Bike_Crash_1`, `Bike\Bike_Scrape_Loop`, `Bike\Bike_Land` |
| `0x29` | `8c240128` | `8c0760ac` | `0x29` | 17 | `Enemies\Anybody_There`, `Enemies\Hey`, `Enemies\Hey_There`, `Enemies\Hmmm`, `Enemies\Hmmm2`, `Enemies\Host1`, `Enemies\Huh`, `Enemies\Ill_Cover_You`, `Enemies\Lost_Him`, `Enemies\Over_Here`, `Enemies\Someone_There`, `Enemies\There_He_Is`, `Enemies\Uuh{1,2,3}`, `Enemies\Well_Get_Him_Later`, `Enemies\Whats_That` |
| `0x2a` | `8c24012c` | `8c07658a` | `0x2a` | 2 | `Cars\CarEngine`, `Cars\CarHorn` |
| `0x2b` | `8c240130` | `8c0765da` | `0x2b` | 4 | `HQ\AmcoCardInsert`, `HQ\AmcoCardScan`, `HQ\AmcoAccessLight`, `HQ\AmcoElecBolt2` |
| `0x2c` | `8c240134` | *default* | -- | 0 | **nie gefuellt** |
| `0x2d` | `8c240138` | *default* | -- | 0 | **nie gefuellt** |
| `0x2e` | `8c24013c` | *default* | -- | 0 | **nie gefuellt** |
| `0x2f` | `8c240140` | `8c076762` | `0x2f` | 2 | `Enemies\BodyFall4`, `Enemies\AirLossAndSnapNeck` |
| `0x30` | `8c240144` | `8c0767b4` | `0x30` | 13 | `Enemies\Gladiator\AQCry1`, `Enemies\Gladiator\AQGLACRY`, `Enemies\Gladiator\AQGLMOAN`, `Enemies\Gladiator\AQIMPACT`, `Enemies\Gladiator\AQGOAL`, `Enemies\Gladiator\AQBeem`, `Enemies\Gladiator\AQBeem2`, `Enemies\Gladiator\AQSWIPE{1,2}`, `Enemies\Gladiator\AQFOOT{1,2,3}`, `Enemies\Gladiator\AQCHEER2` |
| `0x31` | `8c240148` | `8c076966` | `0x31` | 2 | `Misc\CRATEWOOD_LOOP`, `Misc\CRATEWOODEND` |
| `0x32` | `8c24014c` | `8c076a3c` | `0x32` | 4 | `Misc\RATSWILD{1,2,3,4}` |
| `0x33` | `8c240150` | `8c076af0` | `0x33` | 21 | `Enemies\Adam\Adam{1,2,3,4,5,6,7,8,9,10,11,12,15,16,17}`, `Weapons\Adamcannon_charge`, `Weapons\JCANON`, `Explosions\ExplosionMineFull`, `Explosions\kablam1`, `Weapons\charge`, `Weapons\fire` |
| `0x34` | `8c240154` | `8c076e08` | `0x34` | 7 | `Puzzles\Bank\denied`, `Puzzles\Bank\granted`, `Puzzles\Bank\drone_loop`, `Puzzles\Bank\swoosh`, `Puzzles\Bank\zoom`, `Puzzles\Bank\bankatmos`, `Puzzles\Bank\Tick` |
| `0x35` | `8c240158` | `8c076ef8` | `0x35` | 2 | `Puzzles\Camera\drone_Loop`, `Puzzles\Camera\Move_Camera_Loop` |
| `0x36` | `8c24015c` | `8c076f46` | `0x36` | 1 | `Puzzles\Chemicals\bubble` |

Nothing implemented on this port: `src/positional_audio.c` plays `.ADP` files found in the current
AHF directly and has no notion of named groups, random variant pools, or material-selected banks.

## FOB / FPB — the AICA DSP reverb banks (new 2026-08-08)

Two formats that had **zero mentions anywhere in this project** until now, because they are not
packed into any AHF archive — they sit loose on the GD-ROM at `data/REVERB/HHREV.FOB` and
`data/REVERB/HHREV.FPB` (identical on both discs).

**They are real Sega Katana `libaudio64` DSP data, and the game loads them at audio-init time.**
The chain, all ROM-confirmed:

```
FUN_8c02c3d0                      audio system init (sets up 16 streaming voices first)
  └─ FUN_8c02e2a4("Reverb\HHrev")
       ├─ append ".fpb" (0x8c1334b8) → load → FUN_8c1215c4(addr, size)
       └─ append ".fob" (0x8c1334c0) → load → acDspInstallOutputMixer(addr, size)
```

`FUN_8c1215c4` names itself: its own assertion strings are
`"acDspLoadPrograms - address is NULL"` and `"acDspLoadPrograms - sizeInBytes is 0"`. So:

- **`.FPB` = the DSP *program* bank**, installed via `acDspLoadPrograms` — the AICA DSP's effect
  program (this game's reverb).
- **`.FOB` = the DSP *output mixer* configuration**, installed via `acDspInstallOutputMixer`.

### Container

> **Superseded 2026-08-09** — see "PROVEN — `.FPB` is a verbatim AICA DSP register image" below.
> The parser reads `version` and `count` as **bytes**, and `data offset` is really `offsets[0]` of a
> `count`-long `u32` array. The values in this table are right for `count == 1`; the types are not.
> `FUN_8c1215c4` is `acDspInstallProgram`, not `acDspLoadPrograms` (same body/tail split as its
> neighbour, where CRC settles it in favour of the tail).

Both share one header, and both end with an `ENDB` marker:

| Offset | Type | `HHREV.FOB` | `HHREV.FPB` |
|---|---|---|---|
| 0 | magic | `SFOB` | `SFPB` |
| 4 | `u32` version | 1 | 1 |
| 8 | `u32` body size | `0x3c` | `0xc58` |
| 12 | `u32` count | 1 | 1 |
| 16 | `u32` data offset | `0x18` | `0x14` |
| … | body | 32 bytes | 3136 bytes |
| body_size−4 | marker | `ENDB` @`0x38` | `ENDB` @`0xc54` |

The body-size field equals the `ENDB` offset + 4 in both files. `.FPB`'s body starts with the
name of the authoring source file — **`newfx.FPD`** — so `.FPD` is the (not shipped) editor-side
DSP program document these banks were compiled from.

### The driver ships its own defaults, and they confirm the layout

`AUDIO64.DRV` (the ARM7/AICA sound driver) **contains a complete built-in `.FOB` at `0x0a64` and
a complete built-in `.FPB` at `0x237c`** — with byte-identical header shapes to the game's files:
same version, same `0x3c`/`0xc58` sizes, same count, same data offset, `ENDB` at the same relative
position. Its `.FPB` names a different source document, `furutest2.FPD` — evidently the middleware
vendor's own test bank. `HHREV.FPB` is therefore a **drop-in replacement of exactly the same size**,
differing only in coefficients. The driver also carries the two magic/terminator constant pairs
(`SFOB`+`ENDB` at `0x3618`, `SFPB`+`ENDB` at `0x37bc`) that its parser compares against.

That the same header parses two independently-produced files — one authored for this game, one
shipped inside the middleware — is what makes the layout above safe rather than a one-file fit.

### The `.FOB` body reads as 16 (level, pan) pairs — inferred, not proven *(PROVEN 2026-08-09, see below)*

The 32-byte body is 16 two-byte slots. In `HHREV.FOB` the first four are `(15,31) (15,15) (15,0)
(15,0)` and the rest zero; the driver's default has a single `(15,16)`. The first byte is always
`15` where used and the second ranges `0…31` — exactly the field widths of the AICA's `EFSDL`
(4-bit effect send level) and `EFPAN` (5-bit effect pan), and 16 slots matches the AICA's DSP
effect-out slots. Together with the SDK call literally being named *output mixer*, that reading is
well-supported — but it is an inference from value ranges, **not** traced through the driver:
`AUDIO64.DRV` reaches the AICA registers through a base register, so no literal register address
appears in its decompile to confirm it (the same literal-search blind spot documented for the
`.SEQ` ticker). Proving it needs the ARM7 write site, not another byte count.

### PROVEN — the ARM7 write site, and what the driver does on top (2026-08-09)

The write site was found by going through the **command code** instead of searching for a register
literal. `acDspInstallOutputMixer` (`0x8c121672`) builds a 16-byte host-command packet
`{ cmd = 0x9b, aica_addr & 0x1fffff, size }` and hands it to `_acG2SetHostCommand`, which drops it
into a **32-slot × 16-byte ring in AICA RAM** (`_DAT_8c30f870`, write cursor `_DAT_8c30f874 & 0x1f`;
a slot counts as free when its low 16 bits are zero). On the ARM7 side `FUN_00002fe4` polls that
same ring at `0xb200`–`0xb3ff`, reads **byte 0 as the command**, calls the dispatcher, then clears
bytes 0–1 to release the slot.

**The dispatcher has two jump tables, and Ghidra shows only the first.** In `FUN_00003048`:

```arm
30b4  ands  r0, r0, #0xff
30b8  lsl   r0, r0, #2
30bc  cmp   r0, #0x200
30c0  bhs   #0x30d8        ; cmd >= 0x80 -> SECOND table
30c8  cmp   r0, #0x100
30cc  movhs pc, lr         ; 0x40..0x7f -> unhandled, return
...
30d8  and   r0, r0, #0x1ff ; second table at 0x31f4, 48 entries = cmd 0x80..0xaf
```

Ghidra renders the `bhs #0x30d8` path as falling out of its `switch` into `return pcVar5`, which
reads as *"this command is silently ignored"*. **I drew exactly that conclusion, and a control
group caught it**: `acDigiOpen` and `acDigiPlay` send commands in the same `≥ 0x80` range, which
under that reading would also be ignored — yet the game demonstrably plays sound.
`0x9a → 0x4264`, `0x9b → 0x42ac`.

*(Corrected 2026-08-09: this paragraph originally gave `acDigiOpen`/`acDigiPlay` the command byte
`0x9a`. They send `0x90` and `0x93`; `0x9a` is `.FPB`'s. The control group holds, the number was
wrong — full map in the section below.)*

*Never conclude "unhandled" from a decompiled dispatcher without running a command known to work
through the same path.*

Handler `0x9b` (`0x42ac`) takes `(addr, size)` from the packet — substituting a built-in default
bank when `addr == 0` — stores them and calls `FUN_00003500(0)`. That installer has exactly two
callers: this handler, and `0x650` in the driver's own init (which installs the `.FOB` embedded at
`0x0a64`).

**`FUN_00003500(index)`** validates and then writes:

1. `magic == 'SFOB'` (constant at `0x3618`)
2. `version == 1`
3. the word at `body_size - 4` is `'ENDB'` (constant at `0x361c`) — an independent confirmation of
   the header note above that `body_size` is the `ENDB` offset plus 4
4. `index < count` (header word 3)
5. entry = `bank + data_offset (header word 4) + index * 0x20` — **each mixer set is 32 bytes**
6. then **exactly 16 iterations**, two bytes consumed per iteration:

```c
efsdl = clamp_0_7f(trim[i].a + (body[2*i    ] & 0x0f) * 8);
efpan = clamp_0_7f(trim[i].b + (body[2*i + 1] & 0x1f) * 4);
*(uint32*)(0x00802000 + i*4) = (efpan >> 2) & 0x1f | (efsdl & 0x78) << 5;
```

`0x00802000` is the AICA register block immediately after the 64 channel register sets
(64 × 0x80 = 0x2000) — the DSP output mixer. The written word carries a **5-bit field in bits 0–4**
and a **4-bit field in bits 8–11**, which are `EFPAN` and `EFSDL` exactly as the inference above
predicted from the value ranges alone. Hypothesis confirmed.

Three things the inference did not have:

* **A `.FOB` can hold several mixer sets.** `count` is a real field and the command selects one by
  index; Headhunter's file has `count = 1` and the game passes index 0.
* **The values are not written raw.** A signed per-slot trim table in ARM7 RAM (`0xb450`, 32 bytes)
  is added first and the result clamped to `0…0x7f`. That is what the `× 8` and `× 4` scaling is
  for — it buys the trim 3 extra bits of resolution below one `EFSDL` step and 2 below one `EFPAN`
  step. With the trim at zero the round trip is exact.
* **The four non-zero pairs are slots 2–5, not the first four** (correcting the paragraph above):
  slots 0 and 1 are `(0,0)`. `HHREV.FOB` decodes, at zero trim, to registers `0x0F1F`, `0x0F0F`,
  `0x0F00`, `0x0F00` on slots 2–5 and zero elsewhere — full send level on all four. Reading
  `EFPAN` under the AICA's pan encoding (bit 4 selects the side, bits 0–3 the amount), `0x1f` and
  `0x0f` are the two extremes, so slots 2 and 3 are hard-panned opposite ways and 4 and 5 are
  centred — a stereo reverb return. That last sentence is an interpretation of the pan encoding;
  the register values themselves are measured.

Implemented in todo (1990): `src/aica_reverb.c` runs the program, `src/reverb_send.c` applies it.

### PROVEN — `.FPB` is a verbatim AICA DSP register image, and the whole host-command ABI (2026-08-09)

The sibling format. `.FOB` was closed above by following its command byte into the ARM7; the same
route closes `.FPB`, and doing it once for every command produces the complete SH-4 ↔ ARM7
protocol table rather than a single entry.

**Two corrections to the section above first.**

1. The control-group sentence claimed `acDigiOpen`/`acDigiPlay` send `0x9a`. **They do not** —
   `acDigiOpen` sends `0x90` and `acDigiPlay` sends `0x93`. The *argument* survives unchanged
   (both are ≥ `0x80`, so the misreading of the dispatcher would have discarded them too, and the
   game demonstrably plays sound), but the number was wrong. `0x9a` is `.FPB`'s command.
2. "The command selects a mixer set by index" overstates it. `FUN_00003500` does take an index and
   does bounds-check it against `count`, but **both of its callers hardcode `0`** (`0x42dc`, the
   `0x9b` handler, and `0x650`, the driver's own boot). There is no index field in the host-command
   packet. A multi-set `.FOB` is parseable but unreachable.

**The dispatcher has two tables, and this is their exact geometry.** `FUN_00003048` computes
`r0 = (cmd & 0xff) * 4`, then:

| condition | table base | guard | commands covered |
|-----------|-----------|-------|------------------|
| `r0 < 0x200` | `0x30f4` | `r0 < 0x100` else return | `0x00`–`0x3f` (64 entries) |
| `r0 ≥ 0x200` | `0x31f4` | `(r0 & 0x1ff) < 0xc0` else return | `0x80`–`0xaf` (48 entries) |

The two tables are contiguous (`0x30f4 + 64*4 = 0x31f4`), which is why a decompiler that only
recovers the first one reports the second as unreachable padding. Unhandled slots all branch to
`0x32c4`, a bare `mov pc, lr`.

**The complete command map.** Left half from the SH-4 side (scanning every `libaudio64` function
for the `mov.w @(disp,PC)` that feeds the packet's command word), right half from the tables above:

*(Sender column completed 2026-08-10 — the six low commands were `—` here on first pass; see
"Every low command has a sender after all" below for the six that were missing and why.)*

| cmd | SH-4 sender | ARM7 handler | | cmd | SH-4 sender | ARM7 handler |
|-----|-------------|--------------|-|-----|-------------|--------------|
| `0x30` | `acDigiSetLoopPoints` | `0x33d0` | | `0x93` | `acDigiPlay` | `0x3b8c` |
| `0x31` | `acDigiSetAmplitudeEnvelope` | `0x3400` | | `0x94` | `acDigiStop` | `0x3e24` |
| `0x32` | `acDigiSetLfoRegisters` | `0x3478` | | `0x95` | `acDspSetMixerChannel` | `0x3e78` |
| `0x35` | `acCdSetVolume` | `0x32c8` | | `0x96` | `acDigiSetVolume` | `0x3ee0` |
| `0x36` | `acCdSetPan` | `0x32f8` | | `0x97` | `acDigiSetPan` | `0x3f24` |
| `0x3e` | `acCdInit` | `0x3340` | | `0x98` | `acDigiSetPitch` | `0x3f84` |
| `0x80` | — | `0x336c` | | `0x99` | `acDspSetQSoundAngle` | `0x42e8` |
| `0x81` | `acSystemSetMasterVolume` | `0x34e4` | | `0x9a` | `acDspInstallProgram` (`.FPB`) | `0x4264` |
| `0x82` | — | `0x34fc` | | `0x9b` | `acDspInstallOutputMixer` (`.FOB`) | `0x42ac` |
| `0x83` | — | `0x3620` | | `0x9c` | `acDigiMultiPlay` | `0x3cd4` |
| `0x84` | — | `0x36b4` | | `0x9d` | `acDigiMultiStop` | `0x3da0` |
| `0x85` | — | `0x3874` | | `0x9e` | `acSystemRequestArmInterrupt` | `0x435c` |
| `0x89` | — | `0x39f4` | | `0x9f` | — | `0x43a4` |
| `0x8a` | `acSystemSetStereoOrMono` | `0x39f8` | | `0xa0`–`0xab` | `acMidi*` (12 functions) | **none** |
| `0x8f` | — | `0x3a24` | | `0xac` | `acDigiSetSampleRate` | `0x3f94` |
| `0x90` | `acDigiOpen` | `0x3a90` | | `0xad` | `acDigiPlayWithParameters` | `0x4024` |
| `0x91` | `acDigiClose` | `0x3b1c` | | `0xae` | `acDigiSetFilterEnvelope` | `0x411c` |
| `0x92` | `acDigiRequestEvent` | `0x3b4c` | | `0xaf` | `acDigiDolbySurround` | `0x4208` |
| | | | | `0x86`–`0x88`, `0x8b`–`0x8e` | — | none |

36 handlers, 28 of them with a proven SH-4 sender. The eight without one (`0x80`, `0x82`–`0x85`,
`0x89`, `0x8f`, `0x9f`) are almost all the *explicit* DSP-configuration commands — the ones that
take a bank index, a trim pair, or a reset selector in the packet. Headhunter reaches the DSP only
through the two convenience wrappers `0x9a`/`0x9b`.

*(`0x80` was `acSystemInit` in this table on first pass. **Retracted 2026-08-10**: `acSystemInit`
sends no command at all. The `0x80` I read as its command word is `mov.w 0x8c122ff4,r3` = a
**struct offset** — `r3 = 0x80 + r14` with `r14 = 0x8c30f860`, the destination of a 12-byte string
copy that stores `"audio64.drv"` or `"midida.drv"` at `[global + 0x80]` depending on `driverType`.
Same class of mistake as the `0x9a` mix-up in (147): a plausible constant in the right function,
never checked against its use.)*

Four of the remaining eight are now accounted for individually:

- **`0x89` and `0x8f` are deliberately empty** — a bare `mov pc, lr` of their own, *not* the shared
  default at `0x32c4`. Reserved slots, present in the jump field, doing nothing.
- **`0x80` (`0x336c`) is a flag-selected bulk reset**: `byte5` mutes the two CDDA slots, `byte6`
  calls the DSP reset chain at `0x3874`, `byte7` zeroes all 16 output-mixer slots. Never sent.
- **`0x9f` has no sender because the SH-4 bypasses the queue.**
  `acSystemResetArmInterrupt` (`0x8c12306c`) calls `acG2WriteLong` directly with the value `0x20`,
  writing the AICA interrupt register straight over the G2 bus instead of enqueueing a command. So
  a handler with no sender does not always mean dead code — sometimes it means there are two paths
  to the same register and the game takes the short one.

That last pair also decodes cleanly against the AICA interrupt registers, which is what makes the
reading safe: command `0x9e` (`acSystemRequestArmInterrupt`, handler `0x435c`) appends its
`byte2` to the 64-byte ARM7→SH-4 event ring at `0xaec` and then writes `0x20` to `0x008028b8`
(`MCIPD`, main-CPU interrupt pending) to raise the interrupt; command `0x9f` writes the same `0x20`
to `0x008028bc` (`MCIRE`, the reset register) to clear it. Request and acknowledge, one register
apart. Likewise `acSystemSetStereoOrMono` (`0x8a`) writes bit 7 of `0x00802801` — the `MONO` bit of
the AICA common register — confirming its name from the hardware side.

Two things fall out of the table that are worth more than the table:

**MIDI does not exist in this game, twice over.** The twelve `acMidi*` entry points send commands
`0xa0`–`0xab`, and **every one of those slots in the shipped `AUDIO64.DRV` is the do-nothing
default**. Independently, nothing in the game calls them: a full image scan (4-aligned `u32`
literals plus decoded `bsr` displacements) finds three references total, at `0x8c12fa80`,
`0x8c12fa88` and `0x8c12fae8` — all three inside the `am*` Audio Manager block, which is itself
entirely dead (see the Audio Manager section below). So the sequencer path is absent on both sides
of the link, which is the mechanical reason Headhunter's music is streamed ADPCM.

~~**The six low commands `0x30`–`0x3e` have no sender in `libaudio64`.** A scan of the whole SH-4
block for command constants below `0x80` finds none. Whatever drives them, it is not the host
audio API; not traced.~~

*(**Retracted 2026-08-10.** All six do have senders, and they are ordinary `libaudio64` functions —
the scan was blind, not the code. See the next section.)*

#### `.FPB` — command `0x9a` → `0x4264` → `FUN_000036b8`

The `0x9a` handler is the mirror of `0x9b`: take `(addr, size)` from the packet, substitute the
built-in bank at `0x237c` (size from `[0x2fdc]`) when `addr == 0`, stash the pair at `0xc200`, then

```
bl 0x47fc                 /* DSP off  */
bl 0x3894                 /* clear    */
bl 0x47c0                 /* DSP on   */
r0 = 0; bl 0x36b8         /* install  */
```

`FUN_00003894` is not a parser — it is the **pre-clear**, and its five loops name the AICA memory
map by themselves: one word per channel at `chan + 0x20` for all 64 channels (each channel's DSP
send), then `0x803400` × `0x200` words (MPRO, the 128-step microprogram), `0x803000` × `0x80`
(COEF), `0x803200` × `0x40` (MADRS), `0x804000` × `0x100` (TEMP).

`FUN_000036b8` is the installer. Header validation, with the error code it returns:

| check | on failure |
|-------|-----------|
| `magic == 'SFPB'` (constant at `0x37bc`) | `2` |
| `u8 version == 1` at `+0x04` | `8` |
| `u32 body_size` at `+0x08`; `[body_size - 4] == 'ENDB'` (constant at `0x37c0`) | `4` |
| `index < u8 count` at `+0x0c` | `0x10` |

So the header is not the flat five-`u32` shape the 2026-08-08 table guessed. `version` and `count`
are **bytes**, and what that table called `data_offset` is `offsets[0]` of a `count`-long `u32`
array at `+0x10`:

```
+0x00  char  magic[4]      'SFPB'
+0x04  u8    version       == 1
+0x08  u32   body_size     'ENDB' sits at body_size - 4
+0x0c  u8    count
+0x10  u32   offsets[count]   byte offsets from the start of the file
```

Each entry is a 0x40-byte descriptor followed by the payload:

```
+0x00  char  name[0x20]    source document, NUL-padded  ("newfx.FPD")
+0x20  u8    rbl           DSP delay ring-buffer size code
+0x22  u8    (unknown)     staged to ARM7 0xbf1c
+0x23  u8    flags         bits 4/5 set → skip the sound-RAM size check
+0x24  u8    coef_slot     staged to ARM7 0xbf1e
+0x40        payload
```

**The payload is a verbatim image of the AICA DSP register block.** The install copies
`min(body_size, 0xC00)` bytes from `entry + 0x40` straight to AICA `0x803000` — that is
`COEF` (`0x3000`, 0x200) + `MADRS` (`0x3200`, 0x100) + a 0x100 hole + `MPRO` (`0x3400`, 0x800),
0xC00 bytes end to end. No decoding of any kind; the file *is* the register contents.

`HHREV.FPB` confirms it byte for byte: `body_size = 0xC58`, entry at `0x14`, payload at `0x54`,
`ENDB` at `0xC54` — payload length exactly `0xC54 - 0x54 = 0xC00`. The clamp and the file agree to
the byte.

`rbl` at `+0x20` indexes a size table at `0x37c4` (`0x3fff`, `0x7fff`, `0xffff`, `0x1ffff`), which
is checked against the driver's free DSP RAM at `[0xc288]` unless `flags & 0x30`. It is then packed
as `(aica_addr >> 11) & 0xfff | (rbl & 3) << 13` and, at the next driver tick, written to
**`0x00802804`** — the AICA common register holding `RBP`/`RBL`, the DSP delay line's base and
length. `HHREV.FPB` uses `rbl = 2` (64 KB) with `flags = 0x20`, i.e. it deliberately skips the RAM
check; the vendor's `furutest2.FPD` bank uses `flags = 0` and does check.

Both banks are installed once at driver boot (`0x648`/`0x650`, both with `addr == 0` → the built-in
copies), then replaced by the game's pair during `FUN_8c02c3d0`. Implemented in todo (1990).

#### One more name correction

`0x8c1215c4` is **`acDspInstallProgram`**, not `acDspLoadPrograms`. Its body asserts say
`acDspLoadPrograms` and its cold tail says `acDspInstallProgram` — the same split as its neighbour
`0x8c121672`, where Ghidra's CRC matcher settles it byte-exactly in favour of the **tail**
(`acDspInstallOutputMixer` over the body's `acDspLoadOutputMixer`). Same wrapper shape, same
compiler, adjacent addresses: the tail wins here too. Sega evidently renamed this pair
`acDspLoad*` → `acDspInstall*` and updated only some of the assert strings.

### Every low command has a sender after all — and the driver's handlers name the AICA register map (2026-08-10)

The section above closed with "the six low commands `0x30`–`0x3e` have no sender in `libaudio64`".
That was wrong, and the reason it was wrong is worth more than the six names it cost.

#### Why the scan was blind

SH-4's `mov #imm,Rn` is an **8-bit sign-extended** immediate. A command byte below `0x80` fits in
it; a command byte of `0x80` or above does not, so those have to come out of the literal pool via
`mov.w @(disp,PC),Rn`. The previous scan looked only for the literal-pool form — so it found, by
construction, exactly the commands `≥ 0x80` and structurally could not see any command below it.
The gap in the table was an artefact of the instruction encoding, not of the code.

A second blind spot compounded it: the 16-byte packet is not always at `@r15`. Functions with a
frame pointer write the command word with `mov.w R0,@(disp,Rn)` (`0x81nd`), which the
`mov.w Rm,@Rn` (`0x2nm1`) pattern misses. `acDigiSetLoopPoints` uses exactly that form —
`mov #48,r0` … `mov.w r0,@(4,r15)`.

> **Rule of thumb**: when scanning SH-4 for a constant that reaches a fixed field, enumerate *both*
> immediate forms. A scan built around one of them silently partitions the answer by magnitude, and
> the resulting hole looks like a finding.

Rescanning with both forms and both store shapes fills the table above: **28 of the 36 handlers now
have a proven sender**, up from 22.

#### The handlers decode straight onto the AICA channel registers

Each handler indexes two parallel per-channel tables: a software shadow at `0x117c`, stride `0x48`
(64 entries — the shadow ends at `0x237c`, exactly where the built-in `.FPB` bank begins, which is
its own confirmation of the count), and the hardware registers via the base pointer at `[0x0aa8]`,
stride `0x80`. Most handlers write the identical word to both. What they write matches the
published AICA channel-register layout field for field:

| cmd | sender | channel offset | fields written |
|-----|--------|----------------|----------------|
| `0x30` | `acDigiSetLoopPoints` | `+0x08`, `+0x0c` | `LSA`, `LEA` — loop start / end address |
| `0x31` | `acDigiSetAmplitudeEnvelope` | `+0x10`, `+0x14` | `AR \| D1R<<6 \| D2R<<11`; `RR \| DL<<5 \| KRS<<10 \| LPSLNK<<14` |
| `0x32` | `acDigiSetLfoRegisters` | `+0x1c` | `ALFOS \| ALFOWS<<3 \| PLFOS<<5 \| PLFOWS<<8 \| LFOF<<10 \| LFORE<<15` |
| `0x95` | `acDspSetMixerChannel` | `+0x20`, `+0x24` | `ISEL \| IMXL<<4`; `DISDL` (bits 8–11) |
| `0x96` | `acDigiSetVolume` | `+0x28` | `TL` (bits 8–15) |
| `0x97` | `acDigiSetPan` | `+0x24` | `DIPAN` (bits 0–4), with the sign-fold at 0x10 |

Every shift and mask lines up with the hardware documentation, which makes the mapping
self-verifying: three independently-written handlers, three exact matches.

> **Correction to the 2026-07-23 driver survey.** It recorded `FUN_00003e88`/`FUN_00003ee8` as
> writing "packed ADSR-envelope fields into channel offsets `+0x20`/`+0x24`/`+0x28`". The offsets
> were right and the reading was wrong: `+0x20`/`+0x24`/`+0x28` are the DSP send, the direct output
> level/pan and the total level. The real ADSR envelope is `+0x10`/`+0x14`, written by command
> `0x31` at `0x3400` — a handler that survey never reached, because the low half of the jump field
> was the half a decompiler recovers as unreachable padding (see `0x30f4`/`0x31f4` above).

#### CD audio rides in on DSP output slots 16 and 17

`acCdSetVolume` (`0x35`) and `acCdSetPan` (`0x36`) do not touch a channel at all. They write
`0x802040`/`0x802044` and `0x802041`/`0x802045` — that is `EFSDL`/`EFPAN` for DSP output slots 16
and 17, i.e. the two AICA inputs the GD-ROM drive's CDDA stream is wired into. `acCdInit` (`0x3e`)
zeroes the `EFSDL` nibble in both, muting them. So CD audio is mixed by the same 18-slot output
mixer the `.FOB` file configures for slots 0–15; the `.FOB` simply never covers the last two,
because the host API owns them.

`acSystemSetMasterVolume` (`0x81`) is the third non-channel handler: `byte2 & 0xf` stored to
`0x00802800`, the `MVOL` nibble of the AICA common register.

#### The `.FOB` trim table: writer found, and it is unreachable

The signed trim table at `0xb450` — the one that offsets every `.FOB` value before the clamp — has
exactly two users in the whole driver. `0x3580` reads it, inside the `.FOB` parser. `0x3630` writes
it, and that write site is the handler for **command `0x83`**: `slot = byte2`,
`trim.a = byte3 - 0x80`, `trim.b = byte4 - 0x80`, followed by an immediate recombination of that
one slot with the cached `.FOB` body (the parser stashes the body pointer at `0xb008`) and a single
register write.

Command `0x83` has no sender. So on this game the trim table is never written and every `.FOB`
value passes through with a zero offset — the runtime-tweak mechanism exists and is dormant, the
same shape as the `.FOB` bank index.

*Hedge, and it is a real one*: the `0x83` handler addresses the output mixer as
`0x802000 + slot * 0x20`, while the `.FOB` parser's own 16-iteration loop walks it as
`0x802000 + slot * 4`. The loop is certainly right (16 consecutive `EFSDL`/`EFPAN` registers,
`0x2000`–`0x203f`), which makes the `0x20` stride look like a driver bug. Since nothing sends
`0x83`, nothing would ever have caught it — but "unreachable code contains a bug" is a weaker claim
than a reachable one, and it is recorded here as an observation, not a proof.

#### Two precisions on the 2026-08-09 section

**They are jump fields, not pointer tables.** `0x30f4` and `0x31f4` hold ARM `b` instructions, not
addresses: the handler is `entry_addr + 8 + (disp24 << 2)`. The command map above is unchanged (the
targets were resolved correctly), but anyone re-deriving it from the bytes needs the decode.

**"The host packet has no index field" was true of the path in use, not of the protocol.** Command
`0x9b` (`acDspInstallOutputMixer`) indeed carries only `(addr, size)` and calls the parser with
index 0. But command `0x82` is the same parser entered directly, and it *does* take the entry index
from `byte2`. The multi-entry `.FOB` is reachable in principle — just not by anything that sends
commands in this game.

### Audio init in SDK terms — 23 more `libaudio64` functions named (2026-08-08)

The reverb load above sits inside `FUN_8c02c3d0`, the audio-system init. Most of what it calls
was anonymous `FUN_8c12xxxx`, because Ghidra's SDK matcher identifies library functions by CRC32
over their bytes and this game was linked against a build that does not match. **The functions
name themselves anyway**: Sega's `libaudio64` builds its error paths around literals that begin
with the function's own name (`"acDigiOpen - port is out of range"`). Scanning for those and
asking Ghidra's decompiled output which function references each one names 23 of them —
`tools/find_sdk_names.py`.

**All 23 are functions the CRC matcher had not named**; it had named 22 others, and the two sets
are **disjoint**. Run both. Named this way: `acDigiOpen`, `acDigiPlay`, `acDigiPlayWithParameters`,
`acDigiMultiPlay`/`MultiStop`, `acDigiGetCurrentReadPosition`, `acDigiSetSampleRate`/`SetVolume`/
`Stop`, `acDspSetMixerChannel`, `acG2Fill`/`Read`/`Write`, `acCdInit`, `acIntInit`, `acMidiClose`/
`Pause`/`Reset`, `acSystemInit`/`InstallDriver`/`CheckDriverRevision`/`GetIntArrayStartOffset`,
`acTransfer`.

With those names, the init reads directly:

```c
acSetTransferMode(0);
acSystemGetIntArrayStartOffset(&scratch);  /* WRONG, see the 2026-08-09 section below:
                                              this is a sound-memory-base getter */
base = align32(acSystemGetFirstFreeSoundMemory());
for (i = 0; i < 16; i++) {                 /* slot table at 0x8c2046d8, stride 0x14 */
    slot[i].buffer = base;  slot[i].rate = 0x5622;   /* 22050 Hz */
    acG2Fill(base, 0x80, 0x1000);          /* prefill 4 KB with 0x80 */
    acDigiOpen(i + 0x10, base, 0x2000, 3, 0x5622);
    base += 0x2000;
}
load "Reverb\HHrev" .fpb + .fob          /* the DSP banks above */
```

So the engine reserves **16 streaming voices on AICA channels `0x10`–`0x1f`**, each with an 8 KB
buffer carved out of the free sound RAM, opened at 22050 Hz with format code `3`. The `0x80` fill
is the mid-point of unsigned 8-bit PCM, i.e. silence — an inference from the constant, not traced.
This is the sink the loose `data/STREAMS/*.ADP` files (95 on cd1, 61 on cd2) play through.

**A caveat the method carries**: a function can hold a *callee's* message as well as its own —
`acDspLoadPrograms` also carries `"acDspInstallProgram - can't send ..."`. The rule that separates
them: an **argument-validation** message ("is NULL", "out of range") names the function you are
looking at; a "can't send" message names the operation it delegates to. Three functions here have
two names each and are reported separately rather than guessed at.

### The whole `libaudio64` block mapped — and two names from the section above corrected (2026-08-09)

> **Two claims above are wrong.** `acSystemGetIntArrayStartOffset` in the pseudo-code is the wrong
> function, corrected below. And "**all 23 are functions the CRC matcher had not named**; the two
> sets are **disjoint**" was an artifact of how the tool read Ghidra's output, not a finding — see
> the glob note immediately below. The `.fob` loader named `acDspInstallOutputMixer` in the reverb
> section is **right** and stays.

**First, a self-inflicted blind spot.** The previous tool globbed `FUN_*.c`. Ghidra writes the
functions its CRC matcher *did* name under a completely different pattern —
`r10.libaudio64.a._acDigiClose.c` and so on. So the tool was structurally incapable of seeing any
CRC-named function, which is precisely why the two sets came out disjoint: it had been handed only
the complement. The "35 unattributed" figure was inflated the same way; roughly 20 of those 35 were
sitting in the same directory under the other filename shape, already named.

*A glob pattern silently defines the corpus.* `FUN_*.c` does not mean "Ghidra's functions", it
means "the ones Ghidra could not name" — and here that was exactly the set the conclusion was about.

The real limit reported above — "35 names stay unattributed because Ghidra never discovered their
function" — was still a limit of the *implementation*, not of the technique. Attribution does not
need Ghidra at all. `tools/find_sdk_names.py` was rewritten to work straight off the ROM image:

```
message VA -> the 4-aligned literal-pool word holding it
           -> the mov.l @(disp,PC) within 1020 bytes that loads it
           -> the enclosing function
```

and the function boundaries come from the ROM too. Every `rts` (`0x000b`) ends a function; what
follows is the delay slot, then a `mov.w` pool of error codes, then a `mov.l` pool of message
pointers, and then the next function's prologue — `sts.l pr,@-r15` (`0x4f22`) or `mov.l rN,@-r15`
(`0x2fN6`). Scanning forward from each `rts` to the first prologue opcode partitions the block.

Ghidra's function starts, addresses taken as literals, and `bsr` targets are now used only to
**cross-check** that partition; the tool prints them as `G`/`P`/`B` flags per row. Every one of them
lands on a partition boundary (or within 4 bytes of one — 13 leaf getters open with a PC-relative
load *before* the prologue, which the scan steps past; the tool lists those explicitly).

Result: **76 functions in `0x8c1204e0`–`0x8c123420`, 62 of them named**, up from 23. The whole
`libaudio64` link block is now a readable map — `acDigi*` play/open/close/pan/pitch/volume/envelope,
`acMidi*`, `acCd*`, `acG2*`, `acInt*`, `acSystem*`, `acDsp*`, `acTransfer`.

**Scored against Ghidra's CRC matcher**, which is now visible as an independent source: it names 23
functions in this block, the message method names 62. Where both fire — 19 addresses — **17 agree
exactly**. The message method adds **43 names CRC does not have**; CRC adds 4 the message method
cannot see, because those functions carry no assert at all (`acErrorSet` `0x8c1222bc`,
`acG2ClearDspRegisters` `0x8c12234c`, `_acG2SetHostCommand` `0x8c122440`, `acG2FifoCheck`
`0x8c1224ec`). The remaining 2 are genuine name conflicts, both discussed below. So the two
techniques really are worth running together — but as *complements with an overlap that checks
each other*, which is a stronger statement than the retracted "disjoint".

**Correction 1 — a self-naming assert can be a stale copy.** Five *different* functions at
`0x8c122bd0`, `0x8c122c08`, `0x8c122c46`, `0x8c122cb6` and `0x8c122cf2` all print
`"acSystemGetIntArrayStartOffset - ..."`. They are byte-for-byte the same accessor shape (NULL
check → driver-installed check → `*out = <global>`), and only the *parameter* named in the message
differs, because Sega copy-pasted the assert and updated the parameter but not the function name:

| entry | parameter in the message | returns | real name | from |
|---|---|---|---|---|
| `0x8c122bd0` | `interruptArrayStartOffset` | `_DAT_8c30f884` | `acSystemGetIntArrayStartOffset` | parameter matches |
| `0x8c122c08` | `intArrayStartPointer` | `_DAT_8c30f880` | `acSystemGetIntArrayStartPtr` | **Ghidra CRC** |
| `0x8c122c46` | `baseOfSoundMemory` | `_DAT_8c30f864` | **not `…StartOffset`** — a sound-memory-base getter | by elimination |
| `0x8c122cb6` | `interruptArray` | `_DAT_8c30f888` | `acSystemGetIntArray` | **Ghidra CRC** |
| `0x8c122cf2` | `interruptArrayLength` | (u16 immediate) | `acSystemGetIntArrayLength` | **Ghidra CRC** |

So **the parameter name is the reliable discriminator and the function name is not** — the
opposite of what the technique assumes. Ghidra's CRC matcher settles it independently: it gives
three of these five rows three *different* real names, while all five print the same one.

`FUN_8c122c46`, the one Ghidra had discovered as a `FUN_` and the one the section above named, is
therefore **not** `acSystemGetIntArrayStartOffset` — the other four rows already account for the
`IntArray*` family. Its own parameter says `baseOfSoundMemory`; CRC does not name it, so the exact
spelling stays an inference, but the negative is solid.

That is confirmed independently by arithmetic rather than by another string. The init does:

```c
acSetTransferMode(0);
acSystemGetBaseOfSoundMemory(&sndmem);           /* not GetIntArrayStartOffset */
g_alloc = (acSystemGetFirstFreeSoundMemory() + 31) & ~31;   /* 0x8c204bdc */
g_free  = (sndmem - g_alloc) + 0x1eff00;                    /* 0x8c204be0 */
```

`0x1eff00` is the AICA's 2 MB of sound RAM less `0x100`, so `g_free` is *end-of-RAM minus
allocation pointer* — free bytes. That subtraction is only meaningful if `sndmem` is a **memory
base address**; it is meaningless for an "interrupt array start offset". Each of the 16 voices then
takes `0x2000` from `g_alloc` and returns it from `g_free`, which is a bump allocator over sound
RAM, exactly as the base-address reading predicts.

**Why "two names" happens at all** is now mechanical rather than a heuristic: each function is
compiled as a hot body plus an **out-of-line cold tail placed after its own `rts`**. The `rts`
partition therefore splits one function in two, and the tail is merged back by name.

**Correction 2 — the rule "the body's argument check names the function" does not hold either,
and the tail is not always a delegate.** Three envelope setters — `0x8c120884`, `0x8c1209de`,
`0x8c120a58` — all print `"acDigiSetFilterEnvelope - port is out of range"` in their bodies (the
same copy-paste as the `acSystemGet*` family), but their tails say `acDigiSetFilterEnvelope`,
`acDigiSetAmplitudeEnvelope` and `acDigiSetLfoRegisters`. Here the *tail* carries the true name and
the body's is the stale copy — and Ghidra's CRC matcher confirms it independently, naming
`0x8c1209de` `acDigiSetAmplitudeEnvelope`, which is the tail's name and not the body's.

*A correction of my own that CRC caught before it shipped:* applying that same logic to
`0x8c121672` gives `acDspLoadOutputMixer` (body) over `acDspInstallOutputMixer` (tail), and I had
written it up that way. CRC names that address `acDspInstallOutputMixer` — a byte-exact match
against a known SDK object — so **the reverb section above is right and the "correction" is
withdrawn**. The same conflict appears once more, at `0x8c121108`: the assert says
`acSetMultiPlayMask`, CRC says `acDigiMultiSetMask`.

So the honest statement is the weaker one: in this library **either half of a self-naming pair can
be a stale copy**, and the message alone cannot always say which. Where CRC also fires, CRC wins;
where it does not, a name with a matching parameter or a name unique to its entry is the better
bet, and it is a bet. That is why the tool flags every name it sees at more than one entry instead
of picking.

The `.fpb`/`.fob` and QSound pairs are the same wrapper shape: `acDspLoadPrograms` body at
`0x8c1215c4` with an `acDspInstallProgram` tail, and `acDigiSetQSoundAngle` /
`acDspSetQSoundAngle` at `0x8c12155a`.

Two pairs stay genuinely unresolved and are reported as pairs, not guessed: `acDigiSetPitch` /
`acDigiSetCurrentPitch` at `0x8c1217d4` and `acSystemGetCommandFlag` / `acSystemResetArmInterrupt`
at `0x8c12304a`, each of which has no `rts` between the two names' messages.

A by-product worth keeping: `acErrorSet` is `0x8c1222bc` — every assert in the block loads it from
its own literal pool, which is why it shows up in all five accessors above.

### Sega's Audio Manager middleware is linked and completely unused (2026-08-09)

The same ROM-side technique on the second self-naming prefix. The image has exactly three:
`ac` (63 names), `am` (60) and a single `bp`.

`tools/find_sdk_names.py --prefix am --range 0x8c128000-0x8c132000` names **64 functions between
`0x8c128880` and `0x8c1310e0`** — Sega's **Audio Manager**, the layer above `libaudio64`:
`amInit`, `amHeap*` (Init/Alloc/Free/Purge/Check/GetInfo/GetFree/GetMaxPurgable), `amSound*`
(Play/PlayRaw/Stop/IsPlaying/IsLooping/SetVolume/SetPan/SetCallback/Allocate+ReleaseVoiceChannel/
FetchSample/SetEffectsBuss/SetQChannels), `amVoice*` (Allocate/Free/SetStreamIsr/
InstallUserCallback), `amBank*` (Load/Transfer/GetSize/GetHeaderSize/GetNumberOfAssets/
GetAssetSize/FetchAsset/AssetTypeIs/FetchWave{SampleRate,BitDepth,LoopFlag,RandomPitch}/
FetchMidi{Ppqn,Volume,GmModeFlag}), `amUtil*` (unit conversion).

**None of them is called.** Reference scan over the whole image, two ways — 4-aligned `u32` literals
equal to the address (the `jsr @rN` case) and decoded `bsr` displacements (the PC-relative case):

* **0 of 64** are referenced from anywhere *outside* `0x8c128880`–`0x8c132000`
* **46 of 64** have no reference anywhere in the image at all
* 0 references from game code

*The call graph that holds over*: literal references plus `bsr` targets across the whole
`1ST_READ.BIN`. Addresses computed at runtime would escape it, but on SH-4 a function address comes
from a literal pool or a `bsr` displacement in practice. One nuance belongs with it: `amErrorSet`
(`0x8c1255b0`, below the mapped range) **is** live, 40 references including from `a64File*` — the
middleware's error sink is shared, its functional core is not.

This explains the shape of the audio code already documented elsewhere: the game links the
middleware and drives the AICA through `libaudio64` directly anyway. The 16-voice slot table at
`0x8c2046d8`, the `.SEQ` sequencer, the music-track table, the positional-audio layer — `amSound` /
`amVoice` / `amBank` would have done all of it. And it **closes a format question negatively**: the
`amBank*` API describes a complete bank-asset container (header size, asset count, asset type, wave
sample rate / bit depth / loop flag / random pitch, MIDI PPQN / volume / GM mode), and there is no
reader for it in this game. Nothing in the corpus to look for.

**`bpAcSetup` = `FUN_8c0320dc`** — the single `bp` message (`"bpAcSetup - driverType is invalid"`)
names Sega's textbook driver bootstrap: `a64FileInit` → `acIntInstallCallbackHandler` → `acIntInit`
→ pick `"audio64.drv"` (type 1) or `"midida.drv"` (type 2) → size, round up to 2 KB, malloc, read →
`acSystemInit(type, buf, size, cb)` → free. It has **no caller**, and `a64FileInit` is referenced
only from it, so the whole `a64File` layer hangs off one dead function. `midida.drv` appears twice
in the image but **is not on the disc** — only `AUDIO64.DRV` ships, so `driverType 2` is
unreachable in the shipped game.

**The real bootstrap is `FUN_8c02c20a`** (called from `FUN_8c04e7de`), which does the same job
through the game's *own* file I/O instead of `a64File*`:

```c
acIntInstallCallbackHandler(&LAB_8c02badc);
acIntInit();
h    = FUN_8c0a1ff8("audio64.drv", &len);   /* else "Driver file missing 'Audio64.drv" */
size = FUN_8c0a27e4(h);  buf = FUN_8c0a1ec0(size);
FUN_8c0a2388(buf, size, 1, h);  FUN_8c0a22ec(h);
acSystemInit(1, buf, size, 0);
FUN_8c0a1ef4(buf);                          /* driver now lives in AICA RAM only */
```

That closes **how `AUDIO64.DRV` gets into the AICA** — the driver itself was decompiled long ago,
its load path was not.

**A 256-entry volume table at `0x8c204be4`** is built by the same function. ROM constants:
`255.0` (`0x8c02c3b8`), `1e-05` (`0x8c02c3bc`), `53.3333` (`0x8c02c3c8`), and the table address
itself at `0x8c02c3c0`. Reconstructed:

```c
table[i] = max(0, (int)(53.3333f * log10f(max(i / 255.0f, 1e-5f)) + 255.0f));
```

`53.3333 = 20 / 0.375`, i.e. **decibels expressed in the AICA attenuation register's 0.375 dB
steps**, offset by 255 because that attenuation is inverted (255 = full volume). So it maps a
linear 0…255 volume onto the hardware's logarithmic scale. `FUN_8c02ccbc` and `FUN_8c02d0ce` read
it and then write into the *same* 16-slot voice table at `0x8c2046d8` and call
`acDigiStop(slot + 0x10)` — the very voices the audio init opens.

*Hedge*: Ghidra renders SH-4 float arguments as `CONCAT44` pairs, so the expression is
**reconstructed** from the ROM constants and the table's use, not read off the decompile. The
constants are byte-exact; the formula is the only one consistent with all three and with the AICA
register scale.

## ATB / AVQ — 2 more texture formats sitting alongside PVR (newly discovered 2026-07-22)

The real texture loader, `FUN_8c091ff6` (`Texture\<name>.???`), turns out to try **3 different extensions/magics** in sequence, not just `.PVR`: `.AVQ` (magic `AVQB`) first, then `.PVR` (magic `PVRT`, this port's already-fully-implemented format), then `.ATB` (magic `ATBF`) — "Texture not found" only if all 3 fail. A separate flag (`_DAT_8c23ff38`) can force an **`.AVQ`-only** load with no fallback chain at all (no real trigger for this flag traced this pass).

**`.ATB`**: decoded by `FUN_8c0eafa2` (68 lines) — reads `width(u16)`/`height(u16)`/`flags(u16)`/`mip_levels(s8)`, computes total texel count including the full mipmap pyramid (`w·h + (w/2)(h/2) + ...`), and picks a pixel-format mode from 2 flag bits: `flags & 0xf000 == 0x8000` → 4bpp-palette-shaped mode (mode `4` with mips / `0` without), `flags & 0xf000 == 0` → 8bpp-palette-shaped mode (mode `5` with mips / `1` without) — structurally the same palette-indexed shape as standard PVR twiddled/palette formats, just under a different container extension. **Zero real `.ATB` files exist anywhere in the extracted asset corpus** — real, working, non-dead loader code (unlike the earlier Palette-format investigation, this one has a live 3-way fallback chain genuinely reachable from real texture loads, it's just that no real file in this dump happens to need the 3rd fallback), but with nothing this dump exercises to test it.

**`.AVQ`**: decoded by `FUN_8c0eb174` (151 lines) — reads only a single `size(u16)` field and treats the texture as **always square** (`width = height = size`, no separate height field at all, unlike `.ATB`/`.PVR`), same 2 flag-bit branch shape but picks different mode constants (`8`/`0xc` vs `9`/`0xd`) than `.ATB`'s (`0`/`4` vs `1`/`5`) — a genuinely different pixel-format family, consistent with "AVQ" meaning **A**lternate/**A**rcade **V**ector-**Q**uantized (the Dreamcast PVR hardware's real native VQ-compressed texture mode, distinct from plain palette-indexed formats). **CORRECTED 2026-08-08 — there are three, not one.** The "exactly 1" below counted only files packed into AHF archives. Two more sit **loose on the GD-ROM** at `data/ICONS/` on both discs: `ICONJACK.AVQ` (3081 bytes) and `ICONAMUZE.AVQ` (18441 bytes), both magic `AVQB` verified. Given the directory and the names (the player character and the publisher, Amuze), these are the game's icon art — a far less marginal use than the arcade-cabinet prop, and they were invisible to every corpus count this project has run, all of which walk AHF archives only. Original text, otherwise unchanged: **1 real file in the archives**: `assets/S22_GS/TEXTURE/GASSTATION/FROGGERGAME.AVQ` (6153 bytes, magic `AVQB` confirmed byte-exact) — the texture for an in-level arcade-cabinet "Frogger" minigame screen prop at the gas station, a fittingly minor, decorative use for a format this rare in the shipped data.

**Not implemented on this port** (`sdk/impl/pvr_texture.c` only handles `.PVR`); given the real-file count (0 and 1 respectively), low priority — flagged for completeness of the texture-loading picture, not as a next-step recommendation.

## Scene subtitle track — plain-text cutscene subtitles (`.TXT`, newly discovered 2026-07-22)

Found via the corpus-usage ranking sweep (`API[597]`, 44 real corpus call sites across 20 scripts) while tracing an unlabeled ASB stub. A genuinely new, previously-undocumented file format, distinct from both the 3 global CSVs and the 71 per-level key→text hash-map CSVs already ground-truthed for the localization system.

**Location**: `assets/<scene>/LOCALE/<LANG>/SUBTITLE/<name>.TXT` (real, extant directories confirmed across dozens of scenes, e.g. `LEILA_OFFICE`, `ANGELA_F1`, `MAINMENU`, `S22_GS`, all 4 languages). Loader (`FUN_8c0e38a4`, reached via `FUN_8c0e3d6c`/`API[597]`) builds the path from a real recovered `sprintf`-shaped format string (`"...SubTitle\...txt"`-suffixed) combining the generic asset root, the confirmed language-name table (`&PTR_s_Locale_English`, indexed by `DAT_8c152470` — the same BIOS `syCfgGetLanguage`-derived index used everywhere else in this project's localization work), and the popped scene/cutscene name.

**Real sample** (`assets/S22_GS/LOCALE/ENGLISH/SUBTITLE/SCENEGAS_CUT03.TXT`, 337 bytes) — the filename's `GAS_CUT03` matches this project's already-confirmed `.ACM` cutscene of the same name exactly, i.e. this is that cutscene's real, timed subtitle track:

```
;00:01;Don't ya love the smell of roast informer?
;00:06;Yeah.That'll teach people
to go squealing on the Wolfpack.
;00:10;What you do with the other one?
;00:12;He's takin' a lie down in the corridor
outside the John.
;00:15;How about we do some target practise -
starting with those cans, then move onto the squealer.
;00:21;
```

**Format, read directly off the real parser** (`FUN_8c0e38a4`):
- Each entry starts with `;MM:SS;` — a timestamp, parsed digit-by-digit via the confirmed integer-parse helper (`FUN_8c12435c`), computed as `minutes*60 + seconds`. **RETRACTED 2026-08-19** — this used to read "then scaled `*0x3c` (60) — plausibly converting seconds into a frame count at 60fps". That was a misreading of the two stores: `*(node+0x10) = parse(MM) * 0x3c;` followed by `*(node+0x10) += parse(SS);`. The `* 0x3c` **is** the minutes-to-seconds conversion — there is no second scaling and no frame rate anywhere in the module. `FUN_8c0e4006` confirms it from the other end: it compares the field against a value derived from `syTmrCountToMicro()`, i.e. against wall-clock time. **The unit is plain seconds.**
- The text following the 2nd `;` runs until the next `;`, `{`, or literal newline. A literal `\n` in the file **appends to the same timed entry** rather than starting a new one — closing the current output node and opening a fresh linked-list node (`FUN_8c0e3808`/`FUN_8c0e37bc`) with a continuation flag (`node+0x14 = 1`) — i.e. multi-physical-line subtitles for one timestamp are real and supported, matching the sample's 2nd/4th/6th entries above.
- A `{a,b,...}` bracket syntax (comma-separated integers, parsed the same way as the timestamp) also exists in the parser. **Decoded 2026-08-07: it is an inline RGB text colour** — see the "`.TXT` is five formats" subsection below. It genuinely never appears in a subtitle file (0 occurrences across all 335), which is why the original pass, looking only at subtitles, could not see it.
- Building block: a singly-linked list of parsed entries, head node returned as an opaque handle (`API[597]`'s return value) from a `0x18`-byte allocation (`FUN_8c0e3d6c`).

**ASB API**: `API[597]`/`load_scene_subtitle_track(name) -> handle` and `API[598]`. **CORRECTED 2026-08-19** — `API[598]` was named `free_scene_subtitle_track`, with this line itself admitting its target was "not read in full — inferred ... from address adjacency and naming symmetry". Reading `FUN_8c0e3dc8` settles it the other way: it is two instructions, `DAT_8c151e10 = param_1; return;`. It frees nothing — it **stores the handle into the module's active-track global**, the one `FUN_8c0e4006` reads every frame to decide what to draw. So `API[598]` is `set_active_subtitle_track`. Nothing in the module ever frees a node; they come from the arena allocator at `DAT_8c24a50c` and go away with it. Actual playback start is a third function, `FUN_8c0e3dd8` (samples the timer into `_DAT_8c2d345c`, raises `DAT_8c151e14`, resets the sticky font/colour to `Font_Big`/white), reached only from the radio-link conversation setup (`FUN_8c0b38a4`/`FUN_8c0b3a68`).

~~**Not implemented on this port**~~ **STALE, superseded 2026-08-19** — `src/txt_loader.c` now parses this family (and the other two, see below), `api_597`/`api_598` resolve and activate real tracks, and `src/ui_text.c` draws them. There is no "frame-rate-scaling constant" to find: see the timestamp retraction above.

### `.TXT` is five formats, not one — and the subtitle track is the smallest of them (2026-08-07)

Everything above describes `assets/<scene>/LOCALE/<LANG>/SUBTITLE/<name>.TXT`. Counting the corpus shows that is **335 of 802** `.TXT` files. The remaining 467 sit one directory up, in `LOCALE/<LANG>/`, and belong to four further families — each with its own ROM name table, and none previously documented:

| Family | Count | ROM name table | Loader |
|---|---|---|---|
| `SubTitle\<name>.txt` | 335 | (built from the popped script argument) | `FUN_8c0e38a4`, `API[597]` |
| `File_*.txt` + `DBF_*.txt` | 60 names | one 60-record table at `0x8c154720` | see below |
| `Objective_*.txt` | **31** names | `0x8c14d7bc` | `FUN_8c08608c`, already documented — see below |
| `LicenceCaptions.txt` / `LicenceBriefings.txt` | 2 | `0x8c142574` / `0x8c14258c` | `FUN_8c1194a8` |
| `Credits.txt` | 1 | `0x8c1386d8`, with its own lowercase `locale\` prefix | `FUN_8c071fd4` |

**The `{...}` syntax is a colour directive.** Across the 467 non-subtitle files there are 1109 well-formed three-number brackets taking **exactly two distinct values**: `{255,255,255}` (627×) and `{160,200,240}` (482×) — white body text and a pale-blue heading/label colour. Every value is in 0..255. Two non-numeric single-token forms also occur: `{P}` (26×) and `{R}` (22×). **Decoded from the real renderer the following day** — the consumer is not the subtitle parser at all but `FUN_8c0e8854`, the engine's rich-text/word-wrap renderer:

```c
if (*p == '{') {
    if (!isdigit(p[1])) {
        if (p[1] == 'P') {                       /* page break */
            resume = i + (p[3] == '\r' ? 5 : 4); /* also swallows the newline after it */
            return resume;                       /* renderer stops here */
        }
        if (p[1] == 'R') { force_break = 1; p += 3; }   /* hard line break */
    } else {
        colour = 0xff;                           /* alpha forced opaque */
        for (k = 0; k < 3; k++) {                /* EXACTLY 3 groups of EXACTLY 3 digits */
            colour = colour * 0x100 + (p[0]-'0')*100 + (p[1]-'0')*10 + (p[2]-'0');
            p += 4;                              /* 3 digits + 1 separator */
        }
    }
}
```

**Measured against the corpus (2026-09-09, `./txt_walk`).** The counts above had never been re-run;
they hold, with one addition. Over the 437 family-2 files: 1109 well-formed colour brackets, `{P}` 26×,
`{R}` 22×, zero files above the 8 KB scratch cap, exactly the two colours `0xffffffff` (5452 segments)
and `0xffa0c8f0` (496 segments), and `bad_colour_tags == 0`.

But a raw scan for `{` followed by a digit finds **1110**, not 1109. The extra one is a **typo in the
shipped Spanish data**: `HIGHPOLY\LOCALE\SPANISH\DBF_ENPTAGGING.TXT` opens with `{255,255,255)` --
a closing parenthesis where the brace belongs.

It is invisible in play, and *why* it is invisible is the point. The reader sets its pointer to the
first digit and advances a hardcoded `+4` three times: 13 bytes from the `{`, which is exactly one past
where a `}` would sit. **The closing character is never examined.** A reader that searched for `}`
would have swallowed the whole heading up to the next bracket. So this one malformed file is a live
proof of the fixed-width rule, not merely an illustration of it -- and any reimplementation that
"helpfully" validates the terminator diverges from the DC on real shipped data.

Three things this settles that the corpus alone could not:

- **The colour parse is fixed-width.** Each component must be exactly three digits, so `{255,255,255}` parses and `{0,0,0}` would not — the loop advances by a hardcoded 4 bytes per component regardless of content. Every one of the 1109 real brackets is zero-padded to three digits, which is consistent, but it is the code that makes this a requirement rather than a habit.
- **Alpha is hardcoded.** The accumulator starts at `0xff` and is shifted left three times, so the result is always `0xFFRRGGBB` — a document cannot request transparent text.
- **`{R}` is a hard line break, not a paragraph or reset marker.** It sets the same `force_break` flag that a literal `\n` sets a few lines further down (`if (*p == '\n') force_break = 1;`), and the flag is consumed by the identical "start a new line" branch. So `{R}{R}` before a document title is simply two blank lines. **`{P}` is a page break**: the renderer returns the offset just past it, and the caller (`FUN_8c11c090`) resumes from there on the next page via `DAT_8c151e74`.

**The database screen itself** (`FUN_8c11c090`) reads three fields out of each 20-byte record, relative to the record's filename pointer:

| Offset | Field | Meaning |
|---|---|---|
| `+8` | `s16` | associated-asset index, `-1` = none. Only `DBF_Greywolf` (7) and `DBF_Ramirez` (8) set it |
| `+10` | `u16` flags | bit 0 = section separator, bit 3 = the selection cursor (moved within the current group, bounded by the bit-0 records) |
| `+12` | `u32` | the record's own index, `-1` on the last record |

When the asset index is set, the engine both fetches that asset (`FUN_8c0c3c04`) **and shifts the body text's X origin from 250 to 340** — i.e. the two boss dossiers are the only ones that display a picture, and their text indents to make room for it. Body text is drawn with `Font_menu` into a 0x23a×0x160 box; the two column headings use `Font_EstileSmall`.

**Font runtime record, corrected**: the renderer takes each word's width from a **stored 256-byte table at font+`0x202a`** and the line height from font+`0x212a`. That does not contradict this project's earlier finding that the *asset* carries no width metadata — the widths are pixel-sampled at load time by `FUN_8c0e79ba` and cached here — but the record is **`0x2130` bytes** (`FUN_8c0e79ba`'s own `memset`/`malloc`/`memcpy` all use that constant), not the "~0x2010" previously recorded, which was too small to contain either table.

**The database-document table** at `0x8c154720` is 60 records of **stride 20**: `{const char *filename, u32 0, u16 0xffff, u16 group, u32 index, u32 0}`. The `index` field counts 0…59 and the last record carries `-1` as its terminator. Six records have a NULL filename and `group == 1` — they are **section separators**, and they fall exactly where the content groups do (indices 1, 24, 32, 37, 44, 57: the case files, Leila's help topics, the character dossiers, the faction dossiers, the weapon/equipment entries). The `0xffff` field is a not-yet-loaded handle sentinel in every record **except two**: `DBF_Greywolf.txt` carries `7` and `DBF_Ramirez.txt` carries `8` — the game's two named bosses, and the only two dossiers tied to something else by id. There is **no 4-aligned literal anywhere in the image pointing at `0x8c154720`**, so the consumer reaches it by offset from a neighbouring base — the same access pattern that hid the `.SEQ` ticker (see the SEQ section).

#### The offset base is `+0x1e`, and the scripts that unlock documents were mislabelled as waypoints (2026-08-10)

The "consumer reaches it by offset from a neighbouring base" note above is now concrete. Scanning for 4-aligned literals equal to **`0x8c15473e`** — that is `0x8c154720 + 0x1e`, which is **record 1's `group`/flags word** — finds **9 literals in 5 functions**, all inside `0x8c1199xx`–`0x8c11c4xx`: `FUN_8c11b972`, `FUN_8c11b9d6`, `FUN_8c11bba8`, `FUN_8c11c090` (the database screen already documented above), `FUN_8c11c4e8`. The two companion globals resolve the same way: `DAT_8c152634` (7 literals, 5 functions) and `DAT_8c152658` (6 literals, 5 functions), overlapping the same cluster plus `FUN_8c11a6f2` — the Main Menu entry point. **Nothing outside that window touches the table.**

Because the base is record 1's flags word rather than record 0's, every function reached through it is **off by one against the `index` field**: an argument `n` addresses **record `n+1`**. The bound in the code (`< 0x3b`) therefore covers records 1…59, leaving record 0 — whose sentinel is `0xffff` and whose filename is NULL — outside the addressable range.

**This retires the `activate_waypoint_node` label.** `API[301]` (`FUN_8c0265dc`) and `API[595]` (`FUN_8c02a944`) both forward to **`FUN_8c11b82c`**, which writes exactly this table. They are the **document-unlock calls**: "the player has found document *n*". The earlier label came from the API name space, not from the function, and `todo.md`'s own entry noted the mismatch it could not place — *"the node cap (59) doesn't exactly match that system's per-race limit (16), so flagged tentative"*. 59 was not a near-miss against the race system; it was this table.

Three independent checks, each decisive on its own:

- **`API[595]` has 58 call sites, every one of them in `LEILA_OFFICE.ASB`, with arguments 1, 2, 3 … 58 in an unbroken run** and a second argument of `1`. That is a reveal-everything pass over records 2…59 — the whole table bar record 0. No waypoint graph is populated by 58 consecutive literals in one script.
- **`API[301]`'s 8 sites resolve to documents that match their level.** `LEILA_OFFICE` unlocks 32–35 → `DBF_CaseNotes`/`DBF_Queen`/`DBF_Phoenix`/`DBF_Biotech`, which is exactly one whole category group (records 33–36, bounded by the separator at 32). `S27_HQ_3` unlocks 3 → **`File_CodeLockInfo.txt`**, and `S27_HQ_3` is the **only level in the entire corpus** that uses the code-keypad APIs `473`/`474`. The document's own English text opens *"Memo to all Wolfpack members: Weapons Store Security … the weapons storage room on the roof is protected by a codelock mechanism"* — content, script, and puzzle agree. The remaining sites are `S27_HQ_3` → `File_InterReport`, `S37_39_MALL_MF` → `File_Proj_Millenium`, `S48_HQ_3` → `File_Bombchase`.
- **All four callers of `FUN_8c11b82c` are UI**: the two APIs above, plus `FUN_8c11aeda` and `FUN_8c11b1bc`, the two progression-tier advancers already documented in `todo.md`. None is in enemy AI or pathfinding.

**All 53 named documents ship, in all five languages.** `HIGHPOLY.AHF` carries `HEADHUNTER\LOCALE\<LANG>\<name>.TXT` for every one of the 53 non-separator filenames, at exactly 5 languages each (English/German/French/Spanish/Italian) — 430 `.TXT` entries in that archive alone. The screen's backdrop model ships beside them as `HEADHUNTER\OBJECT\VRMENU\LEILA_DATA_FILE_BG.AOB`. So the chain is complete end to end: ROM table → script unlock → localized text → backdrop asset.

**Flag bits, from `FUN_8c11b82c`'s own writes** (this refines the "bit 0 / bit 3" row in the table above rather than replacing it):

| Bit | Set by | Reading |
|---|---|---|
| 0 | static, in the ROM image | section separator (the 6 NULL-filename records) |
| 1 | `\| 0xe` on unlock, cleared by `& 0xfffd` on re-lock | **unlocked**; mirrored to persistent bit-bank `0x87` via `FUN_8c070f98(0x87, n, 0/1)` |
| 2 | `\| 0xe`, `\| 4`, `\| 0xc`; cleared by `& 0xfffb` at every entry | **visible in the rendered list** |
| 3 | `\| 0xe` on the unlocked record, `\| 0xc` on its section header | selection cursor (matches the table above) |

The two loops that `todo.md` read as *"relinking nearest active neighbours"* in a doubly-linked list are doing something simpler: walking **backwards to the enclosing section header** (stop on bit 0, mark it `| 0xc`) and **forwards to the next header** (stop before bit 0), setting bit 2 on every already-unlocked sibling. That is list rebuilding with section headings — a header appears only once at least one document beneath it is unlocked. `DAT_8c152634` is then the count of records *above* the unlocked one with `(flags & 5) != 0`, i.e. its **row position in the rendered list**, and `DAT_8c152658` is the screen's dirty flag. Setting bit 3 on unlock plus writing that row index is the engine scrolling the newly-found document into view.

Not implemented on this port — there is no database screen — but nothing is missing to build one.

**`LicenceCaptions.txt` / `LicenceBriefings.txt` are fixed 16-line files.** `FUN_8c1194a8` reads exactly 16 newline-terminated lines from each into two 16-pointer arrays, and it NUL-overwrites the byte *before* the `\n` — so the format **requires CRLF**, and a bare-LF file would silently lose each line's last character. Every shipped file is CRLF. The 16 captions are 4 licence grades × 4 test types (`C.1 Motorcycle control test` … `AAA.4 Combat technique test`), which matches the licence-progression system documented in `todo.md`.

**`Objective_*.txt` was already ground-truthed** — `todo.md`'s 2026-07-16/23 entries on the pause menu's STAT tab cover it: the 31 names are the game's canonical story/mission order, and `FUN_8c08608c` lazily loads slot `i`'s text on first display into the record's `+4` field, reading up to `0x2000` bytes through the fixed scratch buffer `DAT_8c14b750` before copying to a right-sized allocation. So an objective text file over 8 KB would be silently truncated. *(This row said "35 names, not read this pass" when first written on 2026-08-07 — both halves were wrong: it is 31, and it was already documented. The count came from eyeballing a `strings` dump instead of walking the table.)*

**A fifth language is wired but only partly shipped.** The language table at `0x8c152474` has five entries — `Locale\English\`, `German\`, `French\`, `Spanish\`, **`Italian\`** — indexed by `DAT_8c152470`. English/German/French/Spanish each have 177 files across 37 archives; **Italian has 93 files across 3**. So selecting index 4 is fully reachable in code but would miss localized content in 34 of 37 archives. Consistent with that, `HIGHPOLY/LOCALE/ITALIAN/LICENCEBRIEFINGS.TXT` has **25 lines** where the loader reads exactly 16 — the only shipped file of its kind that does not fit its own reader.

### A **sixth** family, a fourth directive, and five broken shipped translations (2026-08-19, `src/txt_loader.c`)

Implementing the format found one family the "five formats" table above misses, one directive no
write-up mentioned, and — because the parser is now runnable over the whole corpus — five shipped
localizations that silently drop lines on a real Dreamcast.

**The sixth family**: `LEILA_HELP\LEILA_HELP_<0..5>.TXT`, 30 files (6 × 5 languages), all of them in
`S01_04_MOVIE` only. Loader `FUN_8c094454`, behind `API[600]`/`init_leila_hints`. Exactly **three**
display slots per file, split on `\n`: slot 0 is everything up to the first newline, slot 1 up to the
second, **slot 2 is the entire remainder** including any further newlines. Fewer than three lines
leaves the later slots empty. This is a third distinct reader — not the subtitle parser and not the
rich-text renderer — so by parser count `.TXT` is **three** grammars (335 / 437 / 30), while by ROM
name table it is the six families listed here.

**The fourth subtitle directive**: `#"name"` switches the FONT mid-track. The full set is `;MM:SS;`,
`{r,g,b}`, `#"name"` and `\n`. Neither `#"..."` nor `{r,g,b}` occurs in **any** of the 335 shipped
subtitle files — they are parser capability, not observed content, which is exactly why reading the
corpus alone could never have found them.

**Two readers, two colour rules — do not merge them.** The subtitle bracket reads until the delimiter
and accepts any width. The document bracket (`FUN_8c0e8854`, quoted above) is fixed-width. Same
syntax, different grammar, different function.

**The 0x2000 scratch buffer.** All three readers go through one fixed 8 KB buffer, so a larger file is
silently truncated on hardware. The port reproduces the cap; it never fires — the largest shipped
`.TXT` is 5788 bytes.

**Corpus check**: all 802 files parse with **zero leftover bytes** and **zero** malformed colour
brackets (the same zero-leftover check `apt_load`/`ppf_load` use). Document count is **437**, not the
436 an earlier draft claimed: 155 `Objective_*`, 155 `DBF_*`, 110 `File_*`, 10 `LicenceCaptions`, 6
`LicenceBriefings`, 1 `Credits` — yielding 463 pages across 26 `{P}` markers in 16 documents.

#### Five shipped translations lose text on real hardware

`FUN_8c0e4006` walks the cue list **monotonically**: it advances while the *next* timestamp is less
than the elapsed time. Any file that breaks that assumption loses lines. Five of the 335 subtitle
tracks do — **none of them English**. Each was confirmed by diffing against its own English control
file, which is what separated three genuinely different translator errors that all *looked* like
"loses a line":

| File | Class | Lost |
|---|---|---|
| `SXX_SHIP_DECK_BOSS/SPANISH/SCENE60B_62.TXT` | time runs backwards | **10 of 18** |
| `LEILA_OFFICE/GERMAN/SCENE22.TXT` | time runs backwards | 2 |
| `ANGELA_F1/SPANISH/SCENE30.TXT` | missing terminating timestamp | 1 |
| `S81_MOVIE/FRENCH/SCENE64_RL.TXT` | missing terminating timestamp | 1 |
| `S47_FA/GERMAN/SCENE40B_RL.TXT` | duplicate timestamp | 1 |

- **Time runs backwards.** `SXX_SHIP_DECK_BOSS` is the worst case in the corpus: English runs
  `;01:02; … ;01:22;`, Spanish `;00:02; … ;00:22;` — the minutes digit was lost on 14 stamps. After
  the backwards jump the walk never recovers, so the whole escape-boat instruction
  (`¡Ve a la bodega!`) is unreachable. `LEILA_OFFICE/GERMAN` is the same class from transposed
  digits: `;01:58;` where English has `;01:48;`.
- **Missing terminating timestamp.** The English tracks end with an **empty** `;MM:SS;`. That is not
  a stray line — it is what holds the last real cue on screen until that time. Replacing it with text
  deletes the last cue. `ANGELA_F1/SPANISH` writes `;00:41;Seguro que estará...` where English has
  `;00:41;` empty; `S81_MOVIE/FRENCH` does the same at `;00:25;`.
- **Duplicate timestamp.** `S47_FA/GERMAN` writes `;00:06;` twice in a row where English keeps the
  second line as a *continuation* of the same cue. The walk always advances to the **last** cue
  sharing a timestamp, so the first one — `-Uh-oh...` — is never drawn.

The port reproduces the DC walk exactly and therefore behaves the same way. These are documented, not
compensated for; papering over them would be a divergence from the original.

**Method note.** The first defect run reported *six* files. The sixth,
`S37_39_MALL_MF/GERMAN/SCENEE3_MALL_CUT08.TXT`, was an artefact: the file ends `;00:12; ` — with a
space — and the "has text" test was `text[0] != 0`, so a perfectly ordinary empty terminator counted
as lost content. A defect list with one fabricated entry is a broken measurement, not a rounding
error; every remaining finding was re-checked against its English control before being written down.

## AMA — a 3rd, previously-unidentified animation container (newly discovered, first partial byte-level spec)

`API[88]`/`load_object_type_anim`'s real body (`FUN_8c0228d0`, see the `asb_api.c` comment) dispatches on a `kind` argument to one of 3 animation-file parsers: `kind=0` → `.aoa` (`AOA_`, this project's fully-ground-truthed skeletal-clip format), `kind=1` → `.aia` (`IANI`, also fully ground-truthed), `kind=2` → `.ama` — flagged for years only as "a third, still-unidentified animation container, not supported by `aoa_loader.c`". Real `.ama` files exist on disk (15 distinct names found under `assets/**/*.AMA`: the 4 Sewer_Rat clips this session's `Rats_Initialize` finding already ground-truthed, plus environmental prop sway animations — `PALM`/`PALM2`/`PALM3`/`FLAG_7`/`BANDEROLL01`/`A01_VIMPLAR`/`RNG_BANDANA`/`FILOFAX` — plus 2 boss/FX-adjacent ones, `RAMIREZ_SITTING`/`BEATEN_GREYWOLF_BODY`/`SHOCKWAVE_1`/`SHOCKWAVE_2`) — hex-dumped and hand-decoded directly across all 16 files, no prior work to build on.

**Correction (same investigation, widened sample set)**: the first pass (4 rat clips only) claimed a universal `"AMA_"`-prefixed magic/size header and a fixed 24-byte per-track record. Neither survives the wider sample — both are corrected below rather than left standing.

**Container structure, re-verified across all 16 samples**:
```
["AMA_" + u32 block1_size]   OPTIONAL 8-byte prefix — present only on files with 2 "MIXS" blocks (the 4 rat
                               clips + RAMIREZ_SITTING + BEATEN_GREYWOLF_BODY + both SHOCKWAVE files, 8/16
                               samples); files with exactly 1 block (the 8 prop-sway animations) have NO
                               magic/size at all and start directly with "MIXS". When present, the u32 gives
                               the exact byte span from "MIXS" through the end of the first "MIXE" (verified
                               byte-exact on 2 independent samples) — plausibly there so a reader can skip
                               straight to block 2 without parsing block 1, which single-block files don't need.
  "MIXS"                     4-byte tag, opens an animation block
  ["LOOP"]                   OPTIONAL 4-byte tag, no payload — present on 10/16 samples (all 8 prop-sway
                               animations plus RAMIREZ_SITTING/BEATEN_GREYWOLF_BODY — the "idle, repeats
                               forever" clips), absent on the 4 rat clips + both SHOCKWAVE files (one-shot
                               reaction/FX clips) — reads as a genuine "does this clip loop" flag, independent
                               of the magic-header/block-count split above
  "COMP"                     4-byte tag, no payload (purpose still unconfirmed)
  "NUMN" u16 node_count       node/bone count for this block (1 in every sample seen)
  "NODE" u16 node_index       the node this block animates (0 in every sample seen)
  "NUMT" u16 track_count      track count (varies: 1 for PALM, 2 for RAMIREZ_SITTING, 8 for the rat clips/FLAG_7)
  "NUMF" u16 frame_count      total frame count (varies widely per clip, e.g. 101 for a rat walk cycle vs.
                               401 for PALM's slow wind-sway loop)
  <track data, byte layout NOT resolved — see below>
  "MIXE"                     4-byte tag, closes the block
[a 2nd "MIXS"..."MIXE" block follows immediately when present, same header shape, own undeclared length]
"EOF_"                       4-byte end-of-file tag, no payload
"USRN" u16 len  string        real embedded developer username, present in every sample checked
"USRC" u16 len  string        a 2nd real embedded string (workstation/company?), present in every sample checked
```
Real `USRN`/`USRC` values found: the 4 rat clips carry `"JuanG"`/`"MOGOMAN"` (byte-identical across all 4); other files carry different real name/machine pairs (not individually catalogued this pass) — confirms this is genuine per-export authoring-tool metadata, not a hardcoded constant.

**Per-track record: retracted, genuinely unresolved.** The first-pass claim of a fixed 24-byte-per-track record does not hold up: `SEWER_RAT_WALK.AMA`'s first block has `NUMT=8` over exactly `968` track-region bytes — `968/8=121.0` bytes/track (a clean division, but not `24`, and `121` isn't a multiple of `4` either, ruling out a flat float array too). `PALM.AMA`'s single-track (`NUMT=1`) block has `1420` track-region bytes for `NUMF=401` — nowhere near `24` bytes, and not `NUMF`-proportional in an obvious way either (`1420/401 ≈ 3.54` bytes/frame, not a clean per-frame size). The region does contain long runs of "round," slowly-changing `float32` values in the wind-sway sample (consistent with a smoothed position/height curve) and a leading `u32` per track that doesn't obviously act as a fixed-size keyframe count (too small relative to the following data to be "N keyframes × fixed entry size" in the way that seemed to fit the short rat-clip excerpt originally examined). **Honest assessment: the container framing (optional magic/size header exactly correlated with block count, `LOOP` flag, tag vocabulary, `USRN`/`USRC` trailer) is now solid and byte-verified across 16 independent samples; the per-track payload's byte layout is not resolved and the earlier "24-byte record" claim should be treated as retracted, not as a starting point.**

**Follow-up: read the real DC-side parser, `FUN_8c0bd5f8` (`API[88]`'s `kind=2` target), in full — found the concrete architectural link that pattern-matching the raw bytes alone couldn't surface: `.AMA`'s "compressed" track data is decoded through the exact same shared RLE-keyframe function already ground-truthed for `.AOA`'s `ANGL`/`POSI`/`POS2`/`HGT_` tracks, `FUN_8c0bcdd0`.** The function opens the file itself and runs its own tag-dispatch loop (comparing each 4-byte tag read against up to 10 candidate strings held in an array whose initialization Ghidra didn't lift into visible C — the same blind spot already seen for the ASB `CALL_API` table and the `.ABD`/SubObject 27-tag table). At this point the tag↔case mapping was still a structural guess.

**MAJOR follow-up: recovered the exact tag-name literal pointer table from the raw ROM, closing the mapping completely — this project's existing technique (already used for `.AOA`'s 23-entry table at `0x8c13da54` and `.ASW`'s 19-entry table at `0x8c13e3e8`, both documented above/elsewhere in this file) applied to `.AMA` for the first time.** A whole-binary scan for 10 consecutive 4-byte pointers all resolving to short strings in the shared engine-wide tag-name literal pool (the same pool `.AOA`/`.ASW`/`.AOB`/`.ABD`/AGD all draw individual tag names from — e.g. `SIND`/`NAME`/`OMNI`/`SPOT`/`POSI`/`ANGL` around `0x8c13e200`-`0x8c13e370`, `TL2W`-`4W`/`GBSP`/`WPED` around `0x8c13e440`, `PATH`/`CAMS`/`DOOR`/`ITEM`/`LOAT`/`DYNO` further along — a genuine engine-wide shared string pool, one interned copy of each unique 4-char tag referenced by pointer from many different per-format dispatch tables) found exactly one match, at **`0x8c13db54`**:

| Index | Tag | `FUN_8c0bd5f8` case body |
|---|---|---|
| 0 | `AMA_` | reads a `u32`; if NTSC (`DAT_8c149f5c==0`) additionally does a buffered skip-read of that many bytes via the confirmed `FUN_8c0a25e4` — this is the byte-exact-verified `block1_size` field from the first pass, now tag-confirmed rather than just position-confirmed |
| 1 | `MIXS` | allocates the `0x14`-byte block record; zeroes both flag fields (see `LOOP`/`COMP` below); copies a node/bone count **not from the file but from the target object type's own descriptor** (`iStack_1c+6`, where `iStack_1c` is resolved from the object-type table at function entry) and allocates a pointer array of that size — i.e. block-record sizing is driven by the spawning object's real skeleton, the file's own `NUMN` value (below) is never consulted for allocation |
| 2 | `LOOP` | sets the block's loop flag (`*local_20 = 1`) — confirms the first pass's "does this clip loop" reading |
| 3 | `COMP` | sets the block's compressed flag (`local_20[1] = 1`) — confirms `COMP` gates the RLE-vs-raw branch found in the earlier follow-up |
| 4 | `NUMN` | reads a `u16` into a local scratch variable that is **never stored anywhere** — read and discarded, plausibly just a sanity/validation value against the object type's own node count from the `MIXS` case, not load-bearing |
| 5 | `NODE` | reads a `u16` node index into `local_26`, used to select which slot of the `MIXS`-allocated pointer array subsequent tags write into |
| 6 | `NUMT` | reads a `u16` track count, stores it, and allocates a track-count-sized pointer array into that node's slot |
| 7 | `NUMF` | reads a `u16` frame count, stores it, **then immediately decodes all of this node's tracks** (see below) — the actual per-frame data lives inside this one case, not a separate tag |
| 8 | `MIXE` | **unconditionally ends the whole parse** (`local_34 = 0`, breaking the outer `while` loop) |
| 9 | `EOF_` | also unconditionally ends the parse — functionally identical to `MIXE` in this loop |

**This resolves the per-track byte layout completely** (previously "genuinely unresolved" — the earlier retraction stands corrected here, not superseded by another guess): `NUMF`'s case loops `track_count` times (from `NUMT`) and, per track, branches on the `COMP` flag — **compressed**: calls `FUN_8c0bcdd0(track_slot, 1, 1, file)` once, the exact shared RLE decoder `.AOA`'s `HGT_` track uses with the identical `(slots=1, channels=1)` shape, i.e. **each track is one independent RLE-encoded scalar channel**, self-delimiting (the decoder itself consumes exactly its own run-length-encoded byte span, no separate size field needed); **uncompressed**: allocates `frame_count*2` bytes per track and reads the whole grid in **frame-major, track-minor order** — for each of `frame_count` frames, one raw `u16` per track, interleaved (not track-contiguous) — a dense, uncompressed keyframe grid.

**Also resolves an open question from the first pass**: `MIXE` terminating the loop *unconditionally* means the 2nd `"MIXS"`...`"MIXE"` block is never reached from the *start* of the file. This retires the earlier "2 animated nodes per block-pair" theory; a single block's `NODE`-indexed pointer-array slot is the real multi-node mechanism, and every sample has `NUMN=1`, so it was never observed exercised.

> **CORRECTED 2026-09-07 (todo.md 546) — "genuinely dead trailing data" was wrong.** The
> sentence that used to stand here concluded the 2nd block is never read at all. It is read,
> and the mechanism is the `AMA_` case one row above it in the same table: `AMA_` reads a `u32`
> length and **skips exactly that many bytes when `DAT_8c149f5c == 0`** — the 60 Hz flag
> (see `src/video_mode.h`, todo.md (533)). With the flag clear the reader starts *at* the 2nd
> block, and `MIXE` then ends it before a 3rd could follow. So the two blocks are **the same
> clip at two frame rates**, and the video mode selects. Measured over all 49 extracted `.AMA`
> (`HH_AMA_TEST=1`, `src/ama_loader.c`): 41 files carry two blocks, and their per-file frame
> ratio is **1.1818 .. 1.2036** — 60/50 — with the two counts **never equal** in any file
> (e.g. `SEWER_RAT_WALK` 101 vs 84). Two nodes would have to share a frame count; two frame
> rates cannot. The remaining 8 files carry no `AMA_` header and a single block.
>
> Two further corrections from the same pass: `AMA_` is **not** a universal magic (8 of 49 files
> lack it and start directly with `MIXS`), and there is no "24-byte per-track record" — the
> payload is one RLE channel per track under `COMP` (which all 49 files set), else `u16` per
> (frame, track).

**Net result**: `.AMA`'s container, tag vocabulary, exact tag↔case mapping, and per-track payload format are now fully understood at the structural level, byte-verified via the real ROM literal-pointer table rather than inferred from raw-byte pattern-matching. The 2 pieces of genuine remaining depth are (a) `FUN_8c0bcdd0`'s own internal RLE segment format, already independently ground-truthed for `.AOA` — porting `.AMA` support means reusing that existing decoder, not writing a new one — and (b) the semantic meaning of a track's scalar values. **(b) is now SETTLED (2026-09-07, todo.md 546): a track is the blend weight of one `MIXS` morph target.**

Both formats carry a field spelled `NUMT`, and `tools/mixs_ama_link.py` measures whether it is
the same `NUMT` by pairing every `.AMA` under `assets/` with its same-named model:

| Measurement | Result |
|---|---|
| `.AMA` `NUMT` vs. its model's `MIXS` `NUMT` | **21 equal, 0 different** |
| `MELE` sub-entry target index `>= NUMT` | **0 of 22 566** |
| `MELE` head `u16` `< ` the model's total `POIN` count | **31 of 31 blocks** (usually exactly `POIN-1`) |

So `MELE`'s head `u16` is a **vertex index**, its sub-entry `u16` a **target index**, and the
`.AMA` supplies the per-frame weight of each of those `NUMT` targets — `NODE` naming which node
of the model carries the morph. `PALM.AMA`'s single track is the wind sway, and the carrier list
of `.AMA` is exactly the carrier list of `MIXS`.

**Sharpened the same day (todo.md 547) — the index has a base, and the head triple is the rest
position.** The measurement above ("head `u16` below the model's total `POIN` count") was true
and too weak. The index is **local to the last `POIN` block *before* the `MIXS` block**, and the
`MELE` head's three floats are that vertex's **rest position**. With that base the rest position
matches `POIN` byte-for-byte in **6766 of 6766** heads across **31 of 31** blocks; with the raw
index, nine blocks match **zero** (`ANGELA`, the four `JACK*`, `FILOFAX`, `FX_FUELPUMP1`,
`ADAM_LASER_1_EXPLOSION`, and `BEATEN_GREYWOLF_BODY`'s second block). The obvious SIND-style rule
("sum of every `POIN` before the block") fails on 26 of the 31, because in most files `MIXS` sits
*after* all `POIN` blocks.

Both halves are implemented on this port: `src/ama_loader.c` reads the weights (wired into
`api_088`'s `kind == 2`), `aob_loader.c`'s `MIXS` case stores targets, per-vertex deltas and rest
positions (base `model->last_vert_start`, with a `morph_rest_mismatch` counter so a file that
breaks the rule reports itself), and `aob_morph_apply(model, weights, count)` applies them —
weights being **percentages**, `AMA_WEIGHT_SCALE` = 100, measured over all 10 495 track values of
all 49 files (range −54.0 .. 103.0, clustering at exactly 0, 50 and 100). Selftest
`HH_MORPH_TEST=1`. Not yet wired into the per-frame render path.

**Fun, confirmed-real side finding**: the embedded `USRN`/`USRC` strings are genuine authoring-tool metadata — a real developer's name (or handle), "JuanG", and a 2nd string, "MOGOMAN" (plausibly a workstation hostname or team/studio tag), stamped into the file by whatever export tool produced it, identical across all 4 independently-exported rat clips.

**Not implemented on this port** (`aoa_loader.c` has no `.ama` support; `sdk/impl` has no consumer for this format). Closes Bar 2's `.AMA` category from "unknown format, 0% understood" to "container fully mapped, payload partially understood" — a good target for a focused follow-up with more sample files (only the 4 Sewer_Rat clips were examined) if the per-track record is ever fully resolved.

## OBJECT — composite prop container (`FUN_8c0bfd46`, tag table recovered from ROM)

Real, umbrella composite-prop file format (own embedded error strings: `"Object_"` path prefix, `"ERROR: Object file not found!"`, `"ERROR: Reading Object file format!"`, `"ERROR: Old Object file format, please reconvert"`) — a single file bundles geometry, an attached light, decorative trees, a particle emitter, and a dynamic sub-object reference, all resolved through the same object-type table every other spawning system in this project already uses. `FUN_8c0bfd46` had previously been cited elsewhere as "the top-level AOB loader"; that framing is imprecise — AOB-based geometry is only one of its sub-blocks (case `0xd`, shared with `.ABD`'s `FUN_8c0bdd40`).

**17-entry tag table recovered directly from ROM** at `0x8c13de50` (same technique used for `.AMA`'s table at `0x8c13db54` and independently re-verified against `.ABD`'s already-published 27-entry SubObject table at `0x8c13dbec`, byte-exact match — validating the technique itself). Index = case number:

| Case | Tag | Sub-block / confidence |
|---|---|---|
| 0 | `DYNA` | required leading marker (gates "old format" error) — name not literal, just a chosen marker |
| 1 | `EXPL` | allocates the main `0x5c`-byte record — 1 of 3 alternate subtype openers, plausibly "Explosive" |
| 2 | `OBJ_` | same allocation — plausibly the generic "Object" opener |
| 3 | `BONE` | same allocation — plausibly a bone-attached/skinned opener |
| 4 | `TREE` | **Tree** sub-block (confirmed, `FUN_8c0bfa3c`) |
| 5 | `VERS` | small 4-byte field — a version number fits the shape well |
| 6 | `SUNL` | flag bit — plausibly "sun-linked light" |
| 7 | `LGTS` | **Light** sub-block (confirmed, `FUN_8c0b9df8`) — "Light Set" |
| 8 | `RADI` | previously called "4-byte flags word" — reads more like "Radius," a probable earlier mislabel |
| 9 | `PSLI` | reference-index list — "Particle-System LIst" (corrects an earlier "LOD list" guess) |
| 10 | `COLI` | reference-index list — "COLlision-Info list" (corrects an earlier "sound list" guess) |
| 11 | `LGLI` | reference-index list — "LiGht LIst" (corrects an earlier "anim-name list" guess); 9/10/11 together are 3 parallel lists of indices into already-parsed Light/ParticleSystem/Collision-adjacent sub-elements earlier in the same file, not asset-name lists |
| 12 | `COLS` | **Dynamic collision mesh** (confirmed, `FUN_8c0bfb48`) — `COLS` = "COLlision Set"; see the sub-format section below |
| 13 | `OBJS` | **SubObject geometry** (confirmed, `FUN_8c0bdd40`, shared with `.ABD`) — "Objects" fits loosely |
| 14 | `PSYS` | **ParticleSystem** sub-block (confirmed, `FUN_8c0bf76c`) — "Particle SYStem" |
| 15 | `ASLF` | variable-length string-array read (count, then per-entry a nested variable-length string) — tag name not confidently decoded |
| 16 | `EOF_` | terminator (confirmed) |

**Not implemented on this port** (`aob_loader.c` parses raw `.AOB` geometry directly, no composite-container concept exists). `FUN_8c0bfa3c`/`FUN_8c0b9df8` (Tree/Light) have their own byte-level field layouts already documented in project memory, not repeated here.

#### The three embedded sub-formats, ground-truthed from their own tag tables (2026-08-08)

Cases 12/14 and the `MIXS` tag inside case 13's geometry each own a **separate 4-char tag
table**, recovered by `tools/find_tag_tables.py` and tied to a reader by a literal-pool search
for the table address:

| Table | Tags | Reader | Identified by |
|---|---|---|---|
| `0x8c13de08` | `NAME NODE VERT FACE COLE` | `FUN_8c0bfb48` | its own string `"ERROR: In Object file in ReadDynamicCollision!"` |
| `0x8c13dd70` | `NAME PPAR POBJ NODE 3DTM PSYE` | `FUN_8c0bf76c` | its own strings `"...in SubObject!"` / `"\nIn the SubParticleSystem: "` |
| `0x8c13dd2c` | `NUMT MELE BMEL MIXE` | `FUN_8c0bf1bc` | its own string `"Unknown ID to MIXS!"` |

**Correction — `COLS` was never a name mismatch.** The table row above used to read "Dynamic-Object
reference … the one genuine unresolved mismatch in this table". The reader's own embedded error
string names it: **`ReadDynamicCollision`**. `COLS` is a collision mesh, the tag fits, and the
entry that this file singled out as its only unresolved naming conflict is closed.

**`COLS` — dynamic collision mesh** (runtime record `0x28` bytes, type byte `2`). The `u16`
immediately after the `COLS` tag is read *before* the sub-tag loop starts.

| Tag | Payload |
|---|---|
| — | `u16` (leading, pre-loop) → `+2` |
| `NAME` | `u16` len + that many bytes |
| `NODE` | `u16` → `+4` |
| `VERT` | `u16 count`, then the shared `FUN_8c0b8a06` reader → `count × 12` bytes (xyz floats) |
| `FACE` | `u16 count`, then `count × 3` `u16` — a plain **triangle list**, `count × 6` bytes |
| `COLE` | terminator, no payload |

**`PSYS` — particle emitter** (runtime record `0x138` bytes, type byte `3`).

| Tag | Payload |
|---|---|
| `NAME` | `u16` len + bytes |
| `PPAR` | **fixed 188 bytes** — see below |
| `POBJ` | `u16` len + bytes; the name is registered against a global counter (`FUN_8c070df8`), and exceeding 256 raises `"ERROR: Filename too long in SubObject!"` |
| `NODE` | `u16` → `+0x50` |
| `3DTM` | `0x30` bytes → `+8` (a 3×4 matrix); if absent, `FUN_8c011216` initialises `+8` instead |
| `PSYE` | terminator |

`PPAR` (`FUN_8c0b8214`) is **47 consecutive `u32` reads, 188 bytes, no count field** — and the
on-disk order is *not* the struct order. The port only ever needed the total size, but the
sequence is what a real emitter implementation would need, so it is recorded here as
`file index → struct offset`:

```
0x7c 0x80 0x8c 0x84 0x88 [bool→0x3c] 0x90 0x94 0x98 0x9c 0xa0 0xa4 0xa8 0xac
0xb8 0xb0 0xbc 0xb4 0xc0 [bool→0x4c] 0xc4 0xc8 0xcc 0xd0 0xd4 0xd8 0xdc 0xe0
0xe4 0xe8 0xec 0xf0 0xf4 0xf8 0xfc 0x100 0x104 0x108 0x10c
[bool→0x110] [bool→0x114] [bool→0x118] 0x11c 0x120 0x124 0x128 0x40
```

Five of the 47 are read into a scratch and stored as `(value != 0)` booleans. Note the three
transposed pairs (`0x8c` before `0x84`/`0x88`; `0xb8` before `0xb0`; `0xbc` before `0xb4`) — a
reader that assumed ascending struct order would silently swap those fields.

**`MIXS` — vertex morph / blend shapes.**

| Tag | Payload |
|---|---|
| `NUMT` | `u16` → allocates a zeroed `count × 4` runtime **weight** array; nothing else on disk |
| `MELE` | `u16 count`, then per element: `u16`, **3 floats that are read into a stack temp and discarded**, `u16 vert_count`, then `vert_count × (u16 index + 3 floats)` |
| `BMEL` | byte-identical shape to `MELE`, stored in a parallel second array — **populated in only 5 of the 30 files** (`JACK`, `JACK_WET`, `JACKACTIONOUTFIT`, `JACKHALFACTION`, `ANGELA`), with 8 or 16 entries against `MELE`'s 140+, and in exactly the character models that have **no** `.AMA`. Not "two equal mix channels": a second, small target set (measured 2026-09-07, `tools/mixs_ama_link.py`) |
| `MIXE` | terminator |

`MELE`/`BMEL` are two independent morph-target sets; the runtime allocates `(vert_count + 1) × 12`
for the deltas and writes from element `1`, leaving a spare leading slot. The 30 files carrying
`MIXS` are exactly the ones you would expect for blend shapes: character bodies (`JACK*`,
`ANGELA*`, `GREYWOLF_BODY`, `RAMIREZ_SITTING`), cloth/foliage (`FLAG_7`, `BOSS_FLAG`,
`RNG_BANDANA`, `PALM`/`PALM2`/`PALM3`) and expanding effects (`SHOCKWAVE_1`/`_2`).

**Corpus validation.** Each layout above was re-implemented in Python and run over every `.AOB`
on disk, requiring the walk to land exactly on the terminator tag:

| Sub-format | Blocks parsed | Failures | Files |
|---|---|---|---|
| `PSYS` | 1993 | 0 | 606 |
| `COLS` | 1267 | 0 | 919 |
| `MIXS` | 31 | 0 | 30 |

`PSYS`/`PPAR`/`POBJ`/`PSYE` each occur exactly 1993 times, confirming one `PPAR` and one `POBJ`
per emitter. The 1267 collision hulls hold 14 254 vertices and 22 073 triangles in total — ~11
vertices and ~17 triangles each, i.e. genuine low-poly hulls, not render meshes.

> **The hand-decode held up.** `aob_loader.c` and `aob_parser.c` implement all three of these
> from a 2026-07 byte-level hand-decode of `JACKHALFACTION.AOB` alone, before any of these
> readers had been found. Every size in the port (`PPAR` 188, `FACE` `count*6`, `COLS` `+2`,
> the whole `MELE`/`BMEL` walk) matches the ROM. This is the outcome worth recording: the check
> was still worth running, and its value was a *confirmation* plus the field-level structure the
> hand-decode could not have seen.

## ASW — level world file (collision, roads, pedestrians, lights, static geometry, ambient sound)

**This section was missing from this file entirely until now** — the extensive ground truth below already existed scattered across `AGENTS.md`; this consolidates it into one canonical spec entry, with `AGENTS.md` retained as the deeper-dive reference for anything not fully reproduced here. The real DC `.ASW` loader is `FUN_8c0bc854` (confirmed via its own literal `.asw` extension string), reached from the confirmed `.asw`-file-opening chain. Real files are extracted per-level under `assets/*/`, e.g. `assets/BEACHAREA/BEACHAREA.ASW`.

**Top-level 19-entry tag table**, recovered directly from the ROM literal pool at `0x8c13e3e8` (8-byte stride, FourCC + 4 bytes) — index = dispatch case number:

| Idx | Tag | Sub-block |
|---|---|---|
| 0 | `WRLD` | bare marker, no payload — the format header |
| 1 | `VERS` | reads a `u32` version field (own literal version string `"0201"`) |
| 2 | `SUNL` | zero-payload one-shot flag consumed by the very next `LGTS` — followed immediately by `LGTS` in all 87 real occurrences |
| 3 | `LGTS` | a **Light** record (`FUN_8c0b9df8`) — transient, or into the persistent pool when the `SUNL` flag is set. 1242/1242 parse as light records |
| 4 | `OBJS` | inline **static-object** placement with instancing, LOD and lightmaps (`FUN_8c0bade4`); see its own 27-entry table below. 47 018 blocks — the bulk of the format |
| 5 | `BSPX` | a per-BSP-leaf/region light-index list — `u16` count then that many `u16` indices into the same registered-Light array `LGTS` populates (a classic light-linking/PVS optimization) |
| 6 | `BSPT` | BSP plane array (see Collision below) |
| 7 | `BSPG` | BSP polygon/collision geometry (see Collision below) |
| 8 | `HPL_` | reads a single `u16` = the **record count**, passed to the pool allocator (`FUN_8c0a8380`, `count << 6`). `0` in all 91 real levels — see the `HPL_`/`HPS_` section |
| 9 | `HPS_` | a real, named "Helper Point List" (own embedded string `"ERROR: Reading Helper Point List..."`) — one 64-byte **named oriented transform** per chunk (`NAME`/`XVEC`/`YVEC`/`ZVEC`/`POSI`/`ANGL`/`HPE_`), *not* 5 points. Absent from every real level — see the `HPL_`/`HPS_` section |
| 10 | `WROA` | road/traffic-network header — `u16` node count |
| 11 | `TL2W` | 2-lane traffic-junction index list |
| 12 | `TL3W` | 3-lane traffic-junction index list |
| 13 | `TL4W` | 4-lane traffic-junction index list |
| 14 | `ROAS` | one road node's full data (repeated once per `WROA`-declared node) |
| 15 | `GBSP` | DFS-serialized BSP tree (see Collision below) |
| 16 | `WPED` | pedestrian patrol-path list |
| 17 | `WSND` | world ambient/positional sound-source placement list |
| 18 | `EOF_` | terminator |

#### CORRECTED 2026-08-08 — this table was built from the wrong table

The rows above used to read `VISA WRLD VERS SUNL LGTS BSPX … WSND AOA_`, taken from an inline
FourCC array at `0x8c13e3e8`. **`FUN_8c0bc854` does not index that array.** Its own literal pool,
at `0x8c0bc920`, holds `0x8c13d9b0` — the pointer table listed above. The two differ: the inline
one lacks `OBJS` entirely and carries `VISA` and `AOA_` at the ends instead of `WRLD` and `EOF_`,
which shifted rows 0–4 by one and mislabelled row 18. Rows 5–17 happened to realign and were
always right.

Three claims that rested on it are withdrawn:

- **"`VISA` (case 0) is a confirmed genuine no-op."** Case 0 is `WRLD`. It *is* a bare `break` —
  but that is the format header marker, which is unremarkable, not a curiosity. `VISA` occurs
  **twice in the whole corpus**, and both are `OBJS` sub-tags (it is the last entry of the
  `0x8c13d8c4` table); `WRLD` occurs exactly **once per file, in all 72**.
- **"`SUNL` (case 3) is a Light record."** Case 3 is `LGTS`. `SUNL` is the flag (case 2) and
  carries no payload: it is followed immediately by `LGTS` in **all 87** occurrences, and `LGTS`
  parses as a complete light record **1242/1242**.
- **"`AOA_` (case 0x12) is this format's real loop terminator, an unusual but real choice of
  name."** Case 0x12 is `EOF_`. The string `AOA_` does **not occur in a single `.ASW` file**;
  `EOF_` occurs exactly once per file in all 72.

> **This is the second time two tables with overlapping strings but different order have been
> found for one format** (the first was `SURF`'s pair). The rule that settles it is the same both
> times, and it is cheap: take the table address out of the **literal pool of the function that
> uses it**, never from a nearby array that merely looks right. What made this one costly is that
> the wrong table was internally plausible — it produced three confident, quotable findings.

#### `OBJS` — the 27-entry static-object sub-table (`0x8c13d8c4`, reader `FUN_8c0bade4`)

**Provenance correction (same day):** this table was *not* newly recovered here. It had already
been found at `0x8c13d8c4` with eight case-body cross-checks, and written up below under the
heading `### OBJS` (which until today read `### LGTS`). What this round changes is only the
**attribution** — the block is case 4, `OBJS`, not case 4 of the wrong table, `LGTS`. An earlier
`todo.md` entry did record the table as unrecovered; a later pass recovered it, and reading the
older entry without the newer one is what produced the false "newly recovered" claim.

Index = dispatch case; counts are over the 72 unique `.ASW` files:

| Idx | Tag | Count | Idx | Tag | Count | Idx | Tag | Count |
|---|---|---|---|---|---|---|---|---|
| 0 | `INMA` | 1 014 | 9 | `ALPA` | 46 945 | 18 | `POIN` | 39 022 |
| 1 | `INOB` | 8 421 | 10 | `2DOB` | 5 535 | 19 | `SURF` | 38 524 |
| 2 | `LODM` | 1 983 | 11 | `MATR` | 9 435 | 20 | `SURS` | 49 302 |
| 3 | `LODO` | 4 163 | 12 | `POS_` | 37 510 | 21 | `OBJE` | 47 018 |
| 4 | `NAME` | 48 259 | 13 | `UVVE` | 38 298 | 22 | `LMAP` | 5 043 |
| 5 | `GNDO` | 72 | 14 | `UVAN` | 478 | 23 | `ASLF` | 0 |
| 6 | `RADI` | 46 946 | 15 | `ARGB` | 38 524 | 24 | `COLA` | 1 335 |
| 7 | `BBOX` | 46 945 | 16 | `NVER` | 0 | 25 | `VALP` | 6 |
| 8 | `OBLI` | 0 | 17 | `NOLK` | 0 | 26 | `VISA` | 2 |

`OBJE` (47 018) matches the `OBJS` count exactly — one terminator per object. `GNDO` appears
exactly once per file. `OBLI`/`NVER`/`NOLK`/`ASLF` are accepted by the dispatch but occur nowhere
in the corpus (`OBLI`/`NOLK` are the `.AOB` vertex-lighting tags, so the shared dispatch simply
tolerates them here).

**The table verifies itself against two earlier blind reads.** Before it was recovered, this
reader's case `0xb` had been read as "a full `0x30`-byte 3×4 transform matrix", and case `0xe` as
"a `count`-sized pair of sub-arrays, each decoded by the shared RLE keyframe decoder
`FUN_8c0bcdd0`, called twice — a 2-channel animated curve, flicker/intensity or something more
generic". Index 11 is **`MATR`** and index 14 is **`UVAN`**. The matrix lands on the tag named for
it, and the two channels are **U and V**: it is texture-scroll animation, which also answers that
entry's own open question. Two independent derivations meeting is what makes the alignment safe.

**Also resolved: this block is `OBJS`, not `LGTS`.** The reader was catalogued under `LGTS` with
the standing doubt "whether `LGTS`'s literal name ('Light Set'?) is accurate given the embedded
string calls these `StaticObject`". It was never `LGTS`. The tag is `OBJS`, the embedded string
says `StaticObject`, and the name fits.

**The port was already right.** `asw_loader.c` routes `TAG_LGTS` to the light parser and treats
`TAG_SUNL` as a zero-payload marker, with a comment describing `SUNL` as the one-shot flag that
promotes the following `LGTS` — matching the correct table exactly. Only the documentation was
wrong, which is why the mistake survived: nothing misbehaved.


### Collision — `BSPG`/`BSPT`/`GBSP` (solved, implemented, rendering)

- **`BSPG`** (`FUN_8c0bbaa0` → `bspg_parse()`): `u16 poly_count`, then per polygon: `u16 n_obj`+refs, `u16 n_shad`+refs, `u16 n_dyn`+refs, `u16 n_sub_polys`, then per sub-polygon `u32 vert_count` + `vert_count×12` bytes (3×`f32` world XYZ), then `n_sub_polys×u16` extra data. Byte-exact on `E1_ANGELA_INDOOR.ASW` (235 polygons, 472 verts, 10134 bytes).
- **`BSPT`** (`FUN_8c0bc1ac`): `u16 node_count` then `node_count×22` bytes (5×`u32`+`u16` on disk, expanded to a 24-byte runtime node at `DAT_8c152510`). **The 5 `u32`s are decoded** (2026-08-12, `todo.md` (195)) — this is not a flat "plane array", it is a real BSP tree and the level's runtime spatial index:

  ```
  +0x00 float  split plane n.x        \
  +0x04 float                   n.y   |  read as the first 4 of the 5 u32s
  +0x08 float                   n.z   |
  +0x0c float  split plane D         /
  +0x10 uint16 child A index          }  the 5th u32 — 0 = no child on that side
  +0x12 uint16 child B index          }
  +0x14 (disk: uint16 region index) → runtime pointer DAT_8c152514 + index*0x24
  ```

  The 6th on-disk `u16` is the region index; expanding it into a pointer is exactly why the record is 22 bytes on disk and 24 at runtime. **`childA == 0 || childB == 0` is the leaf test** — the tree is walked by `FUN_8c1162e8` with the same classification idiom the `.ACT` walkers use (`d = n·p + D` for both segment endpoints, `side` bits 1/2, `side == 3` → child A only, `side == 0` → child B only, straddle → clip at the plane and recurse both; verified from the opcodes at `0x8c116336`-`0x8c116398`, including `idx*0x18` as `shll; add; shll2; shll`).

  The node's `+0x14` region pointer aims at the **cell** records the `BSPG` handler (`FUN_8c0bbaa0`) allocates — `DAT_8c152514`, stride `0x24`. Their field table is in `todo.md` (77) and is not repeated here; the two fields that matter for a query are:

  ```
  +0x02 / +0x08   uint16 count / (count+1) entity pointers, last entry duplicated as a sentinel
  +0x14           head of a {object, next} linked list — the cell's live collidables
  ```

  Both `+0x08` and the separate static-light array at `+0x18`/`+0x1c` are filled from **the same** global entity-pointer array `_DAT_8c2d3030`, by index, from the file; they differ only in which indices the file lists and in the sentinel (`+0x08` has one, `+0x18` does not).

  `region+0x14` is the **collision broad phase**: `FUN_8c1162e8` walks the tree along the query segment, and at every leaf appends each listed object to the candidate array at `DAT_8c2e3518` (count `DAT_8c15251c`) if `obj[0] == 3 && obj[3] != 0 && *(s16*)(*(int*)(obj+4) + 0x30) != 0`, marking `obj[0x1e9] = 1` so an object spanning several cells is collected once (the flag is cleared again as `FUN_8c11658c`/`FUN_8c1166ac` pop the array). That candidate array is precisely the input to the dynamic phase described under "The two query dispatchers" above.

  **Levels without a `BSPT` tag get a degenerate substitute**, not a disabled system: `FUN_8c115eba` (called from `FUN_8c095274`, the gameplay-entry dispatcher) allocates one node with both children `0` and one cell whose `+0x02`/`+0x08` pair lists every `_DAT_8c2d3030` entity whose type byte is `0` — a single leaf covering the whole world. `FUN_8c115658` (from `FUN_8c0bc854`) is the corresponding reset.

  **Nuance on the leaf test (2026-08-13, `todo.md` (197)).** Three of the four tree walkers — `FUN_8c1162e8` (segment), `FUN_8c1156cc` (sphere insert), `FUN_8c116018` (sphere query) — use `childA == 0 || childB == 0`. The fourth, `FUN_8c012024` (single-point descent), instead loops on `*(u32*)(node + 0x10) != 0`, i.e. it treats a node as a leaf only when **both** children are zero. The two tests differ exactly on nodes with one child, so they are equivalent only if the exporter never emits one. **Measured against the corpus, it never does**: `tools/bspt_leaf_census.py` over all 91 `.ASW` files with a `BSPT` section finds 18381 nodes, **0** with exactly one child, 9236 leaves against 9145 internal nodes — a difference of exactly 91, i.e. `leaves == internal + 1` in *every single tree*, and every child index `< node_count`. The `BSPT` trees are strictly binary. Port note: either test reproduces the original on real data; only hand-authored or fuzzed trees can tell them apart.

  **`node+0x14` and `cell+0x14` are two different fields, and conflating them was a real open question.** `todo.md` (1038) flagged an "unresolved tension": `FUN_8c012024` returns `node[0x14]`, which was described elsewhere as "the leaf's collidable-list head" — a value that starts `NULL` — yet `FUN_8c012060` dereferences it with no null check. There is no tension. `node+0x14` is the **cell pointer** (`DAT_8c152514 + idx*0x24`, written unconditionally at load time by `FUN_8c0bc1ac`, therefore never null); `cell+0x14` is the **list head**. `FUN_8c1162e8` does both hops explicitly: `cell = *(u32*)(node + 0x14)` and then `for (p = *(u32**)(cell + 0x14); p; p = p[1])`. The offset collision is a coincidence of two unrelated structs.

  **Who fills `cell+0x14`, and who empties it.** The whole list is rebuilt from scratch every frame; nothing is ever unlinked individually.

  ```
  FUN_8c04d830 (per-frame world update)
    └─ FUN_8c0f1cc8
         ├─ FUN_8c115870()                      /* wipe: see below */
         └─ for each entry of the object registry _DAT_8c270df8 / _DAT_8c270dfc:
              type 3 and visible (obj[3] != 0):
                 FUN_8c1157e4(obj, obj+8, radius in fr4)
                   ├─ p = (m[0x0c], m[0x1c] + 10.0f, m[0x2c])     /* eye height DAT_8c115848 = 10.0f */
                   ├─ obj[0x1ac] = FUN_8c012024(p)                /* cache the containing cell */
                   └─ FUN_8c1156cc(root, obj, p.x, p.y, p.z, r)
              type 4 with obj[0x18] == 1:
                 FUN_8c1156cc(root, obj, obj[0x04], obj[0x08], obj[0x0c], obj[0x10])
  ```

  The radius is invisible in the decompile (it is a float argument) but explicit in the opcodes at `0x8c0f1cf8`: `mov.l @(4,r1),r2` / `fmov @(r0,r2),fr4` with `r0 = 12`, i.e. **`r = *(float*)(*(u32*)(obj + 4) + 0x0c)`** — per object, not a constant. That same descriptor at `obj+4` is what the broad phase's fourth admission test reads (`*(s16*)(sub + 0x30) != 0`) and what the narrow phase `FUN_8c042304` reads its own radius from (`sub + 0x0c`, its line 62). An object without this descriptor is invisible to collision entirely.

  `FUN_8c1156cc(node, object, x, y, z, r)` — integer args `r4`/`r5`, four floats in `fr4`-`fr7` — is a `void` sphere descent that recurses into whichever child(ren) the sphere overlaps (`-d < r` on one side, `d < r` on the other) and, at a leaf, **prepends** onto the cell's list:

  ```
  cell = *(u32*)(node + 0x14)
  slot = 0x8c2e945c + _DAT_8c2e9458 * 8      /* bump allocator, 8-byte {object, next} records */
  _DAT_8c2e9458++
  if (*(u16*)(cell + 0x06) == 0) {           /* not yet dirty this frame */
      *(u16*)(cell + 0x06) = 1
      *DAT_8c152518++ = cell                 /* dirty list, base &DAT_8c2e7518 */
  }
  slot[0] = object
  slot[1] = *(u32*)(cell + 0x14)
  *(u32*)(cell + 0x14) = slot
  ```

  This **names `cell+0x06`**, which `todo.md` (195) left open: it is the "already on this frame's dirty list" flag, not a traversal marker. It is a `u16`, and it lives on the cell, not on the node — `todo.md` (1036) attributed both it and the list head to "the leaf", i.e. to the node.

  `FUN_8c115870` is the wipe, and it is a bulk operation: `_DAT_8c2e9458 = 0` (the whole record pool is reclaimed at once), then for every cell on the dirty list `&DAT_8c2e7518 .. DAT_8c152518` clear `cell+0x14` and `cell+0x06`, then rewind `DAT_8c152518` to the base. `FUN_8c115854` (from `FUN_8c0954b4`) is the one-time init of the same two globals. `FUN_8c04e448` is a caller-less one-line wrapper around the wipe.

  Consequence for a port: `cell+0x14` is **frame-local scratch**, valid only between `FUN_8c0f1cc8`'s registration pass and the next frame's wipe. The cell's *static* contents (`+0x02`/`+0x08`, `+0x18`/`+0x1c`) come from the file and persist; the dynamic list does not. The same pass also writes `obj+0x1ac`, which the lighting gather (`FUN_8c0c7216`, `todo.md` (77)) reads — one per-frame cell lookup feeds both lighting and collision.
- **`GBSP`** (`FUN_8c0bc3c0`+`FUN_8c0bc294`): a DFS-serialized BSP tree — `u16 node_count`, then depth-first: `u16` flag `0xFFFF`=internal node (3×`u32`+`u16 left`+`u16 right`), anything else=leaf (flag=polygon count, then that many `u16` refs into the `BSPG` polygon array), then a `u16 count2`+`count2×10`-byte tail (purpose undecoded). Byte-exact on `E1_ANGELA_INDOOR.ASW` (1700 nodes, lands exactly on `EOF_`).

Implemented in `asw_loader.c`: `bspg_parse()`, `TAG_BSPT`/`TAG_GBSP` handlers, `render_bspg_geometry()`/`render_bspg_collision()`. Parsing and rendering are solved; collision *response* (character/world queries against the parsed tree) is a separate, later-solved system — see `AGENTS.md`'s BSP collision-query-engine writeup.

### `OBJS` — static-geometry/LOD placement block (real 27-entry tag table, index = case number)

**Renamed 2026-08-08: this section was headed `LGTS`.** That came from the wrong outer tag table
(see the correction under the ASW table above) — `FUN_8c0bade4` is case **4**, `OBJS`, and `LGTS`
is case 3, the genuine Light record. The block's own embedded string always said `StaticObject`,
and with the right outer tag the name now agrees with it instead of contradicting it: `OBJS` =
objects. Everything else in this section stands as written.

This block's own embedded error strings (`"ERROR: In World file!"`, `"In the StaticObject:"`) and its recovered tag table (found at `0x8c13d8c4`, 8 independent case-body cross-checks: `RADI`=a single float, `BBOX`=a 24-byte skip (2×`Vec3` min/max), `ALPA`=1 byte, `MATR`=a real `0x30`-byte 3×4 transform, `POS_`=a `Vec3`, `UVVE`=an 8-byte-per-entry UV array, `UVAN`=the shared `.AOA`/`.AMA` RLE-keyframe decoder called twice per entry, `ARGB`=a raw 4-byte-per-entry color array) confirm it's a **generic inline static-geometry-with-LOD block**, sharing most of the AOB/SubObject 27-tag geometry vocabulary plus a real LOD/instance-specific cluster:

`INMA`, `INOB`, `LODM`, `LODO`, `NAME`, `GNDO`, `RADI`, `BBOX`, `OBLI`, `ALPA`, `2DOB`, `MATR`, `POS_`, `UVVE`, `UVAN`, `ARGB`, `NVER`, `NOLK`, `POIN`, `SURF`, `SURS`, `OBJE`, `LMAP`, `ASLF`, `COLA`, `VALP`, `VISA`

`LODM`/`LODO` match this project's own already-known LOD naming (from the separate FactoryArea LOD investigation); `LMAP` is a real lightmap reference — the likely true source of any "lighting" impression, distinct from `LGTS`'s dynamic Light records.

#### All 27 payloads (2026-08-08) — the remaining 19 cases read

The sentence above used to end "most of the 27 sub-cases beyond the 8 cross-checked above are
unread". They have now been read off `FUN_8c0bade4` directly. The runtime record is `0x54` bytes
and is registered into the shared `&DAT_8c2d3030` object array.

| # | Tag | On-disk payload |
|---|---|---|
| 0 | `INMA` | **none** — sets the record's mode byte (`+0x06`) to 1 |
| 1 | `INOB` | `u16` (gelesen, verworfen) — sets the mode byte to 2 |

**Was das Modusbyte bedeutet (424).** Es gibt genau **drei** Leser im ganzen Abbild
(`mov.b @(6,Rm),R0`, 17 Vorkommen, davon 3 im Objektbereich):

* `FUN_8c0c503c` (2×, die LOD-Auswahl): `if (mode != 0)` → die Position steckt in einer **Matrix
  hinter `+0x08`** und wird bei `+0x0c/+0x1c/+0x2c` gelesen (Spaltenabstand `0x10`); bei `mode == 0`
  steht sie **direkt im Satz** bei `+0x0c/+0x10/+0x14`. Das Byte unterscheidet also `MATR` von
  `POS_` — passend zu den Namen `INMA` („inline matrix") und `INOB`.
* `FUN_8c0bc854` (1×, der Nachlauf nach dem Laden): `if (mode == 2)` → **überspringen**. Nur `INOB`
  ist von der UV-Nullung ausgenommen (423).

Der Port trifft dieselbe Unterscheidung unabhängig über `OBJ_FLAG_USE_WORLD_MATRIX`, das genau für
`INMA`/`INOB`-Objekte gesetzt wird.
| 2 | `LODM` | `u16 count` + `count × f32` — the LOD **switch-distance table**. **Korrigiert (419): die Werte werden NICHT quadriert, sondern mit 100.0 multipliziert** (Literal `0x8c0bb234`); eine `0.0` wird vorher durch `0.001` ersetzt. Also `v = (v == 0 ? 0.001 : v) * 100`. Allocates a parallel `count`-entry pointer array whose slot 0 is the object itself. **Verbraucher (420): `FUN_8c0c503c`** — vergleicht die **Tiefe im Kameraraum** (422): `FUN_8c0cd442(&p, &p, DAT_8c148848 + 0x30)` transformiert die Objektposition an Ort und Stelle in den Kameraraum, und verglichen wird danach nur deren **Z-Komponente** — also eine vorzeichenbehaftete Tiefe entlang der Blickachse, keine euklidische Entfernung und läuft über die Tabelle, bis ein Schwellwert größer als der Abstand ist. **Das Vorzeichen ist ein Modus, kein Wachposten**: ein positiver Eintrag wird direkt verglichen, ein negativer als **Bruchteil einer globalen Bezugsentfernung** gelesen (421):

* `f > 0`: Schwelle = `f` (also der Dateiwert × 100 aus dem Lader), direkt gegen den Abstand
* `f < 0`: Schwelle = `−f × _DAT_8c23fcc0 × 0.01` — das `×0.01` hebt das `×100` des Laders auf, es bleibt `|Dateiwert| × Bezugsentfernung`

`_DAT_8c23fcc0` wird in `FUN_8c04d58c` gesetzt: **8000.0**, und **20000.0** im Level `"S69_DN"` (Literalvergleich über `FUN_8c1247c0`). Ein Dateiwert `−1` heißt also „genau die Bezugsentfernung", `−1/3, −2/3, −1` sind 2667/5333/8000 Einheiten |
| 3 | `LODO` | `u16 registry_index` + `u16 lod_level` — resolves `registry_index` against the same `&DAT_8c2d3030` array and copies that object's `+3` byte (its `ALPA` value) |
| 4 | `NAME` | `u16 len` + bytes — read into a stack scratch and **discarded**; a placed static object keeps no name at runtime (the scratch is reused only to name the object in the error message) |
| 5 | `GNDO` | **none** — a flag |
| 6 | `RADI` | 4 bytes (bounding-sphere radius) |
| 7 | `BBOX` | 24 bytes, **skipped** by a relative seek — read past, never stored |
| 8 | `OBLI` | none (accepted, no body) |
| 9 | `ALPA` | 1 byte |
| 10 | `2DOB` | sub-reader `FUN_8c0b880c` |
| 11 | `MATR` | 48 bytes (3×4 matrix); the position is extracted out of it into `+0xc` |
| 12 | `POS_` | 12 bytes (3 floats) |
| 13 | `UVVE` | `u16 count` + `count × 8` bytes (2 floats per UV) |
| 14 | `UVAN` | a `0x18` record: `u16 count`, `u16`, then per entry **two** RLE keyframe streams via the shared `FUN_8c0bcdd0` — the U and V channels |
| 15 | `ARGB` | `u16 count` + `count × 4` bytes |
| 16 | `NVER` | none (accepted, no body) |
| 17 | `NOLK` | none (accepted, no body) |
| 18 | `POIN` | `u16 count` + the shared `FUN_8c0b8a06` reader → `count × 12` |
| 19 | `SURF` | `u16 count`; allocates `count << 4` and resets the surface-slot counter |
| 20 | `SURS` | sub-reader `FUN_8c0b8f2e(record, slot++, …)` — one surface per occurrence |
| 21 | `OBJE` | terminator |
| 22 | `LMAP` | sub-reader `FUN_8c0b9790` |
| 23 | `ASLF` | **no case exists** — index `0x17` falls through to `default`, the fatal `"ERROR: In World file! … In the StaticObject:"` handler. A dead entry in the string table; consistent with its **0** occurrences in the corpus |
| 24 | `COLA` | a `0xf8` record: 7 `u16` header fields plus one more `u16`, then `count` (from the record's own first field) × 3 parallel `u16` arrays capped at 16 entries each, then a `(count+1) × field₁` array of `u32`. **Der `u32`-Nachspann sind ARGB-Farben, und `field₁` ist exakt die `ARGB`-Gesamtzahl desselben Objekts — also `count+1` vollständige Alternativfassungen seiner Farbtabelle (gemessen 114 von 114, siehe unten).** |
| 25 | `VALP` | none (accepted, no body) |
| 26 | `VISA` | a `0x10` record: `u16 len` + `len` bytes |

#### CLOSED — the three sub-readers read, and the whole format walks byte-exactly

The paragraph that stood here said a byte-exact whole-block walk was not yet possible because
`2DOB`, `SURS` and `LMAP` were gated behind unread sub-readers. All three have now been read, and
with them the format is complete: **47 017 of 47 017 real `OBJS` blocks parse to their own `OBJE`
terminator with zero failures** across the 72 unique `.ASW` files. (`OBJS` matches 47 018 times as
a byte string; the extra one is a coincidental hit inside float data in `BEACHAREA.ASW` at
`0x3e46cd`, not tag-aligned.)

#### Der Port las diese Tabelle bis 2026-08-26 nicht (Nachtrag (395))

Die Tabelle darüber war seit dem 2026-08-08 vollständig — `src/asw_loader.c` folgte ihr aber an
fünf Stellen nicht, und keine davon meldete sich:

| Tag | ROM (siehe oben) | was der Port tat |
|---|---|---|
| `LMAP` | Unterleser `FUN_8c0b9790`, variabel lang | `2 + count × 8` — geraten, nie ROM-belegt |
| `INOB` | **ein `u16`**, dann läuft dieselbe Tag-Schleife weiter | las den `u16` als **Bytezahl** und sprang so weit |
| `COLA` | `16 + N×6 + (N+1)×A×4` Byte | pauschal 4 Byte |
| `UVAN` | `u16 C`, `u16`, `C×u16`, dann `2C` RLE-Kanäle | **kein Fall** — Abbruch des Inline-Lesers |
| `ADDI` / `NFOG` / `MIMA` | 0 / 0 / 2 Byte (`SURS`-Tabelle `0x8c13d674`) | **kein Fall** — Abbruch des Inline-Lesers |

Alle fünf für sich wären kleine Versätze. Zusammen mit einem **Verstärker** wurden sie groß: nach
einem Abbruch lief die äußere Schleife von `asw_load` in **4-Byte-Schritten** weiter über die
Nutzdaten. Marken, die nicht zufällig auf diesem Raster lagen, verfehlte sie **alle** — in
`E2_GASSTATION.ASW` hing die erste verlorene `OBJS` auf Offset ≡ 3 (mod 4), während die Schleife
auf ≡ 2 lief. Ein einziger falscher Tag kostete so bis zu 21 KB Strom am Stück.

Dazu ein Fehler, der nicht in dieser Tabelle steht, weil er den Port allein betrifft: bei
`SIND`/`POIN`/`UVVE` kappte der Leser die **deklarierte Anzahl** an den Puffergrenzen
(`AOB_MAX_INDICES` usw.) und lief nur so weit — die Kappung veränderte also den *Offset*. Bei
vollem Indexfeld blieb der Leser mitten im Strom stehen (`E2_HQ_3.ASW`, `SIND` bei `0x89b7a`:
298 angemeldet, 109 verbraucht). Gekappt wird jetzt nur noch das Speichern.

**Korpusweit bestätigt (402).** Die Stichprobe unten wurde später auf **alle 81 cd1-Archive**
ausgedehnt (`tools/asw_walk_sweep.sh`): **62 Archive tragen eine `.ASW`, 61 davon sauber, 0 Blindlaufstrecken,
0 fehlende Marken** — bis auf einen einzigen Treffer in `BEACHAREA` bei `0x3e46cd`, und das ist genau der in
diesem Dokument seit dem 2026-08-08 vermerkte *zufällige* `OBJS`-Bytetreffer innerhalb von
Fließkommadaten (Offset ≡ 1 mod 4, also nicht tag-ausgerichtet). Die Probe hat ihn unabhängig
wiedergefunden, ohne diese Notiz zu kennen. Zwei weitere Tags mussten dafür nachgetragen werden:
`FILT` verbraucht eine **geschachtelte FourCC** (12× `NONE` gegen 51 929× `BILI` im Korpus — der
Port hatte `BILI` zufällig als eigenes Leertag behandelt und brach bei `NONE` ab), und `VISA`
(`u16 len` + `len` Byte, im Korpus 2×, beide mit Länge 0) fehlte ganz. Die restlichen 19 Archive
enthalten nachgeprüft **keine** `.ASW` (Helden-, Gegner-, Lizenz- und Menüarchive: `.AOB` + `.PVR`,
kein Level).

Gemessen an sieben `.ASW`, jeweils Register-Einträge gegen einen unabhängigen Bytescan derselben
Datei:

| Datei | vorher | nachher | im Bytestrom |
|---|---|---|---|
| `E2_GASSTATION` | 235 | **404** | 404 |
| `E2_HQ_1` | — | **291** | 291 |
| `E2_HQ_2` | 234 | **390** | 390 |
| `E2_HQ_3` | 330 | **691** | 691 |
| `E2_HQ_4` | — | **245** | 245 |
| `E3_MALL_GARAGE` | — | **638** | 638 |
| `E3_HQ_1` | — | **190** | 190 |

Damit stimmt auch der Indexraum aus dem `GBSP`-Nachspann (siehe dort): der größte Objektindex der
Bodendreiecke liegt in jeder der sieben Dateien innerhalb des Registers und berührt dessen Grenze.

**`COLA` und `UVAN` stehen genauso in `.AOB`** (Nachtrag (404)). Beide Längenrechnungen gelten dort
unverändert — nachgerechnet an sechs Dateien aus vier Archiven, jede endet exakt auf derselben
Folgemarke wie in `.ASW` (`POIN` nach `COLA`, `ARGB` nach `UVAN`). Sie waren im `.AOB`-Leser die
**einzige** verbliebene Lücke: `tools/aob_walk.c` maß vorher 823 408 übersprungene Bytes in 1362 von
10 443 Dateien (2,8 %), danach **0 von 29 090 327 Byte in 0 Dateien**. Die Rechnungen leben deshalb
jetzt in `aob_loader.c` (`aob_skip_cola`/`aob_skip_uvan`) und werden von beiden Ladern benutzt.

**`COLA` ist eine Farbzustands-Tabelle, keine Kollisionsdaten** (Nachtrag (397)). Der `(count+1) ×
field₁` große `u32`-Nachspann trägt durchweg ARGB-Werte mit konstantem Alpha `0xff`
(`ff191919` neben `fffeefc0`, `ff040406` neben `ffffffff` — Licht an / Licht aus). Und `field₁`
ist keine freie Schrittweite, sondern **die Gesamtzahl der `ARGB`-Einträge desselben Objekts**:

| Datei | Objekte mit `COLA` | davon `field₁` == ARGB-Gesamt | davon **auch** mit `LMAP` |
|---|---|---|---|
| `E2_GASSTATION` | 7 | 7 | 0 |
| `E2_HQ_3` | 101 | 101 | 48 |
| `E2_HQ_2` | 0 | 0 | 0 |
| `E3_MALL_GARAGE` | 6 | 6 | 0 |

114 von 114, `field₁` von 1 bis 183, kein Gegenbeispiel. `count` ist durch die drei parallelen
u16-Felder (je 16 Slots) auf 16 begrenzt und innerhalb einer Datei konstant (14 und 2 bzw. 10).
Eine naheliegende zweite Vermutung — `COLA` und `LMAP` schlössen einander aus — ist **widerlegt**:
in `E2_HQ_3` tragen 48 der 101 beides.

Reichweite: gemessen ist der `COLA`-Fall des Statikobjekt-Verteilers (`FUN_8c0bade4` Fall 0x18).
`FUN_8c0bdd40` Fall 0x19 (BSPG-Unterobjekte) hat dasselbe Byte-Layout, ist aber nicht vermessen.
**Nachtrag (398): der Leser ist `FUN_8c1147f0(ziel, cola, stufe)`** —
`for (i = 0; i < cola->A; i++) ziel[i] = zeilen[(stufe+1)*A + i];`, wobei `ziel` das Live-ARGB-Feld
des Objekts (`obj+0x2c`, Länge `obj+0x20`) ist. `field₁ == ARGB-Zahl` ist damit nicht nur gemessen,
sondern vom ROM vorausgesetzt. Ausgelöst wird die Kopie von `FUN_8c11483e` (API[503]
`broadcast_blend_frame`, ohne Id-Filter); der id-gefilterte Weg `FUN_8c114b42` (API[424]) setzt nur
Buchhaltungsfelder und kopiert **nicht**. Der Port liest die Tafel seit (398) mit und wendet sie über
`asw_apply_color_state()` an.

**`2DOB`** (`FUN_8c0b880c`) — `u16`; if it is non-zero, one more `u16` whose low byte is kept.
2 or 4 bytes.

**`SURS`** (`FUN_8c0b8f2e`) — one surface, with its **own 15-entry tag table at `0x8c13d674`**:

| Tag | Payload |
|---|---|
| `ENVM` / `ENVS` | 1 byte; sets the object's env-map mode to 1 (sphere) or 2 (planar) |
| `FILT` | one nested FourCC (4 bytes), matched against a 2-entry table; contributes a flag bit |
| `MIMA` | 2 bytes |
| `ADDI` | none — sets flag `0x10` |
| `TEXT` | `u16 len` + name |
| `TEXA` | `u16 len` + name, `u16 frame_count`, then per frame `u16 len` + name, then `u16 k` + 1 byte + `(k+1)×2` skipped |
| `IILI`, `CURI`, `IMLI` | **no case exists** — they fall into the fatal `"ERROR: A Face didn't have a material in object: "` handler; absent from the corpus |
| `COLO` | none |
| `SURE` | terminator — 49 302 of them, exactly one per `SURS` |
| `SLEN` | `u16 count` + `count` bytes (one byte per strip) |
| `SIND` | `u16 count` + `count×3` `u16` |
| `NFOG` | none — sets flag `0x40` |

This is the **same surface grammar as `.AOB`'s `SURF`** — same tags, same payloads, same helper
calls — read by a near-duplicate function with different struct offsets.

**`LMAP`** (`FUN_8c0b9790`) — a real lightmap block. `u16 count`, then per entry:
4 floats, 2 × `Vec3`, `u16 n_strips` + `n_strips` bytes (per-strip lengths), then
`sum(strip_lengths) × 3` `u16`, then `u16 n_idx` + `n_idx` `u16`. At load the three `u16` of each
vertex triple are shifted `<<4`, `<<3`, `<<2` and the index array is multiplied by 12 — the same
"index × element stride = byte offset" convention `SIND` uses, so lightmap geometry is encoded
exactly like ordinary geometry.

#### The `SURF` two-table ambiguity is now settled on both sides

`0x8c13d674` and `0x8c13d6e8` hold the same 15 tag strings in **different order**, and this doc
has carried a standing warning to pick the right one via the literal inside the using function.
Both are now attributed, so there is nothing left to pick:

| Table | Order of the first five | Used by | Literal at |
|---|---|---|---|
| `0x8c13d674` | `ENVM ENVS FILT MIMA ADDI` | `FUN_8c0b8f2e` — `.ASW` `OBJS`/`SURS` | `0x8c0b8fc8` |
| `0x8c13d6e8` | `MIMA ADDI ENVM ENVS FILT` | `FUN_8c0b935c` — `.AOB` `SURF` | `0x8c0b93f8` |

Entries 5–14 are identical; only the first five are permuted. Each function's case bodies match
its own table and contradict the other: in `FUN_8c0b8f2e` case 0 reads a byte and sets env-map
mode 1 (`ENVM`), while in `FUN_8c0b935c` case 0 reads two bytes (`MIMA`) and cases 2/3 are the
env-map pair. Reading either switch against the wrong table renames the five most common surface
tags — silently, and plausibly.

Not implemented on this port.

### `WROA`/`TL2W`-`TL4W`/`ROAS` — road/traffic-light network (implemented, confirmed end-to-end including runtime effect)

`TL2W`/`TL3W`/`TL4W` immediately precede `WROA` in every real file. `WROA` reads a `u16` node count; `ROAS` (own literal error string, `"ERROR: Reading Roads in Static w..."`) is a separately repeated top-level tag, one per node: `u16` flag, then (if nonzero) a 29-byte fixed header (fields undecoded) followed by a repeating sub-tag loop — `POIN`(points)/`2BOX`(a real bounding box)/`ROAE`(terminator). Verified against all 578 real road nodes across all 18 real `WROA`-bearing `.ASW` files, zero parse failures (**that count does not reproduce — see the follow-up below; the layout does**). `TL2W`/`TL3W`/`TL4W` share one function (`FUN_8c0ba718`, mode 0/1/2) reading 2/3/4 lane-index arrays per junction. **Runtime effect confirmed**: `FUN_8c0f1020` is a real per-frame traffic-light phase controller — 3 independent ~2-second countdown timers advancing per-junction phase, toggling an "open"/"closed" byte per road node. Implemented: `RoasNode`/`RoasData`/`roas_parse_node()` in `asw_loader.c`.

#### Follow-up (2026-08-08) — the 29-byte header decoded, and two numbers corrected

`WROA`'s handler (`FUN_8c0bc854` case 10) allocates `count × 0x6c`, so a runtime road node is
**108 bytes**; `ROAS` (case 14) hands slot `n × 0x6c` to the reader and increments `n`.

`ROAS` owns a **3-entry tag table at `0x8c13d888`** (`POIN 2BOX ROAE`), which is how
`FUN_8c0ba8d8` was tied to it (`tools/find_tag_tables.py`, then a literal-pool search for the
table address). The header is not opaque; the reader's field-by-field destinations give it:

| On-disk | Size | Runtime offset | Meaning |
|---|---|---|---|
| leading | `u16` | — | gates the rest of the read; **constant `24` in all 335 real nodes** |
| 1 | `u8` | `+0x24` | **lane count** (1 or 2) -- bounds the post-read summary loop; lateral offset `(lane-(n-1)/2)*width` (FUN_8c0391fc, todo 1201) |
| 2–6 | 5 × `u16` | `+0x26`…`+0x2e` | `+0x26` **lane width**; `+0x2e` base speed (50 on all measured roads, todo 890); others undecoded |
| 7–9 | 3 × `u8` | `+0x30`…`+0x32` | **traffic light**: `+0x30` has light, `+0x31` junction type = phase group (u16 at 0x8c2dfd7c), `+0x32` this road's green phase (FUN_8c03ae0a / FUN_8c0f1020, todo 1202) |
| 10–24 | 15 × `u8` | `+0x5c`…`+0x6a` | **5 slots × 3 bytes**, each slot written back-to-front (`+2`, `+1`, `+0`) |

After the read, the ROM loops `i < header[0]` over those slots and ORs each of the three bytes
into three separate node-level flags (`+0x33`, `+0x1a`, `+0x35`), then stores how many of the
three ended up set at `+0x1b`. So the 15 bytes are 5 slots of 3 independent per-slot categories,
and `header[0]` is how many slots participate in the summary — **not** how many carry data: the
slots past `header[0]` are non-zero in 893 cases across the corpus, so all 5 are always written.

Two corrections to the paragraph above:

- **The leading `u16` is not a boolean.** It is `24` in every one of the 335 nodes. The port's
  `roas_parse_node()` treats it as a "has data" flag and skips the whole record when it is `0` —
  behaviourally identical on all real data, but that branch has never once been taken, so it is
  untested rather than confirmed. Left as is; noting it so nobody reads the branch as evidence.
- **"578 nodes across 18 files" does not reproduce.** Counting `WROA`'s own `u16` gives **349**
  nodes in **15** `.ASW` files as they sit on disk, and **335** in **8** after deduplicating by
  SHA-1 (the same level ships in several archives). Cross-check: `WROA`'s declared count equals
  the number of following `ROAS` blocks in **all 91** files, with zero mismatches, and the counts
  sum to exactly 349 — so 349/335 is what this corpus contains. The *layout* is unaffected and is
  independently re-confirmed here: a 31-byte preamble parses 349/349 blocks byte-exactly, while
  29, 30 and 32 each fail all 349.

_Corpus note: "the corpus" here is every `.ASW` on disk under `assets/`, which is the union of
both discs (72 unique names = 47 cd1 + 40 cd2 − 15 shared), not cd1 alone._

### `WPED` — pedestrian patrol paths

Real, non-trivial payload (`FUN_8c0ba7ac`): `path_count`(`u16`), then per path `type`(`u16`) + a 2nd `u16` + a literal `POIN` marker + `point_count`(`u16`) + `point_count×12` bytes (shared `x,y,z` float reader). Every point has `Y=0.0` exactly — 2D ground-path waypoints, height sampled from collision at runtime. Confirmed real data in 7 real levels (`BEACHAREA`/`FACTORYAREA` variants), matching the only levels that call `API[103]`/`init_pedestrian_crowd` from script. Not yet implemented on this port (currently silently discarded).

### `WSND` — world ambient sound-source placement

Real list (`FUN_8c0bc488`, own embedded error strings `"Error reading soundsource!"`/`"Missing sample in world file!"`): per entry, a name string + 6 more 4-byte fields + a trailing `Vec3` (plausibly world position). Registers each entry directly into this project's already-extensively-documented sound-emitter pool — via `FUN_8c0d468a`/`API[370]`'s target for `.SEQ`-extension names, or `FUN_8c0d4294`/`API[368]`'s target otherwise — closing a real gap: level-placed ambient sounds come from the level's own `.ASW` file at load time, not a separate system. Not implemented on this port.

### `HPL_`/`HPS_` — helper points

`HPS_` (`FUN_8c0ba3ec`) is a real, named "Helper Point List" format (own string `"ERROR: Reading Helper Point List..."`): a nested 7-entry sub-tag loop building named records. Not implemented on this port.

**Sub-tag names recovered 2026-08-07** via `tools/find_tag_tables.py` — the 7-entry table is at `0x8c13d828`:

```
NAME  XVEC  YVEC  ZVEC  POSI  ANGL  HPE_
```

**Correction — the record is a named oriented transform, not "up to 5 `Vec3` points".** The five 12-byte reads land at fixed offsets and the names say what they are:

```c
struct HelperPoint {          /* 64 bytes */
    char *name;               /* +0   NAME: u16 len + that many bytes  */
    float x_axis[3];          /* +4   XVEC \                           */
    float y_axis[3];          /* +16  YVEC  >  orientation basis       */
    float z_axis[3];          /* +28  ZVEC /                           */
    float position[3];        /* +40  POSI                             */
    float angles[3];          /* +52  ANGL  (Euler, redundant with the basis) */
};                            /*      HPE_  ends the record            */
```

The earlier "5 `Vec3` points" reading counted the right number of 12-byte fields and guessed wrong about all of them: three are basis vectors, one is a position, one is an Euler triple. That makes `HPS_` a list of **named oriented anchors** — the shape a level editor exports for dummy/helper objects — rather than a point cloud.

**The 64-byte size is confirmed independently of the field walk.** `HPL_`'s handler calls `FUN_8c0a8380(count)`, which allocates `count << 6`, and each record comes from the bump allocator `FUN_8c0a8368()`, which advances by exactly `0x40`. `4 + 5*12 = 64` — the allocator stride and the field layout agree without either being derived from the other.

**Correction — `HPL_` is the record count, not "plausibly a link/index".** It pre-sizes the pool above; the `HPS_` chunks that follow fill it, one chunk per record.

**Corpus: the entire system is inert in shipped content.** `HPL_` is present in **91 of 91** `.ASW` files and its `u16` is **`0` in all 91**. `HPS_`, `XVEC`, `YVEC`, `ZVEC` and `HPE_` appear in **no** level file at all. So `FUN_8c0a8380(0)` allocates zero bytes and no record is ever built — a complete, working subsystem with no data behind it, the same pattern as `.ACM`'s `CTRT`/`RTRK` track and the CheapShadow projector. That also retires the section's open question ("camera helpers? AI reference points? level-editor markers?") as unanswerable from shipped data: whatever they were for, the levels carry none.

### `BSPX` — per-region light-index list

`FUN_8c0bc0f8`: `u16` count, then that many `u16` indices into the same registered-Light array `SUNL` populates, copied into a new per-region array with a duplicated-last-entry sentinel. Reads as a classic light-linking/PVS optimization (which lights affect which BSP region). Not implemented on this port.

## ASLF — the object type's script list, and how prop scripts start (2026-08-19)

Every `.AOB` in this game is an **Object-container** file, not bare geometry: all 10443 shipped
files carry `DYNA`/`TREE`/`VERS`/`RADI`/`PSLI`/`COLI`/`LGLI`/`EOF_`. Case `0xf` of that container's
17-tag table is `ASLF`, previously recorded as *"not confidently decoded, but the case body reads a
variable-length string array"*. It is the **script list of the object type**, and it is the reason
the game's prop scripts run at all.

**On disk** (verified byte-for-byte against `GRENADE.AOB`):

```
"ASLF"  u16 count
        count x { u16 len; char[len] }      len INCLUDES the trailing NUL
```

`GRENADE.AOB`: `count=1, len=12, "DSO_Grenade\0"`.

**Corpus** (measured, not assumed): **348** of the 10443 files carry an `ASLF`; the count is
exactly **1** in every one of them; the longest name is 26 bytes; there are **66** distinct script
names. The heaviest users are `GRENADE`/`MINE`/`DECOY` (68 files each) and the `DSO_*` props.

### The runtime chain

Three functions, each confirmed by disassembly:

1. **`FUN_8c0ceab8(name)`** builds `<base>\script\<name>.asb` and instantiates it, reusing a parsed
   **template** when one exists. Its own error strings name the system: `"Too many scripts. Increase
   MAX_SCRIPTS in ScriptList.c"` and `"Too many script templates. Increase MAX_SCRIPT_TEMPLATES"`.
   Limits: **32 templates, 128 instances**.
2. **`FUN_8c09934a`** — the generic spawner — calls it at `0x8c099d5c`, reading the count from
   `obj+0x1e0` and the name array from `desc+0x58`, and storing each instance into `obj+0x18c`.
   Those two descriptor fields are exactly what `ASLF` fills (`+0x54` count, `+0x58` array).
   **So a prop does not need a script to call `link_script` — its TYPE names the scripts and the
   spawn wires them.**
3. Immediately after, at `0x8c099d60`..`0x8c099d78`, the spawner **dispatches event 1 with the
   object as arg0**:

```
mov.l r0,@r8          ; instance -> linked_scripts[i]
mov   #1,r5           ; event = 1
mov.l @(32,r15),r6    ; arg0  = the object
jsr   FUN_8c0dc278    ; dispatch(script, event, arg0, arg1)
```

That is how a prop script learns which object it belongs to: `DSO_BARREL.ASB`'s first three
instructions are `EVENT_ARG 0; ADDR_A 32; STORE`. `arg1` is the type descriptor on the DC.

### Ported

`src/aob_loader.c` parses `ASLF` into `AOBModel.script_names[]`; `src/agd_loader.c` loads each named
script at DYNO spawn time and dispatches event 1 with the object handle.

**One instance per object, not one per script.** Sharing is not a small divergence: `S22_GS` spawns
41 props whose type names `DSO_Gas_Bike2`, and dispatching the spawn event into one shared instance
41 times resets its PC mid-run — **11,795,977 executed `CALL_API` in 14 seconds against 423** with
the dispatch disabled. `asb_load_script_instance()` therefore creates a fresh instance per object.
This port has no template/instance split, so an instance is a full load: more memory than the DC
uses, same semantics.

**Why this matters beyond the props**: 43.9 % of the corpus's `CALL_API` sites (14716 of 33518) live
in scripts that are not level scripts. Before this, none of them ran here.

### What an instance shares with its template (2026-09-13, todo.md (636))

`FUN_8c0ce51a(instance, path)` is the loader behind `FUN_8c0ceab8`. Its second half — taken when
`instance+0xa5` (the template index) is not `-1` — builds the instance **from the template record**
field by field, and the pattern is unambiguous:

```
[0]  instr_count      copied
[1]  instr_buf        POINTER copied            shared
[2]  path             POINTER copied            shared
[3]  data1_size       copied
[4]  data1 (ADDR_A)   ALLOCATED + memcpy'd      per instance   (FUN_8c011f62)
[5]  data2_size       copied
[6]  data2 (ADDR_B)   POINTER copied            shared
[7]  jumptable        POINTER copied            shared
[0x29] jumptable_count copied
[8]  pc = instr_buf;  [9] = [10] = 0
```

So **`ADDR_B` is class-static storage and `ADDR_A` is per-instance storage**, and the prop scripts
are written for exactly that. `DSO_XMUSTCAN.ASB` opens with `ADDR_B 100` as a "class initialised"
guard around its rigid-body definition (`API[110]`..`[113]`, `[123]`) and its five `Coke_Can`
sound handles, and keeps only its own object (`ADDR_A 0`) per instance; `DECOY.ASB` does the same
with `ADDR_B 64` around three `Shell*` handles. With a private data2 per instance the guard never
holds: eight cans made eight rigid-body definitions, two past the DC's own `MAX 6`.

**Ported**: `asb_manager_load()` re-points a new instance's `frame_b` at the first loaded copy's
block (matched by base name and instruction count). Measured on `S22_GS`: one definition for
eight worlds, and the per-class loads (`load_object_type_anim`, `load_lightmap`) happen once
instead of once per prop. And `API[14]`/`spawn_object` now attaches the type's `ASLF` scripts too —
`FUN_8c09934a` is the one constructor behind both spawn paths, and the eight cans are script-spawned.

## LGTS inside a `.AOB` — model-carried lights (2026-08-19)

The same `LGTS` block the `.ASW` loader already parses also appears inside models: **108 files, 115
blocks, at most 8 in one file**. Only 13 distinct models carry any — the explosion flashes
(`GRENADEEXPLOSIONLIGHT` ×68, `DSO_BARREL_EXPLOSION_LIGHT`, `FUELPUMPEXPLOSIONLIGHT`), `CHECKPOINT`,
the VR door lights, two spotlights. Block format is identical to the `.ASW`'s, so
`lgts_parse_block()` is shared rather than duplicated.

These are what `API[504]` registers into the engine's **32-slot** runtime static-light table (the cap
is the ROM's own: `FUN_8c0c7216` errors with `"ERROR: More then 32 statics lig[hts]"`) and `API[505]`
removes again. Both are wired in this port, and `lighting.c` runs the registered lights through the
same attenuation kernel and four-light cap as the level's own.

**A trap worth recording**: these FX models are ~325 bytes and contain *no geometry at all*, so
`aob_load()` correctly refuses them — the light data has to be read straight out of the archive
entry. And the object's name is the archive path in mixed case while the entry is upper case, so it
resolves by **suffix**, like every other name lookup here.

## AAD — Animation Sequence manifest (`ASEQ`, newly discovered, resolves a previously "tentative" ASB API)

A previously entirely undocumented, standalone per-object-type file format — real files exist under `assets/**/OBJECT/**/*.AAD` (42 found), named after the object/character they belong to: `ENEMY_FAT.AAD`, `ENEMY_NORMAL.AAD`, `FODDER.AAD`, `DOCKWORKER.AAD`, `BIKE.AAD` (Jack's bike), `GATEBOM_BA.AAD` (a scripted gate/bomb prop), etc. The real loader is `FUN_8c0209a8` (195 lines), confirmed via its own path-building code referencing the real `.aad` extension string and 3 own embedded error strings: `"Error: Invalid lod level!"`, `"Error: Not an 'Animation Sequnce'..."` (a genuine developer typo, "Sequnce" — confirming the magic `ASEQ` really does mean **A**nimation **SEQ**uence), `"Error: Unknown label in 'Animati[on Sequence]'..."`.

**Resolves a previously-tentative ASB API finding.** `API[82]` (`FUN_8c022574`→`FUN_8c0209a8`) was already ground-truthed structurally in an earlier session (200 real corpus call sites — among the most-used previously-unlabeled stubs found) but left labeled `load_object_lod_subresource (tentative)`, with the file extension itself unresolved (`"Object\<name2><name1>.???"` in that entry's own comment) and "the exact real-world purpose... wasn't pinned down with confidence." Both are now closed: the extension is `.aad`, and the real purpose is loading a named **animation-clip manifest** for an object type (optionally LOD-specific, via the object-type descriptor's `+0x4c` LOD-variant array, same mechanism `API[88]` uses) — not a generic "LOD subresource."

**Real 5-entry tag table**, recovered from the ROM literal pool at `0x8c1327dc` (anchored on the confirmed `ASEQ` magic at index 0), matching `FUN_8c0209a8`'s 5-case dispatch exactly:

| Tag | Case body |
|---|---|
| `ASEQ` | opens the manifest — initializes a generic name queue (the confirmed generic queue-init primitive, `FUN_8c070b18`) |
| `NUMA` | **"NUMber of Animations"** — `u16` count, then that many length-prefixed clip-name strings (`u16 len` + `len` raw bytes, null-terminated on read), each pushed onto the queue from `ASEQ`'s case |
| `STAT` | a `u16`-count array of **16-byte-stride** per-clip records — **confirmed, not speculated, to be the animation blend-graph pathfinder's (`FUN_8c0204e8`) real data source**: that function computes `entry_base = **(object_type+4)+0x44) + node_index*0x10` (16 bytes/entry, exact match), and reads a `u16` flags field at `+0` (bits `&1`/`&4`/`&8` tested), a `u16` "list B" length at `+6` with its `u32` array pointer at `+0xc`, and a `u16` "list A" length at `+4` with its `u32` array pointer at `+8` — matching `STAT`'s own on-disk per-entry shape exactly (`u16` flags/pad + `u16` lenA + `u16` lenB + `u32` lenA-array-ptr + `u32` lenB-array-ptr). Reads as a real, bidirectional animation-state adjacency graph (2 parallel edge-lists per node) that `FUN_8c0204e8` performs breadth-first-style traversal over to find a transition route between 2 named clip indices |
| `EVNT` | **"EVeNTs" — a per-clip animation event-marker timeline** (corrected 2026-08-07, see below). On disk: `u16 n_entries`, then `n_entries × { u16 clip_index, u16 pair_count, pair_count × (s16 marker_id, s16 frame) }`; the loader allocates one pointer slot per `NUMA` clip, leaves clips with no entry at `NULL`, and appends its own `0xffff` sentinel after each list. A negative `frame` is a placeholder the loader resolves post-parse to **the owning clip's own length − 1** (`clipset->clips[clip] + 10`), i.e. "fire at this clip's last frame". Optional — only 6 of 56 real files carry an `EVNT` block at all. |

**`EVNT` — corrected 2026-08-07, and the correction reinstates a reading this section had itself retracted.** The text here used to call `EVNT` a "per-clip transition/blend-graph edge list" of `(target_clip_index, transition_frame)` pairs. That is wrong, and two separate checks kill it:

- **The loader never uses field 0 as an index.** `FUN_8c0209a8`'s post-parse fixup indexes the clip table by the *owning* clip (`clipset->clips[clip] + 10`), not by the pair's field 0 — so the "rewritten from the target clip's frame count" claim above was a misreading. Field 0 is only ever tested for `>= 0` as the list terminator.
- **Real files put field-0 values outside the clip range.** All 56 corpus `.AAD` files parse byte-exactly; the 6 that carry `EVNT` number field 0 **sequentially from 0 across the whole file**, ignoring clip boundaries. `BOMBCASE_HIGH_01.AAD` has **2 clips but ids 0…6**; `DISPENSER.AAD` has 2 clips and ids 0…3. Field 0 cannot be a clip index. It is an opaque **marker id**, assigned in authoring order.

`EVNT` is therefore exactly what an earlier pass first guessed and then wrongly retracted: **in-animation event markers, data-driven.** The retraction ("that system is confirmed hardcoded in code, no data table involved") described a *different* mechanism; both exist side by side.

**The two real consumers**, and the runtime path:

- `FUN_8c0207f8(obj)` — resets the per-object animation state at `*(int*)(obj+0x1a0)`, then seeds the cursor from **element 0** of the `EVNT` array (`+4` in the same object-type record `STAT` occupies at `+0`) and sets the initial countdown from **pair[0]'s frame**, scaled by the NTSC/PAL constant `DAT_8c147b38`. (The previous text said "clip index 1" and "the 2nd pair's frame value" — both off by one.)
- `FUN_8c0f1d84(obj)` — the per-frame driver. It decrements `state[4]`; at zero it reads `marker_id` at the cursor, calls the object's optional C callback `(*(code**)(state+0x1c))(obj, marker_id)`, advances the cursor by 4, reloads the countdown from the next pair's frame (`− obj[0x1da] − 1`), and fires **ASB event `0x20`** with `(arg0 = obj, arg1 = marker_id)` to the level's logic script (`DAT_8c151dec`, the `-1` slot) or, if none, the director (`DAT_8c151de8`, `-2`). A negative id at the cursor ends the list. See `todo.md` (131) for the end-to-end corroboration.

State struct at `obj+0x1a0` (`u16` indices): `[0]`/`[1]` current + target `STAT` node, `[3]` phase, `[4]` frames until the next marker, `[5]` `0xffff` sentinel, `[0xc..0xd]` `u32` cursor into the current clip's `EVNT` pair list, `[0xe..0xf]` `u32` optional C callback. The callback is installed by the one-line setter `FUN_8c0207e0(obj, fn)` and by three known sites: `FUN_8c01ae2c` (the `jack_adam_gun` cutscene prop → `LAB_8c01ab5c`), `FUN_8c0b5380` (`Ramirez_Spiders`), `FUN_8c030d58` (→ `LAB_8c031034`).
| `END_` | terminator |

**Confirms the real end-to-end purpose**: after the tag loop, `FUN_8c0209a8` drains the `NUMA`-populated name queue and calls **`FUN_8c0bcf24`** — the already-confirmed `.AOA` per-object animation loader — once per collected name, for the resolved object-type/LOD record. **This is the real mechanism that tells the game which named `.AOA` clips belong to a given object type** — a manifest-driven animation-loading system, not hardcoded per-character clip lists. Real callers include the already-confirmed level-entity `GameData` loader (`FUN_8c0c0d4c`, twice), the confirmed `"Ramirez_Spiders"` boss-encounter setup (`FUN_8c0b5380`), and the confirmed `"jack_adam_gun"` cutscene-prop setup (`FUN_8c01ae2c`) — real, previously-known systems that all turn out to load their animation sets through this one shared manifest format.

Not implemented on this port (`aoa_loader.c` loads named clips directly by path; no manifest-driven per-object-type clip discovery exists). `asb_api.c`'s `api_082` comment updated to record the resolved extension/purpose (comment-only, no behavior change).

## AVT — precomputed stencil-shadow-volume geometry (newly discovered, completes a previously-tentative ASB API)

A previously entirely undocumented, standalone per-level file format — only 5 real files exist, one per level with real cast shadows: `assets/{BEACHAREA,FACTORYAREA,S22_GS,S27_HQ_1,S37_39_MALL_SHOP}/SHADOWVOLUMES/<LevelName>.AVT`. The directory name (`SHADOWVOLUMES`, a real embedded string, `s_ShadowVolumes__8c13ef2c`) and this project's own already-confirmed PVR2 hardware modifier-volume/stencil-shadow calls (`kmGenerateStripHead17`/`kmChangeStripModifierInstruction`, found alongside the `All_CheapShadow` blob-shadow submesh) both point the same direction, now confirmed: `.AVT` stores precomputed shadow-volume silhouette/extrusion data.

**Real loader**: `FUN_8c0cf654`, found via the `.avt` extension string in the ROM. Builds `"ShadowVolumes\<name>.avt"`, opens it, and reads a real 2-level structure:

```
u16       plane_count        (73 in the real GASSTATION.AVT sample)
plane_count × 20 bytes         flat array of fixed-size records — field layout not decoded byte-exact,
                                but structurally consistent with a plane-equation-shaped record
                                (candidate: 4×float32 normal+distance, plus 4 more bytes) given the
                                confirmed-adjacent PVR2 modifier-volume/plane-clipping hardware context
u16       group_count
group_count × 8-byte group header {
  u16     sub_record_count
  s8      offset_a            sign-negated in place immediately after reading (byte flipped to -value)
  s8      offset_b            sign-negated in place immediately after reading
  u32     sub_record_ptr       allocated + filled below, not itself on-disk
}
  each group's sub_record_count × 20 bytes   (same fixed-size record shape as the top-level plane array)
```

**This corrects/completes an earlier session's already-tentatively-ground-truthed `API[483]`** (`FUN_8c028c40`→`FUN_8c0cf654`, already correctly labeled `load_shadow_volumes (tentative)`, 13 real corpus call sites structurally shown to be a room-load-time resource loader alongside the confirmed `.ACT`/`AGD` room-init calls) — that earlier pass's own comment only described the 2nd-level "group + sub-record" structure and never mentioned the top-level flat `plane_count`×20-byte array at all, nor confirmed the `.avt` extension or `"ShadowVolumes\"` path prefix explicitly. Both gaps are closed here. The 2 sign-negated bytes per group are consistent with a packed light-direction-relative offset that gets flipped to derive the actual extrusion push direction at runtime — a classic stencil-shadow-volume precompute technique — but this specific semantic reading isn't disassembly-confirmed beyond the negation operation itself being real.

Not implemented on this port (no shadow-volume system exists in `sdk/impl`/`src/`; the port's rendering has no stencil-buffer shadow pass). `asb_api.c`'s `api_483` comment updated with the completed structure and confirmed extension/path (comment-only, no behavior change).

### The other shadow path — `LightMaps\ShadowMap01`, the CheapShadow blob projector (2026-08-07)

`.AVT` is the *stencil* shadow system. The blob-shadow system it sits next to has its own texture and
its own renderer, both found this pass and both documented in `todo.md` (130):

- **Texture**: `LightMaps\ShadowMap01` → `assets/<LEVEL>/TEXTURE/LIGHTMAPS/SHADOWMAP01.PVR`, in 14
  cd1 archives, all byte-identical. 32×32, ARGB4444, VQ-compressed. **RGB is 0 in every texel — the
  entire content is in the alpha channel**: a soft disc at alpha ≈ 7/15 on an alpha-0 field, ringed
  by a one-pixel fully-opaque border. `./pvr_to_ppm` therefore renders it as a black square; use
  `--alpha` (the tool now also prints an alpha summary and warns on all-black RGB). An independent
  hand-written Python VQ decode reproduces the game decoder's output pixel-for-pixel.
- **Renderer**: `FUN_8c0c636c(int n, Vec3 *poly, const float m[12])`, initialised by
  `FUN_8c0c62b0`. Transforms the n-gon in place, clips it edge-by-edge into a 100-vertex buffer
  (`FUN_8c07a85c`), projects via `FUN_8c010080` into the `DAT_8c25f3a0` scratch area, assigns
  **planar UVs `u = 0.5 + 0.01·y`, `v = 0.5 + 0.01·x`**, and submits through `FUN_8c010744`.
  The in-place transform reads `out.x = m0·x + m4·y + m8·z + m3`, an independent ROM confirmation of
  this project's documented 3×4 row-major / row-vector matrix convention.
- **Neither function is reachable in the retail build.** Together with the small `FUN_8c0c6254` in
  front of them they form 1928 contiguous bytes with no incoming 4-aligned literal, `bsr` or `bra`,
  while every neighbouring function in the same measurement has at least one. `ShadowMap01` and the
  `LightMaps\` prefix each have exactly one literal reference in the whole image, both inside that
  dead block — so the shipped texture can never be sampled.
- What that does **not** show: the CheapShadow *builder* (`FUN_8c0bdd40`) is alive and keeps filling
  its 2000-point buffer. Either a second, untextured consumer exists or the feature was cut down to
  its producer. The descriptor lives at `obj+72` (28 bytes, `+24` byte flag, `+26` u16); its reader
  is unidentified.

## ASE — "Spline" files (the `.ase` extension is new; the format itself was already closed in an earlier session)

**Self-correction, same session**: this was first written up here as "a previously entirely undocumented format... this project's strongest cut-content example yet ([FUN_8c0b8a64] has zero static callers anywhere)." That overclaimed — an earlier session had *already* fully closed this "Spline" format under `todo.md`'s "Biggest unknowns" section, including the tag structure and a real, reachable script API (`API[276]`/`create_spline_instance` → `FUN_8c026248` → `FUN_8c0dc000` → `FUN_8c0b7ebc`, a *sibling* loader to the one found this pass). That earlier work's own conclusion was precise: "real, complete, unused machinery, not literally unreachable code" — `API[276]` is a real, callable ASB script API, just one that **0 of the 297 real shipped scripts happen to call**. That's a different, less extreme claim than "zero reachability anywhere," and this entry's first draft conflated the two. Retained below is the one genuinely new fact this pass added — the earlier write-up never identified the actual `.ase` file extension — plus the observation that a **2nd, independent loader variant** exists with a stronger "unreachable" property than the already-documented one.

**The real `.ase` extension** (not previously identified): found at `0x8c13d604` in the ROM literal pool, resolved by the path-builder in `FUN_8c0b8a64` — a **second, independent implementation** of the identical Spline-parsing logic already ground-truthed via its sibling `FUN_8c0b7ebc` (same 2 error strings, same record layout: `u16 point_count`, `u16` open/closed-loop flag, `u32` unidentified field, then `point_count×12` bytes of `Vec3` control points). `FUN_8c0b8a64` builds `"Object\<name2><name1>.ase"` and links its result into an object-type descriptor's own `+0x24` array (a per-object-type, named "spline slot" system, the same idiom `.AAD` uses) — architecturally distinct from `FUN_8c0b7ebc`'s path (a raw caller-supplied filename, stored in the singleton `DAT_8c151ddc` global reached from `API[276]`).

**`FUN_8c0b8a64` itself has zero static callers anywhere in the decompiled binary** — a genuinely stronger "unreachable" data point than `API[276]`'s already-documented "real API, zero script usage," since this 2nd variant isn't even reachable as a dead script API. Real `.ase` files: `find assets -iname '*.ase'` returns nothing either way. Not implemented on this port (`todo.md`'s existing entry already covers the "not implemented, genuinely unused" conclusion for the format as a whole).

## PAL — Microsoft RIFF-PAL palette import (reachability already established; byte structure decoded here for the first time)

`todo.md`'s own "Biggest unknowns" section already flagged this loader's 2 error strings (`"ERROR: Palette file not found!"`/`"ERROR: Palette file not RIFF format!"`) and confirmed its reachability conclusion — `FUN_8c0b8cd0` (the loader) has **zero static callers anywhere in the corpus**, genuinely unreachable, not just script-unused like the `.ASE`/Spline format above — but never decoded what the loader actually does with a real file. That's closed here.

**This is a standard Microsoft RIFF-PAL palette file**, not a custom Headhunter format at all — the magic really is the literal ASCII bytes `"RIFF"` (confirmed byte-exact in the ROM, right next to the loader's own error string), the classic Windows/DirectDraw 256-color palette container (`RIFF`→size→`"PAL "`→`"data"`→size→version/count→256×4-byte color entries) used by PC-side art tools of the era (Paint Shop Pro, DirectDraw palette editors, etc.) — real evidence of a PC-based authoring pipeline step, not Dreamcast-native content.

**Confirmed byte layout**: opens the file, reads 4 bytes and compares against the literal `"RIFF"` magic (via a real SDK string-compare, `r11_libsh4nlfzn_a___quick_strcmp1`), hard-erroring if it doesn't match. On success, **seeks to file offset `0x14`** (20 bytes — skipping the standard 12-byte `RIFF`+size+`"PAL "` header plus the 8-byte `"data"`+size sub-chunk header, landing exactly on a real RIFF-PAL palette's version/count preamble) and reads exactly **256 × 4-byte color entries**. Each entry is then converted in place: swaps the red/blue byte positions (`(c&0xff)<<0x10 | c&0xff00 | (c>>0x10)&0xff`, a standard BGR↔RGB channel swizzle) and forces alpha to `0xff` (opaque) — **except palette entry 0**, which instead gets its alpha bits masked to `0` — the classic "index 0 = transparent/colorkey" convention from indexed-color 2D graphics.

Not implemented on this port (no real `.pal`-adjacent content exists — `find assets -iname '*.pal'` returns nothing either, matching the loader's own zero-callers status). Genuinely unreachable, real leftover tooling — same "pre-release/dev-pipeline" evidence class as this project's other findings, just for an external standard format rather than an in-house one.

## AVQ — the byte layout, fully decoded and implemented (2026-08-15, todo.md (240))

The "ATB / AVQ" section above found the format and described `FUN_8c0eb174` structurally. This
section replaces the guesswork with the actual layout, and the port now decodes it.

### Header — 9 bytes, confirmed twice

`FUN_8c0eb174` reads exactly three fields and nothing else:

| Offset | Size | Field | ROM |
|---|---|---|---|
| 0 | 4 | magic `AVQB` | consumed by the caller |
| 4 | 2 | `size` | `read(t+6, 2, 1)`, then `t+8 = *(u16*)(t+6)` — **width AND height** |
| 6 | 2 | `flags` | `read(&local, 2, 1)` |
| 8 | 1 | `mip_levels` | `read(t+16, 1, 1)` |

**AVQ textures are always square** — there is no second dimension field; the ROM copies the one
value into both slots. The 9-byte size is confirmed independently by the VMU-icon loader at
`0x8c117064`, which `fopen`s the file and reads a literal `9` bytes before the body.

### Pixel format from `flags`

`FUN_8c0eb174` fills the same internal mode enum the PVR loader (`FUN_8c0eb36c`) uses. Decoding
that enum from the PVR side — where each mode is reached from a known `(category << 8) | pixfmt`
PVR type word — gives the meaning directly:

| `flags & 0xf000` | mode (no mips / with) | PVR equivalent |
|---|---|---|
| `0x8000` | 8 / 12 | `0x0302` / `0x0402` = **VQ, ARGB4444** |
| `0x0000` | 9 / 13 | `0x0300` / `0x0400` = **VQ, ARGB1555** |
| anything else | — | `"\nERROR: Texture format in 'AVQ' not supported!"` (`0x8c13fc18`) |

`flags & 2` is the alpha-enable bit: it sets the "has 1-bit alpha" byte, which the `0x8000` branch
then explicitly clears in favour of the 4-bit-alpha byte. Without it the ARGB1555 branch is an
opaque RGB555 read.

### Body

Identical to PVR's VQ layout — 256-entry codebook (`256 × 4 texels × u16` = 2048 bytes) followed
by one index byte per 2×2 block in Morton order. So `file_size = 9 + 2048 + (size/2)²`, which holds
byte-exactly for all three files.

### The three real files, and what they prove

| File | Bytes | size | flags | Format |
|---|---|---|---|---|
| `S22_GS/TEXTURE/GASSTATION/FROGGERGAME.AVQ` | 6153 | 128 | `0x0000` | VQ / ARGB1555 |
| `HEADHUNTER/TEXTURE/ICONS/ICONJACK.AVQ` (loose) | 3081 | 64 | `0x8002` | VQ / ARGB4444 |
| `HEADHUNTER/TEXTURE/ICONS/ICONAMUZE.AVQ` (loose) | 18441 | 256 | `0x8002` | VQ / ARGB4444 |

Both format branches are exercised by real data. All three decode to correct, legible images
(`./pvr_to_ppm <file>.AVQ out.ppm`).

**Two corrections to the older VMU write-up**, which described these two as "icon textures
resolved from `.PVR`-style resources … Jack + an amulet/pendant icon":

* They are **`.AVQ`**, and they are not resolved through the resource system at all — the paths
  `Headhunter\Texture\Icons\IconJack.avq` / `…\IconAmuze.avq` are **string literals in the ROM**
  (`0x8c140e80` / `0x8c140eac`), opened with a plain `fopen(path, "rb")` (`FUN_8c0a1ff8`). That is
  why they sit loose on the GD-ROM and are invisible to every AHF-walking corpus count.
* `IconAmuze` is not an amulet. It is the **Amuze logo** — Amuze being the developer. The decoded
  image is their chevron mark.

Likewise `FROGGERGAME.AVQ`'s artwork is an arcade cabinet reading **"ASTRO" / "ASTROFLURR"**, not a
Frogger screen; only the filename says Frogger.

### The icon files are a 16-colour indexed image wearing a VQ costume

`FUN_8c116f68`'s icon setup (`0x8c117064` onwards) does something that only works because of how
these two files were authored:

1. It copies `*(u16*)(body + i*8)` for `i` in `0..15` — **the first texel of each of the first 16
   codebook entries** — to `out + 0x60`. That is the VMS header's palette offset, 16 × ARGB4444.
2. It then packs two 4-bit indices per byte into `out + 0x80`, the VMS icon-bitmap offset, looping
   `16 × 32` for `IconJack` (**32×32**, the VMU icon) and `36 × 56` for `IconAmuze` (**72×56**, the
   VMS eyecatch, 16-colour type). The per-pixel sampler is `FUN_8c117704(x, y, body, bw, bh)`,
   passed the source *block* grid (32×32 and 128×128 respectively).

Measured over the actual data, this is not a coincidence:

| File | codebook entries used | of those, flat single-colour | index range |
|---|---|---|---|
| `ICONJACK.AVQ` | 16 | **16** | 0..15 |
| `ICONAMUZE.AVQ` | 14 | **14** | 0..13 |
| `FROGGERGAME.AVQ` | 256 | 7 | 0..255 |

The two icon files use only the first sixteen codebook entries, and every one of them is a **flat
2×2 block of a single colour** — i.e. the codebook *is* the palette and the index block *is* the
indexed image. `ICONAMUZE`'s two unused slots (14, 15) are its transparent entries. The extracted
palettes read exactly as hand-authored: Jack's is skin tones, hair brown and a dark shirt blue;
Amuze's is a pure greyscale ramp plus two `a=0` slots.

`FROGGERGAME.AVQ` is the control: a genuine VQ texture, all 256 entries used, almost none flat. So
`.AVQ` really is a VQ format — the icons just abuse it as a carrier for indexed art.

### Port support

`avq_decode_to_rgba()` in `sdk/impl/pvr_texture.c` rewrites the 9-byte header into the equivalent
PVR one and reuses the already-validated VQ path; `pvr_to_ppm` dispatches on the `AVQB` magic.
Nothing in the game currently *loads* an `.AVQ` (the texture path is `.PVR`-only), so this is
tooling support, not a wired-up feature.

### Follow-up (2026-08-26) — what actually picks the emitter's playback state: the owner pointer

The 2026-07 survey above listed the play-instance state bytes `1`/`2`/`5`/`6`/`9`/`10` and
described the constructor family as variants "for a different playback context (fixed world
position vs. attached moving object vs. no position at all; looping vs. one-shot)". That
reading is right, but it left the *rule* open. There are two rules, one per subgroup, and
each is a single test:

* **`FUN_8c0d4294`** (behind `API[368]`/`API[370]`) branches on the **two radii**: both zero →
  `9`/`10` (non-positional), otherwise `1`/`2`. It writes the position itself, into
  instance `+0x00`/`+0x04`/`+0x08`.
* **`FUN_8c0d44c0`** and **`FUN_8c0d4892`** (behind `API[371]`/`API[372]`) branch on the
  **owner pointer at instance `+0x18`**, which is their first script argument: null →
  `9`/`10`, non-null → `5`/`6`. They contain **no store to the position fields at all**.

```
8c0d45b2  mov.l  @(24,r15),r3      ; first script argument = owner
8c0d45b4  tst    r3,r3
8c0d45c8  mov    #5,r0             ; owner + looping
8c0d45ce  mov    #6,r0             ; owner + one-shot
8c0d45ea  mov    #10,r0            ; no owner + looping
8c0d45f0  mov    #9,r0             ; no owner + one-shot
8c0d4604  [0x8c2c1940] = @(24,r15) ; owner -> instance+0x18
```

`FUN_8c0d4892` is built identically from `0x8c0d48d0`. Cross-checks: `FUN_8c0d2a3a` (the
"is looping" predicate) answers yes for exactly `{1,5,10}`, and the ticker's finish test
covers exactly `{2,6,9}`.

An attached instance gets its coordinates from the owner, refreshed every frame inside the
spatialiser `FUN_8c0d2a70` (called per instance from the ticker):

```c
if (inst->owner) FUN_8c09aeb2(inst->owner + 8, inst);   /* inst+0x00..0x08 */
```

`FUN_8c09aeb2` copies `+0xc` / `+0x1c` / `+0x2c` from `owner + 8` — the translation column of
a 3×4 row-major matrix, i.e. this port's `m[3]`/`m[7]`/`m[11]`. The same refresh also runs at
(re)start time in `FUN_8c0d4a32`, `FUN_8c0d5204` and `FUN_8c0d5640`.

**Why it matters for the port**: `API[371]`/`API[372]` pass no coordinates, so a port that
selected 2D-vs-3D from the radii (the *other* subgroup's rule) turns every owned emitter into
a 3D sound at the world origin. Measured in three levels before the fix: 3, 6 and 1 such
emitters respectively — every single owned registration. Full writeup and the falsy-handle
trap that came with it: `todo.md` (384).

### Follow-up (2026-08-26, same day) — the occlusion damping, and why the second query is reversed

Both were implemented; the reversed second query is **not** a symmetric repeat. `FUN_8c0470da`
returns the hit **nearest to its own segment start**, so `(listener → emitter)` finds the
obstruction's near face and `(emitter → listener)` its far face. The distance between those two
hit points is the obstruction's **thickness**:

```
8c0d2d58  jsr  FUN_8c011526      ; d = |hitA.point - hitB.point|
8c0d2d66  fmov @(32,r2),fr3      ; inst+0x20 = max_dist
8c0d2d68  fdiv fr3,fr14          ; t = d / max_dist
8c0d2d6c  fmov @r0,fr3           ; [0x8c0d2dc0] = 0.1
8c0d2d6e  fcmp/gt fr14,fr3       ; 0.1 > t ?
8c0d2d70  bt   0x8c0d2de0        ; yes -> damp
8c0d2de2  fmov @r0,fr3           ; [0x8c0d2df8] = 10.0
8c0d2de6  fmul fr3,fr2           ; 10*t
8c0d2dea  fsub fr2,fr1           ; 1 - 10*t
8c0d2df0  fmul fr2,fr13          ; gain *= that
```

The two constants are the same number — `1 - 10t` reaches 0 exactly at `t = 0.1`, so the cutoff
is the end of the ramp, not a second threshold, and there is no discontinuity. The reference
length is `max_dist`, so a given wall damps a long-range sound less than a short-range one. The
decompile cannot show this (Ghidra interleaves the paired-single FPU into `CONCAT44` chains); the
opcodes show it in nine lines.

The preceding distance cutoff is `dist(listener, inst) < inst+0x20`, else the sound goes silent.

**Both queries carry the leaf category mask `0x800`** in the hit record's `+0x28`:

```
8c0d2cfc  mov.w #0x800,r2 ; mov.w r2,@(0x124,r15)   ; record A +0x28
8c0d2d26  mov.w #0x800,r2 ; mov.w r2,@(0x0f8,r15)   ; record B +0x28
```

That mask is load-bearing, not decorative. Measured in two levels: `E2_HQ_2` has 311 of 790
collision leaves carrying bit 11, `E2_HQ_3` 141 of 2615 — selective, and non-empty. Ignoring it
(as this port's `act_query_segment` did, a gap `act_loader.h` already flagged) makes the two
queries land on unrelated surfaces hundreds of units apart, turning a doorway into near-total
silence. Same emitter in `E2_HQ_2`, without and with the mask:

```
without   front (-11426.0,922.8,1083.0)  back (-11381.9,716.8,749.6)
          thickness 394.4 / 4000 = 0.0986  -> gain × 0.014   materials 2 / 6
with      front (-11300.5,711.2,808.3)   back (-11300.2,710.1,806.6)
          thickness   2.1 / 4000 = 0.0005  -> gain × 0.995   materials 6 / 6
```

Two hit points 2.1 units apart with the same material on both sides is a wall. 394 units apart
with different materials is two walls.

Not modelled in the port: mode 2's **dynamic** geometry phase (`FUN_8c116800`/`FUN_8c116980`,
which also fires event `0x12` at the hit object), so moving obstacles do not occlude; and the
mode word's bit 15 exclude-object path, which has nothing to exclude without that phase. Full
writeup and the port-side measurements: `todo.md` (385).

### Follow-up (2026-08-26) — the distance curve is `FUN_8c0d707c`, and it is linear

`FUN_8c0d2a70` reads exactly three instance fields as floats — `+0x20`, `+0x24`, `+0x28`.
`+0x1c` (`ref_dist`) does not appear in it at all, so the attenuation curve is not there. It is
`FUN_8c0d707c`, called at `0x8c0d2f38` as `FUN_8c0d707c(inst, distance, inst+0x24 * inst+0x28)`,
its result stored to `inst+0x34`:

```
0x8c0d708e  type 9 or 10       -> return gain unchanged (non-positional)
0x8c0d70b0  gain <= 0          -> 0
0x8c0d70be  d <= inst+0x1c     -> return gain unchanged
0x8c0d70d6  d >= inst+0x20     -> 0
0x8c0d70e6  fsub  span = max - ref
0x8c0d70ee  fsub  span - d
0x8c0d70f6  fadd  + ref              ->  max - d
0x8c0d70fa  fdiv  / span
0x8c0d7102  fmul  * gain
```

i.e. `gain × (max_dist − d) / (max_dist − ref_dist)`, clamped at both ends — which is
**`AL_LINEAR_DISTANCE_CLAMPED` with rolloff 1**, word for word. It is *not* OpenAL's default
`AL_INVERSE_DISTANCE_CLAMPED`, a hyperbola that never reaches zero.

Measured against the port's previous default, 33 distinct emitter/distance samples in `E2_HQ_3`,
zero disagreements between the opcode-derived formula and the OpenAL linear-clamped spec formula:

```
d=1911 ref=1000 max=4000   DC 0.453  AL-linear 0.453  AL-inverse 0.340
d=4642 ref=1000 max=4000   DC 0.000  AL-linear 0.000  AL-inverse 0.162
d=2336 ref= 100 max= 450   DC 0.000  AL-linear 0.000  AL-inverse 0.022
```

The third column is what this port played before: a third too quiet inside the range, and 2–16 %
of full volume left standing for emitters two to eleven times *beyond* their own range.

`inst+0x24` is a runtime multiplier the script never sets — `FUN_8c0d723e` ramps it over a
64-slot table (target value, step count, mode 1 = gain / 2 = pitch), which is what `API[386]`'s
fade rides on. Not ported; the port only has the script gain at `+0x28`. Port-side measurements:
`todo.md` (386).

### GBSP's tail list is the ground-collision triangle table (2026-08-26)

The `.ASW` `GBSP` tag handler is `FUN_8c0bc3c0`. After the DFS-serialised tree it reads a second
table — `u16 count`, then `count × 10` bytes — and then sets `*0x8c2402d4 = 1`. That flag is the gate
the ground query checks *before it searches at all*; when it is clear (level torn down, or GBSP
absent) `FUN_8c077d9c` returns height `-9999999.0f` and surface `0`.

The record layout comes from the **reader**, not the loader (`FUN_8c077d9c`, `0x8c077ec6` ff.):

```
rec  = index * 10 + *0x8c2402ec
obj  = OBJS[*(uint16_t *)(rec + 0)]      /* +0x00  index into the OBJS array (*0x8c2d3030) */
poin = obj[+0x24]                        /*        the POIN pointer, stride 12              */
v0   = poin + *(uint16_t *)(rec + 2) * 12   /* +0x02 */
v1   = poin + *(uint16_t *)(rec + 4) * 12   /* +0x04 */
v2   = poin + *(uint16_t *)(rec + 6) * 12   /* +0x06 */
*(uint16_t *)0x8c240300 = *(uint16_t *)(rec + 8)   /* +0x08 -> the surface type */
```

and the same function publishes, at `0x8c0783c6`–`0x8c0783d0`: `0x8c2402f0` (a 12-byte vec3 copied via
`FUN_8c123e20`), `0x8c2402fc` (the ground height, float) and `0x8c240300` (the surface type).

**`surface` is not the `.ACT` `surface_mask` material.** It is its own small enumeration. Parsed
across all 79 `.ASW` files in `assets/`, the DFS lands byte-exactly on the tail table every time and
`surface` takes values `0..9` — including `1`, `3`, `4` and `8`, which barely occur in `.ACT` trees
and have no name there. The outdoor levels are dominated by exactly those: `BEACHAREA` is
`{0:117, 1:2732, 2:2908, 3:1169, 4:1850, 5:67, 6:82, 7:128}`. The player master tick's footstep
switch (`0x8c103360`) only tests `2`/`6`/`7`/`5` and falls back to Concrete for everything else, so
`1`/`3`/`4`/`8` are ground types with no footstep bank.

**`obj_index` indexes `*0x8c2d3030`, which holds OBJS *and* LGTS records in one space.** Measured
before trying to consume it, and the measurement is why this port does not consume it yet: in 52 of
the 81 corpus `.ASW` files the index exceeds the number of `OBJS` tags in the file (`E2_HQ_3`: 691
tags, indices up to 743). The array has two producers — `FUN_8c0bade4` (the OBJS sub-tag reader, one
`0x54`-byte record each) and a second registration inside the `.ASW` loader at `0x8c0bcab2`, which
feeds `FUN_8c0b9df8`'s result, i.e. a **light**. Against `OBJS + LGTS` the bound holds in **81 of 81**
files, and the tightest case touches it exactly: `E2_HQ_2` has 390 `OBJS` + 3 `LGTS` = 393 entries and
a maximum index of 392.

Parsed by this port since 2026-08-26 (`GbspGroundTri` / `asw_ground_tri()` in `src/asw_loader.h`);
it previously walked the tree only to find the section length and skipped the table. Cross-checked
two ways — an offline Python parse and the in-game C parser agree on all three sampled levels
(`E2_GASSTATION` 170 triangles `{0:4, 2:120, 6:20, 7:26}`, `E2_HQ_1` 163 `{1:48, 2:50, 6:26, 7:39}`,
`E2_HQ_3` 47 `{0:8, 2:25, 6:12, 7:2}`). No consumer yet.
