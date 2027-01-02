/* (653) The enemy directive machine -- see enemy_directive.h for the
 * ground truth each function below transcribes. */
#include "enemy_directive.h"
#include "video_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* FUN_8c05ba96's switch, cases 1..0x36 (the names are the strings the
 * DC copies into enemy+0x120; the category is what each case writes to
 * enemy+0x4c8c -- asb_api.c's api_186 carries the same table). */
static const struct { const char *name; signed char cat; } k_goals[55] = {
    { "(none)", -1 },
    { "FindHero", 2 },                 /*  1 */
    { "(Alerted/Avoid Danger)", 3 },   /*  2: no name string, category 3 */
    { "Guard", 0 },                    /*  3 */
    { "Guard2", 0 },                   /*  4 */
    { "Patrol", 0 },                   /*  5 */
    { "Die", 0 },                      /*  6 */
    { "Pass_out", 3 },                 /*  7 */
    { "Get_Up", 1 },                   /*  8 */
    { "Investigate", 1 },              /*  9 */
    { "Investigate_Sighting", 1 },     /* 10 */
    { "Close_Combat", 3 },             /* 11 */
    { "Shot_Response", 3 },            /* 12 */
    { "Shot_Fight_Object", 3 },        /* 13 */
    { "Stumble", 3 },                  /* 14 */
    { "Evade_Friendly_Fire", 3 },      /* 15 */
    { "Sit_and_Sleep", 0 },            /* 16 */
    { "Avoid_Danger", 3 },             /* 17 */
    { "Find_hero_lose_interest", 0 },  /* 18 */
    { "Alerted", 3 },                  /* 19 */
    { "Wander", 3 },                   /* 20 */
    { "GetToLastSeenHeroPosition", 3 },/* 21 */
    { "Greywolf_KillHero", 3 },        /* 22 */
    { "Greywolf_FinalPos", 3 },
    { "Greywolf_WalkToFinalPos", 3 },
    { "Greywolf_FinalPos_KillHero", 3 },
    { "Greywolf_Falldown", 3 },
    { "Greywolf_GotoActionPoint", 3 },
    { "Ramirez_Holdground", 3 },       /* 28 */
    { "Ramirez_Chickenrun", 3 },
    { "Ramirez_Falldown", 3 },
    { "Adam1_PrimaryBehavior", 0 },    /* 31 */
    { "Adam1_Charge", 0 },
    { "Adam1_Attack", 0 },
    { "Adam1_ShotAt", 0 },
    { "Adam1_Stumble", 0 },
    { "Adam1_LoseInterest", 0 },
    { "Adam1_Die", 0 },
    { "Gladiator_PrimaryBehavior", 0 },/* 38 */
    { "Gladiator_Charge", 0 },
    { "Gladiator_Attack", 0 },
    { "Gladiator_Stumble", 0 },
    { "Alerted_By_Sound", 3 },         /* 42 */
    { "Stun", 0 },                     /* 43 */
    { "Investigate_Enemy_Down", 2 },   /* 44 */
    { "Adam2_Die", -1 },               /* 45 */
    { "Adam3_Wander", -1 },
    { "Adam3_HitHero", -1 },
    { "Adam3_HitByHero", -1 },
    { "Adam2_FaceHero", -1 },
    { "Adam2_FireCannon", -1 },
    { "Adam2_FireLaser", -1 },
    { "Adam2_RandomTurn", -1 },
    { "Adam2_FireCannonNoTracking", -1 },
    { "Adam2_FireWeapon_Random", -1 }, /* 54 */
};

const char *enemy_goal_name(int goal)
{
    return (goal >= 0 && goal <= 54) ? k_goals[goal].name : "?";
}
/* (2089) Read branch by branch (jump table 0x8c05bb4c, each up to its bra
 * 0x8c05c208): 8 Get Up, 20 Wander and the six Greywolf goals 22..27 copy their
 * name and write NO level -- what stood before stays.  The table above has
 * 1/3/3 there; HH_GOAL_ALERT_OLD=1 = alt. */
int enemy_goal_category(int goal)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_GOAL_ALERT_OLD"); old = e && e[0] == '1'; }
    if (!old && (goal == 8 || goal == 20 || (goal >= 22 && goal <= 27))) return -1;
    return (goal >= 0 && goal <= 54) ? k_goals[goal].cat : -1;
}

