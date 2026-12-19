#include "ppf_loader.h"
#include "vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int g_ppf_last_tokens_total    = 0;
int g_ppf_last_tokens_consumed = 0;

/* ------------------------------------------------------------------ */
/* Tokenizer                                                           */
/* ------------------------------------------------------------------ */
/*
 * The DC's own tokenizer is FUN_8c06ce04: "copy everything up to the next
 * whitespace/newline/tab into out_buf", followed by FUN_8c06c702 skipping
 * further whitespace. `,` and `|` are therefore NOT delimiters on the DC --
 * they arrive as their own standalone tokens because the shipped files always
 * surround them with spaces (verified across all 100 real files: every `,`
 * and `|` is space-separated).
 *
 * We split them out explicitly anyway. That is strictly more permissive than
 * the DC, and it is the safe direction: a file written without the spaces
 * would desync the DC parser but parse correctly here, whereas the reverse
 * would silently mis-read real data.
 */

typedef struct {
    char **tok;
    int    count;
    char  *pool;
} TokList;

static int tok_split(TokList *tl, const uint8_t *data, size_t size)
{
    memset(tl, 0, sizeof(*tl));
    if (!data || size == 0) return 0;

    /* Worst case: every byte becomes its own token. */
    tl->pool = (char *)malloc(size * 2 + 2);
    tl->tok  = (char **)malloc(sizeof(char *) * (size + 1));
    if (!tl->pool || !tl->tok) { free(tl->pool); free(tl->tok); memset(tl, 0, sizeof(*tl)); return 0; }

    char *out = tl->pool;
    size_t i  = 0;
    while (i < size) {
        unsigned char c = data[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\0') { i++; continue; }
        if (c == ',' || c == '|') {
            tl->tok[tl->count++] = out;
            *out++ = (char)c;
            *out++ = '\0';
            i++;
            continue;
        }
        tl->tok[tl->count++] = out;
        while (i < size) {
            c = data[i];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\0' ||
                c == ','  || c == '|')
                break;
            *out++ = (char)c;
            i++;
        }
        *out++ = '\0';
    }
    return 1;
}

static void tok_free(TokList *tl)
{
    free(tl->pool);
    free(tl->tok);
    memset(tl, 0, sizeof(*tl));
}

/* ------------------------------------------------------------------ */
/* Value parsing                                                       */
/* ------------------------------------------------------------------ */

static int tok_is(const TokList *tl, int i, const char *s)
{
    return i >= 0 && i < tl->count && strcmp(tl->tok[i], s) == 0;
}

/* A tag token must be a bare non-negative integer. Anything else (a name, a
 * separator) is skipped by the DC's dispatcher, which converts the token with
 * FUN_8c12435c (atoi) and switches on the result -- a non-numeric token
 * converts to 0 there, i.e. "end of file". We are stricter and simply skip it,
 * because treating a stray word as EOF would silently truncate a profile. */
static int tok_int(const char *s, int32_t *out)
{
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || (end && *end != '\0')) return 0;
    *out = (int32_t)v;
    return 1;
}

/* Reads one value, folding an `a | b | c` OR-expression the way the DC's
 * FUN_8c06c77e does. Returns the index just past the value. */
static int read_or_value(const TokList *tl, int i, uint32_t *out)
{
    int32_t v = 0;
    *out = 0;
    if (i >= tl->count || !tok_int(tl->tok[i], &v)) return i;
    *out = (uint32_t)v;
    i++;
    while (tok_is(tl, i, "|") && i + 1 < tl->count && tok_int(tl->tok[i + 1], &v)) {
        *out |= (uint32_t)v;
        i += 2;
    }
    return i;
}

/* Reads `v [, v]*` (each `v` itself an OR-expression) into `out`, capped at
 * `max`. Returns the index just past the list. Values beyond `max` are still
 * consumed so the cursor stays in sync -- desyncing here is exactly the bug
 * tools/ppf_profile.py's docstring warns about (a block body may legitimately
 * use 6 as an *argument*, so a "skip until token 6" reader mis-reads real
 * files). */
static int read_comma_list(const TokList *tl, int i, int32_t *out, int max, int *count)
{
    *count = 0;
    for (;;) {
        uint32_t v = 0;
        int next = read_or_value(tl, i, &v);
        if (next == i) break;             /* not a number -- list ends */
        i = next;
        if (*count < max) out[(*count)++] = (int32_t)v;
        else              (*count)++;     /* count it, drop it */
        if (tok_is(tl, i, ",")) { i++; continue; }
        break;
    }
    if (*count > max) *count = max;
    return i;
}

