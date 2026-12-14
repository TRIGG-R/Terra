/* OpenGL ES 2 renderer: loads GL through SDL, 2D batcher (rects, sprites, text), render targets. */
#pragma once
#include <SDL.h>
#include <SDL_ttf.h>

#define GL_DEPTH_BUFFER_BIT 0x100
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_TRIANGLES 4
#define GL_UNSIGNED_SHORT 0x1403
#define GL_UNSIGNED_BYTE 0x1401
#define GL_FLOAT 0x1406
#define GL_ARRAY_BUFFER 0x8892
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#define GL_STREAM_DRAW 0x88E0
#define GL_STATIC_DRAW 0x88E4
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_TEXTURE_2D 0xDE1
#define GL_TEXTURE0 0x84C0
#define GL_RGBA 0x1908
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_LINEAR 0x2601
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_BLEND 0xBE2
#define GL_DEPTH_TEST 0xB71
#define GL_SCISSOR_TEST 0xC11
#define GL_CULL_FACE 0xB44
#define GL_SRC_ALPHA 0x302
#define GL_ONE_MINUS_SRC_ALPHA 0x303
#define GL_ONE 1
#define GL_LEQUAL 0x203
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_DEPTH_COMPONENT16 0x81A5
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_UNPACK_ALIGNMENT 0xCF5
#define GL_PACK_ALIGNMENT 0xD05

#define GLFUNCS(X) \
  X(unsigned, CreateShader, (unsigned)) X(void, ShaderSource, (unsigned, int, const char *const *, const int *)) X(void, CompileShader, (unsigned)) \
  X(void, GetShaderiv, (unsigned, unsigned, int *)) X(void, GetShaderInfoLog, (unsigned, int, int *, char *)) X(unsigned, CreateProgram, (void)) \
  X(void, AttachShader, (unsigned, unsigned)) X(void, BindAttribLocation, (unsigned, unsigned, const char *)) X(void, LinkProgram, (unsigned)) \
  X(void, GetProgramiv, (unsigned, unsigned, int *)) X(void, GetProgramInfoLog, (unsigned, int, int *, char *)) X(void, UseProgram, (unsigned)) \
  X(int, GetUniformLocation, (unsigned, const char *)) X(void, Uniform1f, (int, float)) X(void, Uniform2f, (int, float, float)) \
  X(void, Uniform3f, (int, float, float, float)) X(void, Uniform1i, (int, int)) X(void, UniformMatrix4fv, (int, int, unsigned char, const float *)) \
  X(void, GenBuffers, (int, unsigned *)) X(void, BindBuffer, (unsigned, unsigned)) X(void, BufferData, (unsigned, long, const void *, unsigned)) \
  X(void, BufferSubData, (unsigned, long, long, const void *)) X(void, EnableVertexAttribArray, (unsigned)) X(void, DisableVertexAttribArray, (unsigned)) \
  X(void, VertexAttribPointer, (unsigned, int, unsigned, unsigned char, int, const void *)) X(void, DrawArrays, (unsigned, int, int)) \
  X(void, DrawElements, (unsigned, int, unsigned, const void *)) X(void, GenTextures, (int, unsigned *)) X(void, BindTexture, (unsigned, unsigned)) \
  X(void, TexImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *)) X(void, TexParameteri, (unsigned, unsigned, int)) \
  X(void, GenerateMipmap, (unsigned)) X(void, ActiveTexture, (unsigned)) X(void, Viewport, (int, int, int, int)) X(void, Enable, (unsigned)) \
  X(void, Disable, (unsigned)) X(void, BlendFunc, (unsigned, unsigned)) X(void, ClearColor, (float, float, float, float)) X(void, Clear, (unsigned)) \
  X(void, DepthMask, (unsigned char)) X(void, DepthFunc, (unsigned)) X(void, GenFramebuffers, (int, unsigned *)) X(void, BindFramebuffer, (unsigned, unsigned)) \
  X(void, FramebufferTexture2D, (unsigned, unsigned, unsigned, unsigned, int)) X(void, GenRenderbuffers, (int, unsigned *)) \
  X(void, BindRenderbuffer, (unsigned, unsigned)) X(void, RenderbufferStorage, (unsigned, unsigned, int, int)) \
  X(void, FramebufferRenderbuffer, (unsigned, unsigned, unsigned, unsigned)) X(unsigned, CheckFramebufferStatus, (unsigned)) \
  X(void, ReadPixels, (int, int, int, int, unsigned, unsigned, void *)) X(void, PixelStorei, (unsigned, int)) X(unsigned, GetError, (void))
#define X(r, n, a) extern r (*gl_##n) a;
GLFUNCS(X)
#undef X

typedef struct { unsigned fbo, tex, depth; int w, h; } Fbo;
typedef struct { float x, y, z; } V3;

SDL_Window *gfx_open(int w, int h, int hidden, int desktop);   /* window + GLES2 context (desktop GL as a fallback); NULL on failure */
const char *gfx_info(void);
unsigned gfx_program(const char *vs, const char *fs, const char **attribs, int nattr);
unsigned gfx_texture(int w, int h, const void *rgba, int mip, int repeat);
Fbo gfx_fbo(int w, int h, int depth);
void gfx_bind(const Fbo *f);                            /* NULL = the output target */
void gfx_output(const Fbo *f);                          /* where "NULL" renders (screenshots) */
void gfx_text_init(TTF_Font *f0, TTF_Font *f1, TTF_Font *f2);

/* 2D batch (pixels, origin top-left). z is NDC depth, used when depth testing is on. */
void g2_state(unsigned tex, int additive, int depth);
void g2_quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, float r, float g, float b, float a, float z);
void g2_quad_ga(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, float r, float g, float b, float atl, float atr, float abr, float abl);
void g2_quad_rot(float cx, float cy, float hw, float hh, float ang, float r, float g, float b, float a, float z);
void g2_gradient(float x0, float y0, float x1, float y1, float r0, float g0, float b0, float a0, float r1, float g1, float b1, float a1);
void g2_flush(void);
int g2_text_width(int size, const char *s);
int g2_text(int x, int y, int size, float r, float g, float b, float a, const char *s);
unsigned gfx_white(void);

/* matrices (column-major) */
void m_persp(float *m, float fovy, float aspect, float n, float f);
void m_look(float *m, V3 eye, V3 at);
void m_mul(float *o, const float *a, const float *b);
