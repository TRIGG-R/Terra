#include "grain.h"
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define PI 3.14159265358979f
#define CH 256

Slot sl[NSLOT];
Layer L[NL];
float G[NG] = {0.22f, 0.375f, 0.45f, 0.28f, 0.86f, 0.6f, 0, 0, 3, 0.8f};
volatile float eng_peak, eng_energy;
volatile int eng_duck;

static uint32_t rs = 2463534242u;
static float rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return (rs >> 8) * (1.0f / 16777216.0f); }
static float rnds(void) { return rnd() * 2 - 1; }

/* ---------- windows ---------- */
#define WN 1024
static float W[4][WN + 1];
static void windows(void) {
  for (int i = 0; i <= WN; i++) {
    float t = (float)i / WN;
    W[0][i] = 0.5f - 0.5f * cosf(2 * PI * t);                                  /* hann */
    W[1][i] = expf(-0.5f * powf((t - 0.5f) / 0.16f, 2)) * (0.5f - 0.5f * cosf(2 * PI * t)); /* gauss */
    W[2][i] = 1 - fabsf(2 * t - 1);                                             /* triangle */
    W[3][i] = (t < 0.04f ? t / 0.04f : expf(-5.0f * (t - 0.04f))) * (t > 0.97f ? (1 - t) / 0.03f : 1);   /* percussive */
  }
}

/* ---------- reverb / delay ---------- */
typedef struct { float *b; int n, i; float s; } Comb;
typedef struct { float *b; int n, i; } Allp;
static Comb cb[2][8]; static Allp ap[2][4];
static const int CT[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617}, AT[4] = {556, 441, 341, 225};
#define DL SR
static float dbuf[2][DL]; static int dw; static float dts = 0.375f, dlp[2];

static void fx_init(void) {
  for (int c = 0; c < 2; c++) {
    for (int i = 0; i < 8; i++) { cb[c][i].n = (int)(CT[i] * 48000.0 / 44100.0) + c * 23; cb[c][i].b = calloc(cb[c][i].n, 4); }
    for (int i = 0; i < 4; i++) { ap[c][i].n = (int)(AT[i] * 48000.0 / 44100.0) + c * 23; ap[c][i].b = calloc(ap[c][i].n, 4); }
  }
}
static float reverb(int c, float in, float fb) {
  float o = 0;
  for (int i = 0; i < 8; i++) {
    Comb *k = &cb[c][i]; float y = k->b[k->i];
    k->s = y * 0.7f + k->s * 0.3f;
    k->b[k->i] = in + k->s * fb;
    if (++k->i >= k->n) k->i = 0;
    o += y;
  }
  for (int i = 0; i < 4; i++) {
    Allp *a = &ap[c][i]; float y = a->b[a->i];
    a->b[a->i] = o + y * 0.5f; o = y - o;
    if (++a->i >= a->n) a->i = 0;
  }
  return o;
}


