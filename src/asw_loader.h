#ifndef HH_ASW_LOADER_H
#define HH_ASW_LOADER_H

#include <stdint.h>
#include "aob_loader.h"
#include "object.h"

/* Ein Bodendreieck aus der GBSP-Schlussliste. Layout und Bedeutung sind aus
 * dem LESER `FUN_8c077d9c` uebernommen; Einzelheiten am Feld `gbsp_ground`
 * weiter unten. */
typedef struct {
    uint16_t obj_index;   /* +0x00 Index in die OBJS-Liste           */
    uint16_t v[3];        /* +0x02/+0x04/+0x06 Vertexindizes in POIN */
    uint16_t surface;     /* +0x08 Untergrundart, siehe gbsp_ground  */
} GbspGroundTri;

/* Ein Eintrag des gemeinsamen Objektregisters -- des Port-Gegenstuecks zu
 * `*0x8c2d3030`. Auf der DC tragen sich dort ZWEI Erzeuger ein, in
 * Dateireihenfolge: `FUN_8c0bade4` je `OBJS`-Satz und der `.ASW`-Lader selbst
 * je `LGTS`-Satz (`0x8c0bcab2`, mit dem Ergebnis des Lichtlesers
 * `FUN_8c0b9df8`). Genau dieses Feld indizieren die Bodendreiecke.
 *
 * Belegt ueber den ganzen Korpus, siehe todo.md (393): gegen `OBJS + LGTS`
 * haelt die Grenze in 81 von 81 Dateien, und der knappste Fall beruehrt sie
 * exakt (E2_HQ_2: 390 + 3 = 393 Eintraege, groesster Index 392).
 *
 * `ordinal` ist die laufende Nummer INNERHALB der eigenen Art -- fuer
 * `ASW_REG_LGTS` also der Index in `asw_light(i)`, fuer `ASW_REG_OBJS` die
 * Nummer des OBJS-Satzes in der Datei. Der Verweis auf ein erzeugtes
 * GameObject fehlt noch: der Port legt Objekte an vier verschiedenen Stellen
 * an und erzeugt fuer 691 OBJS-Saetze nur 330 Objekte. Diese Zuordnung ist
 * der naechste Schritt und wird hier bewusst NICHT geraten. */
typedef enum { ASW_REG_OBJS = 0, ASW_REG_LGTS = 1 } AswRegKind;

typedef struct {
    uint8_t kind;      /* AswRegKind */
    int     ordinal;   /* laufende Nummer innerhalb der Art */
    int     file_off;  /* Dateioffset der Marke -- nur zur Diagnose (394) */
    int     obj_index; /* erzeugtes GameObject, oder -1 -- siehe (408) */
} AswRegEntry;

/* LODO -- ein Objekt verweist per REGISTERINDEX auf ein anderes.
 *
 * ROM: `FUN_8c0bade4` Fall 3 liest `u16 registry_index` + `u16 lod_level`,
 * legt `_DAT_8c2d3030[registry_index]` als Zeiger ab und uebernimmt dessen
 * ALPA-Byte. Der Port hat den Index bis (408) verworfen und stattdessen
 * `OBJECT\<NAME>.AOB` gesucht -- 7599-mal vergeblich, siehe (406).
 *
 * Hier wird der Verweis gelesen und aufgeloest; ANGEWANDT wird er noch
 * nicht: das Modell des Zielobjekts zu teilen erfordert eine
 * Besitzmarkierung in `objman_clear()`/`objman_remove()`, und die liegen in
 * `src/object.c`. Siehe (408) fuer den offenen Rest. */
typedef struct {
    int owner_reg;   /* Registerindex des verweisenden Objekts */
    int ref_reg;     /* Registerindex des Ziels               */
    int level;       /* LOD-Stufe aus der Datei               */
    int owner_obj;   /* GameObject des Verweisenden, oder -1  */
    int ref_obj;     /* GameObject des Ziels, oder -1         */
} AswLodoRef;

int                asw_lodo_count(void);
const AswLodoRef  *asw_lodo_entry(int i);

/* LODM -- die Umschaltentfernungen des LOD-BESITZERS.
 *
 * ROM: `FUN_8c0bade4` Fall 2 liest `u16 count` + `count x f32`, quadriert
 * jeden Wert und ersetzt 0.0 zuvor durch 0.001 (keine Nullentfernung), und
 * legt daneben ein `count`-Zeigerfeld an, dessen Platz 0 das Objekt selbst
 * ist. Zusammen mit den `LODO`-Stufen aus (408) ist das die vollstaendige
 * Tier-Struktur -- die der Port bis (415) aus NAMEN erraten hat.
 *
 * `dist[]` haelt die Werte so, wie sie in der Datei stehen (nicht
 * quadriert); wer die ROM-Semantik will, quadriert selbst. Siehe (416). */
#define ASW_MAX_LOD_TIERS 8

typedef struct {
    int   owner_reg;                 /* Registerindex des Besitzers */
    int   owner_obj;                 /* GameObject, oder -1         */
    int   count;                     /* Zahl der Stufen             */
    int   stored;                    /* wieviele in dist[] passten  */
    float dist[ASW_MAX_LOD_TIERS];
} AswLodmEntry;

/* LOD-Auswahl nach Kameratiefe (433). `fwd` muss normiert sein.
 * `reference` = globale Bezugsentfernung, 0 nimmt die DC-Vorgabe 8000. */
