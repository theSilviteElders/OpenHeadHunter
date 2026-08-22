/* The in-game document database and the chapter loadout that fills it.
 * See document_db.h for the table layout and the ROM addresses. */

#include <stdio.h>
#include <stddef.h>
#include "document_db.h"
#include "inventory.h"
#include "asb_level.h"

typedef struct {
    const char *name;
    unsigned short handle;
    unsigned short flags;   /* the ROM image's own value */
} DocRecord;

/* Dumped from 1ST_READ.BIN at 0x8c154720, stride 20, 60 records. */
static const DocRecord g_doc_rom[DOCDB_RECORDS] = {
    { NULL,                            0xffff, 0xffff },
    { NULL,                            0xffff, 0x0001 },
    { "File_Introduction.txt",         0xffff, 0x0000 },
    { "File_InterReport.txt",          0xffff, 0x0000 },
    { "File_CodeLockInfo.txt",         0xffff, 0x0000 },
    { "File_ProjectModInfo.txt",       0xffff, 0x0000 },
    { "File_Bombchase.txt",            0xffff, 0x0000 },
    { "File_Defeated_Greywolf.txt",    0xffff, 0x0000 },
    { "File_Palmera_Mall_Info.txt",    0xffff, 0x0000 },
    { "File_Crewmans_Letter_Home.txt", 0xffff, 0x0000 },
    { "File_Research_Memo.txt",        0xffff, 0x0000 },
    { "File_Judgement_Cannon.txt",     0xffff, 0x0000 },
    { "File_Homo_Superior.txt",        0xffff, 0x0000 },
    { "File_Onyx_Chip.txt",            0xffff, 0x0000 },
    { "File_Proj_Millenium.txt",       0xffff, 0x0000 },
    { "File_Explosive_Info.txt",       0xffff, 0x0000 },
    { "File_Captains_Diary.txt",       0xffff, 0x0000 },
    { "File_Ship_log.txt",             0xffff, 0x0000 },
    { "File_Biotech_docket.txt",       0xffff, 0x0000 },
    { "File_Consignement_note.txt",    0xffff, 0x0000 },
    { "File_Agents_Handbook.txt",      0xffff, 0x0000 },
    { "File_HumanValue.txt",           0xffff, 0x0000 },
    { "File_Scientific_Paper.txt",     0xffff, 0x0000 },
    { "File_Zweiberg_Memo.txt",        0xffff, 0x0000 },
    { NULL,                            0xffff, 0x0001 },
    { "DBF_Leila_Functions.txt",       0xffff, 0x0000 },
    { "DBF_Leila_Licenses.txt",        0xffff, 0x0000 },
    { "DBF_Leila_VRTerminals.txt",     0xffff, 0x0000 },
    { "DBF_Leila_Dispensers.txt",      0xffff, 0x0000 },
    { "DBF_Leila_Database.txt",        0xffff, 0x0000 },
    { "DBF_Leila_VM.txt",              0xffff, 0x0000 },
    { "DBF_Leila_ACN.txt",             0xffff, 0x0000 },
    { NULL,                            0xffff, 0x0001 },
    { "DBF_CaseNotes.txt",             0xffff, 0x0000 },
    { "DBF_Queen.txt",                 0xffff, 0x0000 },
    { "DBF_Phoenix.txt",               0xffff, 0x0000 },
    { "DBF_Biotech.txt",               0xffff, 0x0000 },
    { NULL,                            0xffff, 0x0001 },
    { "DBF_Greywolf.txt",              0x0007, 0x0000 },
    { "DBF_Wolfpack.txt",              0xffff, 0x0000 },
    { "DBF_Syndicate.txt",             0xffff, 0x0000 },
    { "DBF_FulciBasic.txt",            0xffff, 0x0000 },
    { "DBF_Ramirez.txt",               0x0008, 0x0000 },
    { "DBF_FulciRestrict.txt",         0xffff, 0x0000 },
    { NULL,                            0xffff, 0x0001 },
    { "DBF_EnpWeapons.txt",            0xffff, 0x0000 },
    { "DBF_EnpAmmo.txt",               0xffff, 0x0000 },
    { "DBF_EnpEffects.txt",            0xffff, 0x0000 },
    { "DBF_EnpTagging.txt",            0xffff, 0x0000 },
    { "DBF_Handgun.txt",               0xffff, 0x0000 },
    { "DBF_Grenade.txt",               0xffff, 0x0000 },
    { "DBF_Neurostunner.txt",          0xffff, 0x0000 },
    { "DBF_DecoyShells.txt",           0xffff, 0x0000 },
    { "DBF_Shotgun.txt",               0xffff, 0x0000 },
    { "DBF_ProximityMine.txt",         0xffff, 0x0000 },
    { "DBF_SubMachineGun.txt",         0xffff, 0x0000 },
    { "DBF_MissileLauncher.txt",       0xffff, 0x0000 },
    { NULL,                            0xffff, 0x0001 },
    { "DBF_CombatBelt.txt",            0xffff, 0x0000 },
    { "DBF_CombatSuit.txt",            0xffff, 0x0000 },
};