/* ---------- spectral terrain: height = energy at (time, frequency band) ---------- */
static void fft(float *re, float *im, int n) {
  for (int i = 1, j = 0; i < n; i++) {
    int b = n >> 1; for (; j & b; b >>= 1) j ^= b; j ^= b;
    if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
  }
  for (int len = 2; len <= n; len <<= 1) {
    float a = -2 * PI / len, wr = cosf(a), wi = sinf(a);
    for (int i = 0; i < n; i += len) {
      float cr = 1, ci = 0;
      for (int k = 0; k < len / 2; k++) {
        float ur = re[i + k], ui = im[i + k], vr = re[i + k + len / 2] * cr - im[i + k + len / 2] * ci, vi = re[i + k + len / 2] * ci + im[i + k + len / 2] * cr;
        re[i + k] = ur + vr; im[i + k] = ui + vi; re[i + k + len / 2] = ur - vr; im[i + k + len / 2] = ui - vi;
        float t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t;
      }
    }
  }
}
static void terrain(Slot *s) {
  static float re[1024], im[1024], hw[1024]; static int init;
  if (!init) { for (int i = 0; i < 1024; i++) hw[i] = 0.5f - 0.5f * cosf(2 * PI * i / 1023); init = 1; }
  float mx = 1e-9f;
  for (int t = 0; t < TT; t++) {
    int c = (int)((int64_t)s->n * t / TT) - 512;
    for (int i = 0; i < 1024; i++) { int j = c + i; re[i] = (j >= 0 && j < s->n ? s->d[j] : 0) * hw[i]; im[i] = 0; }
    fft(re, im, 1024);
    for (int b = 0; b < TF; b++) {
      float lo = 3 * powf(140.0f, (float)b / TF), hi = 3 * powf(140.0f, (float)(b + 1) / TF);
      int a = (int)lo, e = (int)hi; if (e <= a) e = a + 1; if (e > 511) e = 511;
      float m = 0; for (int k = a; k < e; k++) { float v = sqrtf(re[k] * re[k] + im[k] * im[k]); if (v > m) m = v; }
      float db = 20 * log10f(m / 256 + 1e-5f), h = (db + 75) / 55; if (h < 0) h = 0;
      s->sg[t][b] = h; if (h > mx) mx = h;
    }
  }
  static float tmp[TT][TF];
  for (int t = 0; t < TT; t++) for (int b = 0; b < TF; b++) {
    float a = 0, w = 0;
    for (int dt = -1; dt <= 1; dt++) for (int db = -1; db <= 1; db++) { int tt = t + dt, bb = b + db; if (tt < 0 || tt >= TT || bb < 0 || bb >= TF) continue; float k = (dt ? 0.6f : 1) * (db ? 0.6f : 1); a += s->sg[tt][bb] * k; w += k; }
    tmp[t][b] = a / w / mx;
  }
  float bm[TF];                                   /* every band keeps some relief: half-normalised by its own peak */
  for (int b = 0; b < TF; b++) { bm[b] = 1e-6f; for (int t = 0; t < TT; t++) if (tmp[t][b] > bm[b]) bm[b] = tmp[t][b]; }
  for (int pass = 0; pass < 2; pass++) {                  /* two more passes: a landscape, not needles */
    static float t2[TT][TF];
    for (int t = 0; t < TT; t++) for (int b = 0; b < TF; b++) { float a = tmp[t][b] * 2, w = 2; if (t > 0) { a += tmp[t - 1][b]; w++; } if (t < TT - 1) { a += tmp[t + 1][b]; w++; } if (b > 0) { a += tmp[t][b - 1]; w++; } if (b < TF - 1) { a += tmp[t][b + 1]; w++; } t2[t][b] = a / w; }
    memcpy(tmp, t2, sizeof tmp);
  }
  for (int b = 0; b < TF; b++) { bm[b] = 1e-6f; for (int t = 0; t < TT; t++) if (tmp[t][b] > bm[b]) bm[b] = tmp[t][b]; }
  for (int t = 0; t < TT; t++) for (int b = 0; b < TF; b++) { float v = tmp[t][b] / (0.35f * bm[b] + 0.65f * 1.0f * (bm[b] > 0.2f ? bm[b] : 0.2f)); if (v > 1) v = 1; s->sg[t][b] = powf(v, 1.3f); }
}

void eng_terrain_live(Slot *s, const float *d, int have, int total) {
  static float re[1024], im[1024], hw[1024]; static int init;
  if (!init) { for (int i = 0; i < 1024; i++) hw[i] = 0.5f - 0.5f * cosf(2 * PI * i / 1023); init = 1; }
  if (have <= 0) { if (s->live || s->n) memset(s->sg, 0, sizeof s->sg); s->n = 0; s->live = 0; return; }
  s->n = total;
  int tmax = (int)((int64_t)(have - 512) * TT / total); if (tmax >= TT) tmax = TT - 1;
  for (int t = s->live; t <= tmax && t < TT; t++) {
    int c = (int)((int64_t)total * t / TT) - 512;
    for (int i = 0; i < 1024; i++) { int j = c + i; re[i] = (j >= 0 && j < have ? d[j] : 0) * hw[i] * 6; im[i] = 0; }   /* the microphone is quiet: fixed gain */
    fft(re, im, 1024);
    for (int b = 0; b < TF; b++) {
      float lo = 3 * powf(140.0f, (float)b / TF), hi = 3 * powf(140.0f, (float)(b + 1) / TF);
      int a = (int)lo, e = (int)hi; if (e <= a) e = a + 1; if (e > 511) e = 511;
      float m = 0; for (int k = a; k < e; k++) { float v = sqrtf(re[k] * re[k] + im[k] * im[k]); if (v > m) m = v; }
      float h = (20 * log10f(m / 256 + 1e-5f) + 75) / 55; if (h < 0) h = 0; if (h > 1) h = 1;
      s->sg[t][b] = powf(h, 1.5f);
    }
    s->live = t + 1;
  }
}