int                 asw_lod_select_by_depth(const float eye[3], const float fwd[3],
                                            float reference);

int                 asw_lodm_count(void);
const AswLodmEntry *asw_lodm_entry(int i);


// ASW tag constants (4-byte ASCII)
#define ASW_TAG(a,b,c,d) ((uint32_t)((a)|((b)<<8)|((c)<<16)|((d)<<24)))

#define TAG_WRLD ASW_TAG('W','R','L','D')
#ifndef TAG_VERS
#define TAG_VERS ASW_TAG('V','E','R','S')
#endif

/* (398) Diese Deklarationen standen bis hierher INNERHALB des
 * `#ifndef TAG_VERS`-Blocks darueber. In jeder Uebersetzungseinheit, die
 * `TAG_VERS` schon von woanders hat, fielen sie ersatzlos weg -- der
 * Aufrufer sah dann nur eine implizite Deklaration. Aufgefallen beim
 * Einhaengen von `asw_apply_color_state` in `asb_api.c`; der Fehler ist
 * aelter und betraf `asw_registry_count` und die Bodendreiecke genauso.
 * ---------------------------------------------------------------------
 * Bodendreiecke des zuletzt geladenen Levels (GBSP-Schlussliste).
 * Verbraucher auf der DC: FUN_8c077d9c -- Bodenhoehe und Untergrundart.
 * Dieser Port parst sie seit 2026-08-26; einen Verbraucher hat er noch
 * nicht, und das steht hier, damit die Zahl nicht fuer eine Wirkung
 * gehalten wird. */
/* COLA-Farbzustand: eine Zeile der Farbbank auf alle passenden Objekte
 * kopieren. `group < 0` = alle (so macht es der ROM in FUN_8c11483e).
 * Rueckgabe: Zahl der veraenderten Objekte. Siehe (398). */
int                asw_apply_color_state(int group, int level);
/* (1357) FUN_8c113f14 je Bild ueber alle COLA-Baenke; Rundruf FUN_8c114b42 */
int                asw_cola_tick(void);
void               asw_cola_model_tick(void *aob_model);   /* (1903) AOBModel that is no object */
/* (1701) eine herausgeloeste Bank (c->rows, c->sink gesetzt) auswerten */
void               asw_cola_eval_sink(struct AobCola *c);
void               asw_cola_arm_now(struct AobCola *c);   /* (1903) FUN_8c114a14/114954 at load */
int                asw_cola_broadcast(int id, int value);
/* (1722) FUN_8c1146e6(id, from, to): run the states from..to-1 once */
int                asw_cola_play(int id, int from, int to);
int  asw_cola_reverse(int id);   /* (1750) FUN_8c114c7c */

/* API[407]: Helligkeitsversatz auf allen Vertexfarben (FUN_8c113514).
 * Rueckgabe: Zahl der veraenderten Objekte. Siehe (399). */
int                asw_shift_vertex_colors(float delta);

/* API[406]: Kontrast/Saettigung um den Grauwert, Prozent (FUN_8c113154).
 * Positiv = vom Mittel weg, negativ = zum Mittel hin. Siehe (413). */
int                asw_saturate_vertex_colors(float percent);

/* Das gemeinsame Objektregister des zuletzt geladenen Levels. */
int                asw_registry_count(void);
const AswRegEntry *asw_registry_entry(int i);
void               asw_registry_reset(void);

/* (1203) TL2W/TL3W/TL4W: the lamp objects of a junction TYPE (group 0/1/2 =
 * 2/3/4 ways), per direction the registry indices of its red / yellow /
 * green lamps (FUN_8c0ba5b8: u32 count, then count/3 u16 per colour).
 * Switched by the traffic-light phases (traffic.c, FUN_8c0f0ce0/0db0). */
#define ASW_TL_MAX_LAMPS 16
typedef struct {
    int      ndir;
    int      n[4];
    uint16_t lamp[4][3][ASW_TL_MAX_LAMPS];   /* [dir][0 red,1 yellow,2 green][k] */
} AswTlGroup;
const AswTlGroup  *asw_tl_group(int g);      /* NULL = this level has none */
void               asw_tl_reset(void);

int                  asw_ground_tri_count(void);
const GbspGroundTri *asw_ground_tri(int i);
void                 asw_ground_tris_reset(void);
/* (695) FUN_8c077d9c: the ground under (x, z) from the GBSP list -- the
 * highest triangle at or below y_from (+50), else the lowest above it.
 * Returns 0 when no ground triangle covers the point. */
int                  asw_ground_probe(float x, float y_from, float z, float *out_y, int *out_surface);
/* (1306) FUN_8c0f9058: the ground term under a bike wheel at P (contact
 * height), axis = the bike matrix's third row, r = wheel radius; the walk's
 * last surface (G_8c240300). -9999999 = none. */
float                asw_wheel_ground(const float axis[3], const float P[3], float r, int *surface);
int   asw_ground_profile(const float A[3], const float B[3], float *s, float *y, int max);   /* (1933) */
int                  asw_gbsp_loaded(void);   /* (1805) a GBSP ground tree is present */
void                 asw_wm_rowvec(const float wm[12], float out[12]);   /* (1630) world_matrix -> v x M */
int                  asw_ground_probe_all(float x, float y_from, float z, float *out_y, int *out_surface);   /* (1271) every triangle */
int                  asw_ground_probe_tree(float x, float y_from, float z, float *out_y, int *out_surface);   /* (1271) DC descent, -1 = no tree */
int                  asw_ground_height_rank(float x, float y, float z, float *out_y, int *out_surface);   /* (1282) FUN_8c078758 */
/* (1067) asw_ground_probe plus the triangle's upward unit normal (may be NULL) */
/* (2080) FUN_8c07a23c: segment against the GBSP ground, nearest hit; 1 = hit */
int                  asw_ground_segment(const float a[3], const float b[3], float point[3], float normal[3], int *surface);
int                  asw_ground_probe_normal(float x, float y_from, float z, float *out_y,
                                             int *out_surface, float out_normal[3]);