/* ------------------------------------------------------------------ */
/* Parser                                                              */
/* ------------------------------------------------------------------ */

static void copy_name(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static int parse_block(PpfProfile *p, const TokList *tl, int i)
{
    PpfBlock blk;
    memset(&blk, 0, sizeof(blk));

    i = read_or_value(tl, i, &blk.cond_mask);
    if (tok_is(tl, i, ",")) i++;
    /* (653) FUN_8c06c7f4: each `v` of the OR-expression is a GOAL ID and
     * sets that bit; 0x7fffffff or -1 sets the "every goal" flag instead
     * (and sets no bit).  The folded `second` is kept for the Python
     * cross-check only. */
    {
        int start = i;
        i = read_or_value(tl, i, &blk.second);
        for (int k = start; k < i; k++) {
            int32_t v = 0;
            if (!tok_int(tl->tok[k], &v)) continue;
            if (v == 0x7fffffff || v == -1) blk.all_goals = 1;
            else if (v > 0 && v < 64)        blk.goal_bits |= (uint64_t)1 << v;
        }
        /* FUN_8c0306d2 sets EVERY bit of the array, not just the flag. */
        if (blk.all_goals) blk.goal_bits = ~(uint64_t)0;
    }
    if (tok_is(tl, i, ",")) i++;
    {
        uint32_t g = 0;
        i = read_or_value(tl, i, &g);
        blk.goal_id  = (int32_t)g;
        blk.priority = (int32_t)g;
    }
    if (tok_is(tl, i, ",")) i++;
    if (i < tl->count) { copy_name(blk.name, sizeof(blk.name), tl->tok[i]); i++; }

    /* Body rows until the closing tag 6 (or tag 0 / end of file).
     *
     * Ground truth is the DC's own body loop at 0x8c06c5ba, a five-way compare
     * followed by a shared tail:
     *
     *     6  -> done                        7  -> FUN_8c06c8aa(blk, cursor)
     *     8  -> FUN_8c06cb40(blk, cursor)   22 -> FUN_8c06c9fc(blk, cursor)
     *     19 -> blk[0x40] = blk[0x3c]       (consumes NO token)
     *     default: nothing -- the tag is dropped and the loop continues
     *
     * Two details this loop gets from that listing and an earlier version of
     * this function got wrong, both caught by running the 100-file corpus and
     * checking every file consumed all its tokens:
     *   - `19` is a legal *block row*, not just the top-level presence flag.
     *     Treating it as "not a row tag, so the block must have ended" desynced
     *     12 of the 100 files (LEILA0_2.PPF stopped after 55 of 135 tokens).
     *   - an unrecognised tag inside a block is SKIPPED, not a block
     *     terminator. Only 6 and 0 end a block. */
    int cap = 0;
    for (;;) {
        int32_t tag = 0;
        if (i >= tl->count) break;
        if (!tok_int(tl->tok[i], &tag)) { i++; continue; }
        i++;                                   /* the tag itself is consumed either way */
        if (tag == 6 || tag == 0) break;       /* end of block */
        if (tag != 7 && tag != 8 && tag != 22 && tag != 19) continue;  /* dropped */
        PpfBlockRow row;
        memset(&row, 0, sizeof(row));
        row.tag = (int)tag;
        if (tag != 19)                          /* tag 19 takes no arguments */
            i = read_comma_list(tl, i, row.values, PPF_MAX_BLOCK_VALUES, &row.count);
        else
            blk.loop_index = blk.row_count;     /* blk+0x40 = blk+0x3c: the restart point */
        if (blk.row_count == cap) {
            cap = cap ? cap * 2 : 8;
            PpfBlockRow *nr = (PpfBlockRow *)realloc(blk.rows, sizeof(PpfBlockRow) * (size_t)cap);
            if (!nr) { free(blk.rows); return i; }
            blk.rows = nr;
        }
        blk.rows[blk.row_count++] = row;
    }

    PpfBlock *nb = (PpfBlock *)realloc(p->blocks, sizeof(PpfBlock) * (size_t)(p->block_count + 1));
    if (!nb) { free(blk.rows); return i; }
    p->blocks = nb;
    p->blocks[p->block_count++] = blk;
    return i;
}

int ppf_load(PpfProfile *p, const uint8_t *data, size_t size)
{
    if (!p) return 0;
    memset(p, 0, sizeof(*p));
    g_ppf_last_tokens_total = g_ppf_last_tokens_consumed = 0;

    TokList tl;
    if (!tok_split(&tl, data, size)) return 0;
    g_ppf_last_tokens_total = tl.count;

    int i = 0;
    while (i < tl.count) {
        int32_t tag = 0;
        if (!tok_int(tl.tok[i], &tag)) { i++; continue; }
        i++;
        if (tag == 0) break;                         /* end of file */

        switch (tag) {
        case 1:
            if (i < tl.count) { copy_name(p->name, sizeof(p->name), tl.tok[i]); i++; }
            break;

        /* Flat single-int tags. */
        case 2: case 3: case 4: case 9: case 10:
        case 11: case 12: case 13: case 14: case 15: {
            uint32_t v = 0;
            int next = read_or_value(&tl, i, &v);
            if (next == i) break;                    /* malformed -- leave default */
            i = next;
            int32_t sv = (int32_t)v;
            switch (tag) {
            case 2:  p->max_health        = (float)sv;         break;
            case 3:  p->unread_tag3       = sv;                break;
            case 4:  p->cover_bias        = (float)sv / 100.0f; break;
            case 9:  p->hits_before_react = sv;                break;
            case 10: p->reaction_frames   = sv;                break;
            case 11: p->sight_range       = sv;                break;
            case 12: p->sight_range_alert = sv;                break;
            case 13: p->charge_range      = sv;                break;
            case 14: p->attack_range      = sv;                break;
            case 15: p->notice_range      = sv;                break;
            }
            p->has_tag |= 1u << tag;
            break;
        }

        /* (scalar, angle) pairs. The DC reads these as floats, unlike every
         * other numeric tag -- corpus values really are fractional (0.3, 0.6). */
        case 16: case 17: case 18: {
            int slot = tag - 16;
            for (int k = 0; k < 2; k++) {
                if (i >= tl.count) break;
                char *end = NULL;
                float f = strtof(tl.tok[i], &end);
                if (end == tl.tok[i]) break;
                p->pair[slot][k] = f;
                i++;
                if (k == 0 && tok_is(&tl, i, ",")) i++;
            }
            p->has_tag |= 1u << tag;
            break;
        }

        /* Presence-only flags: no token is consumed. */
        case 19: p->flag19              = 1; p->has_tag |= 1u << 19; break;
        case 20: p->uses_action_points  = 1; p->has_tag |= 1u << 20; break;
        case 21: p->never_action_points = 1; p->has_tag |= 1u << 21; break;

        case 5:
            i = parse_block(p, &tl, i);
            p->has_tag |= 1u << 5;
            break;

        default:
            /* 6/7/8 outside a block, and anything >= 22, are no-ops in the DC's
             * dispatcher too (its jump table only covers 1..21, and 6/7/8/19
             * branch straight to the loop tail). */
            break;
        }
    }

    g_ppf_last_tokens_consumed = i;
    tok_free(&tl);
    return 1;
}

int ppf_load_file(PpfProfile *p, const char *path)
{
    if (p) memset(p, 0, sizeof(*p));
    FILE *f = hh_fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0) { fclose(f); return 0; }
    uint8_t *buf = (uint8_t *)malloc((size_t)n);
    if (!buf) { fclose(f); return 0; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    int ok = ppf_load(p, buf, got);
    free(buf);
    return ok;
}

void ppf_free(PpfProfile *p)
{
    if (!p) return;
    for (int b = 0; b < p->block_count; b++) free(p->blocks[b].rows);
    free(p->blocks);
    memset(p, 0, sizeof(*p));
}

/* ------------------------------------------------------------------ */
/* Subgoal vocabulary                                                  */
/* ------------------------------------------------------------------ */
/*
 * A tag-8 block row is a SUBGOAL PUSH: values[0] indexes the enemy AI's
 * 68-entry subgoal-name table, which lives in the ROM at 0x8c13f5b0-0x8c13f9bc
 * (documented since 2026-07-18 in the enemy-goal-dispatcher work; the names
 * below are that table, dumped verbatim). The remaining values are that
 * subgoal's arguments.
 *
 * Confirmed by the two entries that carry world coordinates:
 *   8 1 , 0 , 25100 , 0 , 17400 , 100 , 99999999 , 150   -> "Get To"
 *   8 2 , 0 , 26196 , 0 , 17690                          -> "Get Within Firing Range"
 * both of the shape (mode, x, y, z, ...), and the x/z values are
 * real world positions -- src/game_main.c's pre-existing NPC placement scrapes
 * exactly this row out of the raw bytes with sscanf and gets working spawn
 * points from it. So the rows are real, and this is the structured way to read
 * them.
 *
 * (728) ERKLAERT, nicht mehr nur gemeldet: diese Liste ist die ANZEIGE-
 * Reihenfolge des Spiels und indiziert den Verteiler NICHT. Die Zahl in
 * einer `8`-Zeile geht in `FUN_8c05c234`s `switch`, und dessen Fall 0x29 =
 * 41 ist `FUN_8c0e1ec0`, das woertlich `"Stealth Attacked"` in die
 * Warteschlange kopiert -- das Raetsel „41 waere Sit Down" war also ein
 * Tabellenverwechsler. Die richtige Zuordnung steht in enemy_directive.c
 * (`k_subgoals` / `enemy_subgoal_name()`), aus den Zeichenketten des
 * ROM-Abbilds gelesen. Gegenprobe ueber alle 100 `.PPF`: 23 und 18 kommen
 * je 1218-mal vor, 13 1140-mal, 4 696-mal -- „Set Head Mode", „Reaction",
 * „Halt", „Quick Turn Towards" nach dem Verteiler, aber „Dodge",
 * „Update Caution", „Turn Towards" und „Fire" nach dieser Liste hier.
 * `ppf_subgoal_name()` gibt weiter DIESE Liste zurueck (sie ist die des
 * Werkzeugs, das die .PPF schrieb); wer eine Zeile deuten will, nimmt
 * `enemy_subgoal_name()`.
 */
static const char *const k_ppf_subgoal_names[PPF_SUBGOAL_COUNT] = {
    "Go To", "Get To", "Get Within Firing Range", "Get Within Range",
    "Ready Weapon", "UnReady Weapon", "Aim", "Remove Aim",
    "Fire", "Reload", "Get Up", "Fall Down",
    "Halt", "Turn Towards", "Quick Turn Towards", "Align with dir",
    "Change path", "Add CallBack", "Do Nothing", "Reaction",
    "Alert others", "Gun Attack", "Update Caution", "Speech",
    "Wait Other Anim", "Wait Other UB Anim",
    "Dodge must be added to subgoalqueue 0", "Dodge",
    "Goal Completed", "Activate Stimuli", "Activate", "Deactivate",
    "Play Other Anim", "Start Other Anim", "Set Focus", "Set Head Mode",
    "Wait", "Crouch", "Rise from Crouch", "Crouch if clear",
    "Synchronize", "Sit Down", "Stand up", "Sleep",
    "Feel Door", "Remove Previous", "Stumble", "Stealth Attacked",
    "Set Guard Pos here", "Get To Last Seen Hero Position", "DISSAPEAR", "DIE",
    "FIRE FOREVER", "THROW GRENADE", "RESET GOAL AGE", "EMPTY SUBGOAL QUES",
    "Script Message", "All Search", "Adam2 Fire Grenade", "Adam2 Fire Laser",
    "Adam2 Destroy Object", "SetTurnSpeed", "Adam2_FireWeapon",
    "Adam3_HitHeroOneHand", "Adam3_HitHeroTwoHands",
    "StopVertexColorAnimation", "StartVertexColorAnimation", "MaintainPositionXZ",
};

const char *ppf_subgoal_name(int id)
{
    if (id < 0 || id >= PPF_SUBGOAL_COUNT) return NULL;
    return k_ppf_subgoal_names[id];
}

int ppf_find_spawn(const PpfProfile *p, float out_pos[3])
{
    if (!p || !out_pos) return 0;
    for (int b = 0; b < p->block_count; b++) {
        const PpfBlock *B = &p->blocks[b];
        for (int r = 0; r < B->row_count; r++) {
            const PpfBlockRow *row = &B->rows[r];
            if (row->tag != 8 || row->count < 5) continue;
            if (row->values[0] != PPF_SUBGOAL_GET_TO &&
                row->values[0] != PPF_SUBGOAL_GET_WITHIN_FIRING_RANGE) continue;
            /* (subgoal, mode, x, y, z, ...). y is a real height in 9 of the
             * 19 profiles that have a placement row (100 in the VR ranges,
             * -665 in AquaBossBiker1); the other 10 store 0 and need a floor
             * snap. An earlier version of this comment claimed y was always 0
             * -- it was written from the first sample looked at, and the
             * corpus disproved it immediately. */
            out_pos[0] = (float)row->values[2];
            out_pos[1] = (float)row->values[3];
            out_pos[2] = (float)row->values[4];
            return 1;
        }
    }
    return 0;
}