/* ---------- layers ---------- */
void eng_defaults(int k) {
  static const float d[NP] = {0.3f, 120, 18, 0, 0.15f, 0.5f, 0, 0, 1, 0.5f, 0.25f, 0, 0, 0, 0, 0, 0};
  memcpy(L[k].v, d, sizeof d);
}
void eng_init(void) {
  windows(); fx_init();
  for (int k = 0; k < NL; k++) { eng_defaults(k); L[k].v[P_MCH] = (float)(k + 1); L[k].on = 1; L[k].dmul = 1; L[k].boost = 1; L[k].gain = 0; }
}
static void peaks(Slot *s) {
  for (int x = 0; x < PKN; x++) {
    int a = (int)((int64_t)s->n * x / PKN), b = (int)((int64_t)s->n * (x + 1) / PKN); if (b <= a) b = a + 1;
    float lo = 0, hi = 0;
    for (int i = a; i < b && i < s->n; i++) { float v = s->d[i]; if (v < lo) lo = v; if (v > hi) hi = v; }
    s->pk[x][0] = lo; s->pk[x][1] = hi;
  }
  s->ver++;
}
static void kill_slot(int i) { for (int k = 0; k < NL; k++) for (int j = 0; j < MAXG; j++) if (L[k].g[j].slot == i) L[k].g[j].act = 0; }
void eng_slot_free(int i) { kill_slot(i); free(sl[i].d); sl[i].d = NULL; sl[i].n = 0; sl[i].name[0] = 0; sl[i].ver++; }
void eng_slot_set(int i, float *d, int n, const char *name) {
  kill_slot(i); free(sl[i].d); sl[i].d = d; sl[i].n = n;
  snprintf(sl[i].name, sizeof sl[i].name, "%s", name); peaks(&sl[i]); terrain(&sl[i]);
}

static Grain *spawn(Layer *l, int delay, float pos, float size, float st, float spray, float spread, int win, float revp, float dens) {
  Grain *g = NULL; for (int i = 0; i < MAXG; i++) if (!l->g[i].act) { g = &l->g[i]; break; }
  Slot *s = &sl[l->slot]; if (!g || s->n < 64) return NULL;
  float p = pos + spray * 0.2f * rnds(); p -= floorf(p);
  float semi = st + spray * 0.6f * rnds();
  float ratio = exp2f(semi / 12.0f);
  int rev = rnd() < revp;
  g->act = 1; g->delay = delay; g->age = 0; g->slot = l->slot; g->win = win;
  g->len = (int)(size * SR / 1000.0f); if (g->len < 96) g->len = 96;
  g->pos = p * s->n; g->inc = rev ? -ratio : ratio;
  float ov = dens * size / 1000.0f;
  g->amp = 1.0f / sqrtf(fmaxf(1.0f, ov * 0.8f));
  float pan = spread * rnds(); g->pan = pan;
  g->gl = cosf((pan + 1) * PI / 4); g->gr = sinf((pan + 1) * PI / 4);
  g->x0 = p; g->st = semi; g->size = size;
  eng_energy += 1;
  return g;
}
static float fold(float x, int bounce) {
  x -= floorf(x);
  if (!bounce) return x;
  float t = fmodf(x * 2, 2.0f); return t > 1 ? 2 - t : t;
}

