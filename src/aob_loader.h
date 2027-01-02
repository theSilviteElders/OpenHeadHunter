#ifndef HH_AOB_LOADER_H
#define HH_AOB_LOADER_H

#include <stdint.h>
#include <stdlib.h>
#include "lighting.h"   /* HhShadeConst, for hh_shade_const_for_vertex below */

#define AOB_MAX_VERTICES 4096
#define AOB_MAX_INDICES 16384
#define AOB_MAX_UVS 4096
/* ARGB entries are indexed per strip corner by SIND's third u16, so the
 * table is sized like the UV table rather than like the vertex array. */
#define AOB_MAX_ARGB 4096
/* Sentinel in argb_indices[]: this corner has no ARGB entry backing it, so
 * the draw sites must use the per-surface fallback colour instead. */
#define AOB_ARGB_NONE 0xFFFFu
/* ASLF entries per model. Measured across the whole corpus: the count is
 * exactly 1 in all 348 files that carry one, so 4 is headroom, not a guess.
 * (The .AAD loader in this port shipped with a guessed bound that silently
 * truncated JACK.AAD -- see todo.md (261). Hence the measurement.) */
#define AOB_MAX_SCRIPTS 4

#include "light_anim.h"

/* What a model's own LGTS block contributes. Deliberately NOT `AswLight`:
 * including asw_loader.h here would close a cycle (asw_loader.h -> object.h ->
 * aob_loader.h). The .c parses into an AswLight with the shared
 * lgts_parse_block() and copies across the fields a model light actually
 * needs -- the .ASW-only ones (contrast, second colour) have no consumer on
 * this path. */
typedef struct {
    int   type;          /* AswLightType */
    float pos[3];
    float dir[3];
    float colour[3];
    float hotspot;
    float falloff;
    float intensity;
    /* The distance fields matter: lighting.c's attenuation kernel reads all
     * three, so dropping them would make a registered light behave unlike the
     * identical light loaded from a .ASW. */
    float far_start;
    float far_end;
    float near_end;
    int   node;          /* (1226) bone SLOT the light hangs on (LGTS NODE) */
    LightAnim anim;      /* (1750) LGAN, anim.n == 0 = steady */
} AobLight;

/* A PSYS particle emitter.
 *
 * `PPAR` is 47 consecutive u32 reads (188 bytes) whose ON-DISK ORDER IS NOT
 * THE STRUCT ORDER -- three pairs are transposed, and five values are stored
 * as booleans rather than raw. docs/formats.md carries the full
 * file-index -> struct-offset sequence.
 *
 * The parameters are kept INDEXED BY THEIR DC STRUCT OFFSET rather than as
 * named fields, because what the fields mean was never established. Storing
 * them under invented names would look like knowledge; `params[0x7c/4]` says
 * exactly as much as is actually known, and stays correct when someone works
 * out what 0x7c is. `params_set[]` distinguishes "zero" from "never written".
 *
 * ---------------------------------------------------------------------
 * Was die LAUFZEIT davon liest, und was der KORPUS dazu sagt (762)
 * ---------------------------------------------------------------------
 * `FUN_8c0cabf0` baut aus diesem Bauplan den 0xa4-Satz der Unterkomponente
 * -- und die sind seit (761) als Partikelemitter belegt. Dabei fasst es an:
 *
 *     +0x88  `alloc(wert * 0x5c)`         die PARTIKEL selbst, 0x5c je Stueck
 *     +0x04  == 0 -> Einheitsmatrix; == 1 -> Satzflagge bit 0
 *     +0x3c/+0x40/+0x44   je `== 1` -> Satzflagge bit 1
 *     +0x54  k, fuer `1 - k*k` (FUN_8c0cace2)
 *     +0x50  u16, Index in die bildlokale Geometrie des Besitzers
 *
 * `tools/aob_walk --psys` zaehlt das ueber **1993 Emitter in 606 Dateien**
 * nach, und die Zaehlung widerlegt die Haelfte davon: **+0x04, +0x44, +0x50
 * und +0x54 werden aus der Datei NIE gefuellt**. Der Bauplan ist 0x138 Byte
 * gross, die Datei fuellt davon 47 Woerter -- der Rest ist Laufzeitzustand
 * mit Vorgabewerten. Wer die Lesart nicht nachzaehlt, schreibt vier
 * Dateifelder in den Header, die es nicht gibt.
 *
 * Was HAELT, und woran:
 *
 *     +0x88   1..30, immer gesetzt          ANZAHL -- passt zum alloc
 *     +0x3c   nur 0/1 (528 Einsen)          boolesch
 *     +0x40   nur 0/1 (688 Einsen)          boolesch
 *
 * ---- Zwei Kopplungen, je Emitter nachgezaehlt ----
 *
 * Gleiche Spaltensummen sind noch keine Kopplung, also einzeln geprueft:
 *
 *   **`+0x4c` ist der Schalter von `+0xb4`/`+0xc0`.** 1256 Emitter haben
 *   Flagge und beide Floats, **0** haben nur die Flagge, **0** nur die
 *   Werte -- ueber alle 1993 keine einzige Ausnahme.
 *
 *   **`+0xf8`/`+0xfc`/`+0x100`/`+0x104` sind eine Gruppe.** 69 Emitter
 *   haben alle vier, 1924 keinen, **0 teilweise**. Die Hoechstwerte
 *   steigen 22/24/26/30 -- eine Folge, kein Zufall.
 *
 * ---- Offen, benannt statt geglaettet ----
 *
 *   `+0x110` und `+0x128` sind ueber den GANZEN Korpus konstant 0. Tote
 *   Parameter, oder solche, die nur cd2 benutzt.
 *
 * ---- (765) `+0x7c` ist die AUSSTOSSDAUER, und zwar belegt ----
 *
 * (762) hat an `+0x7c` 1942 kleine Zahlen und 51 Ausreisser gemessen und
 * notiert, das "lese sich wie eine Dauer mit einem Sonderwert". Der
 * Verbraucher sagt es jetzt: `FUN_8c0cb41c`, der Bildtakt eines Emitters,
 * zaehlt `satz+0x54` je Bild hoch und vergleicht
 *
 *     if (satz+0x54 < bauplan[0x7c])  neue Partikel ausstossen
 *     else                            satz+0x1c = 0   // Ausstoss beenden
 *
 * Also **Ausstossdauer in Bildern**. Und die 51 Ausreisser sind nicht ein
 * Sonderwert, sondern **drei**, alle aus Neunen:
 *
 *     99999   16 mal        999999   31 mal        9999999   4 mal
 *
 * Kein `0x7fffffff`, wie es Code erzeugen wuerde -- das hat jemand in ein
 * Autorenwerkzeug getippt. Bei 30 Hz sind selbst 99999 Bilder 55 Minuten,
 * also "bis jemand es abschaltet".
 *
 * ---- (767) Was die BEWEGUNG liest, und wo der Satz sich teilt ----
 *
 * `FUN_8c0cbd1c` ist die Partikelbewegung -- 2172 Zeilen Dekompilat, zu gross
 * zum Durchlesen, aber die Frage "welche Bauplanfelder fasst sie an" ist
 * auszaehlbar. Sie liest **23**:
 *
 *     0x38 0x40 0x44 0x58 0x5c 0x60 0x68 0x6c 0x70 0x74 0x78 0x88 0xa8
 *     0xc4 0xd4 0xdc 0xe0 0xf0 0xf4 0xf8 0xfc 0x104 0x110
 *
 * Gegen die Zaehlung von (762) gehalten, welche Woerter die DATEI fuellt,
 * ergibt das eine Trennlinie:
 *
 *     **alle 10, die die Datei nicht fuellt, liegen unter 0x7c**
 *     von den 13 gefuellten liegt **genau eines** darunter: 0x40
 *
 * Der 0x138-Satz zerfaellt also in einen **Laufzeitkopf** (0x00..0x78) und
 * einen **verfassten Block** (0x7c..0x128). Die Ausnahmen sind keine: die
 * Abbildung in `docs/formats.md`, aus `FUN_8c0b8214` gelesen, legt drei der
 * 47 Dateiwoerter ausdruecklich nach unten -- zwei Boolesche nach 0x3c und
 * 0x4c und das letzte Wort nach 0x40.
 *
 * **Eine haesslich huebsche Hypothese, die daran gescheitert ist:** 47
 * Woerter waeren genau `0x7c..0x134` zusammenhaengend, und der Schwanz
 * 0x12c/0x130/0x134 wird nie gefuellt -- drei Woerter, genau so viele wie
 * die drei Ausreisser. Das sah nach einer verrutschten Abbildung aus. Es ist
 * Zufall: `formats.md` hat die Reihenfolge nicht geraten, sondern aus dem
 * Leser abgeschrieben. Eine Zahl, die aufgeht, ist kein Beleg.
 *
 * Nebenbei faellt damit auf: `0x110` ist eines der fuenf Boolean-Ziele, die
 * Bewegung liest es -- und (762) hat es korpusweit als **konstant 0**
 * gemessen. Ein Schalter, den kein ausgeliefertes Asset umlegt. `0x114` und
 * `0x118` haben je 2 Einsen unter 1993.
 *
 * `+0x88` ist damit zweifach belegt: `FUN_8c0cabf0` legt
 * `anzahl * 0x5c` Byte an, und `FUN_8c0cae12` nimmt denselben Wert als
 * Ringgroesse (`satz+0x60 = (satz+0x60 + 1) % anzahl`) UND als Obergrenze
 * der gleichzeitig lebenden Partikel (`satz+0x58 < anzahl`). Zwei
 * unabhaengige Leser, dieselbe Zahl.
 */
#define AOB_PPAR_WORDS   (0x138 / 4)   /* DC runtime record is 0x138 bytes */

typedef struct {
    char     name[32];                 /* NAME -- what API[408]/[409] match on */
    char     sprite[32];               /* POBJ -- the particle's own object/texture */
    int      have_matrix;              /* a 3DTM was present */
    float    matrix[12];               /* 3x4, same convention as everywhere else */
    int      node;                     /* NODE */
    uint32_t params[AOB_PPAR_WORDS];   /* PPAR, indexed by DC struct offset / 4 */
    uint8_t  params_set[AOB_PPAR_WORDS];
} AobEmitter;

/* Measured over the corpus: 1993 blocks in 606 files, at most 26 in one file,
 * longest POBJ name 24 bytes. */
#define AOB_MAX_EMITTERS 32

