#include "aout.h"
#include "grain.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PERIOD 256
typedef struct { char name[48]; int card, ch; } Dev;
static Dev dev[8] = {{"system", -1, 2}};
static int ndev = 1, cur = 0, nch = 2;
static aout_render render;
static SDL_mutex *mx;
static SDL_AudioDeviceID sdl;

void aout_lock(void) { SDL_LockMutex(mx); }
void aout_unlock(void) { SDL_UnlockMutex(mx); }
void aout_init(aout_render cb) { render = cb; mx = SDL_CreateMutex(); }
int aout_count(void) { return ndev; }
const char *aout_dev(int i) { return dev[i].name; }
const char *aout_name(void) { return dev[cur].name; }
int aout_channels(void) { return nch; }

static void sdl_cb(void *u, Uint8 *s, int len) { aout_lock(); render((float *)s, len / 8, 2); aout_unlock(); }

#ifdef HAVE_ALSA
#include <alsa/asoundlib.h>
static SDL_Thread *th;
static SDL_atomic_t run, dead;
static snd_pcm_t *pcm;

static int probe(int card) {
  char n[24]; snprintf(n, sizeof n, "hw:%d,0", card);
  snd_pcm_t *h; if (snd_pcm_open(&h, n, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK) < 0) return 0;
  snd_pcm_hw_params_t *p; snd_pcm_hw_params_alloca(&p);
  unsigned c = 0;
  if (snd_pcm_hw_params_any(h, p) >= 0) snd_pcm_hw_params_get_channels_max(p, &c);
  snd_pcm_close(h);
  return c > AOUT_MAXCH ? AOUT_MAXCH : (int)c;
}
void aout_scan(void) {
  Dev now[8] = {{"system", -1, 2}}; int n = 1, card = -1;
  while (n < 8 && !snd_card_next(&card) && card >= 0) {
    char *name = NULL; if (snd_card_get_name(card, &name) < 0) continue;
    if (!strstr(name, "audiocodec")) {                       /* the internal chip goes through "system" */
      int ch = 0;
      for (int i = 1; i < ndev; i++) if (dev[i].card == card && !strcmp(dev[i].name, name)) ch = dev[i].ch;
      if (!ch) ch = probe(card);
      if (ch >= 2) { snprintf(now[n].name, sizeof now[n].name, "%s", name); now[n].card = card; now[n].ch = ch; n++; }
    }
    free(name);
  }
  char keep[48]; snprintf(keep, sizeof keep, "%s", dev[cur].name);
  memcpy(dev, now, sizeof now); ndev = n;
  int found = 0; for (int i = 0; i < n; i++) if (!strcmp(dev[i].name, keep)) { cur = i; found = 1; }
  if (!found) { cur = 0; SDL_AtomicSet(&dead, th != NULL); }
}
static int alsa_thread(void *u) {
  static float buf[PERIOD * AOUT_MAXCH];
  SDL_SetThreadPriority(SDL_THREAD_PRIORITY_TIME_CRITICAL);
  while (SDL_AtomicGet(&run)) {
    aout_lock(); render(buf, PERIOD, nch); aout_unlock();
    int done = 0;
    while (done < PERIOD && SDL_AtomicGet(&run)) {
      snd_pcm_sframes_t w = snd_pcm_writei(pcm, buf + done * nch, PERIOD - done);
      if (w == -EAGAIN) { snd_pcm_wait(pcm, 20); continue; }
      if (w < 0) { if (snd_pcm_recover(pcm, (int)w, 1) < 0) { SDL_AtomicSet(&dead, 1); return 0; } continue; }
      done += (int)w;
    }
  }
  return 0;
}
/* Elektron: the system leaves the card around -64 dB; we set 0 dB, the level is set by ear */
static void full_volume(int card) {
  char n[16]; snprintf(n, sizeof n, "hw:%d", card);
  snd_ctl_t *c; if (snd_ctl_open(&c, n, 0) < 0) return;
  snd_ctl_elem_info_t *info; snd_ctl_elem_info_alloca(&info);
  snd_ctl_elem_value_t *val; snd_ctl_elem_value_alloca(&val);
  snd_ctl_elem_info_set_interface(info, SND_CTL_ELEM_IFACE_MIXER);
  snd_ctl_elem_info_set_name(info, "PCM Playback Volume");
  if (snd_ctl_elem_info(c, info) >= 0) {
    snd_ctl_elem_value_set_interface(val, SND_CTL_ELEM_IFACE_MIXER);
    snd_ctl_elem_value_set_name(val, "PCM Playback Volume");
    long max = snd_ctl_elem_info_get_max(info);
    for (unsigned i = 0; i < snd_ctl_elem_info_get_count(info); i++) snd_ctl_elem_value_set_integer(val, i, max);
    if (snd_ctl_elem_write(c, val) < 0) fprintf(stderr, "volume: echec\n");
  }
  snd_ctl_close(c);
}
static int alsa_open(const Dev *d) {
  char n[24]; snprintf(n, sizeof n, "plughw:%d,0", d->card);    /* plughw converts format and sample rate */
  int e = snd_pcm_open(&pcm, n, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
  if (e >= 0) e = snd_pcm_set_params(pcm, SND_PCM_FORMAT_FLOAT_LE, SND_PCM_ACCESS_RW_INTERLEAVED, d->ch, SR, 1, 21000);
  if (e < 0) { fprintf(stderr, "audio %s: %s\n", d->name, snd_strerror(e)); if (pcm) snd_pcm_close(pcm); pcm = NULL; return 0; }
  if (strstr(d->name, "Elektron")) full_volume(d->card);
  nch = d->ch; SDL_AtomicSet(&dead, 0); SDL_AtomicSet(&run, 1);
  th = SDL_CreateThread(alsa_thread, "alsa", NULL);
  return th != NULL;
}
static void alsa_close(void) {
  if (th) { SDL_AtomicSet(&run, 0); SDL_WaitThread(th, NULL); th = NULL; }
  if (pcm) { snd_pcm_close(pcm); pcm = NULL; }
}
#else
void aout_scan(void) {}
static int alsa_open(const Dev *d) { return 0; }
static void alsa_close(void) {}
#endif

void aout_close(void) { alsa_close(); if (sdl) { SDL_CloseAudioDevice(sdl); sdl = 0; } }

int aout_open(const char *name) {
  aout_close(); aout_scan();
  int i = 0; for (int k = 1; k < ndev; k++) if (name && !strcmp(dev[k].name, name)) i = k;
  if (i && alsa_open(&dev[i])) { cur = i; fprintf(stderr, "audio: %s, %d canaux\n", dev[i].name, nch); return 1; }
  cur = 0; nch = 2;
  SDL_AudioSpec want = {0}, have;
  want.freq = SR; want.format = AUDIO_F32SYS; want.channels = 2; want.samples = PERIOD; want.callback = sdl_cb;
  sdl = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
  if (!sdl) { fprintf(stderr, "audio: %s\n", SDL_GetError()); return 0; }
  fprintf(stderr, "audio: %s %d Hz, %d trames\n", SDL_GetCurrentAudioDriver(), have.freq, have.samples);
  SDL_PauseAudioDevice(sdl, 0);
  return 1;
}
void aout_poll(const char *wanted) {
#ifdef HAVE_ALSA
  static Uint32 last; if (SDL_GetTicks() - last < 2000) return;
  last = SDL_GetTicks(); aout_scan();
  if (th && SDL_AtomicGet(&dead)) { aout_open(""); return; }          /* card removed */
  if (cur == 0 && !th && wanted[0]) for (int i = 1; i < ndev; i++) if (!strcmp(dev[i].name, wanted)) { aout_open(wanted); return; }
#endif
}
