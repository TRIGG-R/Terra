#define _GNU_SOURCE
/* GRAIN - granular sampler for the TrimUI Brick Pro (1024x768). Record with the built-in microphone. */
#include <SDL.h>
#include <SDL_ttf.h>
#include <dirent.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "grain.h"
#include "aout.h"
#include "fx.h"
#include "midi.h"
#include "gfx.h"

#define SW 1024
#define SH 768
typedef struct { uint8_t r, g, b; } Col;
static const Col BG = {9, 9, 11}, FG = {236, 232, 224}, MID = {150, 148, 144}, DIM = {88, 87, 86}, LINE = {40, 40, 42}, ACC = {255, 92, 28};

static TTF_Font *fnt[3];
static char datadir[400] = ".", recdir[400] = ".";
#define DXW 0.0275f           /* world size of one terrain column / row */
#define DZW 0.0425f
static float yaw_at(float t) { return t * 0.05f + 0.35f * sinf(t * 0.11f); }   /* the view turns slowly around the walker */

/* ---------- 2D helpers on top of the GL batcher ---------- */
static int tw(int size, const char *s) { return g2_text_width(size, s); }
static int txt(int x, int y, int size, Col c, int alpha, const char *fmt, ...) {
  char b[200]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
  return g2_text(x, y, size, c.r / 255.f, c.g / 255.f, c.b / 255.f, alpha / 255.f, b);
}
static void rect(int x, int y, int w, int h, Col c, int a) { g2_state(0, 0, 0); g2_quad((float)x, (float)y, (float)(x + w), (float)(y + h), 0, 0, 1, 1, c.r / 255.f, c.g / 255.f, c.b / 255.f, a / 255.f, 0); }
static float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }

/* ---------- microphone ---------- */
static SDL_AudioDeviceID cap;
static float *recbuf;
static volatile int rec_n, rec_on;
static float rec_pk[PKN][2];
static void cap_cb(void *u, Uint8 *s, int len) {
  if (!rec_on) return;
  float *f = (float *)s; int c = len / 4;
  for (int i = 0; i < c && rec_n < MAXREC; i++) {
    float x = f[i]; recbuf[rec_n] = x;
    int col = (int)((int64_t)rec_n * PKN / MAXREC);
    if (x < rec_pk[col][0]) rec_pk[col][0] = x;
    if (x > rec_pk[col][1]) rec_pk[col][1] = x;
    rec_n++;
  }
}
static void cap_open(void) {
  recbuf = malloc(MAXREC * 4);
  SDL_AudioSpec want = {0}, have;
  want.freq = SR; want.format = AUDIO_F32SYS; want.channels = 1; want.samples = 1024; want.callback = cap_cb;
  int n = SDL_GetNumAudioDevices(1);
  for (int i = 0; i < n; i++) fprintf(stderr, "capture %d: %s\n", i, SDL_GetAudioDeviceName(i, 1));
  cap = SDL_OpenAudioDevice(NULL, 1, &want, &have, 0);
  for (int i = 0; !cap && i < n; i++) cap = SDL_OpenAudioDevice(SDL_GetAudioDeviceName(i, 1), 1, &want, &have, 0);
  if (cap) fprintf(stderr, "mic: %d Hz, %d ch\n", have.freq, have.channels);
  else fprintf(stderr, "mic: none (%s)\n", SDL_GetError());
}

/* ---------- bank ---------- */
static int cl;                                   /* current layer */
static char msg[80]; static float msg_t, now_t;
static void say(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap); msg_t = now_t + 2.4f; }
static int cmpstr(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }
static void bank_load(void) {
  static char names[NSLOT][96]; int n = 0;
  DIR *dp = opendir(recdir);
  if (dp) { struct dirent *e; while ((e = readdir(dp)) && n < NSLOT) { int l = (int)strlen(e->d_name); if (e->d_name[0] != '.' && l > 4 && l < 90 && !strcasecmp(e->d_name + l - 4, ".wav")) snprintf(names[n++], 96, "%s", e->d_name); } closedir(dp); }
  qsort(names, n, 96, cmpstr);
  for (int i = 0; i < n; i++) {
    char p[600]; snprintf(p, sizeof p, "%s/%s", recdir, names[i]); float *d; int len;
    if (!eng_wav_load(p, &d, &len)) { fprintf(stderr, "skip %s\n", names[i]); continue; }
    char nm[48]; snprintf(nm, sizeof nm, "%.44s", names[i]); nm[strlen(nm) - 4] = 0;
    eng_slot_set(i, d, len, nm);
  }
}
static int next_slot(int from, int d) {
  for (int k = 1; k <= NSLOT; k++) { int i = ((from + d * k) % NSLOT + NSLOT) % NSLOT; if (sl[i].n > 0) return i; }
  return from;
}
static int free_slot(void) { for (int i = 0; i < NSLOT; i++) if (!sl[i].n) return i; return -1; }