/* Model-carried LGTS lights. Measured over the corpus, not guessed: 108 files
 * carry 115 blocks in total, and the largest count in one file is 8 -- so 16
 * is headroom. (A first draft of this line said "the largest is 1" from
 * looking at one file. Counting takes a minute; the .AAD loader shipped with
 * exactly that mistake, see todo.md (261).) */
#define AOB_MAX_LIGHTS 16

/* (1730) was 64: FX_LAB_CONSOLE carries 90, DSO_HQ2_WINDOW_EXPLOSION_01 82,
 * FX_MALLSTORE_GLASSBREAK 75, FX_BIG_GLASSBREAK 72, POLICECARS 67 -- counted
 * over every .AOB in install/data. */
#define AOB_MAX_SURFACES 96

/* TEXA texture animations. Caps sized from the real corpus, not guessed:
 * across 786 blocks in 342 files the maxima are 67 frames, a 1385-entry
 * sequence and 50 blocks in one file, with the longest name 29 characters.
 * Frames are covered outright; a longer sequence or a later block is
 * truncated on STORAGE only -- aob_parse_texa() always consumes the whole
 * block, which is what keeps the tag stream in sync. */
#define AOB_MAX_TEXA_ANIMS  12
#define AOB_MAX_TEXA_FRAMES 72
#define AOB_MAX_TEXA_SEQ    256

typedef struct {
    char     name[64];                        /* the animation's own name */
    int      frame_count;
    char     frames[AOB_MAX_TEXA_FRAMES][64]; /* one texture name per frame */
    uint32_t frame_vram[AOB_MAX_TEXA_FRAMES]; /* filled by aob_bind_textures() */
    int      seq_len;
    uint16_t seq[AOB_MAX_TEXA_SEQ];           /* playlist: seq[t] = frame index */
    uint8_t  flag;                            /* 0 = timed, 1 = index-selected */
} AOBTexAnim;

int         aob_parse_texa(const uint8_t *data, int offset, int end, AOBTexAnim *out);

const char *aob_texa_current(const AOBTexAnim *a, int tick);
/* (1730) was 256: 22 surfaces of the corpus have more (GOGGLES 448, REDWOOD
 * 430, GLADIATOR 365, ADAM1 306, several .ASW levels); the strips past the
 * cap were dropped without a word and left holes in the figure. */
#define AOB_MAX_STRIPS   512
#define AOB_MAX_TEXTURES 16
/* Bumped 32 -> 256: a single complex multi-object file (e.g.
 * JACKHALFACTION.AOB, loaded via this path for the J-key bone-hierarchy
 * viewer) creates one scene-graph node per OBJS occurrence (up to ~53)
 * plus the full skeleton (~23) — the old cap of 32 silently dropped nodes
 * past it (aob_node_push returns -1, caller checks and no-ops), matching
 * the same class of bug fixed for aob_viewer's AOB_MAX_OBJECTS. */
#define AOB_MAX_BONES 256
#define AOB_MAX_CHILDREN 8
#define AOB_MAX_BONE_INFLUENCES 4
#define AOB_MAX_BONE_SLOTS 512
/* Max number of separate LINK tags (one per named sub-object) whose
 * run-length bone table we can remember for the deferred per-vertex
 * resolution pass — see AOBModel.link_block_base/runs and the LINK tag
 * handler in aob_loader.c. */
#define AOB_MAX_LINK_BLOCKS 128
#define AOB_MAX_LINK_RUNS   128
/* OBLI shading-constant records and LGLI (obli_idx, vertex_count) pairs.
 * Measured corpus maxima across all 10443 .AOB files: 10 OBLI records per
 * block, NOLK entry counts topping out around 24. Sized well above that.
 * A NOLK index means nothing without an OBLI table to index, so consumers
 * must check n_obli first. */
#define AOB_MAX_OBLI        256
/* Vertex-Morph (`MIXS`). Groesste beobachtete Datei: `BODY_ANGELA01.AOB`
 * mit 1322 betroffenen Vertices und 6610 Deltas ueber 5 Ziele. Die Reihen
 * liegen auf dem Heap (siehe `AOBModel.morph_*`), diese Grenze deckelt nur
 * die Zielzahl, die als Stapelfeld in `aob_morph_apply` auftaucht. */
#define AOB_MAX_MORPH_TARGETS 64
#define AOB_MAX_NOLK_PAIRS  128
/* Max number of separate SIND tags whose raw (object-local) vertex indices
 * we must defer-rebase into global model->indices[] slots once the whole
 * file is parsed — see AOBModel.sind_block_* and the SIND tag handler. */
#define AOB_MAX_SIND_BLOCKS 256
#define AOB_MAX_HULLS       16   /* (1084) figures carry 10 bone hit boxes */
#define AOB_MAX_HULL_VERTS  256
#define AOB_MAX_HULL_TRIS   256

typedef struct {
    float x, y, z;
} AOBVertex;

typedef struct {
    float u, v;
} AOBUV;

typedef struct {
    uint16_t indices[AOB_MAX_BONE_INFLUENCES];
    float weights[AOB_MAX_BONE_INFLUENCES];
    uint8_t count;
} AOBVertexBone;

/* (1357)/(1358) eine COLA-Bank mit Zeitsteuerung.  Kopf u16 (FUN_8c0bade4
 * Fall 0x18 / FUN_8c0bdd40 Fall 0x19): A, n, +0xdc, +0xc8 Schleife, +0xcc
 * Pingpong, +0xd0 gebunden, +0xec Id, Startstufe+9; je Zustand Flag
 * (+0x08), Uebergang (+0x48), Halt (+0x88); dann (n+1) x A ARGB. */
typedef struct AobCola {
    int       nd;             /* -1 = ASW-Objektfeld, sonst Knoten (node_argb_*) */
    int       width, states, group;
    uint32_t *rows;           /* nur bei nd >= 0 eigen; bei -1 gilt cola_rows */
    int       n;
    uint16_t  flag[16], trans[16], dwell[16];
    uint8_t   loop, pp, gated, armed;
    int       frame;
    int32_t   start, end, period;
    int       cur;            /* +0xf0, -1 = noch keine Zeile */
    uint32_t *sink;           /* (1701) Ziel ausserhalb eines Modells (Radar), sonst NULL */
} AobCola;

/* (865) one UVAN block, see AOBModel.uvan */
#define AOB_MAX_UVAN 32
typedef struct {
    int uv_start;     /* global UV index of the owning UVVE's first entry */
    int count;        /* animated corners C */
    int frames;       /* loop length, the u16 after C */
    int obj_node;     /* OBJS node active when parsed, -1 if none */
    int blob_off;     /* u16 idx[C], then 2*C RLE channels (u, v per corner) */
    int blob_len;
} AobUvAnim;

typedef struct AOBNode {
    char name[64];
    float local_matrix[12];
    float world_matrix[12];
    int has_matrix;
    int parent;
    int child_count;
    int children[AOB_MAX_CHILDREN];
    int bone_slot;
} AOBNode;

extern int g_aob_alpa0_override;   /* (964) siehe AOB_SURF_ALPHA */
/* (1606) Laufzeit-ALPA je OBJEKT fuer beliebige Bytes der Reihe obj+0x1a4
 * (Fahrzeuglampen): Bit i von g_aob_row_mask = Byte i gesetzt. */
extern const uint8_t *g_aob_row_ovr;
extern unsigned g_aob_row_mask;
/* (1722) the running clip's ALLI row, one opacity per sub-object; NULL = none */
extern const uint8_t *g_aob_alli;
extern int g_aob_alli_n;