/* FUN_8c05c234's `switch (row->values[0])`, each case's push function
 * and the name string that function writes at entry+1.
 *
 * (728) Die Fragezeichen sind weg: die Zeichenketten stehen im ROM-Abbild
 * und wurden dort gelesen, nicht aus der Anzeigeliste erraten --
 * 0x05 = "Fire" (0x8c13f61c), 0x0d = "Halt" (0x8c13f640),
 * 0x20 = **"Wait"** (0x8c13f7b4, die Anzeigeliste haette hier "Crouch"
 * nahegelegt -- falsch), 0x2d = "DIE" (0x8c13f88c), 0x40 = "SetTurnSpeed".
 * 0x35, 0x36 und 0x37 schreiben ueberhaupt KEINEN Namen (FUN_8c0e247c /
 * FUN_8c0e2408 / FUN_8c0e24f0 legen nur den Typ ab), und 0x30 ist ein
 * leerer Fall -- ein `break;` ohne Rumpf, kein geteilter Zweig mit 0x31.
 * 0x2f ist "Do Nothing" mit einer ERWUERFELTEN Zahl (FUN_8c0b6cc4).
 * 0x10, 0x34, 0x38, 0x39, 0x3f, 0x41 haben keinen Fall.
 *
 * Gegenprobe am Korpus (100 .PPF): die haeufigsten Nummern sind 23 und 18
 * mit je 1218, 13 mit 1140, 4 mit 696 -- "Set Head Mode", "Reaction",
 * "Halt", "Quick Turn Towards". Die Anzeigeliste in ppf_loader.c ordnet
 * denselben Nummern "Dodge", "Update Caution", "Turn Towards" und
 * "Fire" zu; sie indiziert diesen Verteiler NICHT. */
static const char *k_subgoals[0x47] = {
    /* 0x00 */ "Go To", "Get To", "Turn Towards", "Quick Turn Towards",
    /* 0x04 */ "Quick Turn Towards (hero)", "Fire", "Reload", "UnReady Weapon",
    /* 0x08 */ "Remove Aim", "Get Within Firing Range", NULL, "Get Up",
    /* 0x0c */ "Fall Down", "Halt", "Align with dir", "Change path",
    /* 0x10 */ NULL, "Do Nothing", "Reaction", "Alert others",
    /* 0x14 */ "Gun Attack", "Update Caution", "Speech", "Set Head Mode",
    /* 0x18 */ "Wait Other Anim", "Wait Other UB Anim", "Dodge", "Goal Completed",
    /* 0x1c */ "Activate Stimuli", "Deactivate", "Play Other Anim", "Set Focus",
    /* 0x20 */ "Wait", "Rise from Crouch", "Crouch if clear", "Synchronize",
    /* 0x24 */ "Stand up", "Sleep", "Feel Door", "Remove Previous",
    /* 0x28 */ "Stumble", "Stealth Attacked", "Set Guard Pos here", "Get To Last Seen Hero Position",
    /* 0x2c */ "DISSAPEAR", "DIE", "FIRE FOREVER", "Do Nothing (random)",
    /* 0x30 */ "(leerer Fall 0x30)", "THROW GRENADE", "RESET GOAL AGE", "EMPTY SUBGOAL QUES",
    /* 0x34 */ NULL, "(unbenannt 0x35)", "(unbenannt 0x36)", "(unbenannt 0x37)",
    /* 0x38 */ NULL, NULL, "Script Message", "All Search",
    /* 0x3c */ "Start Other Anim", "Adam2 Fire Grenade", "Adam2 Fire Laser", NULL,
    /* 0x40 */ "SetTurnSpeed", NULL, "Adam3_HitHeroOneHand", "Adam3_HitHeroTwoHands",
    /* 0x44 */ "StopVertexColorAnimation", "StartVertexColorAnimation", "MaintainPositionXZ",
};

const char *enemy_subgoal_name(int value)
{
    if (value < 0 || value >= 0x47 || !k_subgoals[value]) return "(no such subgoal)";
    return k_subgoals[value];
}