/* ---------- parameters ---------- */
enum { K_LIN, K_LOG, K_ENUM };
typedef struct { const char *nm; int g, i; float lo, hi, st; int kind; const char *e[6]; int ne; } PD;
static const PD pd[] = {
  {"POSITION", 0, P_POS, 0, 1, 0.004f, K_LIN},
  {"SIZE", 0, P_SIZE, 8, 800, 0, K_LOG},
  {"DENSITY", 0, P_DENS, 0.5f, 150, 0, K_LOG},
  {"PITCH", 0, P_PITCH, -24, 24, 1, K_LIN},
  {"SPRAY", 0, P_SPRAY, 0, 1, 0.01f, K_LIN},
  {"WIDTH", 0, P_SPREAD, 0, 1, 0.01f, K_LIN},
  {"SCAN", 0, P_SCAN, -2, 2, 0.02f, K_LIN},
  {"REVERSE", 0, P_REV, 0, 1, 0.02f, K_LIN},
  {"FILTER", 0, P_CUT, 0, 1, 0.01f, K_LIN},
  {"LEVEL", 0, P_LEVEL, 0, 1.2f, 0.02f, K_LIN},
  {"LFO RATE", 0, P_LFOR, 0.02f, 12, 0, K_LOG},
  {"LFO DEPTH", 0, P_LFOD, 0, 1, 0.01f, K_LIN},
  {"LFO TO", 0, P_LFOT, 0, 5, 1, K_ENUM, {"POSITION", "SIZE", "PITCH", "FILTER", "WIDTH", "DENSITY"}, 6},
  {"WINDOW", 0, P_WIN, 0, 3, 1, K_ENUM, {"HANN", "GAUSS", "TRIANGLE", "PERC"}, 4},
  {"LOOP", 0, P_LOOP, 0, 1, 1, K_ENUM, {"WRAP", "BOUNCE"}, 2},
  {"KEYS", 0, P_KEYS, 0, 1, 1, K_ENUM, {"FREE", "KEYS"}, 2},
  {"MIDI CH", 0, P_MCH, 0, 16, 1, K_LIN},
  {"ECHO", 1, G_DMIX, 0, 1, 0.01f, K_LIN},
  {"TIME", 1, G_DTIME, 0.05f, 0.9f, 0.01f, K_LIN},
  {"FEEDBACK", 1, G_DFB, 0, 0.95f, 0.01f, K_LIN},
  {"REVERB", 1, G_RMIX, 0, 1, 0.01f, K_LIN},
  {"DECAY", 1, G_RDEC, 0, 1, 0.01f, K_LIN},
  {"MASTER", 1, G_MASTER, 0, 1, 0.01f, K_LIN},
  {"MIDI", 1, G_MIDI, 0, 1, 1, K_ENUM, {"TRACKS", "MPE"}, 2},
  {"MPE TO", 1, G_MPEL, 0, 3, 1, K_ENUM, {"1", "2", "3", "4"}, 4},
  {"BEND", 1, G_BEND, 0, 3, 1, K_ENUM, {"2", "12", "24", "48"}, 4},
  {"TONE", 1, G_TONE, 0, 1, 0.01f, K_LIN},
};
#define NPD ((int)(sizeof pd / sizeof *pd))
#define NLP 17
static int row;
static float *pv(const PD *p, int k) { return p->g ? &G[p->i] : &L[k].v[p->i]; }
static void fmtv(const PD *p, float v, char *o, size_t n) {
  if (p->kind == K_ENUM) { snprintf(o, n, "%s", p->e[(int)(v + 0.5f)]); return; }
  switch (p->i + (p->g ? 100 : 0)) {
    case P_POS: case P_SPRAY: case P_SPREAD: case P_REV: case P_LFOD: case P_LEVEL: snprintf(o, n, "%d%%", (int)lroundf(v * 100)); break;
    case P_SIZE: snprintf(o, n, "%d ms", (int)lroundf(v)); break;
    case P_DENS: case P_LFOR: snprintf(o, n, v < 10 ? "%.1f Hz" : "%.0f Hz", v); break;
    case P_PITCH: snprintf(o, n, "%+.1f st", v); break;
    case P_MCH: if (v < 0.5f) snprintf(o, n, "OFF"); else snprintf(o, n, "CH %d", (int)(v + 0.5f)); break;
    case P_SCAN: snprintf(o, n, "%+.2fx", v); break;
    case P_CUT: if (v > 0.995f) snprintf(o, n, "OPEN"); else snprintf(o, n, "%d Hz", (int)(60 * exp2f(v * 8))); break;
    case 100 + G_DTIME: snprintf(o, n, "%d ms", (int)lroundf(v * 1000)); break;
    default: snprintf(o, n, "%d%%", (int)lroundf(v * 100));
  }
}
static float frac_of(const PD *p, float v) {
  if (p->kind == K_LOG) return logf(v / p->lo) / logf(p->hi / p->lo);
  if (p->kind == K_ENUM) return v / (p->ne - 1);
  return (v - p->lo) / (p->hi - p->lo);
}
static void adjust(const PD *p, int d, int fine, int coarse) {
  float *v = pv(p, cl);
  if (p->kind == K_LOG) *v = clampf(*v * powf(1.045f, d * (fine ? 0.25f : coarse ? 4 : 1)), p->lo, p->hi);
  else if (p->kind == K_ENUM) { int n = p->ne; *v = (float)(((int)(*v + 0.5f) + d + n) % n); }
  else *v = clampf(*v + d * p->st * (p->i == P_PITCH && !p->g ? (fine ? 0.1f : 1) : fine ? 0.2f : coarse ? 5 : 1), p->lo, p->hi);
}
static void dice(int k) {
  float *v = L[k].v;
  static const float ps[] = {-12, -7, -5, 0, 0, 0, 3, 5, 7, 12}, sc[] = {0, 0, 0.25f, -0.25f, 1, 0.1f};
  v[P_POS] = (float)rand() / RAND_MAX;
  v[P_SIZE] = 30 * powf(14, (float)rand() / RAND_MAX); v[P_DENS] = 6 * powf(10, (float)rand() / RAND_MAX);
  v[P_PITCH] = ps[rand() % 10]; v[P_SPRAY] = 0.5f * rand() / RAND_MAX; v[P_SPREAD] = (float)rand() / RAND_MAX;
  v[P_SCAN] = sc[rand() % 6]; v[P_REV] = rand() % 3 ? 0 : 0.35f; v[P_CUT] = 0.6f + 0.4f * rand() / RAND_MAX;
  v[P_LFOD] = 0.4f * rand() / RAND_MAX; v[P_LFOT] = (float)(rand() % 6); v[P_WIN] = (float)(rand() % 4);
}

/* ---------- gestures ---------- */
#define GMAX 1800
typedef struct { int state, n; float t; float x[GMAX], y[GMAX]; } Gest;
static Gest gs[NL];
static float size_norm(float s) { return clampf(logf(s / 8) / logf(100), 0, 1); }