typedef struct {
    int vertex_count;
    int index_count;
    int uv_count;

    AOBVertex vertices[AOB_MAX_VERTICES];
    /* Per-vertex normals from NVER, parallel to vertices[] -- (0,0,0) when the
     * object carried no NVER block. Kept as a separate array rather than
     * fields on AOBVertex to match the viewer's layout (see
     * sdk/external/aob_viewer/aob_parser.h, where embedding them per-surface
     * would have cost 200 MB).
     *
     * Ground truth (todo.md (57)): NVER uses the same stride-12 reader as POIN
     * (FUN_8c0b8a06), and the engine skins the normal array with the same
     * routine as the positions -- FUN_8c0c3fa4 calls FUN_8c0105ac twice, with
     * obj+0x50 then obj+0x4c, each with its own LINK run table.
     *
     * Parsed but not yet consumed by the port's renderer: the game computes a
     * per-vertex COLOUR from these (FUN_8c0c7216, cell-based lighting, see
     * todo.md (58)) rather than handing normals to the hardware, and that
     * computation is not implemented yet. */
    float     vert_normals[AOB_MAX_VERTICES][3];
    /* (1182) The NVER entries as the file has them, one table for the whole
     * model (heap, freed in aob_morph_free), and per strip corner the entry
     * it uses (+1, 0 = none). Ground truth: an object's NVER count is NOT its
     * POIN count -- JACK.AOB's All_Head has 360 positions and 521 normals --
     * because a lit model hands FUN_8c010744 FUN_8c0c7216's light values IN
     * PLACE OF its ARGB table, indexed by the SIND triple's third member.
     * Measured on that head: through the third index 89.6 % of the normals
     * lie within 45 deg of their triangle's, through the vertex index 36.7 %
     * (random) -- the patchy white "mask" on Jack's face. */
    float    *nver_tab;
    int       nver_count, nver_cap;
    uint16_t  nrm_indices[AOB_MAX_INDICES];
    uint16_t indices[AOB_MAX_INDICES];
    AOBUV uvs[AOB_MAX_UVS];

    char name[64];
    float radius;
    float center[3];
    float bbox_extent;

    int surface_count;
    int surf_vert_count[AOB_MAX_SURFACES];
    int surf_idx_count[AOB_MAX_SURFACES];
    int surf_vert_start[AOB_MAX_SURFACES];
    int surf_idx_start[AOB_MAX_SURFACES];
    char surf_texture[AOB_MAX_SURFACES][64];
    uint32_t surf_vram[AOB_MAX_SURFACES];
    int surf_bone[AOB_MAX_SURFACES];
    int surf_strip_count[AOB_MAX_SURFACES];
    uint8_t surf_strip_lens[AOB_MAX_SURFACES][AOB_MAX_STRIPS];
    int surf_uv_start[AOB_MAX_SURFACES];
    uint16_t uv_indices[AOB_MAX_INDICES];
    uint8_t has_explicit_uvs;
    /* Per-strip-corner vertex colour, the third element of the SIND triple.
     *
     * Ground truth: FUN_8c010744, the real strip renderer, keeps three base
     * pointers (POIN / UVVE / ARGB) and adds one of the corner's three u16s
     * to each -- `mov.w @r6+,r3; add r13,r3; mov.l @r3+,r0` loads the colour
     * and writes it straight into the TA vertex's base-colour field. So a
     * colour belongs to a strip CORNER, exactly like a UV, and one vertex
     * referenced from several corners can legitimately carry several
     * colours. `vert_argb[]` below (colour per *vertex*, filled by walking
     * the ARGB tag in step with surf_vert_start[]) is a port-side invention
     * kept only as the fallback for geometry that has no SIND ARGB stream.
     * See todo.md (47)/(48). */
    uint32_t argb_table[AOB_MAX_ARGB];   /* 0xAARRGGBB, file order */
    int      argb_count;
    uint16_t argb_indices[AOB_MAX_INDICES];
    uint8_t  has_explicit_argb;
    uint32_t surf_argb[AOB_MAX_SURFACES];      /* 0xAARRGGBB, default 0xFFFFFFFF */
    uint8_t  surf_has_alpha[AOB_MAX_SURFACES]; /* 1 = ARGB1555/ARGB4444 texture */
    uint8_t  surf_visible[AOB_MAX_SURFACES];   /* 1 = drawn (default), 0 = hidden by name */
    /* Per-surface texture filter: 1 = bilinear, 0 = point sampling.
     *
     * Ground truth: the `FILT` tag is a one-word header followed by a mode
     * tag. FUN_8c0b8e80 strcmp's that mode against exactly two strings --
     * "NONE" (returns 0) and "BILI" (returns 4) -- and FUN_8c0b935c ORs the
     * result into the surface flag word, whose bit 2 the polygon-header
     * builder FUN_8c0c3fa4 shifts into the TSP filter field via
     * `(flags & 0xc) << 11`. Since that flag word initialises to 3, a
     * surface carrying no FILT tag has bit 2 clear, so **point sampling is
     * the default and bilinear is opt-in** -- the reverse of what this port
     * used to do (GL_LINEAR_MIPMAP_LINEAR unconditionally, set once at
     * upload time). Measured over 400 asset AOBs: FILT=1212 = BILI(1059) +
     * NONE(153) exactly, against 1340 SURS, i.e. ~79% bilinear. */
    uint8_t  surf_filter[AOB_MAX_SURFACES];
    /* Additive blending, per surface, from the bare `ADDI` marker tag.
     *
     * Ground truth: FUN_8c0b935c dispatches its SURF sub-tags through a
     * 15-entry pointer table at 0x8c13d6e8 (found via the literal at
     * 0x8c0b93f8, inside the function itself -- the OTHER 15-entry table at
     * 0x8c13d674 belongs to a different reader and lists the same strings in
     * a different ORDER, so reading the strings straight out of the ROM gives
     * the wrong tag->index mapping). Entry 1 is "ADDI", and its handler is a
     * bare `flags |= 0x10` with no payload.
     *
     * The polygon-header builder FUN_8c0c3fa4 then reads that bit twice:
     *   - taking the OPAQUE branch requires `(*puStack_48 & 0x10) == 0`, so
     *     ADDI forces the translucent path regardless of texture format;
     *   - the TSP DST blend function comes from `~flags & 0x10`, giving
     *     Inverse Src Alpha (=normal) when clear and One (=additive) when set.
     *     SRC is Src Alpha in both cases.
     * Decoded TSP for the three cases: opaque = One/Zero with Use Alpha
     * clear; normal translucent = 0x94100000 (Src Alpha / Inv Src Alpha,
     * Use Alpha); additive = 0x84100000 (Src Alpha / One, Use Alpha).
     *
     * Measured over the 10443-file asset corpus: ADDI appears in 4118 files
     * (39%), 5543 occurrences -- not a rare case. JACKHALFACTION.AOB alone
     * has 14 of its 52 surfaces marked additive. todo.md (54). */
    uint8_t  surf_additive[AOB_MAX_SURFACES];
    /* (1220) NFOG (SURF tag 14): this surface is drawn WITHOUT fog -- bit
     * 0x40 of the surface word, TSP FogControl "no fog" in FUN_8c0c3fa4.
     * 177 of 10443 corpus models, 271 surfaces (explosions, rockets, FX). */
    uint8_t  surf_nofog[AOB_MAX_SURFACES];

    /* Deckkraft des GANZEN Modells, 0..255, Vorgabe 255.
     *
     * Die Quelle ist `.ASW`s `ALPA` (ein Byte je Objekt, `FUN_8c0bade4`
     * Fall 9). Der Kommentar in `aob_render_with_matrix()` nannte diese
     * Luecke schon woertlich -- "the `param4 != 0xff` term is a per-object
     * alpha the port has no equivalent for". `param4` IST dieses Byte:
     * `FUN_8c0c3fa4` erzwingt bei `param4 != 0xff` den durchscheinenden
     * Weg, unabhaengig davon, ob die Textur Alpha hat.
     *
     * Gemessen (todo (370)): in FACTORYAREA und BEACHAREA traegt **jedes**
     * Objekt 255, in LEILA_OFFICE sechs einen kleineren Wert -- `Windows`
     * mit 145 und fuenf Einrichtungsstuecke mit 101. Das Feld ist also echt
     * und selten, und genau deshalb billig zu pruefen. */
    uint8_t  model_alpha;
/* (964) Laufzeit-ALPA je OBJEKT: die DC haelt die Reihe in obj+0x1a4 (ein
 * Byte je Unterobjekt), Schreiber z. B. der Minentakt FUN_8c09d2e8.  Der
 * Port setzt fuer die Dauer eines obj_render() g_aob_alpa0_override (-1 =
 * keine), und es ersetzt das ALPA der Oberflaechen des ERSTEN Unterobjekts
 * (first_obj_node). */
#define AOB_ROW_OF(m, si) ((m)->surf_obj_node[si] >= 0 ? (int)(m)->node_row[(m)->surf_obj_node[si]] : -1)
#define AOB_ROW_HIT(m, si) (g_aob_row_mask && AOB_ROW_OF(m, si) >= 0 && AOB_ROW_OF(m, si) < 16 && \
                            ((g_aob_row_mask >> AOB_ROW_OF(m, si)) & 1u))
