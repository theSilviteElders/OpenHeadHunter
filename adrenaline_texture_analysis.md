# ADRENALINE_LOWPOLY.PVR — Texture Atlas Color Analysis

Source: `assets/ANGELA_F1/TEXTURE/ITEMS/ADRENALINE_LOWPOLY.PVR`
Decoded with `tools/blender_import/pvr_reader.py` → 128×128 RGBA, VQ-compressed Dreamcast PVR.

UV convention used below: `u` = column / 128 (0 = left edge), `v` = row / 128 (0 = **top** row of
the decoded image, increasing downward) — i.e. plain image pixel coordinates, not yet corrected
for however the renderer's texture sampler orients V.

This atlas is a **patchwork of disjoint regions** (typical low-poly Dreamcast asset), not a
continuous photographic wrap. Each material/decal owns its own rectangle; there is no single
smooth gradient across the whole image.

## Region map

| Region | UV rect (u × v) | Dominant color | Description |
|---|---|---|---|
| Left border strip | 0.00–0.09 × 0.00–0.44 | near-black / dark grey (≈8,8,8 → 40,45,45) | thin filler strip along the left edge of the upper half |
| **Yellow panel** | 0.13–0.41 × 0.00–0.44 | yellow-olive (≈140,125,25) | main yellow material — used by the dome and reused for the bottom trim ring |
| **Silver ribbed panel** | 0.44–1.00 × 0.00–0.44 | cool grey/silver (≈100–160, 110–170, 120–180), bright ribs up to (≈230,240,240) | main body material; 4 pairs of vertical light/dark ribbing stripes (brushed-metal look) |
| **Yellow accent band** | 0.00–1.00 × 0.45–0.51 | yellow (≈130,120,30) | thin full-width horizontal band, bordered by near-black seams directly above and below it |
| Black background fill | remainder of 0.00–1.00 × 0.51–1.00 | near-black (0–25 all channels) | base filler behind/around the decals below |
| Vent/circle decal | 0.00–0.28 × 0.56–0.85 | light-grey square background with a large black-centre circle | round vent or cap decal |
| Donut/ring decal | 0.34–0.62 × 0.56–0.88 | grey ring, black centre, small dot markings around the rim | valve/knob-style decal |
| Solid circle decal | 0.62–0.88 × 0.56–0.88 | grey/silver disc with a bright white highlight (≈246,246,246) | button/cap decal |
| **Display screen decal** | 0.00–0.31 × 0.85–1.00 | saturated teal/cyan (hue ≈180–185°, sat 0.5–1.0; e.g. 57,156,164 / 115,213,222), with thin white dashed horizontal lines | the measurement/LED display panel — this is the blue-green rectangle visible on one face of the syringe body in-game |
| Small teal decal | 0.81–1.00 × 0.85–1.00 | dark teal (≈0,57,65, saturation 1.0) | secondary, smaller display/vent square |

## How this maps onto the in-game model (from screenshot comparison)

Comparing against `compare/adrenalin_2.png` (pixel-sampled directly, see below), the real object's
visible surface, top to bottom, is:

1. Black (thin rim at the very tip of the dome)
2. Grey (shading band directly below the tip — gradient, not a flat color)
3. **Yellow** (large dome body) → uses the **yellow panel** region
4. *(direct transition, no black seam — confirmed by pixel sampling: RGB never drops below ≈(85,80,15) at this boundary)*
5. **Silver/grey** (main cylindrical body) → uses the **silver ribbed panel** region, with the
   **display screen decal** inset on one face only (not wrapped around the whole cylinder)
6. Black (band below the body)
7. **Yellow** (thin trim ring within/below the black band) → reuses the **yellow accent band** region
8. Black (continues below the ring, fading into the background shadow)

Note: there is **no black collar band between the dome and the silver body** in the real
screenshot — only a shading seam. An earlier version of the hand-authored UV profile in
`aob_parser.c` (`g_hand_uv_profiles`, band 4 "black collar") incorrectly assumed one; this should
be corrected to a silver/grey tone consistent with the body panel instead of the black band's UV.

## Method

Colors were classified programmatically per 8×8 pixel block using HSV: value < 0.10 → black,
saturation < 0.30 → grey/white (metallic tones are low-saturation even when cool-tinted), hue
35–75° → yellow, hue 150–220° → teal. Boundaries were then refined with 1-pixel-column/row scans
across each transition to find precise UV cut points.
