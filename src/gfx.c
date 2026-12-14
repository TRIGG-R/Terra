#include "gfx.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define X(r, n, a) r (*gl_##n) a;
GLFUNCS(X)
#undef X

static SDL_GLContext ctx;
static char info[160];
static const Fbo *out_fbo;
static int cur_w = 1024, cur_h = 768;

static int load_gl(void) {
#define X(r, n, a) *(void **)&gl_##n = SDL_GL_GetProcAddress("gl" #n); if (!gl_##n) { fprintf(stderr, "GL: gl%s missing\n", #n); return 0; }
  GLFUNCS(X)
#undef X
  return 1;
}
const char *gfx_info(void) { return info; }
SDL_Window *gfx_open(int w, int h, int hidden, int desktop) {
  SDL_Window *win = NULL;
  for (int pass = desktop ? 1 : 0; pass < 2; pass++) {
    if (pass == 0) { SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES); SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2); SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0); }
    else { SDL_GL_ResetAttributes(); }
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16);
    win = SDL_CreateWindow("GRAIN", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, SDL_WINDOW_OPENGL | (hidden ? SDL_WINDOW_HIDDEN : 0));
    if (!win) { fprintf(stderr, "window: %s\n", SDL_GetError()); continue; }
    ctx = SDL_GL_CreateContext(win);
    if (ctx && load_gl()) { SDL_GL_SetSwapInterval(1); snprintf(info, sizeof info, "%s", pass == 0 ? "GLES2" : "GL (desktop)"); return win; }
    fprintf(stderr, "GL context (%s): %s\n", pass == 0 ? "ES2" : "desktop", SDL_GetError());
    if (ctx) { SDL_GL_DeleteContext(ctx); ctx = NULL; }
    SDL_DestroyWindow(win); win = NULL;
  }
  return NULL;
}

unsigned gfx_program(const char *vs, const char *fs, const char **attribs, int nattr) {
  unsigned s[2], p = gl_CreateProgram(); const char *src[2] = {vs, fs};
  for (int i = 0; i < 2; i++) {
    s[i] = gl_CreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); gl_ShaderSource(s[i], 1, &src[i], NULL); gl_CompileShader(s[i]);
    int ok = 0; gl_GetShaderiv(s[i], GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[1024]; gl_GetShaderInfoLog(s[i], sizeof l, NULL, l); fprintf(stderr, "shader %s: %s\n", i ? "fragment" : "vertex", l); return 0; }
    gl_AttachShader(p, s[i]);
  }
  for (int i = 0; i < nattr; i++) gl_BindAttribLocation(p, i, attribs[i]);
  gl_LinkProgram(p); int ok = 0; gl_GetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) { char l[1024]; gl_GetProgramInfoLog(p, sizeof l, NULL, l); fprintf(stderr, "link: %s\n", l); return 0; }
  return p;
}
unsigned gfx_texture(int w, int h, const void *rgba, int mip, int repeat) {
  unsigned t; gl_GenTextures(1, &t); gl_BindTexture(GL_TEXTURE_2D, t);
  gl_PixelStorei(GL_UNPACK_ALIGNMENT, 1);
  gl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  if (mip) gl_GenerateMipmap(GL_TEXTURE_2D);
  gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mip ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
  gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
  gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
  return t;
}
Fbo gfx_fbo(int w, int h, int depth) {
  Fbo f = {0, 0, 0, w, h};
  f.tex = gfx_texture(w, h, NULL, 0, 0);
  gl_GenFramebuffers(1, &f.fbo); gl_BindFramebuffer(GL_FRAMEBUFFER, f.fbo);
  gl_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, f.tex, 0);
  if (depth) {
    gl_GenRenderbuffers(1, &f.depth); gl_BindRenderbuffer(GL_RENDERBUFFER, f.depth);
    gl_RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, w, h);
    gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, f.depth);
  }
  if (gl_CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { fprintf(stderr, "FBO %dx%d incomplete\n", w, h); f.fbo = 0; }
  gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
  return f;
}
void gfx_output(const Fbo *f) { out_fbo = f; }
void gfx_bind(const Fbo *f) {
  g2_flush();
  if (!f) f = out_fbo;
  gl_BindFramebuffer(GL_FRAMEBUFFER, f ? f->fbo : 0);
  cur_w = f ? f->w : 1024; cur_h = f ? f->h : 768;
  gl_Viewport(0, 0, cur_w, cur_h);
}

/* ---------- 2D batch ---------- */
static const char *VS2 =
  "attribute vec3 aP; attribute vec2 aT; attribute vec4 aC; uniform vec2 uScr; varying vec2 vT; varying vec4 vC;\n"
  "void main(){ gl_Position = vec4(aP.x / uScr.x * 2.0 - 1.0, 1.0 - aP.y / uScr.y * 2.0, aP.z, 1.0); vT = aT; vC = aC; }\n";
static const char *FS2 =
  "#ifdef GL_ES\nprecision mediump float;\n#endif\n"
  "uniform sampler2D uTex; varying vec2 vT; varying vec4 vC;\n"
  "void main(){ gl_FragColor = vC * texture2D(uTex, vT); }\n";
