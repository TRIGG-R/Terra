/* ---------- drawing: OpenGL ES 2. The active sound is a textured spectral terrain you walk through. ---------- */
#define HC 96                 /* mesh half width, in data columns */
#define HR 66                 /* mesh half depth, in data rows */
#define HSC 0.55f
#define FOV 0.95f
#define NSM 150
static const char *VS_T =
  "attribute vec3 aP; attribute vec3 aD; attribute vec2 aS; uniform mat4 uVP; varying vec3 vD; varying vec2 vS; varying vec3 vW;\n"
  "void main(){ vD = aD; vS = aS; vW = aP; gl_Position = uVP * vec4(aP, 1.0); }\n";
static const char *FS_T =
  "#ifdef GL_ES\n#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n#endif\n"
  "uniform sampler2D uTex; uniform vec3 uCam; uniform vec2 uLit; uniform float uEn; varying vec3 vD; varying vec2 vS; varying vec3 vW;\n"
  "void main(){\n"
  "  vec3 n = normalize(vec3(-vS.x, 1.0, -vS.y)); vec3 L = normalize(vec3(-0.55, 0.75, 0.35));\n"
  "  float diff = clamp(dot(n, L), 0.0, 1.0); float rim = pow(1.0 - clamp(n.y, 0.0, 1.0), 2.0); float h = vD.z;\n"
  "  vec2 uv = vec2(vD.x * 0.037, vD.y * 0.055);\n"
  "  float rock = 0.55 * texture2D(uTex, uv).r + 0.45 * texture2D(uTex, uv * 3.7 + 0.31).r;\n"
  "  vec3 low = vec3(0.05, 0.05, 0.06), mid = vec3(0.42, 0.40, 0.38), high = vec3(0.96, 0.90, 0.84);\n"
  "  vec3 base = mix(low, mid, smoothstep(0.0, 0.55, h)); base = mix(base, high, smoothstep(0.5, 1.0, h)); base *= 0.35 + 1.1 * rock;\n"
  "  vec3 col = base * (0.18 + 1.05 * diff) + vec3(0.16, 0.17, 0.22) * rim * 0.6;\n"
  "  float c = abs(fract(h * 18.0) - 0.5); col += (1.0 - smoothstep(0.0, 0.05, c)) * (0.04 + 0.12 * h) * vec3(0.8, 0.75, 0.7);\n"
  "  float lit = 1.0 - smoothstep(uLit.y * 0.6, uLit.y, abs(vD.x - uLit.x));\n"
  "  col = mix(col, col * vec3(1.9, 0.85, 0.45) + vec3(0.30, 0.07, 0.0) * (0.2 + h), lit * 0.55);\n"
  "  float d = length(vW.xz); col += vec3(1.0, 0.36, 0.10) * (exp(-d * d * 38.0) * 0.9 + exp(-(d - 0.17) * (d - 0.17) * 1400.0) * 0.5 * uEn);\n"
  "  float dist = length(vW - uCam); float fog = 1.0 - exp(-dist * dist * 0.045); float edge = smoothstep(2.0, 2.65, d);\n"
  "  col = mix(col, vec3(0.035, 0.03, 0.032), clamp(max(fog * 0.85, edge), 0.0, 1.0));\n"
  "  gl_FragColor = vec4(col, 1.0);\n"
  "}\n";