#define AOB_ALLI_HIT(m, si) (g_aob_alli && AOB_ROW_OF(m, si) >= 0 && AOB_ROW_OF(m, si) < g_aob_alli_n)
#define AOB_SURF_ALPHA(m, si) (AOB_ALLI_HIT(m, si) ? (unsigned)g_aob_alli[AOB_ROW_OF(m, si)] : \
                               AOB_ROW_HIT(m, si) ? (unsigned)g_aob_row_ovr[AOB_ROW_OF(m, si)] : \
                               ((g_aob_alpa0_override >= 0 && (m)->first_obj_node >= 0 && \
                                (m)->surf_obj_node[si] == (m)->first_obj_node) ? (unsigned)g_aob_alpa0_override : \
                               (aob_alpa_enabled() ? 255u - (m)->surf_alpha_cut[si] : 255u)))
    /* The OBJS/OBJ_-created node active when this surface's SURF tag was
     * parsed (i.e. which NAMED sub-object -- "Goggles", "Wp_Grenade", etc.
     * -- owns it), -1 if none. NOT the same thing as surf_bone[], which is
     * the surface's rigid SKINNING bone slot from LINK and is frequently 0
     * (or some other real skeleton slot) for named prop objects that carry
     * no LINK data of their own -- using surf_bone[]/slot_to_node[] to find
     * a surface's owning object (as aob_set_surface_visible_by_name() used
     * to) can never work, since slot_to_node[] is only ever populated for
     * real CHLD-tag skeleton bones, never for OBJS-created name nodes. */
    int      cola_blend;     /* (2100) COLA head word 3 (+0xdc): the object's colours fade, see aob_cola_blend() */
    int      surf_obj_node[AOB_MAX_SURFACES];
    /* (926) `ALPA` je Unterobjekt (OBJS), 0..255 wie `model_alpha` (370):
     * der Lader sprang bisher darueber. Je Oberflaeche ueber
     * surf_obj_node[] eingetragen, Vorgabe 255. 64 von 1518 verschiedenen
     * AOBs tragen Werte < 255 -- HUD-Platten (Use_bg 152, QuickSelect,
     * Hauptmenue), Gate_Back 147/38, und Unterobjekte mit 0. Laufzeit-
     * Schreiber desselben Bytes: der Starttor-Takt (918), 127/10.
     * GESPEICHERT als 255 - ALPA ("Abzug"): Modelle, die nicht ueber
     * aob_load() entstehen (die ASW-Inlinegeometrie, Partikel), sind
     * genullt und muessen deckend bleiben -- ein direkt gespeichertes
     * Alpha machte im ersten Versuch die ganze Stadt durchsichtig. */
    uint8_t  surf_alpha_cut[AOB_MAX_SURFACES];
    uint8_t  node_alpha_cut[AOB_MAX_BONES];
    int      first_obj_node;   /* (964) das erste OBJS-Unterobjekt (obj+0x1a4 Byte 0), -1 = keins */
    /* (1606) Zeile der Reihe obj+0x1a4 je Knoten (-1 = keine): FUN_8c0bfd48
     * haengt COLS (Fall 12), OBJS (13) und PSYS (14) in Dateireihenfolge an. */
    int8_t   node_row[AOB_MAX_BONES];
    int      row_count;
    /* (869) Das Schattennetz. `SHAD` (Eintrag 3 der 27er-Unterobjekttabelle,
     * `FUN_8c0bdd40` Fall 3) macht sein Unterobjekt zum Schattenkoerper:
     * u16 an/aus, dann u16 Wurflaenge -> `typ+0x48` Satz +0x1a, und
     * `FUN_8c09934a` legt daraus `obj+0x1b8` an (Laenge, Richtung (0,-L,0),
     * 1 Scheibe). Korpus: 22 Tags, alle an den CHEAPSHADOW-Unterobjekten,
     * Laenge 300 (Jack, Angela, Greywolf) und 200 (BIKEJACK). */
    /* (874) Die POIN-Reihe des ERSTEN Unterobjekts -- `**(typ+8)` mit +0x3c
     * Anzahl und +0x50 Reihe (`FUN_8c0bdd40` Fall 0xf). `FUN_8c03eefc`
     * (API[152]) bildet daraus die XZ-Huelle des Bodenquaders. -1 = kein
     * POIN gelesen. */
    int      first_poin_start, first_poin_count;
    int      shadow_len;          /* 0 = kein SHAD */
    int      shadow_node;         /* Knoten des SHAD-Unterobjekts */
    uint8_t  surf_shadow[AOB_MAX_SURFACES];   /* Flaeche gehoert dazu */

    int node_count;
    AOBNode nodes[AOB_MAX_BONES];

    int last_link_bone;
    int last_vert_start;
    int cc_byte;
    int link_count;
    uint32_t link_values[64];
    int link_index;

    /* LINK is a run-length-encoded PER-VERTEX bone table, not "one bone per
     * SURF" (the assumption `surf_bone[]`/`link_values` above still serve,
     * kept as a fallback for vertices no run covers) — ground truth from
     * the real engine's skin-transform code (FUN_8c0105ac): each raw u32
     * entry packs bone_slot (low 16 bits) + run_length (high 16 bits) —
     * "the next run_length consecutive vertices use this bone". LINK
     * commonly precedes its own object's POIN, so we can't resolve run
     * ranges into absolute vertex indices until we know where that
     * object's vertices actually start — capture (vertex_count at LINK-
     * parse-time, raw run table) per LINK occurrence here, then walk all
     * of them in a post-parse pass (once the whole file is parsed) to fill
     * vert_owner_bone[]. See aob_loader.c's LINK tag handler and the
     * resolve pass in aob_load(). Confirmed empirically in aob_viewer
     * against JACKHALFACTION.AOB's HalfAction_Body: 20 LINK entries whose
     * run_lengths sum to exactly its full vertex count. */
    int      link_block_base[AOB_MAX_LINK_BLOCKS];
    uint32_t link_block_runs[AOB_MAX_LINK_BLOCKS][AOB_MAX_LINK_RUNS];
    int      link_block_n_runs[AOB_MAX_LINK_BLOCKS];
    int      n_link_blocks;
    int      vert_owner_bone[AOB_MAX_VERTICES]; /* -1 = unresolved, fall back to surf_bone */

    /* (670) `2DOB` -- the sub-object is a 2D object: a camera-facing
     * sprite whose raw x/y are screen-plane offsets from its node's origin,
     * the node's rotation ignored.  Measured on MAINMENU.AHF: every
     * full-screen layer (bglayer_1/2/4, the logos, GAMEOVER) is one, all
     * with raw x +-320 / y +-240 at z = 0 under a root 3DTM that swaps
     * y and z -- applied, they would lie flat and the title screen would
     * be black; the title camera (0,0,-500) with the default focal length
     * 500 sees the raw quad exactly full screen.  2048 of 10443 corpus
     * .AOBs carry the tag (particle systems, HUD, weapon FX, menus; in
     * JACKHALFACTION the two WP_NeuroCharge glows).  Recorded per LINK
     * block (one per sub-object) and resolved per vertex like the bone. */
    uint8_t  link_block_2d[AOB_MAX_LINK_BLOCKS];
    /* (1757) `2DPS` (FUN_8c0bdd40 case 7: sub+3 = 1, sub+8 = vec3): the
     * sprite's middle in its bone's space, FUN_8c0c3fa4 0x8c0c40c2. */
    float    link_block_2dps[AOB_MAX_LINK_BLOCKS][3];

    /* (1234) BWGT -- the joint smoothing of the figures (23 models: Jack,
     * Angela, Adam, Greywolf, Ramirez, SWAT, guards ...).  ROM: FUN_8c0bdd40
     * case 0x10 BPNT (+0x46 count, +0x4c points), 0x12 BLNK (+0x22, +0x30,
     * the same u16 slot | u16 run reader FUN_8c0ba380 as LINK), 0x11 BWGT
     * (+0x44 count, +0x48 entries {target -> buffer + idx*16, w0, n, children
     * -> buffer + (POINcount + bpnt)*16 with weights}).  The renderer
     * (FUN_8c0c3fa4 0x8c0c4292..0x8c0c4310) transforms POIN and BPNT by their
     * bones into 0x8c25f3a0, then FUN_8c0102d0 rewrites each TARGET vertex in
     * place: target = w0*target + sum(w_j * bpnt_j). */
