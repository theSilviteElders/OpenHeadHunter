/* The LICENCE challenges and the progression tier -- see licence.h. */

#include <stdio.h>
#include <string.h>
#include "licence.h"
#include "document_db.h"
#include "asb_level.h"
#include "save_game.h"

/* 0x8c1526c4, 16 s16 -- the score FUN_8c11c6d0 falls back to when the
 * licence has no stored run yet. Dumped from 1ST_READ.BIN. */
static const short k_default_score[LICENCE_COUNT] = {
    20, 40, 27, 52, 52, 49, 40, 55, 61, 80, 65, 88, 102, 89, 70, 81
};

/* 0x8c30f3a2 + n*2: [0] = the state bits, [1] = the stored score. */
static unsigned char g_lic[LICENCE_COUNT][2];
static int g_lic_last_record = -1;          /* DAT_8c152704 */
static short g_sys_rec[LICENCE_COUNT];      /* 0x8c1526e4: the all-time records */
static unsigned char g_sys_file[LICENCE_COUNT];   /* 0x8c24d3f0: the file image */

/* Which documents each group's exam unlocks. Taken from FUN_8c11aeda, NOT
 * from FUN_8c11b1bc -- the two lists are nearly but not quite the same, and
 * document 0x35 in particular sits in group 0 here and in chapter 1 there.
 * Copying the wrong one would have been invisible in every test that only
 * counts documents. */
static const short k_docs_g0[] = { 0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x20,
                                   0x25,0x26,0x27,0x2c,0x2d,0x2e,0x2f,0x30,
                                   0x31,0x32,0x33,0x35 };
static const short k_docs_g1[] = { 0x21,0x28,0x29,0x34,0x39 };
static const short k_docs_g2[] = { 0x22,0x2a,0x36 };
static const short k_docs_g3[] = { 0x23,0x37,0x3a };

static const short *const k_docs[LICENCE_GROUPS] =
    { k_docs_g0, k_docs_g1, k_docs_g2, k_docs_g3 };
static const int k_docs_n[LICENCE_GROUPS] = {
    (int)(sizeof k_docs_g0 / sizeof k_docs_g0[0]),
    (int)(sizeof k_docs_g1 / sizeof k_docs_g1[0]),
    (int)(sizeof k_docs_g2 / sizeof k_docs_g2[0]),
    (int)(sizeof k_docs_g3 / sizeof k_docs_g3[0]),
};

void licence_reset(void)
{
    memset(g_lic, 0, sizeof(g_lic));
    g_lic_last_record = -1;
    for (int n = 0; n < LICENCE_COUNT; n++) {
        asb_cond_flag_write(0x84, n,        0);
        asb_cond_flag_write(0x84, n + 0x10, 0);
        asb_cond_flag_write(0x84, n + 0x20, 0);
    }
}

/* FUN_8c11acb4 -- the flag bank is the authority, not the byte mirror. */
int licence_state(int n)
{
    if (n < 0 || n >= LICENCE_COUNT) return -1;
    int b = 0;
    if (asb_cond_flag_query(0x84, n))        b |= LIC_AVAILABLE;
    if (asb_cond_flag_query(0x84, n + 0x10)) b |= LIC_COMPLETED;
    if (asb_cond_flag_query(0x84, n + 0x20)) b |= LIC_TARGET_MET;
    return b;
}

/* FUN_8c11ac5c. The DC writes the raw `bits & 1` / `& 2` / `& 4` into the
 * flag primitive, which stores any non-zero as set -- reproduced with an
 * explicit !=0 so the stored value is a bit, not 2 or 4. */
void licence_set_state(int n, int bits)
{
    if (n < 0 || n >= LICENCE_COUNT) return;
    g_lic[n][0] = (unsigned char)bits;
    asb_cond_flag_write(0x84, n,        (bits & LIC_AVAILABLE)  != 0);
    asb_cond_flag_write(0x84, n + 0x10, (bits & LIC_COMPLETED)  != 0);
    asb_cond_flag_write(0x84, n + 0x20, (bits & LIC_TARGET_MET) != 0);
}

int licence_default_score(int n)
{
    return (n >= 0 && n < LICENCE_COUNT) ? (int)k_default_score[n] : 0;
}

/* FUN_8c11c6d0 */
int licence_score(int n)
{
    if (n < 0 || n >= LICENCE_COUNT) return 0;
    if (g_lic[n][1] == 0) return (int)k_default_score[n];
    return (int)g_lic[n][1];
}

int licence_last_record(void) { return g_lic_last_record; }

/* FUN_8c11c70c(licence, score) */
int licence_record_run(int n, int score)
{
    if (n < 0 || n >= LICENCE_COUNT) return -1;

    int bits = licence_state(n) | LIC_COMPLETED;

    if (score < licence_score(n)) {
        g_lic[n][1] = (unsigned char)score;
        asb_numbered_flag_write(n + 0xd, score);
        bits |= LIC_TARGET_MET;
        /* Against the all-time table 0x8c1526e4 (zero unless the title's
         * VR menu loaded the system file): beaten or empty = a record. */
        if (score < (int)g_sys_rec[n] || g_sys_rec[n] == 0)
            g_lic_last_record = n;
    }

    licence_set_state(n, bits);
    return bits;
}

