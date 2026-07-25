/* font_preview — render a string through one of the game's real PVR font
 * atlases and write it out as a PPM, without needing the game to run.
 *
 * This is how src/font2d.c's per-font charset table and grid detection were
 * verified: render a known string, look at the result. Cheap to re-run when
 * adding a font to that table.
 *
 *   ./font_preview <FONT.PVR> <out.ppm> ["text"]
 */
#include "font2d.h"
#include <SDL2/SDL.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    if (argc < 3) { printf("usage: font_test <FONT.PVR> <out.ppm> [text]\n"); return 1; }
    const char *text = (argc > 3) ? argv[3] : "HEADHUNTER 1234567890";
    SDL_Init(SDL_INIT_VIDEO);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_Window *win = SDL_CreateWindow("f", 0, 0, 640, 200, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    SDL_GLContext ctx = SDL_GL_CreateContext(win);
    glViewport(0, 0, 640, 200);
    glClearColor(0.f, 0.f, 0.2f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);

    Font2DFont f;
    int r = font2d_load(argv[1], &f);
    if (r != 0) { printf("font2d_load failed: %d\n", r); return 1; }
    printf("width of '%s' @1.0 = %.1f px\n", text, font2d_text_width(&f, text, 1.0f));
    font2d_draw(&f, 10, 10, 1.0f, 255,255,255,255, text);
    font2d_draw(&f, 10, 60, 1.5f, 255,220,80,255, "abcdefghijklm nopqrstuvwxyz");
    font2d_draw(&f, 10, 120, 2.0f, 120,200,255,255, "Score: 1234 (99%)");
    glFinish();

    unsigned char *px = malloc(640*200*3);
    glReadPixels(0,0,640,200,GL_RGB,GL_UNSIGNED_BYTE,px);
    FILE *o = fopen(argv[2], "wb");
    fprintf(o, "P6\n640 200\n255\n");
    for (int y = 199; y >= 0; y--) fwrite(px + y*640*3, 1, 640*3, o);
    fclose(o);
    printf("wrote %s\n", argv[2]);
    SDL_GL_DeleteContext(ctx); SDL_DestroyWindow(win); SDL_Quit();
    return 0;
}