/* ---------- state ---------- */
static void state_save(const char *path) {
  FILE *f = fopen(path, "w"); if (!f) return;
  fprintf(f, "cur %d\n", cl);
  for (int k = 0; k < NL; k++) { fprintf(f, "L %d %d %s\n", k, L[k].on, sl[L[k].slot].name); for (int i = 0; i < NP; i++) fprintf(f, "%.5f ", L[k].v[i]); fprintf(f, "\n"); }
  for (int i = 0; i < NG; i++) fprintf(f, "%.5f ", G[i]);
  fprintf(f, "\n"); fclose(f);
}
static void state_load(const char *path) {
  FILE *f = fopen(path, "r"); if (!f) return;
  char l[200]; int k;
  if (fscanf(f, "cur %d\n", &cl) != 1 || cl < 0 || cl >= NL) cl = 0;
  for (k = 0; k < NL; k++) {
    int kk, on; char nm[100] = "";
    if (!fgets(l, sizeof l, f)) break;
    if (sscanf(l, "L %d %d %99[^\n]", &kk, &on, nm) < 2 || kk != k) break;
    L[k].on = on;
    for (int i = 0; i < NSLOT; i++) if (sl[i].n && !strcmp(sl[i].name, nm)) L[k].slot = i;
    for (int i = 0; i < NP; i++) { float x; if (fscanf(f, "%f", &x) == 1) L[k].v[i] = x; }
    if (fgets(l, sizeof l, f)) {}
  }
  for (int i = 0; i < NG; i++) { float x; if (fscanf(f, "%f", &x) == 1) G[i] = x; }
  fclose(f);
}

/* ---------- input ---------- */
enum { B_A = 1, B_B = 2, B_X = 4, B_Y = 8, B_L1 = 16, B_R1 = 32, B_SEL = 64, B_START = 128, B_MENU = 256, B_UP = 512, B_DOWN = 1024, B_LEFT = 2048, B_RIGHT = 4096, B_L2 = 8192, B_R2 = 16384, B_R3 = 32768, B_L3 = 65536 };
static uint32_t held, prev;
static float lx, ly, rx, ry;
static SDL_GameController *pad;
static float rep_t[20];
static int pressed(uint32_t b) { return (held & b) && !(prev & b); }
static int released(uint32_t b) { return !(held & b) && (prev & b); }
static int repeat(uint32_t b) {
  int i = __builtin_ctz(b);
  if (pressed(b)) { rep_t[i] = now_t + 0.30f; return 1; }
  if ((held & b) && now_t >= rep_t[i]) { rep_t[i] = now_t + 0.06f; return 1; }
  return 0;
}
static float axis(SDL_GameControllerAxis a) { float v = SDL_GameControllerGetAxis(pad, a) / 32767.0f; return fabsf(v) < 0.2f ? 0 : (v - (v > 0 ? 0.2f : -0.2f)) / 0.8f; }
static void poll_input(void) {
  prev = held; held = 0; lx = ly = rx = ry = 0;
  const Uint8 *k = SDL_GetKeyboardState(NULL);
#define K(sc, bit) if (k[SDL_SCANCODE_##sc]) held |= bit;
  K(Z, B_A) K(X, B_B) K(C, B_X) K(V, B_Y) K(Q, B_L1) K(E, B_R1) K(RSHIFT, B_SEL) K(RETURN, B_START) K(ESCAPE, B_MENU)
  K(UP, B_UP) K(DOWN, B_DOWN) K(LEFT, B_LEFT) K(RIGHT, B_RIGHT) K(1, B_L2) K(3, B_R2)
  if (k[SDL_SCANCODE_A]) lx = -1; if (k[SDL_SCANCODE_D]) lx = 1; if (k[SDL_SCANCODE_W]) ly = -1; if (k[SDL_SCANCODE_S]) ly = 1;
  if (k[SDL_SCANCODE_J]) rx = -1; if (k[SDL_SCANCODE_L]) rx = 1; if (k[SDL_SCANCODE_I]) ry = -1; if (k[SDL_SCANCODE_K]) ry = 1;
  if (!pad) for (int i = 0; i < SDL_NumJoysticks() && !pad; i++) if (SDL_IsGameController(i)) pad = SDL_GameControllerOpen(i);
  if (!pad) return;
  /* the TrimUI shows up as an Xbox pad: the engraved letters are crossed */
#define PB(btn, bit) if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_##btn)) held |= bit;
  PB(B, B_A) PB(A, B_B) PB(Y, B_X) PB(X, B_Y) PB(LEFTSHOULDER, B_L1) PB(RIGHTSHOULDER, B_R1) PB(BACK, B_SEL) PB(START, B_START) PB(GUIDE, B_MENU) PB(RIGHTSTICK, B_R3) PB(LEFTSTICK, B_L3)
  PB(DPAD_UP, B_UP) PB(DPAD_DOWN, B_DOWN) PB(DPAD_LEFT, B_LEFT) PB(DPAD_RIGHT, B_RIGHT)
  if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 12000) held |= B_L2;
  if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 12000) held |= B_R2;
  lx = axis(SDL_CONTROLLER_AXIS_LEFTX); ly = axis(SDL_CONTROLLER_AXIS_LEFTY);
  rx = axis(SDL_CONTROLLER_AXIS_RIGHTX); ry = axis(SDL_CONTROLLER_AXIS_RIGHTY);
}

/* ---------- audio / midi ---------- */
static void midi_cb(int st, int d1, int d2) { aout_lock(); eng_midi(st, d1, d2); aout_unlock(); }
static void audio_render(float *out, int frames, int nch) { eng_render(out, frames, nch); }

/* ---------- recording ---------- */
static int rec_layer;
static void rec_begin(void) {
  if (!cap) { say("no microphone"); return; }
  if (free_slot() < 0) { say("bank full: Select+B deletes a sample"); return; }
  memset(rec_pk, 0, sizeof rec_pk); rec_n = 0; rec_on = 1; rec_layer = cl; eng_duck = 1;
  SDL_PauseAudioDevice(cap, 0);
}
static void rec_end(void) {
  if (!rec_on) return;
  rec_on = 0; SDL_PauseAudioDevice(cap, 1); eng_duck = 0;
  int n = rec_n; if (n < SR / 8) { say("too short"); return; }
  float *d = malloc(n * 4), mean = 0, pk = 0;
  for (int i = 0; i < n; i++) mean += recbuf[i]; mean /= n;
  for (int i = 0; i < n; i++) { d[i] = recbuf[i] - mean; if (fabsf(d[i]) > pk) pk = fabsf(d[i]); }
  float g = pk > 1e-4f ? fminf(0.9f / pk, 30.0f) : 1;
  int f = SR / 100; for (int i = 0; i < n; i++) { d[i] *= g; if (i < f) d[i] *= (float)i / f; if (n - 1 - i < f) d[i] *= (float)(n - 1 - i) / f; }
  int i = free_slot(); char nm[48] = "", p[600];
  for (int k = 1; k < 1000; k++) { snprintf(nm, sizeof nm, "rec-%03d", k); snprintf(p, sizeof p, "%s/%s.wav", recdir, nm); struct stat st; if (stat(p, &st)) break; }
  if (!eng_wav_save(p, d, n)) say("cannot save %s", nm); else say("saved %s  %.1fs", nm, (float)n / SR);
  aout_lock(); eng_slot_set(i, d, n, nm); L[rec_layer].slot = i; L[rec_layer].v[P_POS] = 0.5f; aout_unlock();
}

