# Render plan: shader pipeline, later ray tracing (2026-12-01)

Status: **plan only, nothing built yet.** Logged as todo.md (1452).

## Principle

The PC port has two jobs that must not be mixed:

1. **Faithful mode (default, reference).** Looks like the Dreamcast. Every rule cites the ROM (the polygon header builder `FUN_8c0c3fa4`, the SURF reader `FUN_8c0b935c`, the fog table, the modifier volumes). Shaders are only a **more exact tool** for this, not a new look.
2. **Enhanced mode (opt-in, never default).** Higher resolution, MSAA, later ray tracing. Clearly labelled as not original and switched by config or env.

Every phase keeps the old path as a control arm (`HH_RENDER_FF=1` = the current fixed-function path) until the new one matches it on the reference frames.

## Current state (measured 2026-12-01)

- One render core: `sdk/impl/kamui2.c` records strips into 9 contexts (LIST, OPAQUE0-2, PUNCHTHROUGH, TRANS0-2, SHADOW) and flushes them in PVR order in `render_contexts()`.
- Vertices are **pre-transformed on the CPU** (`BatchVertex` = xyz, uv, rgba8) and drawn with `glDrawArrays` from client arrays.
- Per-strip state (`RecordedStrip`) already holds the PVR polygon-header bits we have evidenced:
  - texture filter (FILT, (50)/(51));
  - additive blending (ADDI, (54));
  - per-strip cull (708);
  - offset colour ((1155), off since (1451));
  - no modifier volume ((869));
  - no fog (NFOG, (1220));
  - depth compare ALWAYS ((1318)).
- These bits are mapped onto **legacy GL state**: `glFog` with a fog-coordinate array for the 128-entry fog table, `GL_COLOR_SUM` + `glSecondaryColor` for the offset, `glAlphaFunc` for punch-through, and stencil for the shadow volumes (`shadow_volume_pass`).
- **2D/HUD:** 210 immediate-mode calls (`glBegin`/`glVertex`) in 28 files (HUD, menus, radar, map, fonts, FMV, fades), plus `glMatrixMode`/`glOrtho` stacks.
- **Translucency is not sorted.** The PVR sorts its translucent list, the port draws in submission order; (1318) and (1449) were workarounds for this.
- **Elsewhere:** `aob_viewer` already uses GLSL 330 core (`sdk/external/aob_viewer/shader.c`), which is useful as a starting point.
- **Hardware here:** RTX 3070, OpenGL 4.6 core. Target minimum: GL 3.3 core (all desktop GPUs since ~2010).

## Phase 0: guard rails (prerequisite) -- BUILT (todo.md (1459))

`tools/refshots.py`:
- `capture <dir> [name …]` records 11 fixed frames headless: villa, lab, S27_HQ_3, S48_HQ_2, office, S22_GS fog, the VR range LICENCE_A03, C1, the bike tunnel, and the mall plain and with night vision (names corrected in (1471)).
- `compare <ref> <new>` counts differing pixels, ignoring the FPS line, and writes `diff_<name>.ppm`.
- Two captures of the same build are pixel-identical in every frame, and one full capture takes about 18 s.


- **Reference frames:** a fixed set of headless captures (`HH_SHOT_AT`).
  - Regression levels 11/15/27.
  - The motorbike tunnel and the S05_LAB radar.
  - Night vision, fog levels and the shadow volumes.
  - Stern Mansion mirror room (translucency).
  - Captured from the **current** fixed-function path.
- **Pixel-diff tool:** a small tool that outputs the mean and maximum difference per frame plus a difference image. Acceptance per phase: below a threshold, or every difference explained with a ROM reference.
- **Time measurement:** `HH_FPS`/`HH_PHASE` before and after (feedback: measure first, then optimise).

## Phase 1: shader for the 3D world (core of the switch)

Only `context_flush()` changes; the game code stays as it is. The GL context stays a **compatibility profile** in this phase, so the 2D code keeps working.

- **VBO instead of client arrays:** one stream buffer per frame (orphaning or persistent mapping), with a VAO.
- **One shader, PVR2 TSP as the model.** Per strip it gets a small state word (uniform or vertex attribute, so strips can be batched):
  - **Texture:** point or bilinear, according to the FILT bit. Twiddled/VQ is already decoded on load (`pvr_texture.c`), so the shader sees a normal RGBA texture.
  - **Shading instruction** (decal / modulate / modulate-alpha, `kmChangeStripIgnoreTextureAlpha`): an explicit switch instead of `GL_TEXTURE_ENV`.
  - **Vertex colour:** clamped to 0..1 as on the hardware (1185).
  - **Offset colour:** one shader term (still off by default, (1451)).
  - **Fog table:** the 128 entries as a 1D texture or uniform array, indexed exactly like `kmyFogTableLookup` from 1/w. This replaces the fog-coordinate trick (649) and is bit-exact to the index computation. NFOG is a bit.
  - **Punch-through:** `discard` below the threshold (`kmySetPunchThroughThreshold`).
  - **Night vision** (1137): a colour mask as a uniform instead of `glColorMask` plus a clear.