static unsigned short g_doc_flags[DOCDB_RECORDS];
static int g_doc_row    = 0;    /* DAT_8c152634 */
static int g_doc_dirty  = 0;    /* DAT_8c152658 */
static int g_doc_inited = 0;

static void docdb_init_once(void)
{
    if (g_doc_inited) return;
    g_doc_inited = 1;
    document_db_reset();
}

void document_db_reset(void)
{
    for (int i = 0; i < DOCDB_RECORDS; i++)
        g_doc_flags[i] = g_doc_rom[i].flags;
    g_doc_row   = 0;
    g_doc_dirty = 0;
    g_doc_inited = 1;
}

/* An ARGUMENT id addresses record id+1 -- see document_db.h. Every accessor
 * goes through this so the off-by-one lives in exactly one place. */
static int doc_rec(int id)
{
    if (id < 0 || id >= DOCDB_MAX_ARG) return -1;
    return id + 1;
}

/* FUN_8c11b82c, ported statement for statement. */
int document_set(int id, int on)
{
    docdb_init_once();
    int r = doc_rec(id);
    if (r < 0) return 0;

    g_doc_flags[r] &= (unsigned short)~DOCDB_VISIBLE;

    if (!on) {
        g_doc_flags[r] &= (unsigned short)~DOCDB_UNLOCKED;
        asb_cond_flag_write(0x87, id, 0);
        return 1;
    }

    g_doc_flags[r] |= (unsigned short)(DOCDB_UNLOCKED | DOCDB_VISIBLE | DOCDB_CURSOR);
    asb_cond_flag_write(0x87, id, 1);

    /* Walk back to the enclosing section header: mark every already-unlocked
     * sibling visible on the way, and stop on the separator, which gets both
     * the visible and the cursor bit (`| 0xc`). This is why a heading only
     * appears once something under it has been found. */
    int i = id;
    while (--i >= 0) {
        int ri = doc_rec(i);
        if (ri < 0) continue;
        if (g_doc_flags[ri] & DOCDB_SEPARATOR) {
            g_doc_flags[ri] |= (unsigned short)(DOCDB_VISIBLE | DOCDB_CURSOR);
            break;
        }
        if (g_doc_flags[ri] & DOCDB_UNLOCKED)
            g_doc_flags[ri] |= (unsigned short)DOCDB_VISIBLE;
    }

    /* Forward to the next separator, same rule, but the separator itself is
     * only the stop condition here -- it is not marked. */
    int j = id;
    for (;;) {
        int nxt = j + 1;
        if (nxt >= DOCDB_MAX_ARG) break;
        int rn = doc_rec(nxt);
        if (rn < 0 || (g_doc_flags[rn] & DOCDB_SEPARATOR)) break;
        j = nxt;
        if (g_doc_flags[rn] & DOCDB_UNLOCKED)
            g_doc_flags[rn] |= (unsigned short)DOCDB_VISIBLE;
    }

    /* DAT_8c152634: how many rows the list actually renders before this one.
     * The DC counts `flags & 5` -- separator OR visible, not "unlocked". */
    int row = 0;
    for (int k = id - 1; k >= 0; k--) {
        int rk = doc_rec(k);
        if (rk < 0) continue;
        if (g_doc_flags[rk] & (DOCDB_SEPARATOR | DOCDB_VISIBLE)) row++;
    }
    g_doc_row   = row;
    g_doc_dirty = 1;
    return 1;
}

int document_unlock(int id) { return document_set(id, 1); }

int document_flags(int id)
{
    docdb_init_once();
    int r = doc_rec(id);
    return r < 0 ? -1 : (int)g_doc_flags[r];
}

int document_is_unlocked(int id)
{
    int f = document_flags(id);
    return f > 0 && (f & DOCDB_UNLOCKED) != 0;
}

int document_is_visible(int id)
{
    int f = document_flags(id);
    return f > 0 && (f & DOCDB_VISIBLE) != 0;
}

const char *document_name(int id)
{
    int r = doc_rec(id);
    return r < 0 ? NULL : g_doc_rom[r].name;
}

int document_cursor_row(void)      { docdb_init_once(); return g_doc_row; }
int document_screen_dirty(void)    { docdb_init_once(); return g_doc_dirty; }
void document_screen_clear_dirty(void) { docdb_init_once(); g_doc_dirty = 0; }

int document_unlocked_count(void)
{
    docdb_init_once();
    int n = 0;
    for (int i = 0; i < DOCDB_MAX_ARG; i++)
        if (g_doc_flags[i + 1] & DOCDB_UNLOCKED) n++;
    return n;
}

