/* GRAIN - granular engine: 4 layers, sample bank, delay + reverb. */
#pragma once
#include <stdint.h>
#define SR 48000
#define NL 4
#define MAXG 48
#define NSLOT 24
#define PKN 944
#define MAXREC (SR * 20)
#define TT 384          /* terrain columns: time */
#define TF 128          /* terrain rows: frequency bands */

enum { P_POS, P_SIZE, P_DENS, P_PITCH, P_SPRAY, P_SPREAD, P_SCAN, P_REV, P_CUT, P_LEVEL, P_LFOR, P_LFOD, P_LFOT, P_WIN, P_LOOP, P_KEYS, P_MCH, NP };
enum { G_DMIX, G_DTIME, G_DFB, G_RMIX, G_RDEC, G_MASTER, G_MIDI, G_MPEL, G_BEND, G_TONE, NG };

typedef struct { float *d; int n; char name[48]; float pk[PKN][2]; float sg[TT][TF]; int ver, live; } Slot;
typedef struct { int act, delay, age, len, slot, win; float pos, inc, gl, gr, amp, x0, st, pan, size; } Grain;
typedef struct { int key, ch; float vel, bend, press, slide; } Note;
typedef struct {
  float v[NP]; int slot, on;
  Note nt[16]; int nn;                     /* held MIDI notes */
  int route;                               /* 0 = main mix, 100+k = stereo pair k,k+1, k = mono output k */
  float test;                              /* seconds left of an audition burst */
  float bend, dmul, boost;                 /* live gestures, set by the interface */
  float eff, meter, gain, lph, ph, cd, ic[2][2];
  Grain g[MAXG];
} Layer;
typedef struct { float x, st, pan, amp, size; } GView;

extern Slot sl[NSLOT];
extern Layer L[NL];
extern float G[NG];
extern volatile float eng_peak, eng_energy;
extern volatile int eng_duck;

void eng_init(void);
void eng_midi(int status, int d1, int d2);                 /* MIDI channel message, lock held */
void eng_defaults(int k);
void eng_render(float *out, int frames, int nch);          /* audio thread, lock held */
void eng_slot_set(int i, float *d, int n, const char *name);   /* takes ownership of d; lock held */
void eng_slot_free(int i);
void eng_terrain_live(Slot *s, const float *d, int have, int total);   /* terrain of a recording in progress */
int eng_view(int k, GView *o, int max);                    /* grains of layer k that are sounding */
int eng_wav_load(const char *path, float **d, int *n);
int eng_wav_save(const char *path, const float *d, int n);
void eng_starter(const char *dir);                         /* writes the starter samples if the folder is empty */
