#ifndef HH_CONFIG_H
#define HH_CONFIG_H

typedef struct {
    int   window_width;
    int   window_height;
    float fov_degrees;
    int   vsync;
    int   ahf_index;
    int   starting_scene;  /* 0 = browser, 1 = level */
    int   language;        /* 0=English, 1=German, 2=French, 3=Spanish, 4=Italian */
} HHConfig;

extern HHConfig g_config;

void config_load(const char *path);
void config_save(const char *path);

#endif