#define MAXQ 6000
static float bv[MAXQ * 6 * 9]; static int nb;
static unsigned prog2, vbo2, white, bt, uscr, utex; static int badd, bdepth, binit;

unsigned gfx_white(void) { return white; }
static void batch_init(void) {
  const char *at[3] = {"aP", "aT", "aC"};
  prog2 = gfx_program(VS2, FS2, at, 3); uscr = gl_GetUniformLocation(prog2, "uScr"); utex = gl_GetUniformLocation(prog2, "uTex");
  gl_GenBuffers(1, &vbo2); unsigned char w[4] = {255, 255, 255, 255}; white = gfx_texture(1, 1, w, 0, 0); binit = 1;
}
void g2_flush(void) {
  if (!nb) return;
  gl_UseProgram(prog2); gl_Uniform2f(uscr, (float)cur_w, (float)cur_h); gl_Uniform1i(utex, 0);
  gl_ActiveTexture(GL_TEXTURE0); gl_BindTexture(GL_TEXTURE_2D, bt);
  gl_Enable(GL_BLEND); gl_BlendFunc(GL_SRC_ALPHA, badd ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
  if (bdepth) { gl_Enable(GL_DEPTH_TEST); gl_DepthFunc(GL_LEQUAL); gl_DepthMask(0); } else gl_Disable(GL_DEPTH_TEST);
  gl_BindBuffer(GL_ARRAY_BUFFER, vbo2); gl_BufferData(GL_ARRAY_BUFFER, (long)nb * 9 * 4, bv, GL_STREAM_DRAW);
  gl_EnableVertexAttribArray(0); gl_EnableVertexAttribArray(1); gl_EnableVertexAttribArray(2);
  gl_VertexAttribPointer(0, 3, GL_FLOAT, 0, 36, (void *)0); gl_VertexAttribPointer(1, 2, GL_FLOAT, 0, 36, (void *)12); gl_VertexAttribPointer(2, 4, GL_FLOAT, 0, 36, (void *)20);
  gl_DrawArrays(GL_TRIANGLES, 0, nb);
  gl_DisableVertexAttribArray(1); gl_DisableVertexAttribArray(2);
  gl_DepthMask(1); nb = 0;
}
void g2_state(unsigned tex, int additive, int depth) {
  if (!binit) batch_init();
  if (!tex) tex = white;
  if (tex != bt || additive != badd || depth != bdepth) { g2_flush(); bt = tex; badd = additive; bdepth = depth; }
}
static void vtx(float x, float y, float z, float u, float v, float r, float g, float b, float a) {
  float *p = bv + nb * 9; p[0] = x; p[1] = y; p[2] = z; p[3] = u; p[4] = v; p[5] = r; p[6] = g; p[7] = b; p[8] = a; nb++;
}
void g2_quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, float r, float g, float b, float a, float z) {
  if (nb + 6 > MAXQ * 6) g2_flush();
  vtx(x0, y0, z, u0, v0, r, g, b, a); vtx(x1, y0, z, u1, v0, r, g, b, a); vtx(x1, y1, z, u1, v1, r, g, b, a);
  vtx(x0, y0, z, u0, v0, r, g, b, a); vtx(x1, y1, z, u1, v1, r, g, b, a); vtx(x0, y1, z, u0, v1, r, g, b, a);
}
void g2_quad_ga(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, float r, float g, float b, float atl, float atr, float abr, float abl) {
  if (nb + 6 > MAXQ * 6) g2_flush();
  vtx(x0, y0, 0, u0, v0, r, g, b, atl); vtx(x1, y0, 0, u1, v0, r, g, b, atr); vtx(x1, y1, 0, u1, v1, r, g, b, abr);
  vtx(x0, y0, 0, u0, v0, r, g, b, atl); vtx(x1, y1, 0, u1, v1, r, g, b, abr); vtx(x0, y1, 0, u0, v1, r, g, b, abl);
}
void g2_quad_rot(float cx, float cy, float hw, float hh, float ang, float r, float g, float b, float a, float z) {
  if (nb + 6 > MAXQ * 6) g2_flush();
  float c = cosf(ang), s = sinf(ang), px[4], py[4], ux[4] = {0, 1, 1, 0}, uy[4] = {0, 0, 1, 1}, ox[4] = {-1, 1, 1, -1}, oy[4] = {-1, -1, 1, 1};
  for (int i = 0; i < 4; i++) { float x = ox[i] * hw, y = oy[i] * hh; px[i] = cx + x * c - y * s; py[i] = cy + x * s + y * c; }
  int id[6] = {0, 1, 2, 0, 2, 3};
  for (int i = 0; i < 6; i++) vtx(px[id[i]], py[id[i]], z, ux[id[i]], uy[id[i]], r, g, b, a);
}
void g2_gradient(float x0, float y0, float x1, float y1, float r0, float g0, float b0, float a0, float r1, float g1, float b1, float a1) {
  g2_state(0, 0, 0);
  if (nb + 6 > MAXQ * 6) g2_flush();
  vtx(x0, y0, 0, 0, 0, r0, g0, b0, a0); vtx(x1, y0, 0, 1, 0, r0, g0, b0, a0); vtx(x1, y1, 0, 1, 1, r1, g1, b1, a1);
  vtx(x0, y0, 0, 0, 0, r0, g0, b0, a0); vtx(x1, y1, 0, 1, 1, r1, g1, b1, a1); vtx(x0, y1, 0, 0, 1, r1, g1, b1, a1);
}