static void chunk(float *out, int N, int nch) {
  float lay[NL][2][CH]; float ml[CH] = {0}, mr[CH] = {0};
  for (int k = 0; k < NL; k++) {
    Layer *l = &L[k]; float *v = l->v;
    float *tl = lay[k][0], *tr = lay[k][1]; memset(tl, 0, N * 4); memset(tr, 0, N * 4);
    Slot *s = &sl[l->slot];
    /* modulation */
    float rate = v[P_LFOR]; l->lph += 2 * PI * rate * N / SR; if (l->lph > 2 * PI) l->lph -= 2 * PI;
    float lf = sinf(l->lph) * v[P_LFOD];
    int tg = (int)(v[P_LFOT] + 0.5f);
    float sec = s->n > 0 ? fmaxf(0.05f, (float)s->n / SR) : 1;
    l->ph += v[P_SCAN] * N / SR / sec; l->ph -= floorf(l->ph);
    float pos = v[P_POS] + l->ph + (tg == 0 ? lf * 0.25f : 0);
    int bounce = v[P_LOOP] > 0.5f;
    pos = fold(pos, bounce); l->eff = pos;
    float size = v[P_SIZE] * (tg == 1 ? exp2f(lf * 1.5f) : 1);
    float pitch = v[P_PITCH] + l->bend + (tg == 2 ? lf * 12 : 0);
    float cut = v[P_CUT] + (tg == 3 ? lf * 0.5f : 0);
    float spread = v[P_SPREAD] + (tg == 4 ? lf : 0);
    float dens = v[P_DENS] * l->dmul * l->boost * (tg == 5 ? exp2f(lf * 2) : 1);
    if (spread < 0) spread = 0; if (spread > 1) spread = 1;
    if (dens < 0.2f) dens = 0.2f;
    if (size < 6) size = 6;
    int win = (int)(v[P_WIN] + 0.5f);
    float press = 0; for (int q = 0; q < l->nn; q++) if (l->nt[q].press > press) press = l->nt[q].press;
    dens *= 1 + 2.5f * press;
    int keyed = v[P_KEYS] > 0.5f;
    int tst = l->test > 0; if (tst) l->test -= (float)N / SR;
    float interval = SR / dens, tgt = tst || (l->on && (!keyed || l->nn > 0)) ? 1.0f : 0.0f;
    if (tgt > 0 || l->gain > 0.01f)
      for (int i = 0; i < N; i++) {
        if (--l->cd <= 0) {
          float st = pitch, po = 0, am = 1;
          if (l->nn > 0) { Note *nt = &l->nt[(int)(rnd() * l->nn) % l->nn]; st += nt->key - 60 + nt->bend; po = (nt->slide - 0.5f) * 0.5f; am = 0.25f + 0.75f * nt->vel; }
          Grain *g = spawn(l, i, pos + po, size, st, v[P_SPRAY], spread, win, v[P_REV], dens); if (g) g->amp *= am;
          l->cd += interval * (0.75f + 0.5f * rnd()); if (l->cd < 1) l->cd = 1; }
      }
    /* sound */
    for (int j = 0; j < MAXG; j++) {
      Grain *g = &l->g[j]; if (!g->act) continue;
      Slot *gs = &sl[g->slot]; int n = gs->n; float *d = gs->d;
      if (n < 64 || !d) { g->act = 0; continue; }
      int i = g->delay; g->delay = 0;
      for (; i < N && g->age < g->len; i++) {
        float w = W[g->win][(int)((int64_t)g->age * WN / g->len)];
        int ip = (int)g->pos; float fr = g->pos - ip;
        if (ip < 0) ip = 0; if (ip >= n) ip = n - 1;
        int i2 = ip + 1 >= n ? 0 : ip + 1;
        float y = (d[ip] + (d[i2] - d[ip]) * fr) * w * g->amp;
        tl[i] += y * g->gl; tr[i] += y * g->gr;
        g->age++; g->pos += g->inc;
        if (g->pos >= n) g->pos -= n; else if (g->pos < 0) g->pos += n;
      }
      if (g->age >= g->len) g->act = 0;
    }
    /* filter + level */
    float fc = 60.0f * exp2f(cut * 8.0f); if (fc > 18000) fc = 18000; if (fc < 40) fc = 40;
    int filt = cut < 0.995f;
    float gg = tanf(PI * fc / SR), kq = 1.1f, a1 = 1 / (1 + gg * (gg + kq)), a2 = gg * a1, a3 = gg * a2;
    float lv = v[P_LEVEL], pk = 0;
    for (int i = 0; i < N; i++) {
      l->gain += (tgt - l->gain) * 0.003f;
      float a = tl[i], b = tr[i];
      if (filt) {
        for (int c = 0; c < 2; c++) {
          float x = c ? b : a, v3 = x - l->ic[c][1], v1 = a1 * l->ic[c][0] + a2 * v3, v2 = l->ic[c][1] + a2 * l->ic[c][0] + a3 * v3;
          l->ic[c][0] = 2 * v1 - l->ic[c][0]; l->ic[c][1] = 2 * v2 - l->ic[c][1];
          if (c) b = v2; else a = v2;
        }
      }
      float m = l->gain * lv; a *= m; b *= m; tl[i] = a; tr[i] = b;
      if (!l->route) { ml[i] += a; mr[i] += b; }
      float q = fabsf(a) + fabsf(b); if (q > pk) pk = q;
    }
    l->meter = l->meter * 0.9f + pk * 0.1f;
  }
  /* master: delay + reverb */
  float dmix = G[G_DMIX], rmix = G[G_RMIX], fb = G[G_DFB], rfb = 0.7f + G[G_RDEC] * 0.28f, mst = G[G_MASTER];
  static float duck = 1; float dtg = eng_duck ? 0.0f : 1.0f, pk = 0;
  for (int i = 0; i < N; i++) {
    dts += (G[G_DTIME] - dts) * 0.0005f;
    float rp = dw - dts * SR; while (rp < 0) rp += DL;
    int r0 = (int)rp, r1 = (r0 + 1) % DL; float fr = rp - r0;
    float yl = dbuf[0][r0] + (dbuf[0][r1] - dbuf[0][r0]) * fr, yr = dbuf[1][r0] + (dbuf[1][r1] - dbuf[1][r0]) * fr;
    dlp[0] += (yl - dlp[0]) * 0.35f; dlp[1] += (yr - dlp[1]) * 0.35f;
    float mono = (ml[i] + mr[i]) * 0.5f;
    dbuf[0][dw] = mono * dmix + dlp[1] * fb;
    dbuf[1][dw] = dlp[0] * fb;
    if (++dw >= DL) dw = 0;
    float rin = (ml[i] + mr[i]) * 0.5f * rmix * 0.06f;
    float rl = reverb(0, rin, rfb), rr = reverb(1, rin, rfb);
    duck += (dtg - duck) * 0.002f;
    float o0 = (ml[i] + dlp[0] + rl * 6) * mst * duck, o1 = (mr[i] + dlp[1] + rr * 6) * mst * duck;
    { static float lp[2][2]; float fc = 200.0f * exp2f(G[G_TONE] * 6.6f), ac = 1 - expf(-2 * PI * (fc > 18000 ? 18000 : fc) / SR);   /* TONE: master low-pass, two poles */
      if (G[G_TONE] < 0.995f) { lp[0][0] += (o0 - lp[0][0]) * ac; lp[0][1] += (lp[0][0] - lp[0][1]) * ac; o0 = lp[0][1]; lp[1][0] += (o1 - lp[1][0]) * ac; lp[1][1] += (lp[1][0] - lp[1][1]) * ac; o1 = lp[1][1]; } }
    o0 = tanhf(o0); o1 = tanhf(o1);
    float q = fabsf(o0) > fabsf(o1) ? fabsf(o0) : fabsf(o1); if (q > pk) pk = q;
    float *o = out + i * nch;
    for (int c = 0; c < nch; c++) o[c] = 0;
    o[0] = o0; if (nch > 1) o[1] = o1;
    for (int k = 0; k < NL; k++) {                                  /* independent outputs: a layer routed away leaves the main mix */
      int r = L[k].route; if (!r) continue;
      if (r < 100) { int c = r - 1; if (c < nch) o[c] += (lay[k][0][i] + lay[k][1][i]) * 0.5f * mst * duck; }
      else { int c = r - 101; if (c + 1 < nch) { o[c] += lay[k][0][i] * mst * duck; o[c + 1] += lay[k][1][i] * mst * duck; } }
    }
  }
  eng_peak = eng_peak * 0.9f + pk * 0.1f; if (pk > eng_peak) eng_peak = pk;
}
void eng_render(float *out, int frames, int nch) {
  while (frames > 0) { int n = frames > CH ? CH : frames; chunk(out, n, nch); out += n * nch; frames -= n; }
}
int eng_view(int k, GView *o, int max) {
  int c = 0; Layer *l = &L[k];
  for (int j = 0; j < MAXG && c < max; j++) {
    Grain *g = &l->g[j]; if (!g->act || g->delay) continue;
    Slot *s = &sl[g->slot]; if (s->n < 64) continue;
    float t = (float)g->age / g->len, w = W[g->win][(int)(t * WN)];
    o[c].x = g->pos / s->n; o[c].st = g->st; o[c].pan = g->pan; o[c].amp = w * (0.35f + 0.65f * l->gain); o[c].size = g->size; c++;
  }
  return c;
}


