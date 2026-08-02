#ifndef HH_CONFIG_H
#define HH_CONFIG_H

typedef struct {
    int   window_width;
    int   window_height;
    float fov_degrees;
    int   vsync;
    /* Frame-rate cap in frames per second; 0 disables the limiter.
     * Defaults to 30, which is what the Dreamcast original runs at -- the
     * port was previously free-running at ~500 fps, which is not just wasted
     * work: every gameplay update is dt-scaled, so a wildly different frame
     * cadence changes how animation blending and the ground-snap/collision
     * step behave compared with the machine this code was derived from. */
    int   max_fps;
    int   ahf_index;
    int   starting_scene;  /* 0 = browser, 1 = level */
    int   language;        /* 0=English, 1=German, 2=French, 3=Spanish, 4=Italian */
} HHConfig;

extern HHConfig g_config;

void config_load(const char *path);
void config_save(const char *path);

#endif