void enemy_directive_init(EnemyDirective *d, const PpfProfile *profile)
{
    memset(d, 0, sizeof(*d));
    d->profile = profile;
    d->cur     = -1;
    d->category = 0;
    if (profile) {
        for (int i = 0; i < profile->block_count && i < 64; i++)
            d->loop_index[i] = profile->blocks[i].loop_index;
    }
}

void enemy_directive_post(EnemyDirective *d, uint32_t bits)
{
    d->mailbox |= bits;
}

void enemy_directive_fold(EnemyDirective *d, uint32_t perception)
{
    /* FUN_8c05813a, 0x8c05819e..0x8c0581dc */
    d->cond  = perception;
    d->cond &= ~d->suppress;
    d->cond |= d->mailbox;
    d->mailbox = 0;
    d->cond |= 1u;
}

void enemy_directive_queue_done(EnemyDirective *d, int queue)
{
    if (queue >= 0 && queue < ED_QUEUES) d->busy[queue] = 0;
}

void enemy_directive_clear_queues(EnemyDirective *d)
{
    for (int q = 0; q < ED_QUEUES; q++) d->busy[q] = 0;
}

void enemy_directive_goal_completed(EnemyDirective *d)
{
    d->goal_done = 1;
}

static int queues_idle(const EnemyDirective *d, int n)
{
    for (int q = 0; q < n; q++) if (d->busy[q]) return 0;
    return 1;
}

/* FUN_8c059ae0 + the three-slot clear every caller pairs it with. */
static void goal_cleanup(EnemyDirective *d, const EnemyDirectiveOps *ops, void *ctx)
{
    if (ops->goal_cleanup) ops->goal_cleanup(ctx);
    for (int q = 0; q < 3; q++) d->busy[q] = 0;
    d->goal_done = 0;
}

static int block_count(const EnemyDirective *d)
{
    return d->profile ? d->profile->block_count : 0;
}

/* FUN_8c098fc8: one step. */
static void run_step(EnemyDirective *d, const EnemyDirectiveOps *ops, void *ctx)
{
    const PpfBlock *blk = &d->profile->blocks[d->cur];
    const PpfBlockRow *row = &blk->rows[d->cursor++];
    switch (row->tag) {
    case 7: {                                   /* type 0: FUN_8c05ba96 */
        int goal = row->count > 0 ? row->values[0] : 0;
        int prio = row->count > 1 ? row->values[1] : 0;
        int tmo  = row->count > 2 ? row->values[2] : 0;
        d->frames      = 0;
        d->goal_active = 1;
        for (int q = 0; q < ED_QUEUES; q++) d->busy[q] = 0;
        d->goal        = goal;
        d->goal_prio   = prio;
        {   /* (1965) 0x8c05baea: (int)(tmo * G), G = 25/30 at 50 Hz.  HH_GOAL_G_OLD=1 = alt. */
            static int go = -1;
            if (go < 0) { const char *v = getenv("HH_GOAL_G_OLD"); go = v && v[0] == '1'; }
            d->goal_timeout = go ? tmo : (int)((float)tmo * video_g());
        }
        d->goal_done   = 0;
        int cat = enemy_goal_category(goal);
        if (cat >= 0) d->category = cat;
        if (ops->set_goal) ops->set_goal(ctx, goal, prio, tmo, cat);
        break;
    }
    case 8: {                                   /* type 1: FUN_8c05c234 */
        int q = row->count > 1 ? row->values[1] : 0;
        if (q < 0 || q >= ED_QUEUES) q = 0;
        int busy = ops->push_subgoal ? ops->push_subgoal(ctx, row) : 0;
        if (row->count > 0 && row->values[0] == 0x1b) d->goal_done = 1;   /* Goal Completed */
        if (row->count > 0 && row->values[0] == 0x33) enemy_directive_clear_queues(d);
        if (row->count > 0 && row->values[0] == 0x32) d->frames = 0;      /* RESET GOAL AGE */
        if (busy != 0) d->busy[q] = busy;
        break;
    }
    case 22:                                    /* type 2: FUN_8c05d4f8 */
        if (row->count > 0) {
            d->category = row->values[0];
            if (ops->set_category) ops->set_category(ctx, row->values[0]);
        }
        break;
    default:                                    /* tag 19: not a step on the DC */
        break;
    }
}