#define AOB_MAX_BPNT     2048
#define AOB_MAX_BWGT     2048
#define AOB_MAX_BWGT_CH  8192
#define AOB_MAX_BLNK_BLOCKS 64
    float    bpnt[AOB_MAX_BPNT][3];
    int16_t  bpnt_owner_bone[AOB_MAX_BPNT];   /* bone SLOT, -1 = none */
    int      bpnt_count, last_bpnt_start;
    int      blnk_base[AOB_MAX_BLNK_BLOCKS];
    uint32_t blnk_runs[AOB_MAX_BLNK_BLOCKS][AOB_MAX_LINK_RUNS];
    int      blnk_n_runs[AOB_MAX_BLNK_BLOCKS];
    int      n_blnk_blocks;
    int      bwgt_count, bwgt_ch_count;
    int      bwgt_target[AOB_MAX_BWGT];       /* global vertex index */
    float    bwgt_w0[AOB_MAX_BWGT];
    int      bwgt_ch_start[AOB_MAX_BWGT], bwgt_ch_n[AOB_MAX_BWGT];
    int      bwgt_ch_bpnt[AOB_MAX_BWGT_CH];   /* global BPNT index */
    float    bwgt_ch_w[AOB_MAX_BWGT_CH];
    uint16_t vert_bwgt[AOB_MAX_VERTICES];     /* entry + 1, 0 = none */
    uint8_t  vert_2d[AOB_MAX_VERTICES];
    int16_t  vert_2dps[AOB_MAX_VERTICES];   /* (1757) LINK block of a 2D vertex, +1 */

    /* OBLI -- the model's own shading constants, and LGLI, which says which
     * of them applies to which vertices. Ground truth: todo.md (79).
     *
     * The ROM reads all three constants the shading kernel needs out of ONE
     * 16-byte OBLI record (FUN_8c0c6dd8: `+0x04` -> fr15 scales the light
     * directions, `+0x08` -> fr14 scales the intensities, `+0x0c` -> fr13 is
     * the floor `max` is taken against; `+0x00` is 0.0 in all 2806 records of
     * the corpus and is never read). The record is picked per NOLK entry.
     *
     * `NOLK` ("normal lookup") is what assigns records to vertices: a list of
     * `(obli_idx, vertex_count)` u16 pairs partitioning the object's vertices
     * in order. Ground truth: case 14 of FUN_8c0bdd40 allocates `count << 2`
     * (4 bytes per entry) into model+44, and FUN_8c0c6dd8 takes the pair's
     * second u16 as the kernel's vertex count (`mov.w @(2,r6),r0` at
     * 0x8c0c6fba).
     *
     * NOT LGLI, which an earlier note claimed: LGLI's u16 count is 0 in 10335
     * of the 10443 corpus files, so it carries no per-vertex data at all.
     *
     * `obli_base` rebases the file's block-local index into obli_records[],
     * which accumulates every OBJS sub-object's table while the file numbers
     * each from zero; `base` is derived as `vertex_count - sum(counts)`
     * because NOLK FOLLOWS its object's POIN blocks (measured order: OBJS ->
     * OBLI -> POIN -> NOLK), unlike LINK which precedes them. */
    int      n_obli;
    float    obli_records[AOB_MAX_OBLI][4];

    /* --- Vertex-Morph aus `MIXS` (todo.md 547) -------------------------
     *
     * Grundwahrheit: Leser `FUN_8c0bf1bc`, Untertabelle `0x8c13dd2c`
     * (`NUMT MELE BMEL MIXE`). `NUMT` ist die Zahl der MORPHZIELE,
     * `MELE`/`BMEL` sind zwei Ziel-Deltalisten. Ein `MELE`-Eintrag ist:
     *
     *     u16   Vertexindex, LOKAL zum letzten POIN-Block VOR diesem MIXS
     *     3x f32 Ruhelage des Vertex
     *     u16   Unterzahl
     *     Unterzahl x { u16 Zielindex < NUMT ; 3x f32 Delta }
     *
     * Beide Aussagen sind gemessen, nicht angenommen: mit der Basis
     * „Anfang des letzten POIN vor dem MIXS" stimmt die Ruhelage in
     * **6766 von 6766** Koepfen und **31 von 31** Bloecken byteweise mit
     * `vertices[base + index]` ueberein; ohne die Basis (roher Index)
     * fallen neun Bloecke auf null Treffer. Und **0 von 22 430**
     * Zielindizes erreichen `NUMT`.
     *
     * Die Gewichte je Bild kommen aus der gleichnamigen `.AMA`
     * (`src/ama_loader.c`) -- deren `NUMT` ist dasselbe `NUMT`, gemessen
     * 21 von 21 Paaren gleich, siehe `tools/mixs_ama_link.py`.
     *
     * WAS DER ROM MIT DEN DELTAS TUT -- korrigiert in (549). Die Notiz
     * hier sagte, er QUADRIERE sie (`FUN_8c0a79e4`), und dieser Port
     * speichere sie unquadriert als „benannte Abweichung". Beides war
     * falsch, und die richtige Lesart stand seit laengerem zwei Dateien
     * weiter in `agd_loader.h` („a scale-vec3-by-scalar helper"):
     *
     *     FUN_8c0a79e4(vec3 *v, float s)   ->  v.x*=s; v.y*=s; v.z*=s
     *
     * Ghidra kann das Skalarargument in `fr4` nicht sehen und rendert
     * `v.x * v.x`. Der MIXS-Leser laedt den Skalar per `mova`/`fmov`
     * aus dem Literal bei `0x8c0bf4d4` -- und der ist **0.01**.
     *
     * Damit ist die Rechnung dieses Ports nicht abweichend, sondern
     * BEWEISBAR GLEICH: der ROM legt `delta * 0.01` ab und multipliziert
     * mit dem rohen Prozentgewicht; hier bleibt das Delta roh und das
     * Gewicht wird durch 100 geteilt. `delta*0.01*w == delta*(w/100)`.
     * Aus einer Absicherung ohne Beleg ist eine Gleichung geworden. */
    /* AUF DEM HEAP, und zwar aus einem gemessenen Grund: **30 von 10 443
     * `.AOB` tragen ueberhaupt einen `MIXS`-Block.** Der erste Entwurf
     * (547) legte feste Reihen fuer 8192 Deltas in JEDE `AOBModel` --
     * 240 KB, in einer Struktur, die `asw_loader.c` pro Requisite
     * malloct. Gemessen an BEACHAREA (rund 2400 Modelle) waren das
     * ~570 MB fuer Daten, die 99,7 % der Modelle nicht haben.
     * Siehe todo.md (554).
     *
     * Eigentuemerschaft: `aob_load_data()` nullt die Struktur zu Beginn
     * jedes Ladens, gibt also NICHT frei -- wer ein Modell wegwirft,
     * ruft `aob_morph_free()`. Ein vergessener Aufruf verliert hoechstens
     * die Morphdaten der wenigen Traegerdateien, nicht 240 KB je Modell. */
    int      morph_target_count;                /* NUMT */
    int      morph_delta_count, morph_delta_cap;
    uint16_t *morph_delta_vert;                 /* GLOBALER Vertexindex */
    uint16_t *morph_delta_target;               /* < morph_target_count */
    float    (*morph_delta_xyz)[3];
    /* Ruhelagen genau der betroffenen Vertices, aus dem MELE-Kopf --
     * damit `aob_morph_apply` mehrfach hintereinander laufen kann, ohne
     * sich selbst aufzuaddieren. */
    int      morph_vert_count, morph_vert_cap;
    uint16_t *morph_vert;
    float    (*morph_vert_rest)[3];
    /* Anzahl der MELE-Koepfe, deren Ruhelage NICHT zu `vertices[]` passte.
     * Muss 0 sein; alles andere heisst, die Basisregel stimmt nicht. */
    int      morph_rest_mismatch;
    /* (1989) `BMEL`: the same list for the BPNT points (the joint smoothing's
     * other half); 5 character models, 8 or 16 points.  Rest = bpnt[] itself. */
    int      morph_bp_count;                    /* points */
    struct { int bp; float rest[3]; } *morph_bp;
    int      morph_bpd_count;                   /* deltas */
    struct { int bp, target; float d[3]; } *morph_bpd;

    int      n_nolk_blocks;
    int      nolk_block_base[AOB_MAX_LINK_BLOCKS];
    int      nolk_block_obli_base[AOB_MAX_LINK_BLOCKS];
    /* (1185) NOLK runs over the NVER entries, not the vertices: in every
     * JACK.AOB object (and 6/6 sampled S27_HQ_2 ones) the run counts sum to
     * the NVER count (All_Head 521), never to POIN (360). So each OBLI
     * shading record belongs to a NORMAL, reached through the corner's third
     * SIND member like the normal itself. nver_obli[] parallels nver_tab. */
    int      nolk_block_node[AOB_MAX_LINK_BLOCKS];
    int16_t *nver_obli;
    uint16_t nolk_block_pairs[AOB_MAX_LINK_BLOCKS][AOB_MAX_NOLK_PAIRS][2];
    int      nolk_block_n_pairs[AOB_MAX_LINK_BLOCKS];

    /* First record index of the most recent OBLI block, for NOLK to rebase by. */
    int      last_obli_base;

    int16_t  vert_obli[AOB_MAX_VERTICES];  /* -1 = no NOLK covered this vertex */

    /* SIND vertex_idx is LOCAL to the owning object's own POIN range (same
     * local-vs-global caveat as LINK above, and SIND commonly precedes its
     * own object's POIN too) — ground-truthed in sdk/external/aob_viewer's
     * aob_parser.c against decompiled FUN_8c0b935c: each SIND "point" is a
     * (vertex_idx, uv_idx, argb_idx) triple, not a flat vertex-index list.
     * Raw vertex_idx values are written into indices[] at parse time and
     * rebased to global indices in a post-parse pass, using the same
     * "vertex_count at SIND-parse-time" snapshot LINK already relies on
     * (see link_block_base's comment) — see the SIND tag handler and the
     * resolve pass in aob_load(). */
    int      sind_block_idx_start[AOB_MAX_SIND_BLOCKS];
    int      sind_block_count[AOB_MAX_SIND_BLOCKS];
    int      sind_block_vert_base[AOB_MAX_SIND_BLOCKS];
    /* uv_idx is object-local in exactly the same way vertex_idx is, and gets
     * the same deferred rebase (uv_count snapshotted at SIND-parse time).
     * The draw sites used to add surf_uv_start[si] instead, which is set at
     * UVVE-parse time on `surface_count - 1` only -- so of an object's
     * several surfaces sharing one UVVE block, at most one ever got the
     * right base. See parse_sind_points(). */
    int      sind_block_uv_base[AOB_MAX_SIND_BLOCKS];
    /* argb_idx is object-local exactly like vertex_idx and uv_idx, and needs
     * the same deferred rebase (argb_count snapshotted at SIND-parse time). */
    int      sind_block_argb_base[AOB_MAX_SIND_BLOCKS];
    int      sind_block_nver_base[AOB_MAX_SIND_BLOCKS];   /* (1182) */
    /* (1182) which object (OBJS node, +1; 0 = none open) each SIND block and
     * each NVER block belongs to -- a lit object lights ALL its corners
     * through the third index, also those past its NVER count's POIN range */
    int      sind_block_node[AOB_MAX_SIND_BLOCKS];
    int      node_nver_base[AOB_MAX_BONES + 1];
    int      node_nver_count[AOB_MAX_BONES + 1];
    /* (1224) the same per owning object for ARGB: a SIND colour index is local
     * to its OWN object's ARGB table (ROM per-object arrays).  The global
     * rebase alone let an object without ARGB borrow the NEXT object's colours. */
    int      node_argb_base[AOB_MAX_BONES + 1];
    int      node_argb_count[AOB_MAX_BONES + 1];
    int      n_sind_blocks;

    /* Which surface is currently being filled, and which one the next SURS
     * tag will claim.
     *
     *
     * A single SURF tag declares `cnt` surfaces at once, and each gets its
     * own SIND block afterwards, in order. The old code gave every surface
     * in the group the same surf_idx_start (index_count at SURF-parse time)
     * and then let each SIND block overwrite surf_idx_count of
     * `surface_count - 1` -- so of a group of n surfaces, n-1 kept a count
     * of 0 and the last one claimed only its own final block, starting at
     * the group's shared offset. Everything in between was parsed, stored in
     * indices[], and then never referenced by any surface: on
     * JACKHALFACTION.AOB that silently dropped most of the body mesh (the
     * 52 surfaces covered a fraction of the 10698-entry index stream, with
     * large unowned gaps) and left the surviving fragments reading the wrong
     * surface's texture. Advancing a cursor one surface per SIND block
     * instead reproduces aob_viewer's contiguous 52-surface layout exactly.
     * The same off-by-a-group problem hit TEXT, which carries a surface's
     * texture NAME and was likewise applied to `surface_count - 1`: of each
     * group only the last surface got a name, and it got the *last* name.
     * That is why JACKHALFACTION's body read as one undifferentiated
     * skin-toned blob -- half the surfaces had no texture at all and the
     * rest sampled a neighbour's.
     *
     * A single cursor fixes both, because the real tag order per surface is
     * SURS, then TEXT, then SLEN/SIND -- which is exactly how aob_viewer's
     * parser is structured (it creates the surface at SURS and assigns
     * `cur_surf->texture` at TEXT). See parse_sind_points() and the SURS /
     * TEXT handlers. */
    int      surf_fill_cursor;  /* -1 = none open */
    int      surf_fill_next;    /* next surface a SURS will claim */

    AOBVertexBone vert_bones[AOB_MAX_VERTICES];
    int slot_to_node[AOB_MAX_BONE_SLOTS];

    float bone_table[AOB_MAX_BONE_SLOTS][12];

    /* TEXA texture animations. Attached per surface, exactly like TEXT --
     * see aob_parse_texa() in aob_loader.c for the ROM derivation. */
    int        texa_anim_count;
    AOBTexAnim texa_anims[AOB_MAX_TEXA_ANIMS];
    int        surf_texa[AOB_MAX_SURFACES];   /* index into texa_anims, -1 = none */

    /* (868) KORREKTUR: the ROM state described below belongs to UVAN,
     * not TEXA. Sub-object +0x94 is the UVAN record (FUN_8c0bdd40 case
     * 10); FUN_8c112e14/FUN_8c112f1e count obj+0x1f8 against its loop
     * length and write the UVs; obj+0x200 is a PLAY COUNT, not a hold
     * delay. API[45]/[46] now drive aob_uvan_pause()/aob_uvan_play(); the
     * TEXA fields stay as this port's own default-rate playback -- what
     * starts a TEXA on the DC is not read.
     *
     * Old text: TEXA playback state, driven by API[46]/start_animated_texture and
     * API[45]/pause_animated_texture (src/asb_api.c).
     *
     * Ground truth: FUN_8c113016 (start) and FUN_8c112fc4 (pause) both
     * walk every sub-object of the passed object -- so play/pause is a
     * per-OBJECT operation applying to all of its animated surfaces --
     * and toggle a byte reached through sub-object +0x94.  Start also
     * zeroes two u16 arrays on the object and writes the popped hold
     * delay into a third:
     *
     *     obj+0x1f8[i] = 0            sequence position
     *     obj+0x1fc[i] = 0            tick accumulator
     *     obj+0x200[i] = hold_delay   frames to hold each step
     *
     * This port keeps the same three quantities per surface rather than
     * per sub-object (AOBModel is already per-object here: every
     * GameObject owns its own malloc'd copy), and derives the position
     * from the frame counter instead of accumulating a tick every frame.
     * That needs no per-frame hook and cannot drift; `start` is the frame
     * playback began, and a pause freezes the position it had reached.
     *
     * The defaults -- hold 1, start 0, not paused -- reproduce exactly
     * the free-running behaviour aob_surf_vram_now() had before, so a
     * model no script ever touches animates as it always did. */
    uint16_t texa_hold[AOB_MAX_SURFACES];       /* obj+0x200, 0 read as 1 */
    uint32_t texa_start[AOB_MAX_SURFACES];      /* frame count at start   */
    uint16_t texa_paused_pos[AOB_MAX_SURFACES]; /* obj+0x1f8 when frozen  */
    uint8_t  texa_paused[AOB_MAX_SURFACES];     /* the byte at +0x94      */
    /* (872) obj+0x1a8 [+8]: der Rahmenwaehler einer INDEXgewaehlten TEXA
     * (Flag 1 -> Registraturtyp 4, `FUN_8c0c098c`). `FUN_8c0ecbb4` setzt
     * je Zeichnung cursor = [+8], gekappt auf Laenge-1; der Erbauer
     * `FUN_8c09934a` legt 0 an. Gestellt von `API[26]` (Tuerleuchten),
     * von der Engine fuer Waffenicons (`FUN_8c07d808`) und Verkehrsfarben
     * (`FUN_8c0394a6`). Zeitgesteuerte TEXA (Typ 8) ignorieren ihn, solange
     * [+0xc] = 0xffff ist -- dann gilt Bildzaehler % Laenge. */
    uint16_t texa_index[AOB_MAX_SURFACES];
    /* (878) obj+0x1a8 [+0xc] fuer zeitgesteuerte TEXA (Typ 8): 0xffff =
     * frei auf der Bilduhr (Vorgabe); N = N Durchlaeufe ab [+8], dann der
     * letzte Rahmen. Gesetzt von API[42] (FUN_8c0ecd2c). Port: Zaehlung in
     * geschlossener Form ab `texa_cstart` (30-Hz-Uhr wie UVAN). */
    uint8_t  texa_counted[AOB_MAX_SURFACES];
    int      texa_rep[AOB_MAX_SURFACES];
    float    texa_cstart[AOB_MAX_SURFACES];

    /* ENVM/ENVS environment mapping -- entries 2 and 3 of the same SURF
     * sub-tag table. A surface carrying one of these has TWO texture layers:
     * the TEXT/TEXA *before* the tag is the base skin, the one *after* it is
     * the reflection map. The ROM keeps them in two slots of the 16-byte
     * surface record (`record[6]` and `record[7]`) and packs two independent
     * flag sets into one u16 (`flags = (second << 7) | first`).
     *
     * Getting this wrong is not cosmetic: with no ENVM handling at all, the
     * second TEXT simply overwrites the first, so an env-mapped surface gets
     * painted with its reflection map. Measured structurally (aob_viewer
     * --export-split, before vs after, over 40 distinct env-mapped models):
     * 635 surfaces, 297 of them env-mapped, and **292 had the wrong base
     * texture** -- `environ` instead of `Mine`, `herobike_main`, `glass` and
     * the rest. Nearly half of every env-mapped model was wearing its own
     * reflection map.
     *
     * Mode: 0 = none, 1 = ENVM, 2 = ENVS. Strength is the single byte that
     * follows the tag; the ROM shifts it into the env pass's vertex-colour
     * alpha (`obj[0x89] << 24 | 0xffffff`), and the artists set it in rough
     * 10% steps of 255 (25/38/50/63/76/101/127 dominate the corpus). */
    uint8_t  surf_env_mode[AOB_MAX_SURFACES];
    uint8_t  surf_env_strength[AOB_MAX_SURFACES];
    char     surf_env_texture[AOB_MAX_SURFACES][64];
    uint32_t surf_env_vram[AOB_MAX_SURFACES];
    /* The reflection layer's OWN filter/additive flags. The ROM keeps them in
     * the high half of the same u16 and the env pass reads `flags >> 7`, so
     * they are genuinely independent of the base layer's. */
    uint8_t  surf_env_filter[AOB_MAX_SURFACES];
    uint8_t  surf_env_additive[AOB_MAX_SURFACES];
    /* Mirrors the ROM's obj+0x88 / obj+0x89: the object-wide env mode and the
     * maximum strength over its surfaces. */
    uint8_t  env_mode;
    uint8_t  env_strength_max;

    uint32_t vert_argb[AOB_MAX_VERTICES]; /* per-vertex baked ARGB (0 = unset, use surf_argb) */

    /* COLA -- die Farbzustandsbank des Objekts (nur `.ASW`-Inline-Geometrie).
     *
     * ROM-Beleg (todo (398)): `FUN_8c1147f0(ziel, cola, stufe)` kopiert
     *     for (i = 0; i < cola->A; i++)
     *         ziel[i] = ((u32*)cola->+0xf4)[(stufe + 1) * A + i];
     * -- also eine Zeile von `A` ARGB-Werten aus einer `(n+1) x A`-Tafel in
     * das LIVE-Farbfeld des Objekts (`obj+0x2c`, dessen Laenge `obj+0x20`
     * genau `A` ist). `argb_slots[]` bildet die Dateireihenfolge der
     * `ARGB`-Eintraege auf die Plaetze in `vert_argb[]` ab, damit die Zeile
     * ohne Ratespiel dorthin geht, wo die urspruengliche Farbe stand. */
    uint32_t *cola_rows;      /* cola_states * cola_width, oder NULL      */
    /* Die Dateireihenfolge der `ARGB`-Eintraege als Plaetze in
     * `vert_argb[]`. Das ist das Gegenstueck zum DC-Feld `obj+0x2c` mit
     * Laenge `obj+0x20`, und es wird IMMER gefuehrt, nicht nur bei COLA:
     * `FUN_8c113514`/`FUN_8c113154` (API[407]/[406]) greifen auf dasselbe
     * Feld zu, ohne dass ein COLA-Satz beteiligt waere. */
    int      *argb_slots;
    int       argb_slot_count;
    int       cola_states;    /* n+1                                      */
    int       cola_width;     /* A == Zahl der ARGB-Eintraege des Objekts */
    int       cola_group;     /* +0xec -- die Ausloeser-Id                */
    int       cola_level;     /* zuletzt gesetzte Stufe, -1 = keine       */
    /* (1357)/(1358) Die COLA-Baenke mit ZEITSTEUERUNG (FUN_8c113f14):
     * in `.ASW` eine je Objekt (nd = -1, Zeilen = cola_rows oben, Ziel =
     * argb_slots), in `.AOB` eine je Unterobjekt (FUN_8c0bdd40 Fall 0x19,
     * Unterobjekt+0x98, Ziel = sein Farbfeld +0x5c = node_argb_base[nd]). */
    struct AobCola *colas;
    int       cola_count, cola_cap;
    uint32_t  cola_tick_stamp, cola_bcast_stamp;   /* einmal je Bild/Rundruf */
    uint8_t   cola_said;

    /* ASLF -- the object type's own SCRIPT LIST, and the reason the game's
     * prop scripts ever run.
     *
     * Ground truth (todo.md (264)): case 0xf of the Object-container tag
     * table writes `u16 count` to the type descriptor's +0x54 and a string
     * array to +0x58; the generic spawner FUN_8c09934a then reads exactly
     * those two fields at 0x8c099d5c, calls FUN_8c0ceab8("<base>\script\
     * <name>.asb") per entry, and drops each instance into obj+0x18c with
     * the count at obj+0x1e0.  So a prop does NOT need a script to call
     * link_script -- its TYPE names the scripts and the spawn wires them.
     *
     * On disk: `u16 count`, then per entry `u16 len` + `len` bytes, the
     * length INCLUDING the trailing NUL (GRENADE.AOB: count=1, len=12,
     * "DSO_Grenade\0").  348 of the 10443 shipped .AOB files carry one,
     * 66 distinct script names -- DSO_Mine (70 files), DSO_Grenade (68),
     * Decoy (68) and the other DSO_* props.  Measured, not assumed: the
     * count is exactly 1 in all 348 files and the longest name is 26
     * bytes, so neither bound below is a guess. */
    int  script_count;
    char script_names[AOB_MAX_SCRIPTS][64];

    /* LGTS -- lights carried by the model itself, as opposed to the level's
     * own lights in g_asw_lights.
     *
     * Only 13 distinct models carry any (108 files): the explosion flashes
     * (GRENADEEXPLOSIONLIGHT x68, DSO_BARREL_EXPLOSION_LIGHT x13,
     * FUELPUMPEXPLOSIONLIGHT), CHECKPOINT, the VR door lights and a few
     * spotlights. They are what API[504] registers into the runtime
     * static-light table and API[505] removes again -- see asb_api.c.
     *
     * Parsed with the same lgts_parse_block() the .ASW loader uses: the block
     * format is identical, only the container differs. */
    int      light_count;
    AobLight lights[AOB_MAX_LIGHTS];

    /* PSYS -- particle emitters carried by the model. 1993 blocks across 606
     * files; API[408]/API[409] start and stop them BY NAME, and all 57 names
     * the corpus passes to those two APIs are emitters of this kind. */
    int        emitter_count;
    AobEmitter emitters[AOB_MAX_EMITTERS];

    /* (865) UVAN -- UV animation of one object's UVVE block. The raw
     * streams are kept in `uvan_blob` (malloc'd, released by
     * aob_morph_free() together with the MIXS buffers); aob_uvan_eval()
     * evaluates them. Corpus: 354 blocks in 87 distinct files, at most 30
     * per file and 60 corners per block. */
    int        last_uvve_start;          /* uv_count before the latest UVVE */
    int        uvan_count;
    AobUvAnim  uvan[AOB_MAX_UVAN];
    uint8_t   *uvan_blob;
    int        uvan_blob_len, uvan_blob_cap;
    int        uvan_applied;             /* (866) aob_uvan_apply() ran ... */
    uint32_t   uvan_frame;               /* ... in this render frame */
    /* (868) playback state, ROM: obj+0x1f8 (position), +0x1fc (plays
     * done), +0x200 (play count, 0 = forever), rec+0 (pause byte) -- see
     * aob_uvan_play(). Zero = loop forever from load, as FUN_8c09934a's
     * memset leaves it. */
    float      uvan_t0;                  /* clock when playback (re)started */
    int        uvan_rep;
    int        uvan_paused;
    float      uvan_pause_n;
    /* (1325) a block held at a set position: the DC pauses the record
     * (+0x94 = 1) and writes obj+0x1f8 itself -- the S52 bomb's buttons
     * (FUN_8c031d88).  on = 0 (the memset default) = the clock as above. */
    uint8_t    uvan_fixed_on[AOB_MAX_UVAN];
    uint16_t   uvan_fixed_pos[AOB_MAX_UVAN];
    /* (954) Typ+0x50: the OR of every COLS block's leading u16
     * (FUN_8c0bfb48 -> record+2, FUN_8c0bfd48 0x8c0c0318).  The same
     * surface-mask scheme as .ACT: 0x1000 Shot, 0x2000 Decal, the low bits
     * the material.  FUN_8c06fd20 takes a blast candidate only with
     * 0x1000|0x2000, FUN_8c06f978 an enemy only with 0x1000. */
    uint32_t   col_flags;
    /* (1055) the COLS hulls themselves (FUN_8c0bfb48's record: +2 flags,
     * +4 NODE, +6/+0xc VERT, +8/+0x10 FACE), model space.  FUN_8c03fef8
     * turns them into dynamic polygons for every collision query. */
    int        hull_count;
    struct {
        uint16_t flags, node;
        int      vert0, nvert;   /* into hull_verts */
        int      tri0,  ntri;    /* into hull_tris (3 indices, hull-local) */
    } hulls[AOB_MAX_HULLS];
    int        hull_nverts, hull_ntris;
    float      hull_verts[AOB_MAX_HULL_VERTS][3];
    uint16_t   hull_tris[AOB_MAX_HULL_TRIS][3];
} AOBModel;

