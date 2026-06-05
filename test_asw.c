#include "ahf_manager.h"
#include "asw_loader.h"
#include "object.h"
#include "aob_loader.h"
#include "memory.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int main(void)
{
    static uint8_t work[4 * 1024 * 1024];
    mem_init(work, sizeof(work));
    object_system_init();

    // Try loading a level AHF
    const char *ahf_name = "AHFDATA_BEACHAREA.AHF";
    if (!game_ahf_load(ahf_name)) {
        fprintf(stderr, "Failed to load %s\n", ahf_name);
        return 1;
    }

    fprintf(stderr, "Loaded %s (%d entries)\n", ahf_name, game_ahf_entry_count());

    // Find ASW entry
    int count = game_ahf_entry_count();
    const char *asw_path = NULL;
    for (int i = 0; i < count; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int len = strlen(p);
        if (len >= 5 && strcasecmp(p + len - 4, ".ASW") == 0) {
            asw_path = p;
            fprintf(stderr, "Found ASW: %s\n", p);
            break;
        }
    }

    if (!asw_path) {
        fprintf(stderr, "No ASW file found\n");
        return 1;
    }

    ObjectManager *mgr = objman_get_global();
    int n = asw_load(asw_path, mgr);
    fprintf(stderr, "asw_load returned %d objects\n", n);
    fprintf(stderr, "Object manager has %d objects\n", mgr->count);

    // Dump loaded objects
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = objman_get(mgr, i);
        if (!obj) continue;
        fprintf(stderr, "  [%d] name='%s' aob_model=%p verts=",
                i, obj->name, (void*)obj->aob_model);
        if (obj->aob_model) {
            fprintf(stderr, "%d idx=%d uvs=%d\n",
                    obj->aob_model->vertex_count,
                    obj->aob_model->index_count,
                    obj->aob_model->uv_count);
        } else {
            fprintf(stderr, "N/A\n");
        }
    }

    // Clean up
    objman_clear(mgr);

    return 0;
}