#define TAG_OBJS ASW_TAG('O','B','J','S')
#define TAG_GNDO ASW_TAG('G','N','D','O')
#define TAG_NAME ASW_TAG('N','A','M','E')
#define TAG_POIN ASW_TAG('P','O','I','N')
#define TAG_OBJE ASW_TAG('O','B','J','E')
#define TAG_WSND ASW_TAG('W','S','N','D')
#define TAG_BSPG ASW_TAG('B','S','P','G')
#define TAG_BSPT ASW_TAG('B','S','P','T')
#define TAG_GBSP ASW_TAG('G','B','S','P')
#define TAG_HPL_ ASW_TAG('H','P','L','_')
#define TAG_WROA ASW_TAG('W','R','O','A')
#define TAG_BSPX ASW_TAG('B','S','P','X')
#define TAG_ROAS ASW_TAG('R','O','A','S')
#define TAG_ROAE ASW_TAG('R','O','A','E')
#define TAG_TL2W ASW_TAG('T','L','2','W')
#define TAG_TL3W ASW_TAG('T','L','3','W')
#define TAG_TL4W ASW_TAG('T','L','4','W')
#define TAG_WPED ASW_TAG('W','P','E','D')
#define TAG_EEOF ASW_TAG('E','E','O','F')
#ifndef TAG_EOF_
#define TAG_EOF_ ASW_TAG('E','O','F','_')
#endif
#ifndef TAG_DATA
#define TAG_DATA ASW_TAG('D','A','T','A')
#endif
#define TAG_3DTM ASW_TAG('3','D','T','M')

// Inline mesh tags (also appear in AOB)
#ifndef TAG_RADI
#define TAG_RADI ASW_TAG('R','A','D','I')
#endif
#ifndef TAG_BBOX
#define TAG_BBOX ASW_TAG('B','B','O','X')
#endif
#ifndef TAG_ALPA
#define TAG_ALPA ASW_TAG('A','L','P','A')
#endif
#define TAG_POS_ ASW_TAG('P','O','S','_')
#define TAG_LMAP ASW_TAG('L','M','A','P')
#define TAG_SURF ASW_TAG('S','U','R','F')
#define TAG_SIND ASW_TAG('S','I','N','D')
#define TAG_TEXT ASW_TAG('T','E','X','T')
#define TAG_UVVE ASW_TAG('U','V','V','E')
#define TAG_ARGB ASW_TAG('A','R','G','B')
#define TAG_FILT ASW_TAG('F','I','L','T')
#define TAG_BILI ASW_TAG('B','I','L','I')
#define TAG_VISA ASW_TAG('V','I','S','A')  /* u16 len + len Byte -- Eintrag 26 */
#define TAG_SURS ASW_TAG('S','U','R','S')
#define TAG_SURE ASW_TAG('S','U','R','E')
#define TAG_SLEN ASW_TAG('S','L','E','N')

// Texture atlas (used in IND\x04 geometry blocks)
#define TAG_TEXA ASW_TAG('T','E','X','A')
/* Environment mapping, one payload byte (the reflection strength). Opens the
 * surface's second texture layer -- see surf_env_mode[] in aob_loader.h. */
#define TAG_ENVM ASW_TAG('E','N','V','M')
#define TAG_ENVS ASW_TAG('E','N','V','S')

// IND\x04 container (4th byte = 0x04)
#define TAG_IND4 ASW_TAG('I','N','D',0x04)

// Environmental lighting tags (appear at ASW top-level before any OBJE)
#define TAG_SUNL ASW_TAG('S','U','N','L')
#define TAG_LGTS ASW_TAG('L','G','T','S')
#ifndef TAG_POSI
#define TAG_POSI ASW_TAG('P','O','S','I')  /* position subtag inside OMNI payload; same 4 bytes as aoa_loader.h's TAG_POSI */
#endif

// Environmental prop placement (29/81 ASW files)
// INMA: zero payload → NAME → RADI → BBOX → ALPA → MATR(48)
// INOB: u16 byte-count prefix, then similar sub-tag block
#define TAG_INMA ASW_TAG('I','N','M','A')
#define TAG_INOB ASW_TAG('I','N','O','B')

// Inline mesh metadata tags (non-geometry — skip to reach POIN/SURF)
#define TAG_2BOX ASW_TAG('2','B','O','X')
#define TAG_SUN_ ASW_TAG('S','U','N','_')
#define TAG_NOPO ASW_TAG('N','O','P','O')
#define TAG_HOTS ASW_TAG('H','O','T','S')
#define TAG_FALL ASW_TAG('F','A','L','L')
#define TAG_INTE ASW_TAG('I','N','T','E')
#define TAG_CONT ASW_TAG('C','O','N','T')
#define TAG_FSUR ASW_TAG('F','S','U','R')
#define TAG_LODM ASW_TAG('L','O','D','M')
#define TAG_LODO ASW_TAG('L','O','D','O')  /* u16 + u16 lod_index; precedes NAME in some INOB blocks -- see todo.md's LOD-object investigation */
#define TAG_MATR ASW_TAG('M','A','T','R')
#define TAG_OMNI ASW_TAG('O','M','N','I')