/* (1367) FUN_8c0b935c's tail: `if (flags & 0x10) flags |= 0x40` -- ADDI
 * implies NFOG on the same layer (after (1366)'s move, the skin's ADDI is
 * the skin's own).  The port honoured only the explicit NFOG tag.
 * HH_ADDI_NFOG_OLD=1 = alt. */
int aob_surf_nofog(const AOBModel *model, int si);

/* (868) API[46] FUN_8c021da0 -> FUN_8c113016(obj, n): restart every UVAN
 * of the model and play it n times, then hold the LAST frame (0 = loop
 * forever). Transcribed from the counter FUN_8c112e14: +1 per object
 * update (FUN_8c0f1d84, once per 30 Hz DC frame); at the loop length the
 * position wraps to 0, and once `n` plays are done it is pinned to
 * frames-1. All 45 corpus sites pass n = 1 (DSO_BARREL, DSO_CAR_EXPLOSION1,
 * ...): explosions run their UV animation once.
 * API[45] FUN_8c021d7c -> FUN_8c112fc4: set the pause byte. */
void aob_uvan_play(AOBModel *m, int n);
void aob_uvan_pause(AOBModel *m);
/* (1325) hold every UVAN block of the sub-object `name` at `frame` (< 0:
 * back to the clock).  Returns the blocks matched. */
