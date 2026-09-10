#ifndef HH_APT_LOADER_H
#define HH_APT_LOADER_H

#include <stdint.h>
#include <stddef.h>

// .APT — ActionPoint resource. Standalone files (not AHF tags), found
// under assets/<LEVEL>/ACTIONPOINTS/*.APT (confirmed via the AHF-internal
// path HEADHUNTER\ACTIONPOINTS\<name>.APT, e.g. GASSTATION.APT in
// S22_GS.AHF). Ground-truthed via FUN_8c018920 (API[468]'s real body) and
// validated byte-exact (zero leftover bytes) against all 14 real .APT
// files currently in assets/. See docs/formats.md's "APT" section.
//
// On-disk layout (all fields little-endian):
//   uint32 magic          = 0x29a (666) -- version check, DC errors
//                            "Wrong version of action point file" otherwise
//   uint32 reserved_count  -- always 1 in every real sample; FUN_8c018920
//                            allocates the pool as reserved_count+entry_count+1
//                            slots and sets the live count to reserved_count
//                            *before* appending entries, so index 0 (and any
//                            further reserved indices) is left as a zeroed,
//                            never-explicitly-registered placeholder slot
//   uint32 entry_count
//   entry_count records, each 28 bytes:
//     int32  raw[6]         -- NOT reinterpreted as float bits: the DC casts
//                             each with a plain int->float conversion
//                             ((float)iStack_1c) before storing. Values seen
//                             in real files (tens of thousands, matching
//                             other in-level world coordinates) confirm
//                             these are two 3-float groups (position +
//                             a second vec3).
//                             (613) NICHT MEHR "opaque": `FUN_8c018480`
//                             kopiert sie mit zwei `FUN_8c123e20`-Aufrufen,
//                             und die Funktion ist seit todo.md (611) ein
//                             BLOCKKOPIERER von `r0` Bytes. Beide Aufrufe
//                             tragen `r0 = 0xc`:
//                                 0x8c0184b8: r0=0xc
//                                 0x8c0184d8: r0=0xc
//                             Also zweimal 12 Byte -- zwei Vec3, direkt
//                             gemessen. Was eine fruehere Sitzung ueber
//                             "strukturelle Elimination" erschlossen hatte
//                             (docs/formats.md), steht damit auch als Zahl
//                             im Aufruf. Die semantische Aufteilung
//                             (Position gegen Richtung) bleibt offen -- die
//                             Groesse sagt, WIE VIEL kopiert wird, nicht
//                             wofuer es steht.
//     int32  type_id
//   uint32 reserved_count2 -- always equals reserved_count in every real sample
//   uint32 zone_count       -- independent of entry_count (NOT the same value)
//   zone_count records, each variable-length:
//     uint32 index_count
//     index_count x int32   -- ActionPoint entry indices (1-based against
//                             entry_count, matching the reserved-index-0
//                             convention above) relevant to this zone.
//                             This is DAT_8c147b58 on the DC: the table
//                             FUN_8c018c60 walks per-frame, keyed by the
//                             .ACT zone tree's classification result
//                             (API[464]/asb_actionpoint_zone_classify), to
//                             bulk-mark ActionPoints "active" for whichever
//                             zone the player currently occupies.

typedef struct {
    float pos[3];   /* first 3 of the 6 raw ints, converted to float -- see field-split caveat above */
    float dir[3];   /* remaining 3 */
    int   type_id;
} AptEntry;

typedef struct {
    int   *indices;   /* entry indices relevant to this zone (1-based) */
    int    count;
} AptZoneList;

typedef struct {
    AptEntry    *entries;
    int          entry_count;
    int          reserved_count;   /* leading reserved/placeholder slot count, always 1 in practice */

    AptZoneList *zones;
    int          zone_count;
} AptFile;

// Parses an in-memory .APT file. Returns 1 on success, 0 on malformed/
// unrecognized data (bad magic or a truncated/short buffer). On success,
// file owns malloc'd arrays -- release with apt_free(). On failure, file
// is left zeroed (safe to apt_free() a failed load, it's a no-op).
int  apt_load(AptFile *file, const uint8_t *data, size_t size);

// Convenience wrapper: reads the whole file at `path` and calls apt_load().
int  apt_load_file(AptFile *file, const char *path);

void apt_free(AptFile *file);

#endif
