# Headhunter File Formats

## AHF — Asset Archive

| Field | Type | Description |
|---|---|---|
| Magic | `char[4]` | `"AHFF"` |
| Version | `uint32 LE` | Archive version |
| Entry count | `uint32 LE` | Number of entries |
| Entries... | (see below) | Variable-length entry records |

Each entry record (all offsets relative to archive start):

| Offset | Size | Description |
|---|---|---|
| +0 | `uint32 LE` | Data offset (absolute in file) |
| +4 | `uint32 LE` | Stored size (compressed or raw) |
| +8 | `uint32 LE` | Original size (uncompressed) |
| +12 | (variable) | Path string, null-terminated (starts at +12 if non-zero, else at +16) |

Entry records are padded to 4‑byte boundary. Data is stored uncompressed (stored\_size == original\_size). Path format: `HEADHUNTER\<category>\<name>`, e.g. `HEADHUNTER\MODEL\WNDMENU_GLOW01.AOB`.

### Decoding
```
ahf_entry_t entries[count];
for i in 0..count:
    offset       = read_u32(archive, off + 0)
    stored_size  = read_u32(archive, off + 4)
    orig_size    = read_u32(archive, off + 8)
    path_start   = (archive[off + 12] != 0) ? off + 12 : off + 16
    path         = read_cstring(archive, path_start)
    entry_len    = ((path_end + 1 - off + 3) & ~3)
    entries[i]   = { path, offset, stored_size, orig_size, &archive[offset] }
    off         += entry_len
```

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

Files with `DOWM` header that have been observed: `JACK.AOB` (227 verts, 19‑bone skeleton), `BACK_RING.AOB` (9 verts), `JACKACTIONOUTFIT.AOB` (1107 verts, 19 bones), `ANGELAATBAR.AOB` (96 verts). All of these contain 3D model data following the index, though the format may also serve as a generic container for other asset types.

---

## AOB — 3D/2D Object Model

Most `.AOB` files begin with a `DOWM` container header (see above), followed by the tag‑stream. The actual model tags start after the DOWM entry table.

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
| `3DTM` | 48 bytes | 3D transform matrix |
| `PSLI` / `COLI` / `LGLI` | `uint16 LE` count + `count` × `uint32 LE` | Point/color/light lists |
| `LINK` | `uint16 LE` count + `count` × `uint32 LE` | Child links |
| `DYN_A` / `OBJ_` / `OBJS` / `CHLD` / `3DND` / `2DND` / `4OBJ` / `EOA_` / `AOA_` / `ADDI` / `FILT` / `BILI` / `USRC` | (no payload) | Section markers/boundaries |

### Surface mesh tags (may repeat per surface)

| Tag | Payload | Description |
|---|---|---|
| `SURF` | `uint16 LE` count + `count` × 12‑byte descriptor | Begins a surface group |
| `SURS` / `SURE` | (none) | Surface section markers |
| `TEXT` | `uint16 LE` len + UTF‑8 name | Texture name (without extension) |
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

2. **Idiom `00 03`** (e.g. `INDICATORITEM`): starts with a texture‑name table (unknown tag `TEXA` followed by length‑prefixed texture names), then falls through to shared `UVVE` → `ARGB` → `POIN` → `EEOF` at the end of the data block.

### Decoding
```
AOBModel m = {0};
for each 4‑byte tag tag in file:
    switch tag:
        VERS, NAME, RADI, 2DOB, ALPA, TREE, 3DTM: parse payload
        SURF:           read surface descriptors, increment surface_count
        TEXT, SIND, UVVE, ARGB, POIN: update current surface
        IND\x04:        skip 2‑byte header, then parse embedded sub‑tags recursively
        EEOF, DATA:     done
        default:        fast‑forward to next known tag
if vertex_count > 0 and index_count == 0:
    synthesize indices: 0, 1, 2, ...
```

Reference: `src/aob_loader.c`, `src/aob_loader.h`

---

## PVR — PowerVR Texture

| Offset | Size | Field | Description |
|---|---|---|---|
| +0 | `uint32 LE` | Magic | `0x54525650` (`"PVRT"`) |
| +4 | `uint32 LE` | (alt w/h or unknown) | Sometimes width/height; see notes |
| +8 | `uint32 LE` | tex\_type | Format identifier |
| +12 | `uint32 LE` | wh | `(h << 16) \| w` (pixels) |

After 16‑byte header, body data follows.

### tex\_type encoding

| Bits | Field | Description |
|---|---|---|
| 31–24 | (reserved) | Usually 0 |
| 23–16 | Mipmap count | Number of mip levels |
| 15–8 | **Category** | `0x03` = VQ (Vector Quantized) |
| 7–0 | **Pixel format** | `0x00` = ARGB1555, `0x01` = RGB565, `0x02` = ARGB4444, `0x05` = RGB555 |

Common `tex_type` values: `0x00000302` (VQ ARGB4444), `0x00000300` (VQ ARGB1555), `0x00000301` (VQ RGB565).

### Body format (VQ category `0x03`)

```
body = data[16..]
codebook_size = 256 * 8     // 256 entries, each 4 × uint16 pixels (2×2 block)
index_size = (w/2) * (h/2)  // one byte per 2×2 block

codebook = body[0..codebook_size)   // 256 colour‑lookup entries
indices  = body[codebook_size..)    // index into codebook per block
```

Each codebook entry is 4 × `uint16` pixels in row‑major order (top‑left, top‑right, bottom‑left, bottom‑right). The pixel format is determined by `tex_type & 0xFF` (ARGB1555 is default). Indices are stored in **Morton‑order** within each mip level; the decode function maps them back to raster order via `decode_morton`.

