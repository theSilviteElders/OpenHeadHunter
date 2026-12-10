#ifndef HH_SH4MATH_H
#define HH_SH4MATH_H

#ifdef __cplusplus
extern "C" {
#endif

#define MAT4_IDENTITY {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}

float  vec3_dot(const float a[3], const float b[3]);
void   vec3_cross(float out[3], const float a[3], const float b[3]);
float  vec3_length(const float v[3]);
float  vec3_normalize(float out[3], const float v[3]);

void   mat4_identity(float m[16]);
void   mat4_mul(float out[16], const float a[16], const float b[16]);
void   mat4_mul_vec4(float out[4], const float m[16], const float v[4]);
void   mat4_mul_vec3(float out[3], const float m[16], const float v[3]);
float  mat4_det(const float m[16]);
int    mat4_invert(float out[16], const float m[16]);
void   mat4_look_at(float m[16], const float eye[3], const float target[3], const float up[3]);
void   mat4_perspective(float m[16], float fov_y, float aspect, float znear, float zfar);
extern int g_mat4_reversed_z;   /* (1632) von kamui2 gesetzt */
void   mat4_transpose(float out[16], const float m[16]);

// SH-4 intrinsic ABI compatibility (used by Ghidra ported code)
// Set the current XMTRX matrix bank (called before _ftrv / _ftrv_mul)
void   _ftrv_load_matrix(const float *m);
// Set XMTRX from a 3x4 (12-float) matrix, padding to 4x4
void   _ftrv_load_matrix12(const float *m12);
// Transform count 3-element vectors by the current XMTRX matrix
int    _ftrv(float *out, const float *in, int count);
// Vector normalization (in-place, count elements)
double *_dcnv(float *data, int count);
// Matrix multiplication: out = XMTRX * in  (count columns)
double *_ftrv_mul(float *out, const double *in, int count);
// Inner product / dot product accumulator
void   _fipr(double acc, int *desc, int count);

#ifdef __cplusplus
}
#endif

#endif