/* ---------- MIDI: one channel per layer, or MPE (per-note bend, pressure, slide) ---------- */
static struct { float bend, press, slide; } cs[17];
static float brange(int ch) { static const float R[] = {2, 12, 24, 48}; return G[G_MIDI] > 0.5f && ch >= 2 ? R[(int)(G[G_BEND] + 0.5f) & 3] : 2.0f; }
static int routes(int k, int ch) {
  if (G[G_MIDI] > 0.5f) return k == (int)(G[G_MPEL] + 0.5f) && ch >= 1;           /* MPE: every channel goes to one layer */
  return (int)(L[k].v[P_MCH] + 0.5f) == ch;
}
static void note_off(Layer *l, int ch, int key) {
  for (int i = 0; i < l->nn; i++) if (l->nt[i].ch == ch && l->nt[i].key == key) { l->nt[i] = l->nt[--l->nn]; i--; }
}
void eng_midi(int st, int d1, int d2) {
  int ch = (st & 15) + 1, ty = st & 0xF0;
  if (ty == 0x90 && d2 == 0) ty = 0x80;
  if (ty == 0xB0 && d1 == 74) cs[ch].slide = d2 / 127.0f;
  if (ty == 0xD0) cs[ch].press = d1 / 127.0f;
  if (ty == 0xE0) cs[ch].bend = ((d1 | d2 << 7) - 8192) / 8192.0f * brange(ch);
  for (int k = 0; k < NL; k++) {
    Layer *l = &L[k]; if (!routes(k, ch)) continue;
    if (ty == 0x90) {
      note_off(l, ch, d1);
      if (l->nn < 16) l->nt[l->nn++] = (Note){d1, ch, d2 / 127.0f, cs[ch].bend, cs[ch].press, cs[ch].slide};
    } else if (ty == 0x80) note_off(l, ch, d1);
    else if (ty == 0xB0 && (d1 == 123 || d1 == 120)) l->nn = 0;
    else if (ty == 0xB0 && d1 == 1) l->v[P_SPRAY] = d2 / 127.0f;
    else for (int i = 0; i < l->nn; i++) if (l->nt[i].ch == ch) {
      if (ty == 0xE0) l->nt[i].bend = cs[ch].bend; else if (ty == 0xD0) l->nt[i].press = cs[ch].press;
      else if (ty == 0xB0 && d1 == 74) l->nt[i].slide = cs[ch].slide;
      else if (ty == 0xA0 && l->nt[i].key == d1) l->nt[i].press = d2 / 127.0f;
    }
  }
}

