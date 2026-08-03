/*
 * shader.c — GLSL shader compilation helpers
 */

#include "shader.h"
#include <stdio.h>
#include <stdlib.h>
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>

const char *VERT_SRC =
    "#version 330 core\n"
    "layout(location=0) in vec3 aPos;\n"
    "layout(location=1) in vec2 aUV;\n"
    "layout(location=2) in vec4 aColour;\n"
    "layout(location=3) in vec3 aNormal;\n"
    "uniform mat4 uMVP;\n"
    "out vec2  vUV;\n"
    "out vec4  vColour;\n"
    "out vec3  vPos;\n"
    "out vec3  vNormal;\n"
    "void main() {\n"
    "    gl_Position = uMVP * vec4(aPos, 1.0);\n"
    "    vUV     = aUV;\n"
    "    vColour = aColour;\n"
    "    vPos    = aPos;\n"
    "    vNormal = aNormal;\n"
    "}\n";

const char *FRAG_SRC =
    "#version 330 core\n"
    "in  vec2  vUV;\n"
    "in  vec4  vColour;\n"
    "in  vec3  vPos;\n"
    "in  vec3  vNormal;\n"
    "out vec4  fragColour;\n"
    "uniform sampler2D uTex;\n"
    "uniform int       uHasTexture;\n"
    "uniform vec4      uColour;\n"
    "void main() {\n"
    "    vec4 base = vColour * uColour;\n"
    "    if (uHasTexture != 0)\n"
    "        base *= texture(uTex, vUV);\n"
    /* Real per-vertex normal from the AOB's NVER tag, which the engine skins
     * alongside the positions (todo.md (57): FUN_8c0c3fa4 calls the
     * skin-transform routine FUN_8c0105ac once per array). Falls back to the
     * old screen-space-derivative guess only for geometry that genuinely
     * carries no NVER block -- that fallback is FLAT shading, which is what
     * used to make every model look facetted. */
    "    vec3 N;\n"
    "    if (dot(vNormal, vNormal) > 1e-8) {\n"
    "        N = normalize(vNormal);\n"
    "    } else {\n"
    "        vec3 dx = dFdx(vPos);\n"
    "        vec3 dy = dFdy(vPos);\n"
    "        N = normalize(cross(dx, dy));\n"
    "    }\n"
    /* key light from upper-front-right, fill light from behind */
    "    vec3 L1 = normalize(vec3(0.4, 0.8, 0.6));\n"
    "    vec3 L2 = normalize(vec3(-0.2, -0.3, -1.0));\n"
    "    float diff = 0.55 * max(dot(N, L1), 0.0)\n"
    "               + 0.15 * max(dot(N, L2), 0.0)\n"
    "               + 0.30;\n"  /* ambient */
    "    fragColour = vec4(base.rgb * diff, base.a);\n"
    "}\n";

const char *FRAG_WIRE_SRC =
    "#version 330 core\n"
    "out vec4 fragColour;\n"
    "void main() {\n"
    "    fragColour = vec4(0.0, 1.0, 0.4, 1.0);\n"
    "}\n";

const char *FRAG_FLAT_SRC =
    "#version 330 core\n"
    "uniform vec4 uColour;\n"
    "out vec4 fragColour;\n"
    "void main() { fragColour = uColour; }\n";

const char *VERT_LABEL_SRC =
    "#version 330 core\n"
    "layout(location=0) in vec2 aPos;\n"
    "uniform vec2 uScreenSize;\n"
    "void main() {\n"
    "    vec2 ndc = aPos / uScreenSize * 2.0 - vec2(1.0);\n"
    "    ndc.y = -ndc.y;\n"
    "    gl_Position = vec4(ndc, 0.0, 1.0);\n"
    "}\n";

static unsigned int compile_stage(GLenum type, const char *src)
{
    unsigned int id = glCreateShader(type);
    glShaderSource(id, 1, &src, NULL);
    glCompileShader(id);

    int ok = 0;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(id, sizeof(log), NULL, log);
        fprintf(stderr, "Shader compile error:\n%s\n", log);
        glDeleteShader(id);
        return 0;
    }
    return id;
}

unsigned int shader_compile(const char *vert_src, const char *frag_src)
{
    unsigned int vs = compile_stage(GL_VERTEX_SHADER,   vert_src);
    unsigned int fs = compile_stage(GL_FRAGMENT_SHADER, frag_src);
    if (!vs || !fs) { glDeleteShader(vs); glDeleteShader(fs); return 0; }

    unsigned int prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);

    int ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        fprintf(stderr, "Shader link error:\n%s\n", log);
        glDeleteProgram(prog);
        prog = 0;
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}