// Remaining LGTS sub-tags. Full set, in the ROM's own table order
// (0x8c13d7b8, dispatched by the 19-entry braf table at 0x8c0b9ff4):
//   NAME COLO OMNI SPOT DIRE SUN_ NODE POSI NOPO
//   HOTS FALL INTE CONT FASR FAER NAER LGTE LGAN ROGR
#define TAG_SPOT ASW_TAG('S','P','O','T')
#define TAG_DIRE ASW_TAG('D','I','R','E')
#define TAG_NODE ASW_TAG('N','O','D','E')
#define TAG_FASR ASW_TAG('F','A','S','R')
#define TAG_FAER ASW_TAG('F','A','E','R')
#define TAG_NAER ASW_TAG('N','A','E','R')
#define TAG_LGTE ASW_TAG('L','G','T','E')
#define TAG_LGAN ASW_TAG('L','G','A','N')
#define TAG_ROGR ASW_TAG('R','O','G','R')

// 27 BSPG sub-object tag constants (from FUN_8c0bdd40 dispatch table)
#define TAG_OBLI ASW_TAG('O','B','L','I')
#define TAG_SHAD ASW_TAG('S','H','A','D')
#define TAG_2DOB ASW_TAG('2','D','O','B')
#define TAG_3DND ASW_TAG('3','D','N','D')
#define TAG_2DND ASW_TAG('2','D','N','D')
#define TAG_2DPS ASW_TAG('2','D','P','S')
#define TAG_LINK ASW_TAG('L','I','N','K')
#define TAG_UVAN ASW_TAG('U','V','A','N')
#define TAG_NVER ASW_TAG('N','V','E','R')
#define TAG_NLNK ASW_TAG('N','L','N','K')
#define TAG_NOLK ASW_TAG('N','O','L','K')
#define TAG_BPNT ASW_TAG('B','P','N','T')
#define TAG_BWGT ASW_TAG('B','W','G','T')
#define TAG_BLNK ASW_TAG('B','L','N','K')
#define TAG_MIXS ASW_TAG('M','I','X','S')
#define TAG_C2NI ASW_TAG('C','2','N','I')
#define TAG_N2CI ASW_TAG('N','2','C','I')
#define TAG_COLA ASW_TAG('C','O','L','A')
#define TAG_COLO ASW_TAG('C','O','L','O')
#define TAG_VALP ASW_TAG('V','A','L','P')

// Backdrop (.abd) file tags -- see AGENTS.md's "FUN_8c0bdd40's 27-tag
// SubObject dispatch" section for the full byte-exact writeup.
#define TAG_BACK ASW_TAG('B','A','C','K')
#define TAG_BCOL ASW_TAG('B','C','O','L')
#define TAG_MIMA ASW_TAG('M','I','M','A')  /* 2 Byte -- Tabelle 0x8c13d674, FUN_8c0b8f2e */
#define TAG_ADDI ASW_TAG('A','D','D','I')  /* ohne Nutzlast -- setzt Flaechenflagge 0x10 */
#define TAG_NFOG ASW_TAG('N','F','O','G')  /* 0-byte marker between TEXT and SURE; likely "no fog" for 2D backdrop objects, unconfirmed */
#ifndef TAG_USRN
#define TAG_USRN ASW_TAG('U','S','R','N')  /* artist-credit metadata, u16 len + string */
#endif
#ifndef TAG_USRC
#define TAG_USRC ASW_TAG('U','S','R','C')  /* artist-credit metadata, u16 len + string */
#endif

// Parsed Backdrop (.abd) file: BACK placement floats, BCOL sky-gradient
// colors, and one or more SubObject geometry blocks (parsed via the
// already-implemented bspg_parse_subobj_stream()).
typedef struct {
    float    back_floats[3];   // BACK payload, meaning not confirmed (~3072/128/-128 in the one sampled file)
    int      bcol_count;
    float    bcol_colors[8][3]; // BCOL sky-gradient RGB triples (count capped at 8)
    char     name[64];          // OBJS+NAME string, e.g. "Backdrop_Gasstation"
    int      subobj_count;
    void    *subobjs;           // BSPGSubObject*, one per parsed geometry block
} BackdropData;

extern BackdropData g_backdrop;

void asw_clear_backdrop(void);
void asw_load_backdrop_fallback(void);
/* Wirft den Vertexfarb-Cache der BSPG-Levelgeometrie weg (todo.md 555).
 * `asw_clear_bspg()` ruft es selbst; von aussen noetig, wenn sich die
 * Lichter aendern, ohne dass die Geometrie neu geladen wird. */
void bspg_invalidate_vertex_colours(void);
/* HH_BSPGCOL_TEST=1 */
void bspg_vcol_selftest(void);
void backdrop_free(BackdropData *bd);
int  abd_parse(const uint8_t *data, int size, BackdropData *out);

// Sub-polygon of a BSPG collision polygon (vertex loop, usually 4 verts)
typedef struct {
    int    vert_count;
    float *verts;       // flat [vert_count × 3], XYZ world coords
} BspgSubPoly;

// One collision polygon in the BSPG section (may have multiple sub-polygons)
typedef struct {
    int         n_sub_polys;
    BspgSubPoly *sub_polys;
} BspgCollPoly;

