#ifndef HH_ASW_LOADER_H
#define HH_ASW_LOADER_H

#include <stdint.h>
#include "aob_loader.h"
#include "object.h"

// ASW tag constants (4-byte ASCII)
#define ASW_TAG(a,b,c,d) ((uint32_t)((a)|((b)<<8)|((c)<<16)|((d)<<24)))

#define TAG_WRLD ASW_TAG('W','R','L','D')
#ifndef TAG_VERS
#define TAG_VERS ASW_TAG('V','E','R','S')
#endif
#define TAG_OBJS ASW_TAG('O','B','J','S')
#define TAG_GNDO ASW_TAG('G','N','D','O')
#define TAG_NAME ASW_TAG('N','A','M','E')
#define TAG_POIN ASW_TAG('P','O','I','N')
#define TAG_OBJE ASW_TAG('O','B','J','E')
#define TAG_WSND ASW_TAG('W','S','N','D')
#define TAG_BSPG ASW_TAG('B','S','P','G')
#define TAG_BSPT ASW_TAG('B','S','P','T')
#define TAG_HPL_ ASW_TAG('H','P','L','_')
#define TAG_WROA ASW_TAG('W','R','O','A')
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
#define TAG_SURS ASW_TAG('S','U','R','S')
#define TAG_SURE ASW_TAG('S','U','R','E')
#define TAG_SLEN ASW_TAG('S','L','E','N')

// IND\x04 container (4th byte = 0x04)
#define TAG_IND4 ASW_TAG('I','N','D',0x04)

// BSPG geometry data (from BSPG section of ASW file)
#define BSPG_MAX_VERTICES 65536
#define BSPG_MAX_INDICES 262144
#define BSPG_MAX_FACES 8192

typedef struct {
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

// Quick info without loading objects
int  asw_info(const char *path, AswInfo *info);

// Parse an embedded OBJE chunk (creates a GameObject)
 GameObject *asw_parse_obje(const uint8_t *data, int size, const char *name);

// Parse BSPG data section — fills BSPGGeometry with vertex/index data
int  bspg_parse(const uint8_t *data, int size, BSPGGeometry *geo);

// Free BSPG geometry data
void bspg_free(BSPGGeometry *geo);

#endif