- **Kept:** blending stays fixed-function blend state (ADDI = `SRC_ALPHA, ONE`). Shadow volumes stay stencil-based; the PVR modifier volume is exactly a two-sided inside test.
- **Done when:** the reference frames show no unexplained difference, and the frame time is the same or lower.

## Phase 2: move 2D/HUD over, then core profile

- **Small immediate API:** `im_begin(prim)`, `im_color`, `im_uv`, `im_vertex`, `im_end` (around 100 lines). It records into the same stream buffer and uses the same shader with an "ortho/2D" flag.
- **Port the 28 files mechanically,** one file per step with a reference frame of the affected screen (pause menu, map, radar, BANKHACK, fonts, FMV).
- **Replace the matrix stack** (`glOrtho`/`glPushMatrix`) with an explicit projection per 2D call.
- **Then the core profile:** `SDL_GL_CONTEXT_PROFILE_CORE` 3.3. The control arm `HH_RENDER_FF=1` ends here and is removed only once all reference frames match.

## Phase 3: PVR-exact parts that only shaders allow

Before each item, read the ROM: which mode does Headhunter set?

- **Translucent sorting. ANSWERED (todo.md (1453)): the 3D world is AUTOSORT.**
  - `FUN_8c04e7de` fills the Kamui system configuration at 0x8c149f64. It sets `nPassDepth` = 2.
  - Pass 0 `dwRegionArrayFlag` = 0xa0: `KM_PASSINFO_AUTOSORT` + `USE_ANOTHERLIST` + `UA_OPMOD_AS_TRMOD`. Its buffer is 2.5 MB, split 60 % opaque, 10 % opaque modifiers, 20 % translucent, 10 % punch-through.
  - Pass 1 = 0xa1: `PRESORT` with the same extras. Its buffer is 320 KB, split 30 % opaque, 70 % translucent. Z is cleared between passes, because `DISABLE_Z_CLEAR` is not set.
  - Checked against the raw opcodes (`mov.w` literals at 0x8c04e9c8/0x8c04e9ca).
  - Pass 0 is the world; the pass switch `_kmContinuePass` sits at 0x8c189a38. The world HUD (`FUN_8c04ddb4`) and the error/loading screens draw in pass 1, i.e. presorted in submission order, over a cleared Z.
  - Consequences for the port:
    - **World translucency** needs per-pixel sorting. **Built in (1454):** a per-triangle back-to-front sort on the CPU in TRANS0/TRANS1 (`HH_TRANS_SORT=0` = old), costing 0.4 ms per frame. It is wrong only for intersecting triangles. Still open for phase 3: exact per-pixel sorting (depth peeling or per-pixel lists).
    - **HUD:** submission order is correct, as the port already does.
    - `UA_OPMOD_AS_TRMOD`: the opaque modifier volumes (the shadows) also apply to translucent polygons. **Built in (1455):** the parity is rebuilt against the nearest translucent receiver layer (depth saved and restored via an FBO blit), and translucent receivers are drawn split by the stencil, with colour × intensity inside the volume (`HH_TRANS_SHADOW=0` = old). This is an approximation: layers behind the nearest receiver take its result.
- **Depth:**
  - The PVR compares 1/w as a float, with no near/far plane. The world context uses **KM_GREATEREQUAL** (todo.md (1518)), the same as the port's `GL_LEQUAL`.
  - With reversed-Z (`glClipControl` 4.5 or the `ARB_clip_control` extension) and a float depth buffer, distant z-fighting disappears and the depth relationship becomes closer to the hardware.
  - Check: do the outdoor levels currently z-fight at a distance? **Yes, and even close up (todo.md (1517)):** near 0.1 with far planes up to 8.5e6. **First step built:** near = 1.0, the DC's own strip clip. That removed the moiré on the lab's alarm glow, the flicker on C1's kerb and a dark wedge on the bike's tail light. Reversed-Z remains the exact solution.
