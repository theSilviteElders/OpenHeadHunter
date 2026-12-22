/* The in-game document database and the chapter loadout that fills it.
 * See document_db.h for the table layout and the ROM addresses. */

#include <stdio.h>
#include <stddef.h>
#include "document_db.h"
#include "inventory.h"
#include "asb_level.h"
#include "txt_loader.h"
#include "txt_layout.h"
#include "ui_text.h"
#include "paths.h"
#include "locale.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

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

int document_db_restore_from_flags(void)
{
    const char *e = getenv("HH_DOC_RESTORE_OLD");
    if (e && e[0] == '1') return 0;
    docdb_init_once();
    int n = 0;
    for (int id = 0; id < DOCDB_MAX_ARG; id++)            /* local_8 < 0x3b */
        if (asb_cond_flag_query(0x87, id)) { g_doc_flags[id + 1] |= (unsigned short)DOCDB_UNLOCKED; n++; }
    return n;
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

/* Die BESCHRIFTUNG eines Eintrags -- der Text, der in der Liste steht.
 *
 * Sie steht NICHT im ROM. `FUN_8c11bba8` liest sie aus dem Satzfeld `+0x10`,
 * und dieses Feld ist im Abbild in JEDEM Satz 0: ein Laufzeitschlitz, wie
 * der Textzeiger der Zielliste. Gefuellt wird er aus
 * `LOCALE\DATABASE_CAPTIONS.CSV` -- 59 Zeilen, geladen von
 * `FUN_8c07b3b8(0x8c2e2e1c, "DATABASE_CAPTIONS", 0x3b)`.
 *
 * 59 Zeilen gegen die SATZINDIZES 1..59: Zeile n gehoert zu Satz n. Die
 * Probe ist nicht die ZAHL, sondern die AUSRICHTUNG -- alle sechs Trenner
 * treffen im CSV genau auf eine Abschnittsueberschrift: Documents, Leila
 * Files, Intelligence, Criminal Profiles, Weapons, Combat Gear.
 *
 * ZWEI INDEXRAEUME, um eins versetzt. Alles in dieser Datei spricht die
 * API-Nummer, nicht die Satznummer: `doc_rec(id) = id + 1`, weil
 * `FUN_8c11b82c` die Tabelle ueber `0x8c154720 + 0x1e` erreicht -- ueber
 * das Flagwort von SATZ 1. Also
 *
 *     Satz r        = id + 1
 *     CSV-Zeile r  -> locale_table_row-Index r - 1 = id
 *
 * Der erste Anlauf nahm `id - 1` und BESTAND den namentlichen Test -- weil
 * ich ihn mit Satznummern statt API-Nummern befragt hatte und sich die
 * beiden Fehler aufhoben. Aufgefallen ist es an einer ZAHL: der
 * Trennerzaehler des Bildschirmtests meldete 5 statt 6.
 *
 * > Zwei Fehler, die sich aufheben, bestehen jeden Test, der beide
 * > zugleich benutzt. Was sie trennt, ist eine Groesse, die nur von EINER
 * > Seite abhaengt -- hier die ANZAHL der Trenner.
 *
 * Die sechs Trenner sind in API-Nummern 0, 23, 31, 36, 43, 56. Satz 0 hat
 * keine Beschriftung; er liegt ausserhalb des adressierbaren Bereichs. */
/* Der BILDINDEX des Satzes (`handle`, Feld +0x08). 0xffff heisst "keins";
 * genau zwei Saetze tragen einen: `DBF_Greywolf` die 7 und `DBF_Ramirez`
 * die 8 -- die beiden benannten Bosse. `FUN_8c11c090` holt dann das Asset
 * UND schiebt den x-Ursprung des Fliesstextes von 250 auf 340, macht also
 * Platz fuer das Bild. -1, wenn keins da ist. */
int document_asset_index(int id)
{
    int r = doc_rec(id);
    if (r < 0) return -1;
    return g_doc_rom[r].handle == 0xffff ? -1 : (int)g_doc_rom[r].handle;
}

const char *document_caption(int id)
{
    if (id < 0 || id >= DOCDB_MAX_ARG) return NULL;
    return locale_table_row("DATABASE_CAPTIONS", id);
}

const char *document_name(int id)
{
    int r = doc_rec(id);
    return r < 0 ? NULL : g_doc_rom[r].name;
}

int document_cursor_row(void)      { docdb_init_once(); return g_doc_row; }
int document_screen_dirty(void)    { docdb_init_once(); return g_doc_dirty; }
void document_screen_clear_dirty(void) { docdb_init_once(); g_doc_dirty = 0; }

void document_set_cursor_row(int row) { docdb_init_once(); g_doc_row = row < 0 ? 0 : row; }
void document_set_open(int on)        { docdb_init_once(); g_doc_dirty = on ? 1 : 0; }

int document_row_count(void)
{
    docdb_init_once();
    int n = 0;
    for (int id = 0; id < DOCDB_MAX_ARG; id++)
        if (g_doc_flags[id + 1] & (DOCDB_SEPARATOR | DOCDB_VISIBLE)) n++;
    return n;
}

int document_row_id(int row)
{
    docdb_init_once();
    int k = -1;
    for (int id = 0; id < DOCDB_MAX_ARG; id++) {
        if (g_doc_flags[id + 1] & (DOCDB_SEPARATOR | DOCDB_VISIBLE)) k++;
        if (k == row) return id;
    }
    return -1;
}

/* FUN_8c11c090, the part before the text: a record shown with bit 8 ("new")
 * loses it; the heading above gets bit 8 again only if a record of its
 * section still carries it. */
void document_clear_new(int id)
{
    docdb_init_once();
    if (id < 0 || id >= DOCDB_MAX_ARG) return;
    unsigned short *f = &g_doc_flags[id + 1];
    if ((*f & DOCDB_SEPARATOR) || !(*f & DOCDB_CURSOR)) return;
    *f &= (unsigned short)~DOCDB_CURSOR;
    int end = id;                                       /* the last record before the next separator */
    while (end + 1 < DOCDB_MAX_ARG && !(g_doc_flags[end + 2] & DOCDB_SEPARATOR)) end++;
    int any = 0, k = end;
    while (k >= 0 && !(g_doc_flags[k + 1] & DOCDB_SEPARATOR)) {
        if (g_doc_flags[k + 1] & DOCDB_CURSOR) any = 1;
        k--;
    }
    if (k >= 0) {
        g_doc_flags[k + 1] &= (unsigned short)~DOCDB_CURSOR;
        if (any) g_doc_flags[k + 1] |= (unsigned short)DOCDB_CURSOR;
    }
}

/* FUN_8c11c4e8: only on a separator -- bit 4 of the separator flips, and
 * every UNLOCKED record up to the next separator takes the new state. */
void document_toggle_section(int row)
{
    int id = document_row_id(row);
    if (id < 0 || !(g_doc_flags[id + 1] & DOCDB_SEPARATOR)) return;
    g_doc_flags[id + 1] ^= (unsigned short)DOCDB_VISIBLE;
    int open = (g_doc_flags[id + 1] & DOCDB_VISIBLE) != 0;
    for (int j = id + 1; j < DOCDB_MAX_ARG && !(g_doc_flags[j + 1] & DOCDB_SEPARATOR); j++)
        if (g_doc_flags[j + 1] & DOCDB_UNLOCKED) {
            if (open) g_doc_flags[j + 1] |= (unsigned short)DOCDB_VISIBLE;
            else      g_doc_flags[j + 1] &= (unsigned short)~DOCDB_VISIBLE;
        }
    fprintf(stderr, "[docdb] section %d %s (FUN_8c11c4e8)\n", id, open ? "opened" : "closed");
}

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

/* ------------------------------------------------------------------ */
/* (592) Umbruchprobe ueber alle Dokumente der Datenbank               */
/* ------------------------------------------------------------------ */
/*
 * `txt_doc_parse()` nimmt die Markierungen heraus, `txt_doc_layout()`
 * bricht um -- beides zusammen ist erst die Seitenaufteilung, die der
 * Datenbankbildschirm braucht. Gemessen wird mit den ECHTEN Glyphenbreiten
 * der Schrift `Font_menu`: die einzige Frage, die dieser Test beantwortet,
 * ist "passt es in den Kasten", und ein geschaetztes Mass beantwortet sie
 * nicht.
 *
 * DIE ZAHLEN KOMMEN AUS DEM MASCHINENCODE, nicht aus dem Kastenmass in der
 * Doku. Der erste Anlauf nahm `0x23a x 0x160` woertlich als Breite und
 * Hoehe und mass Unsinn. `FUN_8c0e8854` rechnet bei `8c0e88f0` anders:
 *
 *     8c0e88f8   breite    = param_4 - param_2   = 0x23a - x
 *     8c0e8908   hoehe     = param_5 - param_3   = 0x160 - 0x98 = 0xc8
 *     8c0e8914   zeilen    = hoehe / *(schrift + 0x212a)
 *
 * `0x23a` ist also der RECHTE RAND, nicht die Breite: mit dem x-Ursprung
 * 250 sind es 320 Pixel, mit 340 (die zwei Dossiers mit Bild) nur 230.
 *
 * Und die Zeilenschranke ist KEIN Fehlerfall. `FUN_8c0e8854` gibt den
 * Rest-Versatz zurueck (`DAT_8c151e74`), `FUN_8c11c090` blaettert damit
 * weiter -- ein zu langes Dokument wird auf mehrere Seiten verteilt. Der
 * erste Anlauf meldete "126 Seiten sprengen die Zeilenzahl" und hielt das
 * fuer einen Befund; es war die Blaetterei bei der Arbeit. Gezaehlt wird
 * deshalb, WIE VIELE Seiten ein Dokument braucht, nicht ob es eine sprengt.
 */
static float docdb_measure(const char *s, void *ud)
{
    (void)ud;
    return ui_text_measure("font_menu", s);
}

void document_layout_selftest(void)
{
    int id, files = 0, marked = 0, shown = 0, over = 0, fails = 0;
    int most = 0; const char *most_doc = "-";
    float widest = 0.0f;
    const char *widest_doc = "-";
    float lh, box;
    int max_lines;

    if (!getenv("HH_DOCDB_TEST")) return;

    {   /* (593) Die Beschriftungen. Geprueft wird die AUSRICHTUNG, nicht
         * die Zeilenzahl: alle sechs Trenner muessen ihre
         * Abschnittsueberschrift tragen. Eine um eins verschobene
         * Zuordnung liefert sonst weiter gueltige Zeichenketten und faellt
         * nie auf -- dieselbe Falle wie bei den Reitertexten (585). */
        static const struct { int id; const char *want; } k_sep[] = {
            {  0, "Documents" }, { 23, "Leila Files" }, { 31, "Intelligence" },
            { 36, "Criminal Profiles" }, { 43, "Weapons" }, { 56, "Combat Gear" }
        };
        int q, hit = 0, have = 0, caps = 0, seps = 0;
        if (locale_table_row_count("DATABASE_CAPTIONS") <= 0)
            locale_load_from_ahf("DATABASE_CAPTIONS");
        for (q = 0; q < DOCDB_MAX_ARG; q++) {
            int fl = document_flags(q);
            if (document_caption(q)) caps++;
            if (fl > 0 && (fl & DOCDB_SEPARATOR)) seps++;
        }
        /* Die Zahl, die den Indexversatz gefunden hat: sie haengt NUR an
         * der Tabelle, nicht an der CSV -- hier koennen sich keine zwei
         * Fehler aufheben. */
        if (seps != 6) {
            fprintf(stderr, "[docdb-test] FEHLER: 6 Trenner erwartet, %d "
                    "gezaehlt -- Indexversatz?\n", seps);
            fails++;
        }
        for (q = 0; q < 6; q++) {
            const char *c = document_caption(k_sep[q].id);
            if (!c) continue;
            have++;
            if (!strcmp(c, k_sep[q].want)) hit++;
            else fprintf(stderr, "[docdb-test] Trenner %d: '%s' statt '%s'\n",
                         k_sep[q].id, c, k_sep[q].want);
        }
        fprintf(stderr, "[docdb-test] Beschriftungen: %d von 59; Trenner %d, "
                "davon namentlich richtig: %d von %d\n", caps, seps, hit, have);
        if (have == 0)
            fprintf(stderr, "[docdb-test] DATABASE_CAPTIONS nicht geladen -- "
                    "der Beschriftungsarm faellt aus\n");
        else if (hit != have) fails++;
        else if (caps != 59) {
            fprintf(stderr, "[docdb-test] FEHLER: 59 Beschriftungen erwartet\n");
            fails++;
        }
    }

    lh = ui_text_line_height("font_menu");
    if (lh <= 0.0f) {
        fprintf(stderr, "[docdb-test] Font_menu fehlt -- der Umbrucharm faellt aus\n");
        return;
    }
    box       = (float)(0x23a - 250);          /* rechter Rand minus x-Ursprung */
    max_lines = (int)((0x160 - 0x98) / lh);    /* (param_5-param_3)/Zeilenhoehe */
    fprintf(stderr, "[docdb-test] Kasten %d px breit (0x23a-250), Zeilenhoehe "
            "%.1f -> %d Zeilen je Seite\n", (int)box, lh, max_lines);
    if (max_lines < 1) max_lines = 1;

    for (id = 0; id < DOCDB_RECORDS; id++) {
        const char *nm = document_name(id);
        char stem[128];
        size_t l;
        int lang, p;
        if (!nm) continue;             /* Abschnittstrenner */
        snprintf(stem, sizeof stem, "%s", nm);
        l = strlen(stem);
        if (l > 4 && strcasecmp(stem + l - 4, ".txt") == 0) stem[l - 4] = '\0';
        /* Der Name im ROM ist gemischt geschrieben (`DBF_Leila_Functions`),
         * der Eintrag im Archiv durchgehend gross. Auf der DC ist das egal,
         * hier nicht: der erste Anlauf fand NULL Dateien. */
        for (l = 0; stem[l]; l++)
            if (stem[l] >= 'a' && stem[l] <= 'z') stem[l] -= 32;

        for (lang = 0; lang < 5; lang++) {
            static const char *dir[5] = { "ENGLISH","GERMAN","FRENCH","SPANISH","ITALIAN" };
            TxtDocument d;
            int d_ok = 0, root, doc_pages = 0;
            for (root = 0; root < paths_asset_root_count() && !d_ok; root++) {
                char path[512];
                snprintf(path, sizeof path, "%s/HIGHPOLY/LOCALE/%s/%s.TXT",
                         paths_asset_root(root), dir[lang], stem);
                memset(&d, 0, sizeof d);
                d_ok = txt_doc_parse_file(&d, path);
            }
            if (!d_ok) continue;
            files++;
            marked += d.page_count;
            for (p = 0; p < d.page_count; p++) {
                TxtDocLayout inf;
                int need;
                /* OHNE Zeilenschranke umbrechen, dann rechnen, auf wie
                 * viele Bildschirmseiten das faellt -- genau das tut das
                 * ROM, indem es an der Schranke abbricht und beim
                 * zurueckgegebenen Versatz weitermacht. */
                if (!txt_doc_layout(&d, p, box, 0, docdb_measure, NULL,
                                    NULL, 0, &inf))
                    continue;
                need = (inf.lines + max_lines - 1) / max_lines;
                if (need < 1) need = 1;
                doc_pages += need;
                over += inf.overflow;
                if (inf.widest > widest) { widest = inf.widest; widest_doc = nm; }
            }
            shown += doc_pages;
            if (doc_pages > most) { most = doc_pages; most_doc = nm; }
            txt_doc_free(&d);
        }
    }

    fprintf(stderr, "[docdb-test] %d Dateien; %d Seiten per {P} markiert, "
            "%d Bildschirmseiten nach Umbruch\n", files, marked, shown);
    fprintf(stderr, "[docdb-test] breiteste Zeile %.0f px (%s); meiste Seiten "
            "%d (%s); Woerter breiter als der Kasten: %d\n",
            widest, widest_doc, most, most_doc, over);

    if (files == 0) {
        fprintf(stderr, "[docdb-test] keine Datei gefunden -- HIGHPOLY fehlt, "
                "der Arm faellt aus\n");
        return;
    }
    /* 53 benannte Dokumente x 5 Sprachen = 265. Die Zahl steht in
     * docs/formats.md; hier wird sie nachgerechnet statt geglaubt. */
    if (files != 265) { fprintf(stderr,
        "[docdb-test] FEHLER: 265 erwartet (53 Dokumente x 5 Sprachen)\n"); fails++; }
    /* Die eigentliche Invariante: KEINE gesetzte Zeile darf breiter sein
     * als der Kasten. Sie kann es nur werden, wenn ein einzelnes Wort
     * breiter ist -- das ROM bricht innerhalb eines Wortes nicht. */
    if (widest > box + 0.5f) { fprintf(stderr,
        "[docdb-test] FEHLER: eine Zeile ist breiter als der Kasten\n"); fails++; }
    if (over > 0) { fprintf(stderr,
        "[docdb-test] HINWEIS: %d Woerter sind allein breiter als der Kasten "
        "-- sie laufen heraus, weil das ROM Woerter nicht trennt\n", over); }
    fprintf(stderr, "[docdb-test] %s (%d Abweichungen)\n",
            fails ? "FEHLGESCHLAGEN" : "in Ordnung", fails);
}
