#include "sh4math.h"
#include <math.h>
#include <string.h>
#include <stddef.h>

// --- Vec3 ---

float vec3_dot(const float a[3], const float b[3])
{
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

void vec3_cross(float out[3], const float a[3], const float b[3])
{
    out[0] = a[1]*b[2] - a[2]*b[1];
    out[1] = a[2]*b[0] - a[0]*b[2];
    out[2] = a[0]*b[1] - a[1]*b[0];
}

float vec3_length(const float v[3])
{
    return sqrtf(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
}

float vec3_normalize(float out[3], const float v[3])
{
    float len = vec3_length(v);
    if (len > 1e-8f) {
        float inv = 1.0f / len;
        out[0] = v[0] * inv;
        out[1] = v[1] * inv;
        out[2] = v[2] * inv;
    } else {
        out[0] = v[0];
        out[1] = v[1];
        out[2] = v[2];
    }
    return len;
}

// --- Mat4 (column-major, matching OpenGL convention) ---

void mat4_identity(float m[16])
{
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

void mat4_mul(float out[16], const float a[16], const float b[16])
{
    int i, j, k;
    float tmp[16];
    for (j = 0; j < 4; j++) {
        for (i = 0; i < 4; i++) {
            float sum = 0.0f;
            for (k = 0; k < 4; k++)
                sum += a[k*4 + i] * b[j*4 + k];
            tmp[j*4 + i] = sum;
        }
    }
    memcpy(out, tmp, sizeof(tmp));
}

void mat4_mul_vec4(float out[4], const float m[16], const float v[4])
{
    int i;
    for (i = 0; i < 4; i++)
        out[i] = m[0*4+i]*v[0] + m[1*4+i]*v[1] + m[2*4+i]*v[2] + m[3*4+i]*v[3];
}

void mat4_mul_vec3(float out[3], const float m[16], const float v[3])
{
    float w = m[0*4+3]*v[0] + m[1*4+3]*v[1] + m[2*4+3]*v[2] + m[3*4+3];
    float inv_w = (w != 0.0f) ? 1.0f / w : 1.0f;
    out[0] = (m[0*4+0]*v[0] + m[1*4+0]*v[1] + m[2*4+0]*v[2] + m[3*4+0]) * inv_w;
    out[1] = (m[0*4+1]*v[0] + m[1*4+1]*v[1] + m[2*4+1]*v[2] + m[3*4+1]) * inv_w;
    out[2] = (m[0*4+2]*v[0] + m[1*4+2]*v[1] + m[2*4+2]*v[2] + m[3*4+2]) * inv_w;
}

float mat4_det(const float m[16])
{
    float a = m[0], b = m[4], c = m[8],  d = m[12];
    float e = m[1], f = m[5], g = m[9],  h = m[13];
    float i = m[2], j = m[6], k = m[10], l = m[14];
    float n = m[3], o = m[7], p = m[11], q = m[15];

    float det = a*(f*(k*q - l*p) - g*(j*q - l*o) + h*(j*p - k*o))
              - b*(e*(k*q - l*p) - g*(i*q - l*n) + h*(i*p - k*n))
              + c*(e*(j*q - l*o) - f*(i*q - l*n) + h*(i*o - j*n))
              - d*(e*(j*p - k*o) - f*(i*p - k*n) + g*(i*o - j*n));
    return det;
}

int mat4_invert(float out[16], const float m[16])
{
    float det = mat4_det(m);
    if (fabsf(det) < 1e-15f) {
        mat4_identity(out);
        return 0;
    }
    float inv_det = 1.0f / det;

    float a = m[0], b = m[4], c = m[8],  d = m[12];
    float e = m[1], f = m[5], g = m[9],  h = m[13];
    float i = m[2], j = m[6], k = m[10], l = m[14];
    float n = m[3], o = m[7], p = m[11], q = m[15];

    out[0]  =  (f*(k*q - l*p) - g*(j*q - l*o) + h*(j*p - k*o)) * inv_det;
    out[1]  = -(e*(k*q - l*p) - g*(i*q - l*n) + h*(i*p - k*n)) * inv_det;
    out[2]  =  (e*(j*q - l*o) - f*(i*q - l*n) + h*(i*o - j*n)) * inv_det;
    out[3]  = -(e*(j*p - k*o) - f*(i*p - k*n) + g*(i*o - j*n)) * inv_det;
    out[4]  = -(b*(k*q - l*p) - c*(j*q - l*o) + d*(j*p - k*o)) * inv_det;
    out[5]  =  (a*(k*q - l*p) - c*(i*q - l*n) + d*(i*p - k*n)) * inv_det;
    out[6]  = -(a*(j*q - l*o) - b*(i*q - l*n) + d*(i*o - j*n)) * inv_det;
    out[7]  =  (a*(j*p - k*o) - b*(i*p - k*n) + c*(i*o - j*n)) * inv_det;
    out[8]  =  (b*(g*q - h*p) - c*(f*q - h*o) + d*(f*p - g*o)) * inv_det;
    out[9]  = -(a*(g*q - h*p) - c*(e*q - h*n) + d*(e*p - g*n)) * inv_det;
    out[10] =  (a*(f*q - h*o) - b*(e*q - h*n) + d*(e*o - f*n)) * inv_det;
    out[11] = -(a*(f*p - g*o) - b*(e*p - g*n) + c*(e*o - f*n)) * inv_det;
    out[12] = -(b*(g*l - h*k) - c*(f*l - h*j) + d*(f*k - g*j)) * inv_det;
    out[13] =  (a*(g*l - h*k) - c*(e*l - h*i) + d*(e*k - g*i)) * inv_det;
    out[14] = -(a*(f*l - h*j) - b*(e*l - h*i) + d*(e*j - f*i)) * inv_det;
    out[15] =  (a*(f*k - g*j) - b*(e*k - g*i) + c*(e*j - f*i)) * inv_det;

    return 1;
}

void mat4_transpose(float out[16], const float m[16])
{
    int i, j;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++)
            out[j*4 + i] = m[i*4 + j];
}

void mat4_look_at(float m[16], const float eye[3], const float target[3], const float up[3])
{
    float f[3], s[3], u[3];

    f[0] = target[0] - eye[0];
    f[1] = target[1] - eye[1];
    f[2] = target[2] - eye[2];
    vec3_normalize(f, f);

    vec3_cross(s, f, up);
    vec3_normalize(s, s);

    vec3_cross(u, s, f);

    mat4_identity(m);
    m[0]  = s[0]; m[4]  = s[1]; m[8]  = s[2];
    m[1]  = u[0]; m[5]  = u[1]; m[9]  = u[2];
    m[2]  = -f[0]; m[6] = -f[1]; m[10] = -f[2];
    m[12] = -vec3_dot(s, eye);
    m[13] = -vec3_dot(u, eye);
    m[14] =  vec3_dot(f, eye);
}

/* (1632) Reversed-Z: kamui2 setzt das, wenn ein Float-Tiefenpuffer mit
 * glClipControl(ZERO_TO_ONE) laeuft. Dann bildet die Matrix die Nahebene
 * auf Tiefe 1 und die Fernebene auf 0 ab -- Tiefe = A + B/Abstand, also
 * proportional zu 1/w wie der PowerVR-Tiefenspeicher der DC. */
int g_mat4_reversed_z = 0;

void mat4_perspective(float m[16], float fov_y, float aspect, float znear, float zfar)
{
    float f = 1.0f / tanf(fov_y * 0.5f);
    float inv_range = 1.0f / (znear - zfar);

    memset(m, 0, 16 * sizeof(float));
    m[0]  = f / aspect;
    m[5]  = f;
    m[11] = -1.0f;
    if (g_mat4_reversed_z) {
        m[10] = znear / (zfar - znear);
        m[14] = znear * zfar / (zfar - znear);
        return;
    }
    m[10] = (znear + zfar) * inv_range;
    m[14] = 2.0f * znear * zfar * inv_range;
}

// --- SH-4 intrinsic ABI compatibility ---

// Current XMTRX matrix register bank (4x4 = 16 floats)
static float g_xmtrx[16];

void _ftrv_load_matrix(const float *m)
{
    memcpy(g_xmtrx, m, 16 * sizeof(float));
}

void _ftrv_load_matrix12(const float *m12)
{
    // 3x4 matrix (12 floats) → pad to 4x4
    mat4_identity(g_xmtrx);
    g_xmtrx[0]  = m12[0]; g_xmtrx[4]  = m12[1];  g_xmtrx[8]  = m12[2];  g_xmtrx[12] = m12[3];
    g_xmtrx[1]  = m12[4]; g_xmtrx[5]  = m12[5];  g_xmtrx[9]  = m12[6];  g_xmtrx[13] = m12[7];
    g_xmtrx[2]  = m12[8]; g_xmtrx[6]  = m12[9];  g_xmtrx[10] = m12[10]; g_xmtrx[14] = m12[11];
}

int _ftrv(float *out, const float *in, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        float x = in[i*3 + 0];
        float y = in[i*3 + 1];
        float z = in[i*3 + 2];
        float w = 1.0f;
        out[i*4 + 0] = g_xmtrx[0]*x + g_xmtrx[4]*y + g_xmtrx[8]*z  + g_xmtrx[12]*w;
        out[i*4 + 1] = g_xmtrx[1]*x + g_xmtrx[5]*y + g_xmtrx[9]*z  + g_xmtrx[13]*w;
        out[i*4 + 2] = g_xmtrx[2]*x + g_xmtrx[6]*y + g_xmtrx[10]*z + g_xmtrx[14]*w;
        out[i*4 + 3] = g_xmtrx[3]*x + g_xmtrx[7]*y + g_xmtrx[11]*z + g_xmtrx[15]*w;
    }
    return (int)(size_t)(out + count * 4);
}

double *_dcnv(float *data, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        float *v = data + i * 3;
        vec3_normalize(v, v);
    }
    return (double *)(data + count * 3);
}

