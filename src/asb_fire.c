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

static int s_depth = 0;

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

    uint8_t *saved_pc   = s->pc;
    int      saved_act  = s->active;
    int      saved_yld  = s->yielded;
    uint32_t saved_arg0 = s->event_arg0;
    uint32_t saved_arg1 = s->event_arg1;
    int      saved_top  = s->stack_top;

    if (!asb_script_dispatch(s, event, arg0, arg1)) {
        /* No handler. asb_script_dispatch() writes event_arg0 before it
         * looks, so put it back. */
        s->event_arg0 = saved_arg0;
        return 0;
    }

    s_depth++;
    asb_script_execute(s);
    s_depth--;

    s->pc         = saved_pc;
    s->active     = saved_act;
    s->yielded    = saved_yld;
    s->event_arg0 = saved_arg0;
    s->event_arg1 = saved_arg1;

    /* The DC runs every script on one shared value stack, so an unbalanced
     * handler would corrupt its caller there too. Here each script has its
     * own stack, which makes the imbalance both detectable and cheap to
     * undo -- and a silent one is exactly the class of bug (471) was
     * about, so it gets a line. */
    if (s->stack_top != saved_top) {
        fprintf(stderr, "[asb] fire: Handler fuer Ereignis %u in '%s' liess %d Wert(e) "
                        "auf dem Stapel -- zurueckgesetzt\n",
                event, s->name ? s->name : "?", s->stack_top - saved_top);
        s->stack_top = saved_top;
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
