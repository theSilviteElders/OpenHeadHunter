#ifndef HH_ASSET_INDEX_H
#define HH_ASSET_INDEX_H

#include <stddef.h>

/* On-disk fallback for assets an .AOB names but the OPEN archive does not
 * contain.
 *
 * The DC has every archive it needs resident at once; this port keeps one
 * primary plus one supplemental AHF open, so a cross-archive reference
 * silently resolves to nothing. Measured on a level run: a HUD model asks for
 * `HEADHUNTER\TEXTURE\Font_Estile.PVR` (which lives in HEADHUNTER.AHF, under
 * TEXTURE\FONTS\) and two others ask for `Grenade.PVR`/`Mine.PVR` (HERO.AHF,
 * under TEXTURE\JACK\) -- 26 and 5 failed lookups in one run, one per frame,
 * because nothing remembered the miss either.
 *
 * ui_text.c's load_font already solved the same problem for font atlases the
 * same way (archive first, then the extracted tree); this generalises it so
 * every texture consumer gets it, instead of one more hand-rolled copy.
 *
 * Note the directory in the requested path is NOT reliable -- the model asks
 * for `TEXTURE\Font_Estile.PVR` while the file sits in `TEXTURE\FONTS\`, and
 * `TEXTURE\Grenade.PVR` is not even under the archive the path names. So the
 * match is on the basename, ranked by how many trailing path components agree
 * and by whether the archive directory matches the requested one, which keeps
 * genuinely ambiguous basenames (HERO/TEXTURE/JACK/GRENADE.PVR versus
 * HERO/TEXTURE/ANGELA/GRENADE.PVR) resolving to the nearer of the two rather
 * than to whichever the directory walk happened to reach first. */

/* Resolve an AHF-style path (backslashes, any case) to a real file under one
 * of the configured asset roots. Returns 1 and fills `out` on success, 0 on
 * failure. Both outcomes are memoised, so a miss costs one lookup, not one
 * per frame. */
int asset_index_find(const char *ahf_path, char *out, size_t out_size);

/* (2062) Name the running level's archive (any of "AHFDATA_S52_BA.AHF",
 * "S52_BA"): it wins among files of the same name. */
void asset_index_set_level(const char *archive);

/* Entries indexed, or 0 before the first lookup builds the index. For the
 * startup report. */
int asset_index_count(void);

#endif /* HH_ASSET_INDEX_H */