int  aob_uvan_set_frame_by_name(AOBModel *m, const char *name, int frame);
void aob_uvan_selftest(void);   /* (868) HH_UVAN_TEST=1 */

/* (866) Writes this frame's animated UVs into model->uvs[] (absolute
 * values, so nothing has to be restored). Once per render frame; the
 * renderers call it. HH_UVAN_OFF=1 is the control arm. */
void aob_uvan_apply(AOBModel *m);
/* (867) Keeps the UVAN block data[off..next) for `m` (also used by the
 * .ASW inline-mesh parser, same format). */
void aob_uvan_keep(AOBModel *m, const uint8_t *data, int off, int next,
                   int obj_node);

/* (865) Writes the animated UVs of block `a` at `frame` (wrapped into the
 * block's own loop length): out[2k], out[2k+1] = (u, v) of global UV index
 * uvan[a].uv_start + idx[k], for k < uvan[a].count, and the global index
 * into out_index[k] if given. Returns the count, 0 if nothing. */
int  aob_uvan_eval(const AOBModel *m, int a, float frame, float *out,
                   int *out_index, int cap);
/* Same, for a block whose blob has been moved out of the model. */
int  aob_uvan_eval_raw(const AobUvAnim *u, const uint8_t *blob, float frame,
                       float *out, int *out_index, int cap);

void aob_bone_table_sync(const AOBModel *model);
/* Laengenrechnung fuer `COLA` und `UVAN`, gemeinsam von `.ASW` und `.AOB`
 * benutzt. `offset` zeigt hinter die Marke; Rueckgabe ist der Offset
 * dahinter, oder -1, wenn der Block nicht in den Puffer passt. Siehe (395),
 * (397) und (404). */
int  aob_skip_cola(const uint8_t *data, int offset, int end);
uint32_t aob_game_clock(void);   /* (1357) DAT_8c14a218, Spielbilder */
/* (1358) eine COLA-Bank an `offset` (hinter der Marke) an model->colas
 * anhaengen; with_rows = Zeilen kopieren (AOB).  Rueckgabe: die Bank. */
AobCola *aob_cola_add(AOBModel *model, const uint8_t *data, int offset, int end, int nd, int with_rows);
int  aob_skip_uvan(const uint8_t *data, int offset, int end);

/* ACHTUNG, geaendert in (405): der Rueckgabewert heisst "geparst", nicht
 * "hat Geometrie". 116 der 10 443 `.AOB` im Korpus sind geometrielose
 * Lichter und FX-Ziele; sie melden jetzt Erfolg. Wer Geometrie braucht,
 * prueft `model->vertex_count > 0` selbst. */
int  aob_load(const char *path, AOBModel *model);

/* Wie `aob_load()`, aber ohne "[aob] not found"-Meldung. Fuer Aufrufer, bei
 * denen das Fehlen der Regelfall ist -- siehe (406). */
int  aob_load_quiet(const char *path, AOBModel *model);

/* Laufende Zaehler seit Programmstart: geparste Modelle, davon ohne
 * Geometrie, und wie viele davon trotzdem Lichter bzw. Skriptlisten
 * tragen. Siehe (405). */
void aob_load_stats(int *parsed, int *empty, int *empty_lights, int *empty_scripts);

/* Kennzahlen des letzten Tag-Laufs -- siehe (404). `resyncs`/`bytes`:
 * wie oft und wie weit `find_known_tag()` ueber Unverstandenes gesprungen
 * ist. `first_off`/`first_tag`: die erste Marke, die kein Fall kannte.
 * `clean_end`: 1, wenn der Lauf an `EEOF`/`DATA` endete. */
void aob_walk_stats(int *resyncs, int *bytes, int *first_off,
                    const char **first_tag, int *clean_end);

/* Wo endete der Lauf, wie gross war die Datei, und welche Marke las er
 * zuletzt? Echte `.AOB` haben keinen Terminator -- sie enden auf
 * `USRN`/`USRC`. Ein grosser Rest hinter `end_off` waere der Befund. */
void aob_walk_tail(int *end_off, int *size, const char **last_tag);

/* Same parser as aob_load(), fed from a file on disk instead of from the
 * archive that happens to be open.  Needed for the shared HUD widgets, which
 * live in HEADHUNTER.AHF while a level archive is loaded -- see
 * src/hud_sprite.c. */
int  aob_load_disk(const char *disk_path, AOBModel *model);
/* (845) parse an AOB that is already in memory (an archive entry) */
int  aob_load_mem(const uint8_t *data, int size, const char *name, AOBModel *model);

/* Diagnostic: prints the model's PSYS emitters when HH_PSYS_DEBUG is set. */
void aob_report_emitters(const AOBModel *model, const char *path);

/* The texture a surface shows this frame: its TEXA animation's current frame
 * when it has one, otherwise the plain per-surface texture. */
uint32_t aob_surf_vram_now(const AOBModel *model, int si);

/* API[46]/FUN_8c113016 and API[45]/FUN_8c112fc4 -- start (with a hold
 * delay in frames) or pause every TEXA-animated surface of one model.
 * `hold_delay` <= 0 is stored as 1, the rate playback already ran at. */
void aob_texa_play(AOBModel *model, int hold_delay);
void aob_texa_pause(AOBModel *model);
/* (872) API[26] / FUN_8c0218f4: [+8] = value auf jeder animierten Flaeche,
 * aber nur, wenn value <= Zahl dieser Flaechen (der ROM vergleicht genau so,
 * `cmp/gt` gegen obj+0x1a8 [+0]). Gibt die Zahl der gestellten Flaechen. */
int  aob_texa_select(AOBModel *model, int value);
/* (872) Nur den Waehler der n-ten animierten Flaeche -- [+8][n], wie
 * FUN_8c0394a6 ([+8][0]) und FUN_8c07d808 ihn setzen. */
void aob_texa_index_set(AOBModel *model, int nth, int value);
int  aob_texa_index_get(const AOBModel *model, int nth);   /* -1 = keine solche Flaeche */
/* (904) FUN_8c0cb494: Partikel stellen die TEXA-Position je Zeichnung
 * (Flaeche+0x16); -1 hebt die Vorgabe auf. Laenge des ersten Satzes, 0 = keiner. */
void aob_texa_force_pos(int pos);
int  aob_texa_first_len(const AOBModel *model);
/* (878) API[42] / FUN_8c0ecd2c(obj, n): n != 0 -> [+8] = 0, [+0xc] = n;
 * n == 0 -> nur [+0xc] = 1 (vom aktuellen Waehler einmal zu Ende). */
void aob_texa_count_play(AOBModel *model, int n);
/* HH_TEXA_COUNT_TEST=1: geschlossene Form gegen FUN_8c0ecbb4 woertlich. */
void aob_texa_count_selftest(void);

/* The surface's current sequence position, and via `out_frame` the frame
 * index it selects. -1 when the surface has no TEXA animation. */
int  aob_texa_position(const AOBModel *model, int si, int *out_frame);

/* Steps since playback began, without the sequence wrap; -1 when paused
 * or unanimated. The wrapped position hides whether the hold delay is
 * honoured -- see the note in aob_loader.c. */
int  aob_texa_steps(const AOBModel *model, int si);

/* HH_TEXA_TEST=1 -- see the writeup at the bottom of aob_loader.c. */
void aob_texa_selftest(void);

/* Wendet die `MIXS`-Morphziele auf `model->vertices[]` an.
 *
 * `weights` sind PROZENTE wie in der `.AMA` (0..100, Ueberschwinger
 * erlaubt), `count` ihre Zahl; fehlende Ziele zaehlen als 0. Setzt zuerst
 * alle betroffenen Vertices auf ihre Ruhelage zurueck, ist also
 * wiederholbar und mit `weights = 0` exakt die Umkehrung. Ergebnis: die
 * Zahl der veraenderten Vertices. */
int aob_morph_apply(AOBModel *model, const float *weights, int count);

/* Gibt die Morphreihen frei und nullt die Zaehler. Aufzurufen, bevor ein
 * `AOBModel` weggeworfen wird -- `aob_load_data()` tut es NICHT, weil es
 * die Struktur zu Beginn nullt und dort auch Stapelmuell stehen kann. */
void aob_morph_free(AOBModel *model);

/* HH_MORPH_TEST=1 */
void aob_morph_selftest(void);

/* The ENVM reflection pass -- a second draw over the same geometry with
 * generated sphere-map UVs. Called at the end of aob_render_with_matrix();
 * no-ops unless the model actually carries ENVM surfaces. See its definition
 * in aob_loader.c for the ROM derivation. */