### Pixel format functions (given a `uint16`)

| Format | Bit layout | Alpha | Conversion |
|---|---|---|---|
| ARGB1555 | `a:1 r:5 g:5 b:5` | 1‑bit (0/255 or 255) | `a*255, r*255/31, g*255/31, b*255/31` |
| RGB565 | `r:5 g:6 b:5` | Always 255 | `r*255/31, g*255/63, b*255/31` |
| ARGB4444 | `a:4 r:4 g:4 b:4` | 4‑bit | `a*255/15, r*255/15, g*255/15, b*255/15` |
| RGB555 | `r:5 g:5 b:5` (no alpha) | Always 255 | `r*255/31, g*255/31, b*255/31` |

### Codebook endianness

Codebook pixels may be stored in big‑endian byte order despite the AHF archive being little‑endian. Auto‑detection compares the number of opaque pixels (alpha bit set) in LE vs BE interpretation of the first 16 codebook entries; the byte order with more opaque pixels is chosen.

### Non‑VQ formats (not yet implemented)

For `tex_type & 0xFF00 != 0x0300`, the data is **not** VQ compressed. Supported pixel formats are:
- ARGB1555 (raw 16‑bit, twiddled)
- RGB565 (raw 16‑bit, twiddled)
- ARGB4444 (raw 16‑bit, twiddled)
- RGB555 (raw 16‑bit, twiddled)
- 4‑bit / 8‑bit palette (indexed, twiddled)
- Mipmap chains

These require a separate path: read raw twiddled pixels, detwiddle, and convert pixel format.

Reference: `sdk/impl/pvr_texture.c`, `sdk/include/pvr_texture.h`

---

## SFD — Sofdec Video

Container format for FMV sequences. The Dreamcast library `libsofdec` provides ADX audio + custom video decoding. In this codebase, all Sofdec functions are stubs that return zeros/memset silence.

### Known subsystems

| Prefix | Purpose |
|---|---|
| `ADXB_` | Audio codec base (ADX) |
| `ADXPD_` | Audio playback driver |
| `ADXF_` | File stream manager |
| `ADXSJD_` | Stream job dispatcher |
| `ADXSTM_` | Stream thread manager |
| `ADXT_` | Timer/playback controller |

Not yet implemented.

Reference: `sdk/impl/sofdec.c`

---

## ADX — Audio (CRI ADX)

Compressed audio codec developed by CRI Middleware. Standard Dreamcast ADPCM format. The `audio64` SDK module wraps ADX playback through the AICA sound processor.

The current `audio64.c` is entirely stub — no actual audio decoding.

Reference: `sdk/impl/audio64.c`

---

## SG\_MWA / MW — Sound Middleware

Proprietary Dreamcast audio middleware ("Sega MW" / "MWave"). Provides mixing, reverb, streaming, and 3D positioning. The reimplementation in `sg_mwa.c` is fully stubbed.

Key interfaces: `mwlAc*` (low‑level AICA transfer), `mwRna*` (reverb/mixing), `mwSndRes*` (sound resource), `SJMEM`/`SJRBF`/`SJUNI` (stream job memory/buffer/unit).

Reference: `sdk/impl/sg_mwa.c`

---

## IANI — Animation Container (.AOA / .AIA)

Animation data container format. Files with extension `.AOA` (animation overlay archive) and `.AIA` (animation clip archive) both use the `IANI` container. AOB models reference these files via `ANIM`, `MANI`, and `LOOP` tags.

Binary tag-stream format (similar to AOB/ASW):

| Offset | Bytes | Tag | Description |
|---|---|---|---|
| +0 | `49 41 4e 49` | `IANI` | Container magic |
| +4 | `56 45 52 53` | `VERS` | Version string (e.g. `"0100"`, 4 bytes) |
| +8 | `4e 55 4d 5f` | `NUM_` | Followed by `uint16 LE` — number of animated bones |
| +10 | `44 41 54 41` | `DATA` | Animation keyframe data |
| ... | (variable) | ... | Per-bone keyframes (floats — likely quaternion rotation + translation) |
| end | `45 4f 46 5f` | `EOF_` | End marker |

### DATA format (preliminary)

After the `DATA` tag, keyframe data follows. Each record likely contains:
- Bone index / identifier
- Rotation (stored as euler angles or quaternion — 3–4 `float32 LE`)
- Translation (3 `float32 LE`)
- Timing data (frame number or timestamp)

Parsing is not yet implemented.

### Observed files

| Extension | Content | Examples |
|---|---|---|
| `.AOA` | Animation overlay archive (combined animation set for a model) | `JACKACTIONOUTFIT.AOA` |
| `.AIA` | Single animation clip (walk, run, jump, idle, etc.) | `STRAIGHT.AIA`, `FORWARD.AIA`, `JUMP.AIA`, `HOLD_GUN.AIA` |

`.AIA` filenames are descriptive of the animation (e.g. `STRAIGHT` = walk straight, `FORWARDTURNRIGHTLEANRIGHT` = forwards+turn right+lean right). File sizes range from ~400 bytes (simple clips) to ~1000+ bytes (complex multi-bone animations).

---

## Shinobi BIOS — Low‑level Runtime

Sega's `shinobi` SDK layer for Dreamcast initialization and system services. The stub (`sdk/impl/shinobi.c`) provides `kdInitSystem` and related startup — currently only logs to stderr.

Reference: `sdk/impl/shinobi.c`, `sdk/include/shinobi.h`