/* ---------- WAV ---------- */
int eng_wav_save(const char *path, const float *d, int n) {
  FILE *f = fopen(path, "wb"); if (!f) return 0;
  uint32_t bytes = (uint32_t)n * 2; uint32_t h[11] = {0x46464952, 36 + bytes, 0x45564157, 0x20746d66, 16, 0x00010001, SR, SR * 2, 0x00100002, 0x61746164, bytes};
  fwrite(h, 4, 11, f);
  for (int i = 0; i < n; i++) { float x = d[i] * 32767; if (x > 32767) x = 32767; if (x < -32768) x = -32768; int16_t s = (int16_t)lrintf(x); fwrite(&s, 2, 1, f); }
  fclose(f); return 1;
}
int eng_wav_load(const char *path, float **out, int *outn) {
  FILE *f = fopen(path, "rb"); if (!f) return 0;
  fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
  if (sz < 44 || sz > 200 * 1024 * 1024) { fclose(f); return 0; }
  uint8_t *b = malloc(sz); if (fread(b, 1, sz, f) != (size_t)sz) { free(b); fclose(f); return 0; } fclose(f);
  if (memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) { free(b); return 0; }
  int tag = 0, chn = 0, bits = 0, rate = 0; uint8_t *data = NULL; uint32_t dlen = 0;
  for (long p = 12; p + 8 <= sz;) {
    uint32_t cl = b[p + 4] | b[p + 5] << 8 | b[p + 6] << 16 | (uint32_t)b[p + 7] << 24;
    if (!memcmp(b + p, "fmt ", 4) && p + 24 <= sz) { tag = b[p + 8] | b[p + 9] << 8; chn = b[p + 10] | b[p + 11] << 8; rate = b[p + 12] | b[p + 13] << 8 | b[p + 14] << 16 | b[p + 15] << 24; bits = b[p + 22] | b[p + 23] << 8; if (tag == 0xFFFE && p + 34 <= sz) tag = b[p + 32] | b[p + 33] << 8; }
    else if (!memcmp(b + p, "data", 4)) { data = b + p + 8; dlen = cl; if (p + 8 + dlen > (uint32_t)sz) dlen = sz - p - 8; break; }
    p += 8 + cl + (cl & 1);
  }
  int bps = bits / 8;
  if (!data || chn < 1 || bps < 2 || bps > 4 || rate < 8000 || (tag != 1 && tag != 3) || (tag == 3 && bps != 4)) { free(b); return 0; }
  int fr = dlen / (bps * chn); if (fr < 64) { free(b); return 0; }
  double step = (double)rate / SR; int n = (int)(fr / step); if (n > SR * 30) n = SR * 30;
  float *d = malloc(n * 4);
  for (int i = 0; i < n; i++) {
    double pp = i * step; int i0 = (int)pp; double fq = pp - i0; float v[2];
    for (int q = 0; q < 2; q++) {
      int ii = i0 + q; if (ii >= fr) ii = fr - 1; float acc = 0;
      for (int c = 0; c < chn; c++) {
        uint8_t *s = data + ((long)ii * chn + c) * bps; float x;
        if (tag == 3) { float t; memcpy(&t, s, 4); x = t; }
        else if (bps == 2) x = (int16_t)(s[0] | s[1] << 8) / 32768.0f;
        else if (bps == 3) x = (int32_t)(s[0] << 8 | s[1] << 16 | (uint32_t)s[2] << 24) / 2147483648.0f;
        else x = (int32_t)(s[0] | s[1] << 8 | s[2] << 16 | (uint32_t)s[3] << 24) / 2147483648.0f;
        acc += x;
      }
      v[q] = acc / chn;
    }
    d[i] = v[0] + (v[1] - v[0]) * (float)fq;
  }
  free(b); *out = d; *outn = n; return 1;
}