/* ------------------------------------------------------------------ */
/* FUN_8c11b1bc -- the chapter loadout                                 */
/* ------------------------------------------------------------------ */

/* Each chapter grants a fixed set of items and a fixed set of documents.
 * Both lists are the ROM's own call sequences, in ROM order. The item
 * quantities are what the DC passes; inventory_add() then applies the fixed
 * ammunition reload sizes and the tier capacity ladder on top -- which is
 * exactly why the DC can pass 5 for 0x50 and 0x14 for 0x51 without either
 * number having to be the real one. */
typedef struct { short id, qty; } LoadItem;

static const LoadItem k_items_t0[] = { {2,1}, {4,1}, {1,1}, {0x50,5} };
static const short    k_docs_t0[]  = { 0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x20,
                                       0x25,0x26,0x27,0x2c,0x2d,0x2e,0x2f,0x30,
                                       0x31,0x32,0x33 };

static const LoadItem k_items_t1[] = { {3,1}, {8,1}, {0x58,1}, {0x50,5}, {0x51,0x14} };
static const short    k_docs_t1[]  = { 0x21,0x28,0x29,0x34,0x35,0x39 };

static const LoadItem k_items_t2[] = { {9,1}, {0x30,1}, {0x52,0x5a} };
static const short    k_docs_t2[]  = { 0x22,0x2a,0x36 };

static const LoadItem k_items_t3[] = { {5,1}, {0x32,1}, {0x57,1}, {0x53,5} };
static const short    k_docs_t3[]  = { 0x23,0x37,0x3a };

static void grant(const LoadItem *items, int n_items,
                  const short *docs, int n_docs)
{
    for (int i = 0; i < n_items; i++)
        inventory_add(items[i].id, items[i].qty);
    for (int i = 0; i < n_docs; i++)
        document_set(docs[i], 1);
}

int document_grant_chapter_loadout(void)
{
    docdb_init_once();

    /* FUN_8c07107e(0xc) is read as a SIGNED char on the DC -- the -1 arm is
     * "the game has not started a chapter yet", which is what NEWGAME leaves
     * behind. Anything outside -1..2 falls through and the function returns
     * without touching a thing. */
    int tier = (signed char)asb_numbered_flag_query(12);

    if (tier == -1) {
        asb_numbered_flag_write(12, 0);
        grant(k_items_t0, (int)(sizeof k_items_t0 / sizeof k_items_t0[0]),
              k_docs_t0,  (int)(sizeof k_docs_t0  / sizeof k_docs_t0[0]));
        return 0;
    }
    if (tier == 0) {
        asb_numbered_flag_write(12, 1);
        /* The DC also sets condition flag [0xbd, 5] here -- a room/level flag
         * bank this port already carries; kept so the two stay in step. */
        asb_cond_flag_write(0xbd, 5, 1);
        grant(k_items_t1, (int)(sizeof k_items_t1 / sizeof k_items_t1[0]),
              k_docs_t1,  (int)(sizeof k_docs_t1  / sizeof k_docs_t1[0]));
        return 1;
    }
    if (tier == 1) {
        asb_numbered_flag_write(12, 2);
        grant(k_items_t2, (int)(sizeof k_items_t2 / sizeof k_items_t2[0]),
              k_docs_t2,  (int)(sizeof k_docs_t2  / sizeof k_docs_t2[0]));
        return 2;
    }
    if (tier == 2) {
        asb_numbered_flag_write(12, 3);
        asb_cond_flag_write(0xbd, 6, 1);
        grant(k_items_t3, (int)(sizeof k_items_t3 / sizeof k_items_t3[0]),
              k_docs_t3,  (int)(sizeof k_docs_t3  / sizeof k_docs_t3[0]));
        return 3;
    }
    return -1;
}

void document_db_dump(const char *why)
{
    docdb_init_once();
    fprintf(stderr, "[docdb] %s -- %d von %d freigeschaltet, Zeile=%d, schmutzig=%d\n",
            why ? why : "", document_unlocked_count(), DOCDB_MAX_ARG,
            g_doc_row, g_doc_dirty);
    int shown = 0;
    for (int i = 0; i < DOCDB_MAX_ARG; i++) {
        int r = i + 1;
        if (!(g_doc_flags[r] & (DOCDB_UNLOCKED | DOCDB_VISIBLE))) continue;
        fprintf(stderr, "[docdb]   %2d %-30s Flaggen=%#x%s\n", i,
                g_doc_rom[r].name ? g_doc_rom[r].name : "(Abschnitt)",
                g_doc_flags[r],
                (g_doc_rom[r].flags & DOCDB_SEPARATOR) ? "  <- Ueberschrift" : "");
        if (++shown >= 40) { fprintf(stderr, "[docdb]   ...\n"); break; }
    }
}