/* (683) FUN_8c09c322 (FUN_8c117bd8) + FUN_8c09c574 */
int licence_sys_load(int from_title)
{
    unsigned char rec[LICENCE_COUNT];
    if (!save_game_sys_read(rec)) return 0;
    memcpy(g_sys_file, rec, sizeof(g_sys_file));
    if (from_title)
        for (int n = 0; n < LICENCE_COUNT; n++)
            g_sys_rec[n] = (short)(signed char)rec[n];
    return 1;
}

/* FUN_8c09c2ea -> FUN_8c09c4c0 -> FUN_8c1179ac */
int licence_sys_save(void)
{
    if (g_lic_last_record >= 0)
        g_sys_file[g_lic_last_record] = g_lic[g_lic_last_record][1];
    return save_game_sys_write(g_sys_file);
}

/* FUN_8c1190d8, the licence arm after FUN_8c11b9d4 */
void licence_sync_scores(int from_title)
{
    if (g_lic_last_record == -1) licence_sys_load(from_title);
    for (int n = 0; n < LICENCE_COUNT; n++) {
        g_lic[n][0] = (unsigned char)licence_state(n);
        if (!from_title)
            g_lic[n][1] = (unsigned char)asb_numbered_flag_query(n + 0xd);
        else if (g_lic_last_record == -1)
            g_lic[n][1] = (unsigned char)g_sys_rec[n];
    }
}

/* FUN_8c118dcc's head */
void licence_commit_record(void)
{
    if (g_lic_last_record < 0) return;
    licence_sys_save();
    fprintf(stderr, "[licence] record for licence %d (%d s) written to the system file\n",
            g_lic_last_record, (int)g_lic[g_lic_last_record][1]);
    g_lic_last_record = -1;
}

/* FUN_8c049420's four arms. Story progress 0/3/5/6 -> group 0/1/2/3; each
 * makes that group's three TRAINING licences available and leaves the exam
 * alone. The DC guards on the first one already being available, so this is
 * idempotent. */
void licence_make_group_available(int group)
{
    if (group < 0 || group >= LICENCE_GROUPS) return;
    int base = group * 4;
    if (licence_state(base) & LIC_AVAILABLE) return;
    for (int i = 0; i < 3; i++)
        licence_set_state(base + i, LIC_AVAILABLE);
    fprintf(stderr, "[licence] group %d: licences %d..%d available\n", group, base, base + 2);
}

/* FUN_8c11aeda */
int licence_progress_evaluate(void)
{
    for (int g = 0; g < LICENCE_GROUPS; g++) {
        int base = g * 4;
        int exam = base + 3;

        /* All three training runs done and the exam not yet offered? Offer
         * it. Note the DC tests the exam's AVAILABLE bit here, not its
         * completed bit -- so a finished exam does not re-open. */
        int all_done = 1;
        for (int i = 0; i < 3; i++)
            if (!(licence_state(base + i) & LIC_COMPLETED)) { all_done = 0; break; }
        if (all_done && !(licence_state(exam) & LIC_AVAILABLE))
            licence_set_state(exam, LIC_AVAILABLE);

        /* Exam completed and the tier not yet this far? Advance and unlock.
         * The guard is `<`, not `==`: the tier can jump forward, which is
         * the one real behavioural difference from the debug-menu path in
         * document_db.c (that one tests exact equality). */
        int tier = (signed char)asb_numbered_flag_query(12);
        if ((licence_state(exam) & LIC_COMPLETED) && tier < g) {
            asb_numbered_flag_write(12, g);
            asb_cond_flag_write(0x84, 0xfe, 1);   /* "progression changed" */
            for (int i = 0; i < k_docs_n[g]; i++)
                document_set(k_docs[g][i], 1);
        }
    }
    return (signed char)asb_numbered_flag_query(12);
}

void licence_dump(const char *why)
{
    fprintf(stderr, "[licence] %s -- Stufe(Flagge 12)=%d, letzter Rekord=%d\n",
            why ? why : "", (int)(signed char)asb_numbered_flag_query(12),
            g_lic_last_record);
    for (int g = 0; g < LICENCE_GROUPS; g++) {
        fprintf(stderr, "[licence]   Gruppe %d:", g);
        for (int i = 0; i < 4; i++) {
            int n = g * 4 + i;
            int b = licence_state(n);
            fprintf(stderr, "  %2d[%c%c%c]%d", n,
                    (b & LIC_AVAILABLE)  ? 'v' : '-',
                    (b & LIC_COMPLETED)  ? 'f' : '-',
                    (b & LIC_TARGET_MET) ? 'z' : '-',
                    licence_score(n));
        }
        fprintf(stderr, "\n");
    }
    fprintf(stderr, "[licence]   (v=verfuegbar f=fertig z=Ziel erreicht; Zahl=Punktstand)\n");
}
