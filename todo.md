# Headhunter PC Port — Todo

## Status

AOB parser works for simple 3-vertex models (WNDMENU_GLOW01, HUD_AMMO, INDICATORITEM). All parse with correct vertex counts, auto-generated sequential indices, and surface texture bindings. POIN count field is 65535 in the file (ignored; computed from data size).

## Next Steps

- [ ] Test more complex model (e.g. BACK_RING.AOB from ANGELA_F1.AHF) to validate >3 vertex counts
- [ ] Parse `IND\x04` data properly (currently skipped) — likely triangle-strip vertex indices
- [ ] Render AOB models in the grid scene alongside PVR textures
- [ ] Remove temporary debug output (tag trace, hex dumps) before final commit

## Known Issues

- POIN count = 65535 in the file — count computed from remaining data size; `comp` field also garbage
- TEXA texture atlas tag is unhandled (falls through to default/linear scan)
- No animation support yet (MANI, ANIM, LOOP etc. tags ignored)