/* FUN_8c059bc8 */
static void select_block(EnemyDirective *d, const EnemyDirectiveOps *ops, void *ctx)
{
    const PpfProfile *p = d->profile;
    int best = -1, best_prio = -99999;          /* 0xfffe7961 */
    for (int i = 0; i < block_count(d); i++) {
        const PpfBlock *blk = &p->blocks[i];
        if ((d->cond & blk->cond_mask) != blk->cond_mask) continue;
        int eligible;
        if (!d->goal_active) eligible = blk->all_goals;
        else eligible = (d->goal > 0 && d->goal < 64) ? (int)((blk->goal_bits >> d->goal) & 1u) : 0;
        if (!eligible) continue;
        if (best_prio < blk->priority) { best_prio = blk->priority; best = i; }
    }
    if (best < 0) {
        d->cur = -1;
        if (d->goal_active) { goal_cleanup(d, ops, ctx); d->goal_active = 0; }
        return;
    }
    const PpfBlock *bb = &p->blocks[best];
    if (d->busy[3] && (!(bb->cond_mask & 8u) || !(bb->cond_mask & 0x10u))) return;

    if (best == d->cur) {
        if (!d->goal_active || bb->priority <= d->goal_prio) {
            if (!d->goal_active && d->cursor == bb->row_count) {
                d->cursor = d->loop_index[best];  /* blk+0x40: restart at the loop point */
                d->frames = 0;
            } else {
                d->frames++;
            }
        } else {
            /* The block outranks the goal it started itself: restart. */
            goal_cleanup(d, ops, ctx);
            d->cursor = 0; d->goal_active = 0; d->frames = 0;
        }
        return;
    }
    const PpfBlock *cb = d->cur >= 0 ? &p->blocks[d->cur] : NULL;
    if (!cb || cb->priority < bb->priority ||
        (d->goal_active && d->goal_prio < bb->priority) ||
        (!d->goal_active && queues_idle(d, 3) && cb && d->cursor == cb->row_count)) {
        goal_cleanup(d, ops, ctx);
        d->cursor = 0; d->frames = 0;
        d->cur = best; d->goal_active = 0;
        d->changes++;
    } else {
        d->frames++;
    }
}

/* FUN_8c059e82 */
static void run_sequence(EnemyDirective *d, const EnemyDirectiveOps *ops, void *ctx)
{
    if (d->cur < 0 || d->busy[3]) return;
    const PpfBlock *blk = &d->profile->blocks[d->cur];
    int guard = 0;
    for (;;) {
        if (d->cursor >= blk->row_count) return;
        const PpfBlockRow *row = &blk->rows[d->cursor];
        if (row->tag == 8) {
            int q = row->count > 1 ? row->values[1] : 0;
            if (q < 0 || q >= ED_QUEUES) q = 0;
            if (d->busy[q]) return;
            run_step(d, ops, ctx);
        } else if (row->tag == 22 || row->tag == 19) {
            run_step(d, ops, ctx);
        } else {                                   /* tag 7: a goal */
            if (d->goal_active) return;
            if (!queues_idle(d, ED_QUEUES)) return;
            run_step(d, ops, ctx);
            return;                                /* the DC runs at most one goal step */
        }
        if (++guard > 256) return;                 /* a block of only instant steps */
    }
}

int enemy_directive_tick(EnemyDirective *d, const EnemyDirectiveOps *ops, void *ctx)
{
    if (!d->profile) return 0;
    /* Port-side: frame-counted queues run down. */
    for (int q = 0; q < ED_QUEUES; q++) if (d->busy[q] > 0) d->busy[q]--;

    /* FUN_8c05d1f8: goal timeout */
    if (d->goal_active && d->frames >= d->goal_timeout) {
        goal_cleanup(d, ops, ctx);
        if (d->cur >= 0 && d->cursor == d->profile->blocks[d->cur].row_count) {
            d->cur = -1; d->cursor = 0;
        }
        d->goal_active = 0; d->frames = 0;
    }
    /* FUN_8c05d2a2: goal reported done */
    if (d->goal_active && d->goal_done) {
        for (int q = 0; q < 3; q++) d->busy[q] = 0;
        d->goal_active = 0; d->goal_done = 0;
    }
    select_block(d, ops, ctx);
    run_sequence(d, ops, ctx);
    /* FUN_8c059f84's gate */
    return d->goal_active && queues_idle(d, ED_QUEUES);
}