- **Modifier volumes beyond shadows. ANSWERED (todo.md (1516)):** the ROM switches the PVR's global **cheap-shadow mode** on (`FUN_8c03f256`: `_kmSetCheapShadowMode(0x99)`). In that mode a pixel inside a volume is only scaled by the intensity (0x99/0xff); there is **no second TSP parameter set**. `kamui2.c` already does exactly this (`g_cheap_intensity`). The shader needs one intensity multiply from the stencil bit, nothing more.
- **Not needed:**
  - The bump unit. **Ruled out (todo.md (1516)):** no cd1 texture uses PVR pixel format 4 (BUMP); all 10223 PVRs are 0/2/3/5. The only "BUMP" strings in the ROM (`BUMP01`..`BUMP16`, 0x8c13c174..) are the medallion parts of the pause menu (`FUN_8c09b878`, `pause_menu.c`).
  - Palette textures (already expanded on load).

## Phase 4: enhanced mode, conservative

All of these are off by default and switched through `headhunter.cfg`:

- **Internal resolution and MSAA:** render to an FBO and scale. Faithful mode = 640×480 nearest-neighbour as a selectable look.
- **Anisotropic filtering:** only on bilinear surfaces; point-sampled surfaces stay point-sampled.
- **Widescreen:** projection only; the HUD stays anchored at 4:3. The risk is culling decisions in the ROM that assume a 4:3 frustum, so measure that.

## Phase 5 (distant future): ray tracing

### What it requires

- **An API with ray tracing.** OpenGL has none, so this means **Vulkan** (`VK_KHR_acceleration_structure` + `VK_KHR_ray_query`). Phase 5 therefore requires a **backend abstraction:** `kamui2.c` records API-neutrally (this is already almost true with strips plus state words after phase 1/2), and a GL backend and a Vulkan backend consume the recording.
  - Reasonable intermediate step: build a Vulkan rasteriser first, identical to the GL path and checked with the same reference frames, and only then add RT.
- **Geometry on the GPU per object, not just pre-transformed vertices:**
  - **Static level geometry** (ASW inline geometry, BSPG surfaces): one BLAS per room, built once on level load.
  - **Rigid objects** (DYNO, doors, the bike): one BLAS per model, with an instance transform in the TLAS. The 3×4 matrices already exist (`object.c`, row-vector convention: transpose for Vulkan's `VkTransformMatrixKHR`).
  - **Skinned characters** (Jack, enemies): skinning on the GPU (compute), then a BLAS refit per frame. The CPU skinning in `aob_render_skinned` serves as the reference.
  - Translucent and ADDI surfaces: any-hit or a separate mask.
- **Material data the game does not have:**
  - The DC has no PBR. Textures are albedo, often with baked light.
  - Vertex colours are prelit (ASW) or computed per vertex (4 lights per object, `lighting.c`).
  - LMAP is not a lightmap but the receiver geometry of the glow pool ((1143)), i.e. additive light decals.
  - Light sources would have to be derived from data:
    - the level lights (`lighting.c`, the 4-slot table);
    - ADDI surfaces as emitters (neon, flames);
    - the glow pool (`glow_pool.c`).

### What it could be used for, ranked by benefit and fidelity

1. **Shadows.** Ray-traced instead of stencil volumes. Closest to the original, because the original already has hard shadow volumes. Soft shadows would be enhanced.
2. **Reflections on ENVM surfaces** (environment mapping, ENVM/ENVS): the original fakes reflections there, and RT would show the real thing. Only on surfaces that already carry ENVM in the original, so the art intent is kept.
3. **Ambient occlusion:** subtle, cheap with ray query.
4. **Global illumination:** the biggest change to the look. It conflicts with baked vertex colours and the glow decals (double lighting). It would only make sense with "unlit" albedo, which the data does not separate, so it has the lowest priority.

### Risks

- The look moves away from the original. Every RT effect therefore needs its own switch, and the faithful mode stays the reference.
- Effort: the Vulkan backend alone is larger than phases 1-3 together.
- **Engine invariant:** game logic must not depend on render state; currently it does not (software pre-transform). Keep it that way.

## Order and size (rough)

| Phase | Content | Size | Prerequisite |
|---|---|---|---|
| 0 | Reference frames, diff tool | small | — |
| 1 | World shader in `context_flush` | medium | 0 |
| 2 | 2D/HUD via the immediate API, core profile | medium (many files, mechanical) | 1 |
| 3 | Sorting, depth, modifier modes (ROM first) | medium | 2 |
| 4 | Resolution/MSAA/widescreen | small | 1 |
| 5a | Backend abstraction + Vulkan rasteriser | large | 2 |
| 5b | RT shadows, reflections, AO | large | 5a |

Phases 0-3 improve **fidelity** (they are the real reason to switch). Phase 4 is convenience; phase 5 is a separate project on top.
