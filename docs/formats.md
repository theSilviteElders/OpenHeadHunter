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
