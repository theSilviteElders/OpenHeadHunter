#pragma once
/*
 * aob_export.h — split an already-parsed aob_model_t out to standalone files.
 *
 * Goal: eliminate the need to re-parse the raw AOB tag stream (FourCC
 * dispatch, forward-scanning, SIND/LINK/BWGT run-length decoding, the
 * three header variants, ...) at all for future consumers. Everything
 * aob_parser.c already resolved -- global vertex/UV/colour indices, the
 * per-vertex bone assignment, the node/skeleton hierarchy -- gets written
 * out as plain fixed-layout binary arrays plus one JSON manifest tying
 * them together. See aob_export.c's header comment for the exact format.
 *
 * Deliberately NOT exported (matches what the renderer itself doesn't use
 * either): BWGT blend data (vert_bones[]/bpnt_*) -- parsed by aob_parser.c
 * but not applied by default (see AGENTS.md's BWGT section); the
 * aob_viewer-only draw_verts[]/draw_indices[] bake (rest-pose-only,
 * redundant with the raw+indexed data exported here); mode-5 proximity
 * debug data.
 */

#include "aob_parser.h"

/*
 * aob_export_split — write model's data to out_dir (created if missing,
 * including parent directories). Returns 1 on success, 0 on failure
 * (message printed to stderr).
 */
int aob_export_split(const aob_model_t *model, const char *out_dir);
