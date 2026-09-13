#ifndef ASB_FIRE_H
#define ASB_FIRE_H

#include <stdint.h>
#include "asb_vm.h"
#include "object.h"

/* FUN_8c0dc278(script, event, arg0, arg1): look the event up in the
 * script's jump table, run the handler to its YIELD *now*, then put the
 * caller's PC (and the rest of its execution state) back.  This is how
 * every ROM producer delivers an event -- there is no "next frame".
 * Returns 1 when a handler ran, 0 when the script has none. */
int asb_script_fire(asb_script_t *s, uint32_t event, uint32_t arg0, uint32_t arg1);

/* The same, for an object's own script list (obj+0x18c, count obj+0x1e0).
 * first_only = 1 mirrors producers that read only *(obj+0x18c) -- the
 * rigid-body solver FUN_8c0a4484 does -- first_only = 0 walks the list the
 * way FUN_8c116800/FUN_8c06fd20 do.  Returns the number of handlers run. */
int asb_object_fire(const GameObject *obj, uint32_t event, uint32_t arg0, uint32_t arg1,
                    int first_only);

/* HH_EVENT_DEFERRED=1 restores the port's old "set the PC, let the
 * per-frame loop run it" delivery for comparison.  The ROM never defers:
 * every producer goes through FUN_8c0dc278. */
int asb_event_deferred(void);

#endif
