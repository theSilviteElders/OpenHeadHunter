#pragma once
/*
 * shader.h — compile/link GLSL shaders for the AOB viewer
 */

/* Compile vertex + fragment source and return a program ID.
 * Returns 0 on failure. */
unsigned int shader_compile(const char *vert_src, const char *frag_src);

/* ── Built-in shader sources (defined in shader.c) ──────────────────────── */
extern const char *VERT_SRC;
extern const char *FRAG_SRC;
extern const char *FRAG_WIRE_SRC;
extern const char *FRAG_FLAT_SRC;  /* flat uniform colour — for bone overlay */
extern const char *VERT_LABEL_SRC; /* 2-D screen-space vert for label quads */