double *_ftrv_mul(float *out, const double *in, int count)
{
    // out = XMTRX * in (interpret 'in' as count consecutive column vectors)
    // count columns: process each 4-float column of the input matrix
    int c;
    for (c = 0; c < count; c++) {
        float v[4];
        v[0] = (float)in[c*4 + 0];
        v[1] = (float)in[c*4 + 1];
        v[2] = (float)in[c*4 + 2];
        v[3] = (float)in[c*4 + 3];
        out[c*4 + 0] = g_xmtrx[0]*v[0] + g_xmtrx[4]*v[1] + g_xmtrx[8]*v[2]  + g_xmtrx[12]*v[3];
        out[c*4 + 1] = g_xmtrx[1]*v[0] + g_xmtrx[5]*v[1] + g_xmtrx[9]*v[2]  + g_xmtrx[13]*v[3];
        out[c*4 + 2] = g_xmtrx[2]*v[0] + g_xmtrx[6]*v[1] + g_xmtrx[10]*v[2] + g_xmtrx[14]*v[3];
        out[c*4 + 3] = g_xmtrx[3]*v[0] + g_xmtrx[7]*v[1] + g_xmtrx[11]*v[2] + g_xmtrx[15]*v[3];
    }
    return (double *)(out + count * 4);
}

void _fipr(double acc, int *desc, int count)
{
    // desc points to descriptor array: each iteration reads a vector location,
    // computes elementwise product, accumulates into acc
    int i;
    (void)acc;
    (void)desc;
    for (i = 0; i < count; i++) {
    }
}