// Dispatch table for 27 BSPG sub-object types (indexed by case 0..0x1a)
extern const uint32_t bspg_sub_tags[27];

/* One SURS surface inside a sub-object: a triangle-strip run list plus the
 * SIND corner stream and the texture name.
 *
 * SIND is the same triple stream the AOB parser uses -- each strip corner is
 * an independent (vertex_idx, uv_idx, argb_idx) u16 triple, hence 6 bytes per
 * entry (see AGENTS.md's SIND invariant). SLEN gives one byte per strip.
 * TEXT is a u16-length-prefixed texture name. */
#define BSPG_MAX_SURS   16
#define BSPG_MAX_SLEN   256
typedef struct {
    char      texture[64];
    int       n_strips;
    uint8_t   strip_lens[BSPG_MAX_SLEN];
    int       n_corners;
    uint16_t *sind;        /* n_corners * 3 */
    uint32_t  vram;        /* kamui2 texture handle, 0 = none; filled lazily */
    int       tex_tried;   /* 1 once the texture load has been attempted */
    int       nofog;       /* (2069) the NFOG tag: drawn without fog (0x8c02efe0) */
} BSPGSurface;

// Per-sub-object data from the 27-entry FUN_8c0bdd40 dispatch
typedef struct {
    // NAME (case 0)
    uint16_t   name_count;
    uint8_t   *name_data;

    // OBLI (case 1)
    uint16_t   obli_count;
    float     *obli_data;

    // ALPA (case 2)
    uint8_t    alpha;

    // SHAD (case 3)
    uint16_t   shadow_u1;
    uint16_t   shadow_u2;

    // 2DOB flag (case 4)
    int        has_2dob;

    // 3DND (case 5) / 2DND (case 6) / 2DPS (case 7)
    int        is_3d;
    int        is_2dps;
    uint8_t    ps_data[12];

    // LINK (case 8) — surface index list
    uint16_t   link_count;
    uint16_t  *link_data;

    // UVVE (case 9) — UV data (8-byte entries)
    uint16_t   uvve_count;
    uint8_t   *uvve_data;

    // ARGB (case 11) — color data
    uint16_t   argb_count;
    uint32_t  *argb_data;

    // NVER (case 12) — normal vectors
    uint16_t   nver_count;
    float     *nver_data;

    // NLNK (case 13) — normal link
    uint16_t   nlnk_count;
    uint32_t  *nlnk_data;

    // NOLK (case 14) — normal lookup
    uint16_t   nolk_count;
    uint32_t  *nolk_data;

    // POIN (case 15) — vertex positions
    uint16_t   poin_count;
    float     *poin_data;

    // BPNT (case 16) — bone point
    uint16_t   bpnt_count;
    float     *bpnt_data;

    // BWGT (case 17) — bone weights
    uint16_t   bwgt_count;

    // BLNK (case 18) — bone link
    uint16_t   blnk_count;
    uint32_t  *blnk_data;

    // SURF (case 19) — surface (16-byte entries)
    uint16_t   surf_count;
    uint8_t   *surf_data;

    // SURS (case 20) — surface sub-data. Each SURS opens an inline
    // SLEN/SIND/FILT/BILI/TEXT/NFOG/SURE stream (byte-exact formats confirmed
    // against real .abd files, see the case-20 handler). These used to be
    // parsed-and-discarded; they are kept now so Backdrop geometry can be
    // drawn (todo.md (87)).
    int          surs_count;
    int          n_surfaces;
    BSPGSurface  surfaces[BSPG_MAX_SURS];

    // COLA (case 25) — internal counter
    int        terminated; // true when OBJE (case 24) is hit
} BSPGSubObject;

// One 42-byte sub-object from the compact BSPG format.
// Internal layout varies by type — raw bytes kept for future decoding.
// type=0..5 appear to be BSP internal nodes; type=6 (~160 entries) are leaves.
#define BSPG_COMPACT_STRIDE 42
typedef struct {
    uint8_t type;                      // type group (0..type_count-1)
    uint8_t raw[BSPG_COMPACT_STRIDE];  // raw bytes, uninterpreted
} BSPGCompactSubObj;

// BSPG geometry data (from BSPG section of ASW file)
#define BSPG_MAX_VERTICES 65536
#define BSPG_MAX_INDICES 262144
#define BSPG_MAX_FACES 8192