typedef struct { float gx, gz, y, vx, vy, vz, life, max, r, rot, amp; int warm; } Smoke;
static Smoke sm[NSM]; static int nsm;
static unsigned prog_t, vbo_t, ibo_t[3], tex_rock, tex_glow, tex_smoke;
static int ni_t[3], stride = 1, u_vp, u_tex, u_cam, u_lit, u_en;
static Fbo scene, shotf; static float ss = 1, *mesh;
static float cam_wc, cam_wr, hbreath = 1, VP[16], eng_pulse;
static float meter_smooth;
static float row_of(float pitch) { return (clampf(pitch, -24, 24) + 24) / 48.0f * (TF - 1); }
static float yaw_at(float t) { return t * 0.05f + 0.35f * sinf(t * 0.11f); }
static float H(const Slot *s, int c, int r) { return (s->n <= 0 || c < 0 || c >= TT || r < 0 || r >= TF) ? 0 : s->sg[c][r]; }
static float Hf(const Slot *s, float c, float r) {
  int c0 = (int)floorf(c), r0 = (int)floorf(r); float fc = c - c0, fr = r - r0;
  return (H(s, c0, r0) * (1 - fc) + H(s, c0 + 1, r0) * fc) * (1 - fr) + (H(s, c0, r0 + 1) * (1 - fc) + H(s, c0 + 1, r0 + 1) * fc) * fr;
}
static float vnoise(float x, float y, int per, int seed) {
  int xi = (int)floorf(x), yi = (int)floorf(y); float fx = x - xi, fy = y - yi; fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
  float v[4];
  for (int i = 0; i < 4; i++) { unsigned a = (unsigned)(((xi + (i & 1)) % per + per) % per), b = (unsigned)(((yi + (i >> 1)) % per + per) % per); unsigned h = a * 374761393u + b * 668265263u + seed * 1442695041u; h = (h ^ (h >> 13)) * 1274126177u; v[i] = ((h ^ (h >> 16)) & 0xFFFF) / 65535.0f; }
  return (v[0] * (1 - fx) + v[1] * fx) * (1 - fy) + (v[2] * (1 - fx) + v[3] * fx) * fy;
}
static void scene_init(void) {
  const char *at[3] = {"aP", "aD", "aS"};
  prog_t = gfx_program(VS_T, FS_T, at, 3);
  u_vp = gl_GetUniformLocation(prog_t, "uVP"); u_tex = gl_GetUniformLocation(prog_t, "uTex"); u_cam = gl_GetUniformLocation(prog_t, "uCam");
  u_lit = gl_GetUniformLocation(prog_t, "uLit"); u_en = gl_GetUniformLocation(prog_t, "uEn");
  gl_GenBuffers(1, &vbo_t); gl_GenBuffers(3, ibo_t);
  for (int s = 1; s <= 3; s++) {
    int nx = 2 * HC / s + 1, nz = 2 * HR / s + 1; unsigned short *ix = malloc((size_t)(nx - 1) * (nz - 1) * 6 * 2); int n = 0;
    for (int j = 0; j < nz - 1; j++) for (int i = 0; i < nx - 1; i++) {
      unsigned short a = (unsigned short)(j * nx + i), b = a + 1, c = (unsigned short)((j + 1) * nx + i), d = c + 1;
      ix[n++] = a; ix[n++] = c; ix[n++] = b; ix[n++] = b; ix[n++] = c; ix[n++] = d;
    }
    gl_BindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_t[s - 1]); gl_BufferData(GL_ELEMENT_ARRAY_BUFFER, (long)n * 2, ix, GL_STATIC_DRAW); ni_t[s - 1] = n; free(ix);
  }
  mesh = malloc((size_t)(2 * HC + 1) * (2 * HR + 1) * 8 * 4);
  /* rock: tileable noise with strata */
  { const int N = 256; unsigned char *px = malloc(N * N * 4);
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
      float f = 0, a = 0.5f, fx = x / 32.0f, fy = y / 32.0f; int per = 8;
      for (int o = 0; o < 5; o++) { f += a * vnoise(fx, fy, per, o); fx *= 2; fy *= 2; per *= 2; a *= 0.5f; }
      float strata = 0.5f + 0.5f * sinf((float)y / N * 6.2832f * 14 + f * 7);
      float v = clampf(0.25f + 0.55f * f + 0.28f * strata * f, 0, 1); unsigned char b = (unsigned char)(v * 255);
      px[(y * N + x) * 4] = px[(y * N + x) * 4 + 1] = px[(y * N + x) * 4 + 2] = b; px[(y * N + x) * 4 + 3] = 255;
    }
    tex_rock = gfx_texture(N, N, px, 1, 1); free(px); }
  { unsigned char px[64 * 64 * 4];
    for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) { float r = hypotf(x - 31.5f, y - 31.5f) / 32.0f, a = r >= 1 ? 0 : powf(1 - r, 2.4f); unsigned char *p = px + (y * 64 + x) * 4; p[0] = p[1] = p[2] = 255; p[3] = (unsigned char)(a * 255); }
    tex_glow = gfx_texture(64, 64, px, 0, 0); }
  { unsigned char *px = malloc(128 * 128 * 4);
    for (int y = 0; y < 128; y++) for (int x = 0; x < 128; x++) {
      float r = hypotf(x - 63.5f, y - 63.5f) / 64.0f, f = 0, a = 0.55f, fx = x / 24.0f, fy = y / 24.0f; int per = 6;
      for (int o = 0; o < 4; o++) { f += a * vnoise(fx + 3.1f * o, fy + 1.7f * o, per * 8, 9 + o); fx *= 2; fy *= 2; a *= 0.5f; }
      float al = powf(clampf(1 - r, 0, 1), 1.4f) * clampf(0.25f + 1.5f * f, 0, 1); unsigned char *p = px + (y * 128 + x) * 4; p[0] = p[1] = p[2] = 255; p[3] = (unsigned char)(clampf(al, 0, 1) * 255);
    }
    tex_smoke = gfx_texture(128, 128, px, 1, 0); free(px); }
  scene = gfx_fbo((int)(SW * ss), (int)(SH * ss), 1);
}
static int proj(float x, float y, float z, float *sx, float *sy, float *sz, float *pxs) {
  float *m = VP, cx = m[0] * x + m[4] * y + m[8] * z + m[12], cy = m[1] * x + m[5] * y + m[9] * z + m[13];
  float cz = m[2] * x + m[6] * y + m[10] * z + m[14], cw = m[3] * x + m[7] * y + m[11] * z + m[15];
  if (cw < 0.12f) return 0;
  *sx = (cx / cw * 0.5f + 0.5f) * SW * ss; *sy = (1 - (cy / cw * 0.5f + 0.5f)) * SH * ss; *sz = cz / cw; *pxs = (SH * ss * 0.5f) / tanf(FOV * 0.5f) / cw;
  return 1;
}
/* a soft sprite in the world; rw/rh are half sizes in world units */
static void sprite(unsigned tex, float x, float y, float z, float rw, float rh, float rot, float r, float g, float b, float a) {
  float sx, sy, sz, pxs; if (!proj(x, y, z, &sx, &sy, &sz, &pxs)) return;
  float hw = rw * pxs, hh = rh * pxs; if (hw > 300 * ss) hw = 300 * ss; if (hh > 400 * ss) hh = 400 * ss;
  if (hw < 0.8f || hh < 0.8f || a < 0.004f) return;
  g2_state(tex, 1, 1); g2_quad_rot(sx, sy, hw, hh, rot, r, g, b, a, sz);
}
static void draw(float dt) {
  int sy0 = 108, cy = 280; const int sw = PKN;
  Layer *al = &L[cl]; Slot *as = &sl[al->slot];
  static Slot recslot; Slot *ts = as;
  /* where the walker stands: x = time in the sample, z = pitch */
  float pitch = al->v[P_PITCH], tx, tz;
  if (rec_on) { eng_terrain_live(&recslot, recbuf, rec_n, MAXREC); ts = &recslot; tx = (float)rec_n / MAXREC * (TT - 1); tz = (TF - 1) / 2.0f + 6 * sinf(now_t * 0.7f); }
  else { tx = al->eff * (TT - 1); tz = row_of(pitch); }
  float k = clampf(dt * 7, 0, 1); if (fabsf(tx - cam_wc) > 150) cam_wc = tx;
  cam_wc += (tx - cam_wc) * k; cam_wr += (tz - cam_wr) * clampf(dt * 6, 0, 1);
  hbreath += ((1 + clampf(eng_peak, 0, 1) * 0.45f) - hbreath) * clampf(dt * 12, 0, 1);
  eng_pulse += (clampf(eng_energy / 10.0f, 0, 1) - eng_pulse) * clampf(dt * 10, 0, 1);
  float yaw = yaw_at(now_t), D = 1.85f, CH = 1.15f + 0.08f * sinf(now_t * 0.17f);
  V3 eye = {-sinf(yaw) * D, CH, -cosf(yaw) * D}, at = {sinf(yaw) * 0.55f, 0.05f, cosf(yaw) * 0.55f};
  float P[16], V[16]; m_persp(P, FOV, (float)SW / SH, 0.1f, 9.0f); m_look(V, eye, at); m_mul(VP, P, V);

  /* ---- scene target ---- */
  gfx_bind(&scene);
  gl_Disable(GL_SCISSOR_TEST); gl_DepthMask(1); gl_ClearColor(BG.r / 255.f, BG.g / 255.f, BG.b / 255.f, 1); gl_Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  /* sky: a low warm glow on the horizon */
  g2_gradient(0, 0, SW * ss, SH * ss * 0.40f, 0.035f, 0.03f, 0.032f, 1, 0.20f, 0.07f, 0.03f, 1);
  g2_gradient(0, SH * ss * 0.40f, SW * ss, SH * ss * 0.62f, 0.20f, 0.07f, 0.03f, 1, 0.035f, 0.03f, 0.032f, 1);
  g2_flush();
  /* terrain */
  if (ts->n > 0 || rec_on) {
    int st = stride, nx = 2 * HC / st + 1, nz = 2 * HR / st + 1;
    int c0 = (int)floorf(cam_wc / st) * st - HC, r0 = (int)floorf(cam_wr / st) * st - HR; float *v = mesh;
    for (int j = 0; j < nz; j++) for (int i = 0; i < nx; i++) {
      int c = c0 + i * st, r = r0 + j * st; float h = H(ts, c, r), hs = HSC * hbreath;
      *v++ = (c - cam_wc) * DXW; *v++ = h * hs; *v++ = (r - cam_wr) * DZW;
      *v++ = (float)c; *v++ = (float)r; *v++ = h;
      *v++ = (H(ts, c + st, r) - H(ts, c - st, r)) * hs / (2 * st * DXW); *v++ = (H(ts, c, r + st) - H(ts, c, r - st)) * hs / (2 * st * DZW);
    }
    gl_UseProgram(prog_t); gl_UniformMatrix4fv(u_vp, 1, 0, VP); gl_Uniform3f(u_cam, eye.x, eye.y, eye.z);
    gl_Uniform2f(u_lit, al->eff * (TT - 1), al->v[P_SPRAY] * 0.2f * (TT - 1) + 1.5f); gl_Uniform1f(u_en, eng_pulse);
    gl_ActiveTexture(GL_TEXTURE0); gl_BindTexture(GL_TEXTURE_2D, tex_rock); gl_Uniform1i(u_tex, 0);
    gl_Disable(GL_BLEND); gl_Enable(GL_DEPTH_TEST); gl_DepthFunc(GL_LEQUAL); gl_DepthMask(1);
    gl_BindBuffer(GL_ARRAY_BUFFER, vbo_t); gl_BufferData(GL_ARRAY_BUFFER, (long)nx * nz * 32, mesh, GL_STREAM_DRAW);
    gl_EnableVertexAttribArray(0); gl_EnableVertexAttribArray(1); gl_EnableVertexAttribArray(2);
    gl_VertexAttribPointer(0, 3, GL_FLOAT, 0, 32, (void *)0); gl_VertexAttribPointer(1, 3, GL_FLOAT, 0, 32, (void *)12); gl_VertexAttribPointer(2, 2, GL_FLOAT, 0, 32, (void *)24);
    gl_BindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_t[st - 1]); gl_DrawElements(GL_TRIANGLES, ni_t[st - 1], GL_UNSIGNED_SHORT, (void *)0);
    gl_DisableVertexAttribArray(1); gl_DisableVertexAttribArray(2);
  }
  /* grains, smoke and the walker's beam: glowing sprites placed in the terrain */
  GView gv[MAXG]; float rmix = G[G_RMIX], rdec = G[G_RDEC], cut = al->v[P_CUT];
  float wisp = clampf(cut, 0, 1);                       /* the filter shapes the smoke: closed = low, wide, slow fog; open = tall thin wisps */
  for (int k2 = 0; k2 < NL; k2++) {
    aout_lock(); int n = eng_view(k2, gv, MAXG); aout_unlock();
    int act = k2 == cl; Layer *lk = &L[k2];
    for (int i = 0; i < n; i++) {
      float gx = act ? gv[i].x * (TT - 1) : cam_wc + (gv[i].x - lk->eff) * (TT - 1);
      float gz = cam_wr + (gv[i].st - (act ? pitch : lk->v[P_PITCH])) * (TF - 1) / 48.0f + gv[i].pan * 5;
      float ground = (act ? Hf(ts, gx, gz) : 0.05f) * HSC * hbreath;
      float y = ground + (act ? 0.035f : 0.22f) + gv[i].amp * 0.05f, x = (gx - cam_wc) * DXW, z = (gz - cam_wr) * DZW;
      float rw = 0.026f + sqrtf(gv[i].size) * 0.0023f, a = gv[i].amp * (act ? 1.5f : 0.6f);
      if (act) { sprite(tex_glow, x, y, z, rw, rw, 0, 1.0f, 0.36f, 0.11f, a); if (gv[i].amp > 0.4f) sprite(tex_glow, x, y, z, rw * 0.35f, rw * 0.35f, 0, 1, 0.9f, 0.8f, a * 0.7f); }
      else sprite(tex_glow, x, y, z, rw * 0.7f, rw * 0.7f, 0, 0.75f, 0.78f, 0.85f, a * 0.8f);
      if (nsm < NSM && rmix > 0.02f && (rand() & 255) < (int)(rmix * 60 * gv[i].amp * (act ? 1 : 0.35f))) {
        Smoke *s = &sm[nsm++]; float rr = (float)rand() / RAND_MAX;
        s->gx = gx + (rr - 0.5f) * 4; s->gz = gz + ((float)rand() / RAND_MAX - 0.5f) * 3; s->y = ground + 0.02f;
        s->vy = (0.03f + 0.38f * wisp) * (0.6f + (float)rand() / RAND_MAX * 0.8f); s->vx = ((float)rand() / RAND_MAX - 0.5f) * 0.06f; s->vz = ((float)rand() / RAND_MAX - 0.5f) * 0.06f;
        s->max = s->life = (1.4f + 4.2f * rdec) * (1.25f - 0.5f * wisp); s->r = (0.06f + 0.05f * rr) * (1.3f - 0.5f * wisp); s->rot = ((float)rand() / RAND_MAX - 0.5f) * 0.6f;
        s->amp = 0.20f * (act ? 1 : 0.5f); s->warm = act;
      }
    }
  }
  for (int i = 0; i < nsm;) {
    Smoke *s = &sm[i]; s->life -= dt;
    if (s->life <= 0) { sm[i] = sm[--nsm]; continue; }
    float t = 1 - s->life / s->max;
    s->y += s->vy * dt; s->gx += (s->vx * 0.8f + 0.04f * sinf(now_t * 0.9f + s->gz)) * dt / DXW; s->gz += (s->vz + 0.03f * cosf(now_t * 0.7f + s->gx * 0.2f)) * dt / DZW; s->r *= 1 + 0.35f * dt;
    float x = (s->gx - cam_wc) * DXW, z = (s->gz - cam_wr) * DZW;
    float a = s->amp * fminf(1, t / 0.12f) * powf(1 - t, 1.3f);
    float rw = s->r * (1.45f - 0.9f * wisp), rh = s->r * (0.55f + 2.0f * wisp);
    float w = s->warm ? 1 - t : 0.0f;
    sprite(tex_smoke, x, s->y, z, rw, rh, s->rot, 0.55f + 0.45f * w, 0.52f + 0.1f * w, 0.55f - 0.2f * w + 0.1f * t, a);
    i++;
  }
  if (ts->n > 0 && !rec_on) {                                                     /* the playhead beam */
    float gnd = Hf(ts, cam_wc, cam_wr) * HSC * hbreath;
    for (int i = 0; i < 7; i++) sprite(tex_glow, 0, gnd + i * 0.07f, 0, 0.05f - i * 0.004f, 0.06f, 0, 1, 0.36f, 0.11f, 0.5f - i * 0.06f);
  }
  g2_flush();

  /* ---- output: scene, delay echoes (the picture repeated, receding), then the interface ---- */
  gfx_bind(NULL); gl_Disable(GL_DEPTH_TEST); gl_Disable(GL_SCISSOR_TEST); gl_ClearColor(BG.r / 255.f, BG.g / 255.f, BG.b / 255.f, 1); gl_Clear(GL_COLOR_BUFFER_BIT);
  g2_state(scene.tex, 0, 0); g2_quad(0, 0, SW, SH, 0, 1, 1, 0, 1, 1, 1, 1, 0);
  { float dm = G[G_DMIX], fb = G[G_DFB], tm = G[G_DTIME];
    int ne = dm > 0.02f ? 1 + (int)(fb * 6) : 0; float sc = 1 - (0.05f + 0.20f * tm), px = SW / 2.0f, py = SH * 0.34f, base = clampf(dm * 2.4f, 0, 1) * 0.55f;
    g2_state(scene.tex, 1, 0);
    for (int e = 1; e <= ne; e++) {
      float s = powf(sc, (float)e), a = base * powf(0.3f + fb * 0.65f, (float)e), yo = -e * 5.0f;
      g2_quad(px - px * s, py - py * s + yo, px + (SW - px) * s, py + (SH - py) * s + yo, 0, 1, 1, 0, 1.0f, 0.78f - 0.04f * e, 0.62f - 0.05f * e, a, 0);
    } }
  if (!clean) g2_gradient(0, 420, SW, SH, BG.r / 255.f, BG.g / 255.f, BG.b / 255.f, 0.0f, BG.r / 255.f, BG.g / 255.f, BG.b / 255.f, 0.90f);
  g2_gradient(0, 0, SW, 96, BG.r / 255.f, BG.g / 255.f, BG.b / 255.f, 0.85f, BG.r / 255.f, BG.g / 255.f, BG.b / 255.f, 0.0f);