/* ---------- controls ---------- */
static int quit, clean, del_armed; static float del_t;
static float touch_age, fine_pitch;
static int touching;
static void controls(float dt) {
  Layer *l = &L[cl];
  if ((held & B_SEL) && pressed(B_START)) { quit = 1; return; }
  if (pressed(B_L1) && !(held & B_SEL)) { cl = (cl + NL - 1) % NL; }
  if (pressed(B_R1) && !(held & B_SEL)) { cl = (cl + 1) % NL; }
  l = &L[cl];
  int fine = !!(held & B_L2), coarse = !!(held & B_R2) && !(held & B_L2);
  if (held & B_SEL) {                                   /* Select + d-pad: volume and tone, always at hand */
    int dv = repeat(B_UP) ? 1 : repeat(B_DOWN) ? -1 : 0, dtn = repeat(B_RIGHT) ? 1 : repeat(B_LEFT) ? -1 : 0;
    if (dv) { G[G_MASTER] = clampf(G[G_MASTER] + dv * 0.02f, 0, 1); say("volume %d%%", (int)lroundf(G[G_MASTER] * 100)); }
    if (dtn) { G[G_TONE] = clampf(G[G_TONE] + dtn * 0.02f, 0, 1); say("tone %d%%", (int)lroundf(G[G_TONE] * 100)); }
  } else {
  if (repeat(B_UP)) row = (row + NPD - 1) % NPD;
  if (repeat(B_DOWN)) row = (row + 1) % NPD;
  int d = repeat(B_RIGHT) ? 1 : repeat(B_LEFT) ? -1 : 0;
  if (d) adjust(&pd[row], d, fine, coarse);
  }
  if (pressed(B_A)) l->on = !l->on;
  if (pressed(B_X)) { int s = next_slot(l->slot, (held & B_SEL) ? -1 : 1); l->slot = s; l->v[P_POS] = 0.5f; }
  if (pressed(B_B)) {
    if (held & B_SEL) {
      if (del_armed && now_t < del_t) {
        int s = l->slot; char p[600]; snprintf(p, sizeof p, "%s/%s.wav", recdir, sl[s].name); unlink(p);
        char nm[48]; snprintf(nm, sizeof nm, "%s", sl[s].name);
        int nx = next_slot(s, 1); eng_slot_free(s);
        for (int k = 0; k < NL; k++) if (L[k].slot == s) { L[k].slot = nx == s ? 0 : nx; }
        say("deleted %s", nm); del_armed = 0;
      } else if (sl[l->slot].n) { del_armed = 1; del_t = now_t + 2.5f; say("Select+B again to delete %s", sl[l->slot].name); }
    } else rec_begin();
  }
  if (released(B_B)) rec_end();
  if (rec_on && rec_n >= MAXREC) rec_end();
  if (pressed(B_Y) && !(held & B_SEL)) {
    Gest *g = &gs[cl];
    if (g->state == 0) { g->state = 1; g->n = 0; g->t = 0; say("gesture: recording"); }
    else if (g->state == 1) { if (g->n > 10) { g->state = 2; g->t = 0; say("gesture: loop %.1fs", g->n / 60.0f); } else g->state = 0; }
    else { g->state = 0; say("gesture: cleared"); }
  }
  if (pressed(B_START) && !(held & B_SEL)) { dice(cl); say("random"); }
  if (pressed(B_MENU) && !(held & B_SEL)) clean = !clean;
  if ((held & B_SEL) && pressed(B_Y)) { aout_scan(); int n = aout_count(), i = 0; for (int k = 0; k < n; k++) if (!strcmp(aout_dev(k), aout_name())) i = k; i = (i + 1) % n; aout_unlock(); aout_open(i ? aout_dev(i) : ""); aout_lock(); say("output: %s", aout_name()); }

  /* left stick walks the terrain on two axes (time and pitch), relative to the slowly turning view; right stick shapes the grains */
  { float yw = yaw_at(now_t), fwd = -ly, mxw = lx * cosf(yw) + fwd * sinf(yw), mzw = -lx * sinf(yw) + fwd * cosf(yw);
    static int was; touching = (lx != 0 || ly != 0);
    if (touching && !rec_on) {
      float sp = 0.34f * (fine ? 0.3f : 1.0f);                        /* slow walk, finer near the centre of the stick */
      float mq = hypotf(lx, ly), cv = mq * mq; mxw *= cv; mzw *= cv;
      l->v[P_POS] = clampf(l->v[P_POS] + mxw * sp * dt / DXW / (TT - 1), 0, 1);
      l->v[P_PITCH] = clampf(l->v[P_PITCH] + mzw * sp * 0.6f * dt / DZW * 48.0f / (TF - 1), -24, 24);
    }
    if (was && !touching && !fine) l->v[P_PITCH] = roundf(l->v[P_PITCH]);          /* settle on a semitone */
    was = touching; }
  if (rx != 0 || ry != 0) {
    l->v[P_SIZE] = clampf(l->v[P_SIZE] * powf(2, rx * 1.5f * dt), 8, 800);
    l->v[P_DENS] = clampf(l->v[P_DENS] * powf(2, -ry * 1.5f * dt), 0.5f, 150);
  }
  for (int k = 0; k < NL; k++) { L[k].bend = 0; L[k].dmul = 1; L[k].boost = (k == cl && (held & B_R2) && !(held & B_L2)) ? 2.5f : 1; }
  /* gestures */
  for (int k = 0; k < NL; k++) {
    Gest *g = &gs[k]; if (!g->state) continue;
    g->t += dt; int idx = (int)(g->t * 60);
    if (g->state == 1) {
      while (g->n <= idx && g->n < GMAX) { g->x[g->n] = L[k].v[P_POS]; g->y[g->n] = size_norm(L[k].v[P_SIZE]); g->n++; }
      if (g->n >= GMAX) { g->state = 2; g->t = 0; }
    } else if (g->n > 0 && !(k == cl && touching)) {
      int i = idx % g->n; L[k].v[P_POS] = g->x[i]; L[k].v[P_SIZE] = 8 * powf(100, g->y[i]);
    }
  }
}