typedef struct {
    // Accumulated totals across all sub-objects
    int vertex_count;
    int normal_count;
    int face_count;
    int index_count;

    float *vertices;      // [vertex_count][3] float
    float *normals;       // [normal_count][3] float
    uint16_t *indices;    // [index_count] triangle indices

    // Per-face: each face has a count of indices (vert_count * 3)
    uint16_t *face_vert_counts; // [face_count]
    uint16_t *face_indices_ptr; // packed u16 per-face indices

    // BSPG header: two u16s parsed by bspg_parse()
    uint16_t sub_obj_count; // count_a — number of BSP sub-objects
    uint16_t type_count;    // count_b — number of type-index u16s in stream

    // Type indices from the header
    uint16_t *type_indices;

    // Per-sub-object pair arrays (filled by FUN_8c0bdd40 sub-type dispatch)
    uint16_t pair8_count;   // local_28 + 0x1C
    uint16_t *pair8_data;   // local_28 + 0x24
    uint16_t pair13_count;  // local_28 + 0x1E
    uint16_t *pair13_data;  // local_28 + 0x28
    uint16_t pair14_count;  // local_28 + 0x20
    uint16_t *pair14_data;  // local_28 + 0x2C
    uint16_t pair18_count;  // local_28 + 0x22
    uint16_t *pair18_data;  // local_28 + 0x30
    uint16_t pair8b_count;  // local_28 + 0x40
    void    *pair8b_data;   // local_28 + 0x5C
    uint16_t pair9_count;   // local_28 + 0x3E
    void    *pair9_data;    // local_28 + 0x58
    uint32_t raw_buf;       // local_28 + 0x90

    // Sub-objects from tagged dispatch parsing
    int             subobj_count;
    int             subobj_count_parsed;
    BSPGSubObject  *subobjs;

    // Raw payload for compact-format BSPG (fallback when stride detection fails)
    uint8_t *raw_payload;
    int      raw_payload_size;

    // Compact format parsed sub-objects
    // Layout: 1 header byte + compact_count × BSPG_COMPACT_STRIDE(42) bytes
    // actual count = type_indices[type_count-1] (may differ from sub_obj_count)
    uint8_t            compact_hdr_byte;
    int                compact_count;
    BSPGCompactSubObj *compact_subobjs;

    // BSPT section: BSP split planes
    // Structure: u16 plane_count + plane_count × 22-byte entries
    // Each entry: 11 × u16 (mix of f16 spatial + u16 child/poly refs — format TBD)
    int       bspt_plane_count;
    uint8_t  *bspt_planes;     // raw: plane_count × 22 bytes

    // GBSP section: BSP geometry (tree + collision polygon refs)
    // Header: u16 total_count (= polygon/node count) + 0xFFFF sentinel
    // Body: variable-length FFFF-terminated records (BSP nodes + polygon lists)
    uint16_t  gbsp_total_count; // first u16 in GBSP payload
    uint8_t  *gbsp_raw;         // raw GBSP payload (after 'GBSP' FourCC tag)
    int       gbsp_raw_size;

    /* GBSP-Schlussliste: die BODENdreiecke. Ground truth ist der Leser
     * `FUN_8c077d9c` (die Bodenhoehen-Abfrage), nicht der Lader:
     *
     *     r14 = index * 10 + *0x8c2402ec          Satz
     *     r13 = OBJS[*(u16*)(r14 + 0)]            +0x00 = Objektindex
     *     r12 = r13[+0x24]                        POIN-Zeiger, Schrittweite 12
     *     Vertex = r12 + *(u16*)(r14 + 2) * 12    +0x02/+0x04/+0x06 = drei Ecken
     *     *(u16*)0x8c240300 = *(u16*)(r14 + 8)    +0x08 = UNTERGRUNDART
     *
     * Der DC-Lader `FUN_8c0bc3c0` (der `GBSP`-Tag-Behandler) liest die Liste
     * hinter dem Baum ein und setzt danach `*0x8c2402d4 = 1` -- das Tor, das
     * die Bodenabfrage abfragt, bevor sie ueberhaupt sucht.
     *
     * WICHTIG, weil naheliegend und falsch: `surface` ist NICHT das
     * `.ACT`-`surface_mask`-Material. Es ist eine eigene Aufzaehlung. Im
     * ganzen Korpus nimmt sie die Werte 0..9 an, darunter 1/3/4/8, die in
     * `.ACT` praktisch nicht vorkommen und dort auch keinen Namen haben.
     * Der Schrittklang-Waehler des Spieler-Haupttakts kennt nur 2/6/7/5
     * (Concrete/Wood/Metal/Water) und faellt fuer alles andere auf Concrete
     * zurueck. */
    /* (Die geparste Bodendreiecksliste haengt NICHT am Objekt, sondern am
     * Level -- siehe asw_ground_tri_count()/asw_ground_tri() unten. Die DC
     * haelt sie ebenfalls global.) */

    // Parsed collision polygons (correct format: FUN_8c0bbaa0)
    // BSPG section: u16 poly_count, then per-polygon:
    //   n_obj u16 refs, n_shad u16 refs, n_dyn u16 refs,
    //   n_sub_polys, per-subpoly: u32 vert_count + vert_count×12 bytes (xyz f32),
    //   n_sub_polys × u16 extra
    int           coll_poly_count;
    BspgCollPoly *coll_polys;
} BSPGGeometry;

typedef struct {
    char name[128];
    char version[8];
    int  object_count;
    int  bsp_face_count;
    int  bsp_vertex_count;
} AswInfo;

// Load an ASW file — parses tags and creates GameObjects in the manager
// Returns number of objects created, or <0 on error
int  asw_load(const char *path, ObjectManager *mgr);

// Load ASW into global object manager
int  asw_load_to_global(const char *path);

/* Archive entry path of the .ASW most recently loaded, or NULL. */
const char *asw_current_path(void);
void        asw_forget_current(void);   /* (1920) */

// Quick info without loading objects
int  asw_info(const char *path, AswInfo *info);

// Parse an embedded OBJE chunk (creates a GameObject)
 GameObject *asw_parse_obje(const uint8_t *data, int size, const char *name);

// Parse a tagged sub-object data stream (the 27-entry FUN_8c0bdd40 dispatch).
// Reads tags from 'data' starting at *offset, processes each tag's payload,
// and stores results in 'out'. Stops when TAG_OBJE (case 24) is encountered.
// Returns the offset after the last consumed byte, or <0 on error.
int  bspg_parse_subobj_stream(const uint8_t *data, int size, int *offset,
                               BSPGSubObject *out);

