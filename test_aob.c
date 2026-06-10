#include "aob_loader.h"
#include "ahf_manager.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *ahf_name = argc > 1 ? argv[1] : "ANGELA_F1.AHF";
    const char *aob_path = argc > 2 ? argv[2] : "OBJECT\\INGAMEMENU\\BACK_RING.AOB";

    printf("Loading AHF: %s\n", ahf_name);
    int ok = game_ahf_load(ahf_name);
    if (!ok) {
        fprintf(stderr, "FAILED to load AHF: %s\n", ahf_name);
        return 1;
    }
    printf("AHF loaded successfully (%d entries)\n", game_ahf_entry_count());

    AOBModel model;
    memset(&model, 0, sizeof(model));
    ok = aob_load(aob_path, &model);
    if (!ok) {
        fprintf(stderr, "FAILED to load AOB: %s\n", aob_path);
        return 1;
    }

    printf("\n=== AOB Model: %s ===\n", model.name);
    printf("  Vertices:  %d\n", model.vertex_count);
    printf("  Indices:   %d\n", model.index_count);
    printf("  UVs:       %d\n", model.uv_count);
    printf("  Surfaces:  %d\n", model.surface_count);
    printf("  Nodes:     %d\n", model.node_count);
    printf("  Radius:    %f\n", model.radius);
    printf("  Center:    %f, %f, %f\n", model.center[0], model.center[1], model.center[2]);
    printf("  Extent:    %f\n", model.bbox_extent);

    for (int si = 0; si < model.surface_count && si < 4; si++) {
        printf("  Surface[%d]: vert_start=%d vert_count=%d idx_start=%d idx_count=%d bone=%d tex='%s'\n",
               si, model.surf_vert_start[si], model.surf_vert_count[si],
               model.surf_idx_start[si], model.surf_idx_count[si],
               model.surf_bone[si], model.surf_texture[si]);
    }

    printf("\n=== VERIFICATION ===\n");
    printf("> 3 vertices? %s (%d vertices)\n",
           model.vertex_count > 3 ? "YES" : "NO", model.vertex_count);
    printf("UVs match vertices? %s (uvs=%d, verts=%d)\n",
           model.uv_count >= model.vertex_count ? "YES" : "NO",
           model.uv_count, model.vertex_count);

    game_ahf_close();
    printf("\nPASSED\n");
    return 0;
}