/* ---------- text atlas ---------- */
typedef struct { float u0, v0, u1, v1; int w, h; } Gl;
static Gl gly[3][96]; static unsigned atlas;
void gfx_text_init(TTF_Font *f0, TTF_Font *f1, TTF_Font *f2) {
  TTF_Font *f[3] = {f0, f1, f2}; const int AW = 1024, AH = 512;
  unsigned char *px = calloc(AW * AH, 4); int x = 1, y = 1, rowh = 0;
  SDL_Color w = {255, 255, 255, 255};
  for (int k = 0; k < 3; k++) for (int c = 0; c < 95; c++) {
    char s[2] = {(char)(32 + c), 0}; SDL_Surface *sf = TTF_RenderText_Blended(f[k], s, w); if (!sf) continue;
    SDL_Surface *cv = SDL_ConvertSurfaceFormat(sf, SDL_PIXELFORMAT_ABGR8888, 0); SDL_FreeSurface(sf); if (!cv) continue;
    if (x + cv->w + 1 > AW) { x = 1; y += rowh + 1; rowh = 0; }
    if (y + cv->h + 1 > AH) { SDL_FreeSurface(cv); continue; }
    for (int j = 0; j < cv->h; j++) for (int i = 0; i < cv->w; i++) {
      unsigned char *src = (unsigned char *)cv->pixels + j * cv->pitch + i * 4, *d = px + ((y + j) * AW + x + i) * 4;
      d[0] = d[1] = d[2] = 255; d[3] = src[3];
    }
    gly[k][c] = (Gl){(float)x / AW, (float)y / AH, (float)(x + cv->w) / AW, (float)(y + cv->h) / AH, cv->w, cv->h};
    x += cv->w + 1; if (cv->h > rowh) rowh = cv->h; SDL_FreeSurface(cv);
  }
  atlas = gfx_texture(AW, AH, px, 0, 0); free(px);
}
int g2_text_width(int size, const char *s) { int w = 0; for (; *s; s++) { int c = (unsigned char)*s - 32; if (c < 0 || c > 94) c = '?' - 32; w += gly[size][c].w; } return w; }
int g2_text(int x, int y, int size, float r, float g, float b, float a, const char *s) {
  g2_state(atlas, 0, 0);
  for (; *s; s++) {
    int c = (unsigned char)*s - 32; if (c < 0 || c > 94) c = '?' - 32;
    Gl *q = &gly[size][c]; if (!q->w) continue;
    g2_quad((float)x, (float)y, (float)(x + q->w), (float)(y + q->h), q->u0, q->v0, q->u1, q->v1, r, g, b, a, 0); x += q->w;
  }
  return x;
}

/* ---------- matrices ---------- */
void m_persp(float *m, float fovy, float aspect, float n, float f) {
  float t = 1.0f / tanf(fovy * 0.5f); memset(m, 0, 64);
  m[0] = t / aspect; m[5] = t; m[10] = (f + n) / (n - f); m[11] = -1; m[14] = 2 * f * n / (n - f);
}
void m_look(float *m, V3 e, V3 a) {
  float fx = a.x - e.x, fy = a.y - e.y, fz = a.z - e.z, l = sqrtf(fx * fx + fy * fy + fz * fz); fx /= l; fy /= l; fz /= l;
  float sx = fy * 0 - fz * 1, sy = fz * 0 - fx * 0, sz = fx * 1 - fy * 0;          /* f x up(0,1,0) */
  l = sqrtf(sx * sx + sy * sy + sz * sz); sx /= l; sy /= l; sz /= l;
  float ux = sy * fz - sz * fy, uy = sz * fx - sx * fz, uz = sx * fy - sy * fx;
  m[0] = sx; m[4] = sy; m[8] = sz; m[12] = -(sx * e.x + sy * e.y + sz * e.z);
  m[1] = ux; m[5] = uy; m[9] = uz; m[13] = -(ux * e.x + uy * e.y + uz * e.z);
  m[2] = -fx; m[6] = -fy; m[10] = -fz; m[14] = fx * e.x + fy * e.y + fz * e.z;
  m[3] = m[7] = m[11] = 0; m[15] = 1;
}
void m_mul(float *o, const float *a, const float *b) {
  float r[16]; for (int c = 0; c < 4; c++) for (int rr = 0; rr < 4; rr++) { float s = 0; for (int k = 0; k < 4; k++) s += a[k * 4 + rr] * b[c * 4 + k]; r[c * 4 + rr] = s; }
  memcpy(o, r, 64);
}