// Free a BSPGSubObject's dynamically allocated members
void bspg_subobj_free(BSPGSubObject *so);

// Parse BSPG data section — fills BSPGGeometry with vertex/index data.
// Handles both tagged (FourCC dispatch) and compact BSPG formats.
// Returns bytes consumed, or <0 on error.
int  bspg_parse(const uint8_t *data, int size, BSPGGeometry *geo);

// Free BSPG geometry data
void bspg_free(BSPGGeometry *geo);

// Global collision mesh — persists from last asw_load until next load or clear
extern BSPGGeometry g_bspg;
void asw_clear_bspg(void);

// WPED — pedestrian path data ("World PEDestrians"), ground-truthed 2026-07-20
// via the real DC loader (FUN_8c0ba7ac). Real per-level layout:
//   u16 path_count, then per path:
//     u16 type, u16 flag, "POIN" FourCC marker (4 bytes), u16 point_count,
//     point_count × 12 bytes (x,y,z float32)
// Confirmed against 7 real .ASW files (BEACHAREA/FACTORYAREA/FACTORYAREA_NIGHT/
// FACTORYAREA_ONLINE_RACE, 22-25 paths each) — exactly the levels whose ASB
// scripts call API[103]/init_pedestrian_crowd. Every point's Y was 0.0 in the
// real file decoded (2D ground waypoints).
//
// `type` is a CONFIRMED DEAD FIELD: read from the file and passed to
// FUN_8c0a2ddc (API[100]), whose entire body is `{ return; }` -- a true
// no-op even with real native args, not just an unused ASB stub. Kept here
// for fidelity to the on-disk format; has zero runtime effect on the DC.
//
// `flag` IS real and consumed: create_pedestrian_path (FUN_8c0a28e4) stores
// it verbatim at the path record's +4 field, and the per-pedestrian walker
// stepper (FUN_8c0a2de8) reads it to choose end-of-path behavior --
// flag==0 reverses direction (ping-pong/bounce along the same points),
// flag!=0 wraps around to the start (closed loop). Seen in {0,1} in real
// files, matching this exact boolean role.
typedef struct {
    uint16_t type;
    uint16_t flag;
    int      point_count;
    float   *points;   // [point_count][3], xyz world-space
} WpedPath;

typedef struct {
    int       path_count;
    WpedPath *paths;
} WpedData;

// (1208) DEAD ON CD1: the DC loader creates the paths only when a pedestrian
// TYPE is registered (G_8c151880 != 0, 0x8c0ba83e); types come only from
// API[102] -> FUN_8c0a2bf8, which has 0 call sites on cd1, and the spawner
// FUN_8c0a2c2c has no caller at all.  Kept parsed for format fidelity.
// Global pedestrian-path data — filled by TAG_WPED handler, cleared on next asw_load
extern WpedData g_wped;
void asw_clear_wped(void);

// Parse a WPED section (data points just past the "WPED" FourCC).
// Returns bytes consumed, or <0 on error.
int  wped_parse(const uint8_t *data, int size, WpedData *out);

// Free WpedData's dynamically allocated members
void wped_free(WpedData *wp);

// ROAS -- one road-node record, ground-truthed 2026-07-20 via manual SH4
// disassembly of FUN_8c0ba8d8 (no Capstone available in this environment;
// register-argument tracing over FUN_8c0a2388's call sites gave the exact
// per-field sizes without needing to transcribe Ghidra's collapsed
// condition chain -- see todo.md's road-network Follow-ups 4-10 for the
// full derivation and self-corrections along the way).
//
// Real per-node layout (each ROAS is its own repeated top-level ASW tag,
// one per node counted by the preceding WROA's u16 count -- NOT nested
// inside WROA's own bytes):
//   u16 flag          -- read but confirmed LOCAL-ONLY (never stored into
//                         the persisted record by FUN_8c0ba8d8); if
//                         nonzero, the fixed header below follows;
//                         if zero, no header/sub-tags are read at all
//                         (not yet seen in real data -- all real nodes
//                         across the full corpus had a nonzero flag)
//   [24 fixed header fields, present only when the flag above is nonzero]
//     u8, u16 x5, u8 x18           -- 29 bytes total (NOT including the
//                                      2-byte flag above -- the "31 bytes"
//                                      figure in earlier session notes was
//                                      the flag+header combined, a bug that
//                                      briefly made it into a first cut of
//                                      this parser and was caught by a
//                                      from-scratch re-verification before
//                                      landing); individual field semantics
//                                      not decoded (byte-exact size/order
//                                      only, no meaning yet)
//   then a repeating sub-tag loop until "ROAE" (terminator, 0 payload):
//     "POIN" + u16 point_count + point_count x 12 bytes (xyz float32)
//     "2BOX" + 4 x float32 (16 bytes) -- a real bounding box
//     "ROAE" -- ends the loop, no further bytes
// Verified byte-exact against all 578 real nodes across all 18 real
// WROA-bearing .ASW files in the corpus (zero parse failures).
typedef struct {
    uint8_t  header[29];      // raw header bytes, fields not yet decoded
    int      point_count;     // 0 if no POIN sub-tag was present
    float   *points;          // [point_count][3], xyz world-space, or NULL
    int      has_bbox;
    float    bbox[4];         // raw 4 floats from a 2BOX sub-tag, if present
} RoasNode;

typedef struct {
    int        node_count;
    RoasNode  *nodes;
} RoasData;