void aob_render_env_pass(const AOBModel *model, const float *m, int skinned);

/* Apply a 3x4 bone/node matrix to a bind-pose point, ROW-VECTOR: v' = v x M,
 * translation at m[3]/m[7]/m[11]. Shared by every skinned draw path
 * (aob_loader.c, object.c, game_main.c's browser scene) so the convention
 * can only ever be changed in one place -- it used to be open-coded three
 * times in the transposed column-vector form, which laid every skeleton on
 * its side. See mul_3x4's derivation comment in aob_loader.c. */
static inline void aob_xform_point(const float *m, float x, float y, float z,
                                   float *ox, float *oy, float *oz)
{
    *ox = m[0]*x + m[4]*y + m[8]*z  + m[3];
    *oy = m[1]*x + m[5]*y + m[9]*z  + m[7];
    *oz = m[2]*x + m[6]*y + m[10]*z + m[11];
}

/* Find surfaces whose owning named node matches `name` (e.g. "Goggles",
 * "Wp_Gun" — see AGENTS.md for JACKHALFACTION.AOB's known submesh names)
 * and set their surf_visible flag. Returns the number of surfaces matched.
 * Mirrors the DC original's FUN_8c0ca38c (resolve by name) + FUN_8c0fb3c0
 * (set visibility) pair used for weapon/goggles submesh switching. */
int  aob_set_surface_visible_by_name(AOBModel *model, const char *name, int visible);
/* (1311) the run-time ALPA (0..255) of the named sub-object's surfaces */
int  aob_set_surface_alpha_by_name(AOBModel *model, const char *name, int alpha);

/* Same match/set as aob_set_surface_visible_by_name, but matches every
 * surface whose owning node name starts with `prefix` (e.g. "Wp_"/"WP_"
 * catches every weapon submesh JACKHALFACTION.AOB bundles -- see AGENTS.md
 * -- without needing the exact, incomplete name list the DC original's
 * own weapon-hide call sites use). Returns the number of surfaces matched. */
int  aob_set_surfaces_visible_by_prefix(AOBModel *model, const char *prefix, int visible);

/* Does this model own a sub-object of this name?  Same match rule as
 * aob_set_surface_visible_by_name (case-insensitive, against the owning
 * OBJS node's NAME), just asking instead of setting.
 *
 * Exists for API[29]/FUN_8c0219d4, which is a *lookup*, not a setter: the
 * DC walks its global live-object list (base held in DAT_8c14b0ac, end in
 * _DAT_8c23556c, stride 0xc, object pointer at entry+4) and, for each
 * object's model, runs exactly the traversal API[39]/FUN_8c021be0 runs --
 * count at model+6, pointer array at model+8, name at entry+0x90, entries
 * whose first byte is non-zero skipped -- returning the first *object*
 * whose model carries a sub-object of the requested name.  So the DC's
 * "which object is this?" question is answered by a name that lives on the
 * geometry, not by any separate object registry.
 *
 * Returns the matching surface index, or -1.  Name-keyed, so unlike a
 * bit-indexed sibling it does not depend on this port's surface array
 * being index-aligned with the DC's model+8 array. */
int  aob_find_surface_by_name(const AOBModel *model, const char *name);
int  aob_bind_textures(AOBModel *model);
void aob_render(const AOBModel *model);
void aob_render_with_matrix(const AOBModel *model, const float *m4x4);
int  aob_render_named(const char *path);
void aob_render_skinned(const AOBModel *model);
void aob_draw_bones(const AOBModel *model);
void aob_render_wireframe_gl(const AOBModel *model);

/* Resolve a vertex's own shading constants: the OBLI record its LGLI pair
 * assigns it, or the corpus modes when the model has no OBLI table. Defined in
 * aob_loader.c; declared here rather than in lighting.h because AOBModel is an
 * anonymous typedef and cannot be forward-declared there. */
/* (1185) the OBLI record of a strip corner: through its normal entry when it
 * has one (nver_obli), else the per-vertex fallback. HH_OBLI_VERTEX=1 = old. */
void hh_shade_const_for_corner(const AOBModel *model, int idx, int vi, HhShadeConst *out);
void hh_shade_const_for_vertex(const AOBModel *model, int vi,
                               HhShadeConst *out);

/* Resolve the world matrix vertex `vi` should be transformed by: its own
 * LINK-run-derived bone (model->vert_owner_bone[]) if resolved, else
 * `fallback_m` (typically the owning surface's own bone). Shared by
 * aob_loader.c's own skinned renderers and object.c's
 * obj_render_opaque_skinned — see aob_loader.c for the full derivation of
 * why BWGT is deliberately not consulted here. */
const float *aob_resolve_vertex_matrix(const AOBModel *model, int vi, const float *fallback_m);
/* (1234) If vertex vi is a BWGT target, write its blended world position
 * (the ROM's FUN_8c0102d0 rule) to out and return 1; else 0.  `fallback_m`
 * as for aob_resolve_vertex_matrix.  HH_BWGT=0 turns it off. */
int aob_bwgt_world(const AOBModel *model, int vi, const float *fallback_m, float out[3]);

/* (926) Kontrollarm HH_AOB_ALPA=0: ALPA der Unterobjekte ignorieren. */
int aob_alpa_enabled(void);

/* (1447) 1 when the strip starting at index idx belongs to a sub-object with normals */
int aob_strip_lit(const AOBModel *m, int idx);

/* (1154) Where the DC takes a strip corner's colour from, FUN_8c0c3fa4
 * (0x8c0c3fa4 decompile l. 368-430): a model WITHOUT a normal array
 * (+0x54 == 0) hands FUN_8c010744 its ARGB table (+0x5c) -- the SIND
 * triple's colour is the base colour, modulated with the texture; a model
 * WITH normals gets FUN_8c0c7216's light values in the intensity format
 * (DAT_8c151c80 = 1) and the corner colour is never read.  Per vertex here,
 * since vert_normals[] is (0,0,0) where NVER is absent.
 * Returns the corner colour to use, 0 = "none, take the face colour". */
/* (1182) The normal a strip corner is lit with: the NVER entry its SIND
 * third index names (see nver_tab), for a vertex of an object that carries
 * NVER at all; else the old per-vertex slot. HH_CORNER_NORMAL_OLD=1 = always
 * the per-vertex slot. */
static inline const float *aob_corner_normal(const AOBModel *m, int idx, int vi)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_CORNER_NORMAL_OLD"); old = (e && e[0] == '1'); }
    const float *vn = m->vert_normals[vi];
    if (!old && m->nver_tab && idx >= 0 && idx < AOB_MAX_INDICES) {
        int k = (int)m->nrm_indices[idx] - 1;
        if (k >= 0 && k < m->nver_count) return m->nver_tab + 3 * k;
    }
    return vn;
}

/* (1227) HH_AOB_SUM accumulator, see aob_loader.c */
#define AOB_SUM_N 8
typedef struct { uint32_t h[AOB_SUM_N]; long n[AOB_SUM_N]; } AobSum;
void aob_sum_init(AobSum *s);
void aob_sum_accum(AobSum *s, const AOBModel *model);
void aob_sum_print(const AobSum *s, const char *name);

/* (2100) The list rule of all four DC draw functions (0x8c0c4554, 0x8c0c5482,
 * 0x8c0c59aa, 0x8c0c5f34): translucent if the surface flag 0x10 is set OR the
 * object's colour bank has +0xdc != 0.  Seven objects have it: the city's water
 * (3x), the boss room's black cover, the foyer's Plate01, HQ 3's shadow light
 * and INDICATORBG (one object, drawn by hud_sprite.c).
 * HH_COLA_BLEND_OLD=1 = alt: opaque, their alpha did nothing. */
static inline int aob_cola_blend(const AOBModel *m)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_COLA_BLEND_OLD"); old = (e && e[0] == '1'); }
    return !old && m->cola_blend;
}

static inline uint32_t aob_corner_argb(const AOBModel *m, int idx, int vi)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_CORNER_ARGB_OLD"); old = (e && e[0] == '1'); }
    int lit = vi >= 0 && vi < AOB_MAX_VERTICES &&
              (m->vert_normals[vi][0] != 0.0f || m->vert_normals[vi][1] != 0.0f ||
               m->vert_normals[vi][2] != 0.0f);
    /* (1182) lit is a property of the OBJECT: a corner whose object has NVER
     * is lit even where its vertex lies past the NVER count */
    if (idx >= 0 && idx < AOB_MAX_INDICES && m->nrm_indices[idx]) lit = 1;
    if (lit && !old) return 0;
    int ci = m->has_explicit_argb ? m->argb_indices[idx] : AOB_ARGB_NONE;
    if (ci != AOB_ARGB_NONE && ci < m->argb_count) return m->argb_table[ci];
    if (vi >= 0 && vi < AOB_MAX_VERTICES) return m->vert_argb[vi];
    return 0;
}

#endif

/* Welchen Knoten treibt der Knochen `slot` eines `.AOA`-Clips?
 *
 * GROUND TRUTH (600): `FUN_8c0bfa3c`, der Skelettleser des ROMs, liest die
 * Kinder eines `TREE` in ZWEI FLACHE FELDER -- `kinder[i*2]` und
 * `matrizen[i*0x30]` -- mit `i` von 0 bis zur Kindzahl. Das Skelett hat also
 * seine eigene, beim `TREE` bei 0 beginnende Nummerierung, und genau die
 * indiziert ein Clip. Das ist der SLOT, nicht der Index im Knotenfeld.
 *
 * Beides faellt nur zusammen, wenn vor dem `TREE` kein Knoten angelegt
 * wurde. Gemessen mit `aob_walk --slots`: bei 57 von 10443 Modellen ist das
 * so -- darunter `JACKHALFACTION.AOB`, an dem in diesem Projekt jede
 * Animation geprueft wurde. Bei den anderen 10386 liegt zwischen Slot und
 * Knoten ein Versatz, und wer `nodes[slot]` schreibt, posiert den falschen.
 *
 * -1, wenn der Slot keinen Knoten hat. */
int aob_anim_node_for_slot(const AOBModel *model, int slot);
/* (1711) world matrix of the emitter `name`: its 3DTM (x) the world matrix of
 * its bone slot, as FUN_8c011236 builds ctx+0x1c8 (0x8c10a7c8..0x8c10a834).
 * Uses the matrices of the last pose; 0 = no such emitter or never posed. */
int aob_emitter_world(const AOBModel *model, const char *name, float out[12]);