/* ---------- drawing: OpenGL ES 2. The active sound is a textured spectral terrain you walk through. ---------- */
#define HC 96                 /* mesh half width, in data columns */
#define HR 66                 /* mesh half depth, in data rows */
#define HSC 0.24f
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
  "  vec3 low = vec3(0.05, 0.05, 0.06), mid = vec3(0.26, 0.25, 0.25), high = vec3(0.78, 0.72, 0.66);\n"
  "  vec3 base = mix(low, mid, smoothstep(0.0, 0.55, h)); base = mix(base, high, smoothstep(0.5, 1.0, h)); base *= 0.35 + 1.1 * rock;\n"
  "  vec3 col = base * (0.14 + 0.85 * diff) + vec3(0.16, 0.17, 0.22) * rim * 0.6;\n"
  "  float c = abs(fract(h * 18.0) - 0.5); col += (1.0 - smoothstep(0.0, 0.05, c)) * (0.04 + 0.12 * h) * vec3(0.8, 0.75, 0.7);\n"
  "  float lit = 1.0 - smoothstep(uLit.y * 0.6, uLit.y, abs(vD.x - uLit.x));\n"
  "  col = mix(col, col * vec3(1.9, 0.85, 0.45) + vec3(0.30, 0.07, 0.0) * (0.2 + h), lit * 0.55);\n"
  "  float d = length(vW.xz); col += vec3(1.0, 0.36, 0.10) * (exp(-d * d * 38.0) * 0.9 + exp(-(d - 0.17) * (d - 0.17) * 1400.0) * 0.5 * uEn);\n"
  "  float dist = length(vW - uCam); float fog = 1.0 - exp(-dist * dist * 0.045); float edge = smoothstep(1.55, 2.6, d);\n"
  "  col = mix(col, vec3(0.17, 0.062, 0.026), clamp(max(fog * 0.85, edge), 0.0, 1.0));\n"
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
/* ---------- setup page: audio output, one output per layer, MIDI channels ---------- */
static int setup, srow;
static struct { char audio[48]; } cfg;
#define NSROW (1 + NL + NL + 3)
static void setup_save(const char *path) {
  FILE *f = fopen(path, "w"); if (!f) return;
  fprintf(f, "audio=%s\n", cfg.audio); for (int k = 0; k < NL; k++) fprintf(f, "route%d=%d\n", k, L[k].route);
  fclose(f);
}
static void setup_load(const char *path) {
  FILE *f = fopen(path, "r"); if (!f) return; char l[128];
  while (fgets(l, sizeof l, f)) {
    l[strcspn(l, "\n")] = 0;
    if (!strncmp(l, "audio=", 6)) snprintf(cfg.audio, sizeof cfg.audio, "%.47s", l + 6);
    else if (!strncmp(l, "route", 5)) { int k, v; if (sscanf(l + 5, "%d=%d", &k, &v) == 2 && k >= 0 && k < NL) L[k].route = v; }
  }
  fclose(f);
}
/* output choices for a card with n channels: main mix, the stereo pairs, then each output alone */
static int route_options(int n, int *opt) {
  int c = 0; opt[c++] = 0;
  for (int k = 1; k + 1 <= n; k += 2) opt[c++] = 100 + k;
  for (int k = 1; k <= n; k++) opt[c++] = k;
  return c;
}
static void route_name(int r, char *o, size_t n) {
  if (!r) snprintf(o, n, "MAIN MIX"); else if (r < 100) snprintf(o, n, "OUT %d", r); else snprintf(o, n, "OUT %d + %d", r - 100, r - 99);
}
static void routes_check(void) { aout_lock(); for (int k = 0; k < NL; k++) { int opt[2 * AOUT_MAXCH + 2], no = route_options(aout_channels(), opt), ok = 0; for (int i = 0; i < no; i++) if (opt[i] == L[k].route) ok = 1; if (!ok) L[k].route = 0; } aout_unlock(); }
/* called without the audio lock: switching cards waits for the audio thread */
static void setup_controls(void) {
  if (pressed(B_B) || pressed(B_MENU) || pressed(B_L3)) { setup = 0; return; }
  if ((held & B_SEL) && pressed(B_START)) { quit = 1; return; }
  if (repeat(B_UP)) srow = (srow + NSROW - 1) % NSROW;
  if (repeat(B_DOWN)) srow = (srow + 1) % NSROW;
  int d = repeat(B_RIGHT) ? 1 : repeat(B_LEFT) ? -1 : 0, v = srow - 1;
  if (pressed(B_A) && v >= 0 && v < NL) { aout_lock(); L[v].test = 0.9f; aout_unlock(); }
  if (!d) return;
  if (srow == 0) {
    aout_scan(); int n = aout_count(), i = 0; for (int k = 0; k < n; k++) if (!strcmp(aout_dev(k), aout_name())) i = k;
    i = (i + d + n) % n; snprintf(cfg.audio, sizeof cfg.audio, "%s", i ? aout_dev(i) : ""); aout_open(cfg.audio); routes_check();
  } else if (v < NL) {
    int opt[2 * AOUT_MAXCH + 2], no = route_options(aout_channels(), opt), i = 0; for (int k = 0; k < no; k++) if (opt[k] == L[v].route) i = k;
    aout_lock(); L[v].route = opt[(i + d + no) % no]; L[v].test = 0.9f; aout_unlock();
  } else if (v < 2 * NL) {
    aout_lock(); float *c = &L[v - NL].v[P_MCH]; *c = clampf(roundf(*c) + d, 0, 16); aout_unlock();
  } else if (v == 2 * NL) { aout_lock(); G[G_MIDI] = G[G_MIDI] > 0.5f ? 0 : 1; aout_unlock(); }
  else if (v == 2 * NL + 1) { aout_lock(); G[G_MPEL] = (float)(((int)(G[G_MPEL] + 0.5f) + d + NL) % NL); aout_unlock(); }
  else { static const char *E[] = {"2", "12", "24", "48"}; (void)E; aout_lock(); G[G_BEND] = (float)(((int)(G[G_BEND] + 0.5f) + d + 4) % 4); aout_unlock(); }
}
static void draw_setup(void) {
  rect(0, 0, SW, SH, BG, 250);
  txt(40, 22, 2, FG, 255, "SETUP");
  txt(40, 70, 0, DIM, 255, "up/down: choose    left/right: change    A: test sound    B: back");
  static const char *SEC[] = {"AUDIO OUTPUT", "LAYER OUTPUTS", "MIDI CHANNEL PER LAYER", "MIDI MODE"};
  int y = 104;
  for (int i = 0; i < NSROW; i++) {
    int sec = i == 0 ? 0 : i == 1 ? 1 : i == 1 + NL ? 2 : i == 1 + 2 * NL ? 3 : -1;
    if (sec >= 0) { y += i ? 14 : 0; txt(40, y, 0, MID, 255, "%s", SEC[sec]); rect(40, y + 27, 944, 1, LINE, 255); y += 36; }
    int sel = i == srow; char lab[32], val[64]; int v = i - 1;
    if (i == 0) { snprintf(lab, sizeof lab, "DEVICE"); snprintf(val, sizeof val, "%.30s  %d ch", aout_name(), aout_channels()); }
    else if (v < NL) { snprintf(lab, sizeof lab, "LAYER %d  %.12s", v + 1, sl[L[v].slot].name); route_name(L[v].route, val, sizeof val); }
    else if (v < 2 * NL) { snprintf(lab, sizeof lab, "LAYER %d", v - NL + 1); float c = L[v - NL].v[P_MCH]; if (c < 0.5f) snprintf(val, sizeof val, "OFF"); else snprintf(val, sizeof val, "CHANNEL %d", (int)(c + 0.5f)); }
    else if (v == 2 * NL) { snprintf(lab, sizeof lab, "MODE"); snprintf(val, sizeof val, G[G_MIDI] > 0.5f ? "MPE (every channel to one layer)" : "TRACKS (one channel per layer)"); }
    else if (v == 2 * NL + 1) { snprintf(lab, sizeof lab, "MPE PLAYS LAYER"); snprintf(val, sizeof val, "%d", (int)(G[G_MPEL] + 0.5f) + 1); }
    else { static const char *E[] = {"2", "12", "24", "48"}; snprintf(lab, sizeof lab, "MPE BEND RANGE"); snprintf(val, sizeof val, "%s semitones", E[(int)(G[G_BEND] + 0.5f) & 3]); }
    if (sel) rect(36, y - 2, 952, 30, ACC, 26);
    txt(56, y, 0, sel ? ACC : MID, 255, "%s", lab); txt(980 - tw(0, val), y, 0, sel ? FG : MID, 255, "%s", val);
    y += 32;
  }
  y += 10; txt(40, y, 0, MID, 255, "MIDI INPUTS"); rect(40, y + 27, 944, 1, LINE, 255); y += 36;
  if (!midi_ports()) txt(56, y, 0, DIM, 255, "none found: plug a controller in the USB port");
  for (int i = 0; i < midi_ports() && i < 3; i++) { txt(56, y, 0, FG, 255, "%s", midi_port_name(i)); y += 30; }
}
static void draw(float dt) {
  int sy0 = 108, cy = 280; const int sw = PKN;
  Layer *al = &L[cl]; Slot *as = &sl[al->slot];
  static Slot recslot; Slot *ts = as;
  /* where the walker stands: x = time in the sample, z = pitch */
  float pitch = al->v[P_PITCH], tx, tz;
  if (rec_on) { eng_terrain_live(&recslot, recbuf, rec_n, MAXREC); ts = &recslot; tx = (float)rec_n / MAXREC * (TT - 1); tz = (TF - 1) / 2.0f + 6 * sinf(now_t * 0.7f); }
  else { tx = al->eff * (TT - 1); tz = row_of(pitch); }
  float k = clampf(dt * 3.5f, 0, 1); if (fabsf(tx - cam_wc) > 150) cam_wc = tx;
  cam_wc += (tx - cam_wc) * k; cam_wr += (tz - cam_wr) * clampf(dt * 3, 0, 1);
  hbreath += ((1 + clampf(eng_peak, 0, 1) * 0.15f) - hbreath) * clampf(dt * 4, 0, 1);
  eng_pulse += (clampf(eng_energy / 10.0f, 0, 1) - eng_pulse) * clampf(dt * 10, 0, 1);
  float yaw = yaw_at(now_t), D = 2.2f, CH = 1.30f + 0.08f * sinf(now_t * 0.17f);
  V3 eye = {-sinf(yaw) * D, CH, -cosf(yaw) * D}, at = {sinf(yaw) * 0.55f, -0.34f, cosf(yaw) * 0.55f};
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
      float rw = 0.04f + sqrtf(gv[i].size) * 0.0034f, a = gv[i].amp * (act ? 1.6f : 0.6f);
      if (act) { sprite(tex_glow, x, y, z, rw, rw, 0, 1.0f, 0.36f, 0.11f, a); if (gv[i].amp > 0.4f) sprite(tex_glow, x, y, z, rw * 0.35f, rw * 0.35f, 0, 1, 0.9f, 0.8f, a * 0.7f); }
      else sprite(tex_glow, x, y, z, rw * 0.7f, rw * 0.7f, 0, 0.75f, 0.78f, 0.85f, a * 0.8f);
      if (nsm < NSM && rmix > 0.02f && (rand() & 255) < (int)(rmix * 150 * gv[i].amp * (act ? 1 : 0.35f))) {
        Smoke *s = &sm[nsm++]; float rr = (float)rand() / RAND_MAX;
        s->gx = gx + (rr - 0.5f) * 4; s->gz = gz + ((float)rand() / RAND_MAX - 0.5f) * 3; s->y = ground + 0.02f;
        s->vy = (0.03f + 0.38f * wisp) * (0.6f + (float)rand() / RAND_MAX * 0.8f); s->vx = ((float)rand() / RAND_MAX - 0.5f) * 0.06f; s->vz = ((float)rand() / RAND_MAX - 0.5f) * 0.06f;
        s->max = s->life = (1.4f + 4.2f * rdec) * (1.25f - 0.5f * wisp); s->r = (0.06f + 0.05f * rr) * (1.3f - 0.5f * wisp); s->rot = ((float)rand() / RAND_MAX - 0.5f) * 0.6f;
        s->amp = 0.34f * (act ? 1 : 0.5f); s->warm = act;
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
      { float X0 = px - px * s, Y0 = py - py * s + yo, X1 = px + (SW - px) * s, Y1 = py + (SH - py) * s + yo, W = X1 - X0, Hh = Y1 - Y0;
        float xs[4] = {X0, X0 + W * 0.14f, X1 - W * 0.14f, X1}, ys[3] = {Y0, Y0 + Hh * 0.25f, Y1};
        float fx[4] = {0, 1, 1, 0}, fy[3] = {0, 1, 1};                       /* soft borders: the copy fades out at its edges */
        for (int j = 0; j < 2; j++) for (int i = 0; i < 3; i++)
          g2_quad_ga(xs[i], ys[j], xs[i + 1], ys[j + 1], (xs[i] - X0) / W, 1 - (ys[j] - Y0) / Hh, (xs[i + 1] - X0) / W, 1 - (ys[j + 1] - Y0) / Hh,
                     1.0f, 0.78f - 0.04f * e, 0.62f - 0.05f * e, a * fx[i] * fy[j], a * fx[i + 1] * fy[j], a * fx[i + 1] * fy[j + 1], a * fx[i] * fy[j + 1]); } 
    } }
  if (!clean) g2_gradient(0, 440, SW, 520, BG.r / 255.f, BG.g / 255.f, BG.b / 255.f, 0.0f, BG.r / 255.f, BG.g / 255.f, BG.b / 255.f, 0.93f); g2_gradient(0, 520, SW, SH, BG.r / 255.f, BG.g / 255.f, BG.b / 255.f, 0.93f, BG.r / 255.f, BG.g / 255.f, BG.b / 255.f, 0.93f);
  g2_gradient(0, 0, SW, 96, BG.r / 255.f, BG.g / 255.f, BG.b / 255.f, 0.85f, BG.r / 255.f, BG.g / 255.f, BG.b / 255.f, 0.0f);

  /* 5. header */
  txt(40, 22, 2, FG, 255, "TERRA");
  for (int k = 0; k < NL; k++) {
    int x = 236 + k * 178; char nm[20]; snprintf(nm, sizeof nm, "%.9s", sl[L[k].slot].name[0] ? sl[L[k].slot].name : "empty");
    Col c = k == cl ? FG : DIM;
    rect(x, 31, 9, 9, L[k].on ? (k == cl ? ACC : MID) : LINE, 255);
    if (!L[k].on) { rect(x + 1, 32, 7, 7, BG, 255); }
    int x2 = txt(x + 18, 24, 1, c, 255, "%d", k + 1); txt(x2 + 8, 28, 0, c, k == cl ? 255 : 190, "%s", nm);
    if (L[k].nn > 0) rect(x + 140, 31, 9, 9, ACC, 255);
    rect(x, 56, 154, 1, LINE, 255);
    float m = clampf(L[k].meter * 1.6f, 0, 1); rect(x, 56, (int)(154 * m), 1, k == cl ? ACC : MID, 255);
  }
  if (rec_on) {
    int on = ((int)(now_t * 3)) & 1; if (on) rect(900, 32, 12, 12, ACC, 255);
    txt(922, 26, 0, ACC, 255, "%4.1fs", (float)rec_n / SR);
  } else {
    float pkn = clampf(eng_peak, 0, 1); meter_smooth += (pkn - meter_smooth) * 0.4f;
    txt(900, 64, 0, DIM, 255, "MIDI %d", midi_ports());
    rect(900, 56, 84, 1, LINE, 255); rect(900, 56, (int)(84 * meter_smooth), 1, meter_smooth > 0.9f ? ACC : FG, 255);
  }
  /* info line */
  if (as->n > 0) {
    int x = txt(40, sy0 - 40, 0, MID, 255, "%s", as->name);
    txt(x + 14, sy0 - 40, 0, DIM, 255, "%.1fs", (float)as->n / SR);
  } else txt(40, sy0 - 40, 0, DIM, 255, "no sample: hold B to record");
  { const Gest *g = &gs[cl]; if (g->state) txt(sw - 150, sy0 - 40, 0, g->state == 1 ? ACC : MID, 255, g->state == 1 ? "REC GESTURE" : "GESTURE LOOP"); }
  if (now_t < msg_t) { int w = tw(1, msg); txt((SW - w) / 2, cy - 14, 1, FG, (int)(255 * clampf((msg_t - now_t) * 2, 0, 1)), "%s", msg); }

  /* 6. parameters */
  if (!clean) {
    for (int i = 0; i < NPD; i++) {
      const PD *p = &pd[i]; float v = *pv(p, cl); char val[32]; fmtv(p, v, val, sizeof val);
      int sel = i == row, x, y, w;
      if (i < NLP) { int c = i / 6, r = i % 6; x = 40 + c * 330; y = 476 + r * 29; w = 300; }
      else { int c = i - NLP; x = 40 + c * 100; y = 676; w = 90; }
      Col nc = sel ? ACC : DIM, vc = sel ? FG : MID;
      if (i < NLP) {
        txt(x, y, 0, nc, 255, "%s", p->nm); txt(x + w - tw(0, val), y, 0, vc, 255, "%s", val);
        rect(x, y + 26, w, 1, LINE, 255); rect(x, y + 26, (int)(w * clampf(frac_of(p, v), 0, 1)), 1, sel ? ACC : MID, 255);
      } else {
        txt(x, y, 0, nc, 255, "%s", p->nm); txt(x, y + 24, 0, vc, 255, "%s", val);
        rect(x, y + 52, w, 1, LINE, 255); rect(x, y + 52, (int)(w * clampf(frac_of(p, v), 0, 1)), 1, sel ? ACC : MID, 255);
      }
    }
  }
  if (setup) draw_setup();
}

