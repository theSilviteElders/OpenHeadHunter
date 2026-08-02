#include "config.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

HHConfig g_config = {
    .window_width   = 1280,
    .window_height  =  720,
    .fov_degrees    =  60.0f,
    .vsync          =    1,
    .max_fps        =   30,   /* 0 = uncapped; 30 matches the Dreamcast */
    .ahf_index      =    0,
    .starting_scene =    1,   /* default: level scene */
    .language       =    0,   /* default: English */
};

static void clamp_config(void)
{
    if (g_config.window_width  < 320)  g_config.window_width  = 320;
    if (g_config.window_height < 240)  g_config.window_height = 240;
    if (g_config.fov_degrees   < 30.0f) g_config.fov_degrees  = 30.0f;
    if (g_config.fov_degrees   > 120.0f) g_config.fov_degrees = 120.0f;
    if (g_config.vsync < 0 || g_config.vsync > 1) g_config.vsync = 1;
    if (g_config.max_fps < 0)   g_config.max_fps = 0;
    if (g_config.max_fps > 480) g_config.max_fps = 480;
    if (g_config.ahf_index      < 0)   g_config.ahf_index      = 0;
    if (g_config.starting_scene < 0 || g_config.starting_scene > 1)
        g_config.starting_scene = 1;
    if (g_config.language < 0 || g_config.language > 4) g_config.language = 0;
}

void config_load(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return;

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq || eq == line) continue;
        *eq = '\0';
        char *key = line;
        char *val = eq + 1;
        char *nl = strchr(val, '\n');
        if (nl) *nl = '\0';

        if      (strcmp(key, "window_width")   == 0) g_config.window_width   = atoi(val);
        else if (strcmp(key, "window_height")  == 0) g_config.window_height  = atoi(val);
        else if (strcmp(key, "fov_degrees")    == 0) g_config.fov_degrees    = (float)atof(val);
        else if (strcmp(key, "vsync")          == 0) g_config.vsync          = atoi(val);
        else if (strcmp(key, "max_fps")        == 0) g_config.max_fps        = atoi(val);
        else if (strcmp(key, "ahf_index")      == 0) g_config.ahf_index      = atoi(val);
        else if (strcmp(key, "starting_scene") == 0) g_config.starting_scene = atoi(val);
        else if (strcmp(key, "language")       == 0) g_config.language       = atoi(val);
    }
    fclose(f);
    clamp_config();
}

void config_save(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "window_width=%d\n",   g_config.window_width);
    fprintf(f, "window_height=%d\n",  g_config.window_height);
    fprintf(f, "fov_degrees=%.2f\n",  g_config.fov_degrees);
    fprintf(f, "vsync=%d\n",          g_config.vsync);
    fprintf(f, "max_fps=%d\n",        g_config.max_fps);
    fprintf(f, "ahf_index=%d\n",      g_config.ahf_index);
    fprintf(f, "starting_scene=%d\n", g_config.starting_scene);
    fprintf(f, "language=%d\n",       g_config.language);
    fclose(f);
}