// Global road-node data -- filled by TAG_ROAS handlers (one call appends
// one node), cleared by TAG_WROA (the start of a fresh road-network
// section) and on the next asw_load.
extern RoasData g_roas;
void asw_clear_roas(void);

// Parse one ROAS node (data points just past the "ROAS" FourCC) and
// append it to 'out'. Returns bytes consumed, or <0 on error.
int  roas_parse_node(const uint8_t *data, int size, RoasData *out);

// Free RoasData's dynamically allocated members
void roas_free(RoasData *rd);

// ── LGTS lights ──────────────────────────────────────────────────────────────
//
// One light source, parsed from an LGTS block. The grammar and every field
// offset are ROM-derived, not fitted to the data: FUN_8c0b9df8 is the LGTS
// reader and its 19 sub-tags are listed at 0x8c13d7b8 (todo.md (74)); the
// semantics of each field come from the attenuation kernel FUN_8c0c6b28
// (todo.md (73)). The names below are the file format's own.
//
// Validated across the ASW corpus: 1385/1385 blocks parse to their terminating
// LGTE with no unknown sub-tag, and the tag counts cross-check -- exactly one
// type tag per block (OMNI+SPOT+DIRE+SUN_ == 1385), POSI appears on precisely
// the OMNI blocks, and NOPO/HOTS/FALL on precisely the other three.
typedef enum {
    ASW_LIGHT_OMNI = 0,   // point light, positioned by POSI
    ASW_LIGHT_SPOT = 1,   // cone; HOTS/FALL are thresholds on u = 1 + dir.(to light), 0 on the axis (1189)
    ASW_LIGHT_DIRE = 2,   // 3ds Max "Direct": half-infinite beam from pos along dir, HOTS/FALL radii (1190)
    ASW_LIGHT_SUN  = 3    // infinite directional, no distance attenuation at all
} AswLightType;

typedef struct {
    char    name[64];      // NAME
    int     type;          // AswLightType, from OMNI/SPOT/DIRE/SUN_
    // Both colours ARE consumed -- the gather scales each by the occlusion
    // factor into its own output array (0x8c0c7642 reads +0x2c, 0x8c0c7680
    // reads +0x20). Corrects an earlier note here claiming colour B was
    // gathered but never read; see todo.md (77).
    float   colour[3];     // header colour A  (record +0x20)
    float   colour_b[3];   // header colour B  (record +0x2c)
    float   pos[3];        // POSI, or NOPO's second vec3
    float   dir[3];        // NOPO's first vec3; direction the light travels
    float   hotspot;       // HOTS
    float   falloff;       // FALL
    float   intensity;     // INTE -- 0 means the light is skipped entirely
    float   contrast;      // CONT -- parsed by the ROM, no known consumer
    float   far_start;     // FASR -- attenuation begins
    float   far_end;       // FAER -- hard cutoff
    float   near_end;      // NAER -- inside this the light fades back toward 0
    uint8_t flag_1d;       // header byte 1 (record +0x1d)
    uint8_t flag_1e;       // header byte 2 (record +0x1e)
    uint8_t rogr;          // ROGR
    uint8_t has_pos, has_dir, has_anim;   // has_anim: an LGAN block was present
    /* (1226) NODE: the bone SLOT the light hangs on.  FUN_8c055c38 places an
     * attached light each frame at its record pos (x) owner+0x184 + node*48
     * (the TREE-order matrices, see particle_fx.h (1225)).  31 of 115 .AOB
     * lights carry a non-zero NODE (CHECKPOINT, CARGO_ALARM_ON, VR_DOOR_LIGHT,
     * SPOTLIGHT_*, START/FINISHBANNER). */
    uint16_t node;
    LightAnim anim;        /* (1750) LGAN, anim.n == 0 = steady */
    int      reg;          /* (1994) place in 0x8c2d3030 (OBJS and LGTS counted together), -1 = the SUNL sun */
} AswLight;

typedef struct {
    int       count;
    AswLight *lights;
} AswLightData;

// Every light of the current level, appended in file order by TAG_LGTS.
// Cleared at the start of each asw_load.
extern AswLightData g_asw_lights;
/* (1994) The room cell at p (BSPT descent FUN_8c012024) and the lights BSPG
 * lists for it, as indices into g_asw_lights in the ROM's order. -1 = the
 * level has no cells. */
int  asw_cell_at(const float p[3]);
void asw_visibility_update(ObjectManager *mgr, const float eye[3], const float dir[3]);   /* (2008) */
int  asw_slot_visible(int slot);
int  asw_cell_lights(int cell, const int **list);
void asw_clear_lights(void);

// Parse one LGTS block. 'offset' points just past the "LGTS" FourCC. Fills
// *out and returns the offset just past the block's LGTE terminator, or -1 if
// the block is malformed (in which case *out is undefined).
int  lgts_parse_block(const uint8_t *data, int offset, int size, AswLight *out);

// Render g_bspg as solid filled triangles (always on in level scene)
void render_bspg_geometry(void);
/* (1449) the sky (BCOL gradient + panorama); asw_backdrop_late() = HH_BACKDROP_LATE=1 */
void render_backdrop_sky(void);
int  asw_backdrop_late(void);
// Render g_bspg collision mesh as a wireframe overlay (GL_LINE_LOOP per sub-poly)
// Only renders when toggled on via asw_toggle_collision_render()
void render_bspg_collision(void);
void asw_toggle_collision_render(void);

#endif