/* ---------- starter samples ---------- */
static void norm(float *d, int n, float to) {
  float m = 0; for (int i = 0; i < n; i++) if (fabsf(d[i]) > m) m = fabsf(d[i]);
  if (m > 0) for (int i = 0; i < n; i++) d[i] *= to / m;
  int f = SR / 20; for (int i = 0; i < f && i < n; i++) { float a = (float)i / f; d[i] *= a; d[n - 1 - i] *= a; }
}
static float *gen_pad(int *np) {
  int n = SR * 8; float *d = calloc(n, 4);
  static const float fq[] = {110, 164.81f, 220, 261.63f, 329.63f, 392.0f, 493.88f};
  for (int j = 0; j < 7; j++) for (int v = 0; v < 3; v++) {
    float f = fq[j] * (1 + (v - 1) * 0.0035f), ph = rnd(), inc = f / SR, lf = rnd() * 6.28f;
    for (int i = 0; i < n; i++) {
      ph += inc; if (ph >= 1) ph -= 1;
      float am = 0.6f + 0.4f * sinf(2 * PI * i / SR / 8.0f * (1 + j % 3) + lf);
      d[i] += (2 * ph - 1) * am / (1 + j * 0.25f);
    }
  }
  float a = 0, b = 0;
  for (int i = 0; i < n; i++) {
    float fc = 500 + 1400 * (0.5f + 0.5f * sinf(2 * PI * i / n)), g = 1 - expf(-2 * PI * fc / SR);
    a += (d[i] - a) * g; b += (a - b) * g; d[i] = b;
  }
  norm(d, n, 0.8f); *np = n; return d;
}
static float *gen_pluck(int *np) {
  int n = SR * 7; float *d = calloc(n, 4);
  static const float fq[] = {220, 261.63f, 329.63f, 392, 440, 523.25f, 329.63f, 392};
  for (int k = 0; k < 8; k++) {
    int t0 = (int)(k * 0.85f * SR), len = (int)(SR / fq[k]); float *line = calloc(len, 4); int p = 0;
    for (int i = 0; i < len; i++) line[i] = rnds();
    for (int i = t0; i < n && i < t0 + SR * 2; i++) {
      float y = line[p]; d[i] += y; int q = (p + 1) % len; line[p] = 0.5f * (y + line[q]) * 0.9965f; p = q;
    }
    free(line);
  }
  norm(d, n, 0.8f); *np = n; return d;
}
static float *gen_bell(int *np) {
  int n = SR * 7; float *d = calloc(n, 4);
  static const float fq[] = {523.25f, 659.25f, 783.99f, 987.77f, 1318.5f, 783.99f};
  static const float tt[] = {0, 1.1f, 2.3f, 3.6f, 4.5f, 5.3f};
  for (int k = 0; k < 6; k++) {
    int t0 = (int)(tt[k] * SR);
    for (int i = t0; i < n && i < t0 + SR * 2; i++) {
      float t = (float)(i - t0) / SR, idx = 3.2f * expf(-t * 2.2f);
      d[i] += sinf(2 * PI * fq[k] * t + idx * sinf(2 * PI * fq[k] * 3.5f * t)) * expf(-t * 1.5f) * (t < 0.003f ? t / 0.003f : 1);
    }
  }
  norm(d, n, 0.8f); *np = n; return d;
}
static float *gen_dust(int *np) {
  int n = SR * 7; float *d = calloc(n, 4); float lp = 0;
  for (int i = 0; i < n; i++) { lp += (rnds() - lp) * 0.02f; d[i] += lp * 0.25f; }
  for (int i = 0; i < n; i++) if (rnd() < 0.0011f) {
    float f = 700 + rnd() * 5500, amp = 0.3f + rnd() * 0.7f, dec = 400 + rnd() * 1800;
    for (int j = 0; j < 4000 && i + j < n; j++) { float t = (float)j / SR; d[i + j] += sinf(2 * PI * f * t) * expf(-t * dec) * amp; }
  }
  norm(d, n, 0.8f); *np = n; return d;
}
void eng_starter(const char *dir) {
  DIR *dp = opendir(dir); int have = 0;
  if (dp) { struct dirent *e; while ((e = readdir(dp))) { int l = (int)strlen(e->d_name); if (l > 4 && !strcasecmp(e->d_name + l - 4, ".wav")) have = 1; } closedir(dp); }
  if (have) return;
  struct { const char *nm; float *(*f)(int *); } S[] = {{"01-pad", gen_pad}, {"02-pluck", gen_pluck}, {"03-bell", gen_bell}, {"04-dust", gen_dust}};
  for (int i = 0; i < 4; i++) {
    int n; float *d = S[i].f(&n); char p[600]; snprintf(p, sizeof p, "%s/%s.wav", dir, S[i].nm); eng_wav_save(p, d, n); free(d);
  }
}
