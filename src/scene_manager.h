#ifndef HH_SCENE_MANAGER_H
#define HH_SCENE_MANAGER_H

#define MAX_SCENES 50

typedef int  (*SceneInitFn)(void);
typedef int  (*SceneUpdateFn)(float dt);
typedef void (*SceneRenderFn)(void);
typedef void (*SceneShutdownFn)(void);

typedef struct {
    const char     *name;
    SceneInitFn     init;
    SceneUpdateFn   update;
    SceneRenderFn   render;
    SceneShutdownFn shutdown;
    void           *user_data;
} SceneDescriptor;

void scene_manager_init(void);
int  scene_register(int id, const SceneDescriptor *desc);
void scene_set(int id);
int  scene_get_current(void);
const char *scene_get_name(int id);
void scene_update(float dt);
void scene_render(void);
int  scene_is_transitioning(void);

// Built-in scene IDs
enum {
    SCENE_BROWSER = 0,
    SCENE_LEVEL,
    SCENE_TITLE,
    SCENE_MAIN_MENU,
    SCENE_GAMEPLAY,
    SCENE_COUNT = MAX_SCENES,
};

#endif