/* ---------- main ---------- */
int main(int argc, char **argv) {
  const char *shot = getenv("GRAIN_SHOT");
  const char *dd = getenv("GRAIN_DATA"), *rd = getenv("GRAIN_REC");
  if (dd) snprintf(datadir, sizeof datadir, "%s", dd);
  if (rd) snprintf(recdir, sizeof recdir, "%s", rd);
  char statef[500], setupf[500]; snprintf(statef, sizeof statef, "%s/state3.txt", datadir); snprintf(setupf, sizeof setupf, "%s/setup.txt", datadir);
  mkdir(datadir, 0755); mkdir(recdir, 0755);

  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
  if (TTF_Init()) { fprintf(stderr, "TTF: %s\n", TTF_GetError()); return 1; }
  SDL_Window *win = gfx_open(SW, SH, shot != NULL, getenv("GRAIN_DESKTOP") != NULL);
  if (!win) { fprintf(stderr, "no OpenGL ES 2: exit 2\n"); return 2; }               /* launch.sh then starts the SDL-renderer build */
  fprintf(stderr, "video: %s, driver %s\n", gfx_info(), SDL_GetCurrentVideoDriver());
  SDL_ShowCursor(SDL_DISABLE);
  fnt[0] = TTF_OpenFont("font.ttf", 22); fnt[1] = TTF_OpenFont("font.ttf", 30); fnt[2] = TTF_OpenFont("font.ttf", 40);
  if (!fnt[0] || !fnt[1] || !fnt[2]) { fprintf(stderr, "font: %s\n", TTF_GetError()); return 1; }
  if (getenv("GRAIN_SS")) ss = clampf((float)atof(getenv("GRAIN_SS")), 0.5f, 2.0f);
  gfx_text_init(fnt[0], fnt[1], fnt[2]); scene_init();
  if (!prog_t) { fprintf(stderr, "terrain shader failed: exit 2\n"); return 2; }

  eng_init(); srand(SDL_GetTicks());
  eng_starter(recdir); bank_load();
  { int k = 0; for (int i = 0; i < NSLOT && k < NL; i++) if (sl[i].n) { L[k].slot = i; L[k].v[P_POS] = 0.2f + 0.2f * k; k++; } }
  L[0].v[P_DENS] = 14; L[1].v[P_PITCH] = 7; L[1].v[P_SIZE] = 220; L[2].v[P_PITCH] = 12; L[2].v[P_DENS] = 30; L[2].v[P_SPRAY] = 0.4f; L[3].v[P_SIZE] = 60; L[3].v[P_DENS] = 40; L[3].on = 0;
  if (!shot) state_load(statef);

  if (shot) {
    shotf = gfx_fbo(SW, SH, 0); gfx_output(&shotf);
    L[0].v[P_SCAN] = 0.1f; L[1].on = 1; L[0].v[P_LFOD] = 0.3f; L[3].on = 1;
    static float b[1600 * 2]; int frames = getenv("GRAIN_FRAMES") ? atoi(getenv("GRAIN_FRAMES")) : 90;
    for (int f = 0; f < frames; f++) {
      eng_render(b, 800, 2); now_t = f / 60.0f;
      L[0].v[P_POS] = 0.5f + 0.35f * sinf(f * 0.05f); L[0].v[P_SIZE] = 90 + 60 * sinf(f * 0.03f);
      draw(1 / 60.0f); g2_flush();
    }
    row = 3; if (getenv("GRAIN_SETUP")) { setup = 1; srow = 2; L[1].route = 103; L[2].route = 5; } draw(1 / 60.0f); g2_flush();
    { unsigned char *px = malloc(SW * SH * 4), *fl = malloc(SW * SH * 4);
      gl_BindFramebuffer(GL_FRAMEBUFFER, shotf.fbo); gl_PixelStorei(GL_PACK_ALIGNMENT, 1); gl_ReadPixels(0, 0, SW, SH, GL_RGBA, GL_UNSIGNED_BYTE, px);
      for (int y = 0; y < SH; y++) memcpy(fl + y * SW * 4, px + (SH - 1 - y) * SW * 4, SW * 4);
      SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(fl, SW, SH, 32, SW * 4, SDL_PIXELFORMAT_ABGR8888); SDL_SaveBMP(s, shot); }
    return 0;
  }

  aout_init(audio_render);
  setup_load(setupf);
  if (!aout_open(cfg.audio)) say("no sound: audio unavailable");
  routes_check();
  cap_open();
  midi_start(midi_cb);
  fx_start();
  Uint32 last = SDL_GetTicks();
  while (!quit) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) quit = 1;
      if (e.type == SDL_JOYBUTTONDOWN) fprintf(stderr, "button %d\n", e.jbutton.button);
    }
    Uint32 t = SDL_GetTicks(); float dt = (t - last) / 1000.0f; last = t; now_t = t / 1000.0f;
    if (dt > 0.1f) dt = 0.1f;
    poll_input();
    if (!rec_on && (pressed(B_L3) || ((held & B_SEL) && pressed(B_MENU)))) { setup = !setup; srow = 0; }
    else if (setup) setup_controls();
    else { aout_lock(); controls(dt); aout_unlock(); }
    aout_poll(cfg.audio);
    eng_energy *= expf(-dt * 6); fx_level = clampf(eng_energy / 12.0f, 0, 1);
    draw(dt); g2_flush();
    SDL_GL_SwapWindow(win);
    { static float fav; static int slow; fav += (dt * 1000 - fav) * 0.03f;               /* too slow: a coarser terrain mesh */
      if (fav > 25 && stride < 3 && ++slow > 90) { stride++; slow = 0; fprintf(stderr, "mesh stride %d (frame %.1f ms)\n", stride, fav); } else if (fav <= 25) slow = 0; }
  }
  rec_on = 0; if (cap) SDL_CloseAudioDevice(cap);
  midi_stop(); fx_stop(); aout_close();
  state_save(statef); setup_save(setupf);
  SDL_Quit();
  return 0;
}
