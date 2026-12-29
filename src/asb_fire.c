/* Synchronous event delivery -- see asb_fire.h.
 *
 * The VM's own asb_script_dispatch() only moves the PC; the handler then
 * runs in the script's next per-frame slice.  (635) measured what that
 * costs: a PC left for "next frame" was overwritten by the timer service
 * before it ever ran, and the handler was simply lost.  The ROM never
 * defers: FUN_8c0dc278 saves the PC, runs the handler, restores it.  This
 * file is that call, usable from any producer in the port. */

#include "asb_fire.h"

#include <stdio.h>
#include <stdlib.h>

static int s_depth = 0;

/* The strong definition is asb_vm.c's (705); this one keeps the file
 * linkable against a VM without it (the handler then stops at a sleep). */
__attribute__((weak)) void asb_script_run_fired_handler(asb_script_t *s) { asb_script_run_handler(s); }

int asb_event_deferred(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_EVENT_DEFERRED"); v = (e && e[0] == '1'); }
    return v;
}

int asb_script_fire(asb_script_t *s, uint32_t event, uint32_t arg0, uint32_t arg1)
{
    if (!s) return 0;
    /* A handler that fires at itself again would otherwise recurse without
     * bound. The DC has no such guard -- it has a real call stack and the
     * content never does this -- so the cap is a port-side safety net, and
     * it says so when it bites. */
    if (s_depth >= 8) {
        fprintf(stderr, "[asb] fire: Schachtelung 8 erreicht in '%s' -- Ereignis %u verworfen\n",
                s->name ? s->name : "?", event);
        return 0;
    }

    uint8_t *saved_pc    = s->pc;
    int      saved_act   = s->active;
    int      saved_yld   = s->yielded;
    uint32_t saved_arg0  = s->event_arg0;
    uint32_t saved_arg1  = s->event_arg1;
    int      saved_top   = s->stack_top;
    int32_t  saved_sleep = s->sleep_remaining;

    if (!asb_script_dispatch(s, event, arg0, arg1)) {
        /* No handler. asb_script_dispatch() writes event_arg0 before it
         * looks, so put it back. */
        s->event_arg0 = saved_arg0;
        return 0;
    }

    /* The handler runs now, past every gate: a sleeping or blocked body
     * still takes events on the DC (the modal box and the movie player
     * run a nested loop there, and FUN_8c0dc278 is called from inside
     * it). */
    s->sleep_remaining = 0;
    uint8_t *saved_api = s->api_pc;
    s->api_pc = NULL;
    s_depth++;
    asb_script_run_fired_handler(s);
    s_depth--;
    s->api_pc = saved_api;

    if (s->yielded || !s->active) {
        /* The handler reached its YIELD (or ran off the end of the file,
         * which the ROM's runner would treat the same way -- it stops at
         * the instruction count): the interrupted state comes back whole,
         * the way FUN_8c0dc278 writes the caller's PC back. */
        s->pc              = saved_pc;
        s->active          = saved_act;
        s->yielded         = saved_yld;
        s->event_arg0      = saved_arg0;
        s->event_arg1      = saved_arg1;
        /* (705) a sleep the handler set stays on the script (the ROM saves
         * and restores only the PC), so the body sleeps it out */
        if (s->sleep_remaining < saved_sleep) s->sleep_remaining = saved_sleep;

        /* The DC runs every script on one shared value stack, so an
         * unbalanced handler would corrupt its caller there too. Here each
         * script has its own stack, which makes the imbalance both
         * detectable and cheap to undo -- and a silent one is exactly the
         * class of bug (471) was about, so it gets a line. */
        if (s->stack_top != saved_top) {
            fprintf(stderr, "[asb] fire: Handler fuer Ereignis %u in '%s' liess %d Wert(e) "
                            "auf dem Stapel -- zurueckgesetzt\n",
                    event, s->name ? s->name : "?", s->stack_top - saved_top);
            s->stack_top = saved_top;
        }
        return 1;
    }

    /* The handler stopped short of its YIELD -- a blocking API (movie,
     * message box) or a sleep.  It keeps the script until it is done.  A
     * body that was merely parked at its own YIELD has nothing to come
     * back to; a body that was mid-run is parked as a continuation and
     * resumed when the handler's YIELD finally comes. */
    if (!saved_yld && saved_act) {
        if (s->cont_count < (int)(sizeof(s->cont) / sizeof(s->cont[0]))) {
            struct asb_cont *c = &s->cont[s->cont_count++];
            /* (2005) Fired from the body's own CALL_API (API[162] at itself):
             * the PC still stands ON the call, the VM steps past it only when
             * the handler came back at once.  Parked like that the call ran a
             * second time with an empty stack -- S48_HQ_2 after its scene:
             * four underflows and an event 0 to itself.
             * HH_FIRE_REPEAT_OLD=1 = alt. */
            static int rep = -1;
            if (rep < 0) { const char *e = getenv("HH_FIRE_REPEAT_OLD"); rep = e && e[0] == '1'; }
            c->pc              = (!rep && saved_api && saved_api == saved_pc) ? saved_pc + 8 : saved_pc;
            c->arg0            = saved_arg0;
            c->arg1            = saved_arg1;
            c->stack_top       = saved_top;
            c->sleep_remaining = saved_sleep;
            c->active          = saved_act;
            fprintf(stderr, "[asb] fire: Ereignis %u unterbrach den laufenden Rumpf von '%s' "
                            "und blockiert -- Rumpf als Fortsetzung %d geparkt\n",
                    event, s->name ? s->name : "?", s->cont_count);
        } else {
            fprintf(stderr, "[asb] fire: '%s' hat keinen Platz fuer eine weitere Fortsetzung "
                            "-- Rumpf bei Ereignis %u verloren\n",
                    s->name ? s->name : "?", event);
        }
    }
    return 1;
}

int asb_object_fire(const GameObject *obj, uint32_t event, uint32_t arg0, uint32_t arg1,
                    int first_only)
{
    asb_manager_t *m = asb_get_manager();
    if (!obj || !m) return 0;
    int n = 0;
    for (int k = 0; k < obj->linked_script_count; k++) {
        int slot = obj->linked_scripts[k];
        if (slot < 0 || slot >= m->count || !m->scripts[slot]) continue;
        n += asb_script_fire(m->scripts[slot], event, arg0, arg1);
        if (first_only) break;
    }
    return n;
}
