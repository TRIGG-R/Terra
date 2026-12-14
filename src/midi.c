#include "midi.h"
#ifdef HAVE_ALSA
#include <alsa/asoundlib.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#define MAXP 8
static struct { snd_rawmidi_t *h; char name[32], card[48]; int run, need, n; unsigned char d[2]; } port[MAXP];
static volatile int running, nopen, activity;
static pthread_t th;
static midi_fn cb;

static void scan(void) {
  int card = -1;
  while (!snd_card_next(&card) && card >= 0) {
    char cn[16]; snprintf(cn, sizeof cn, "hw:%d", card);
    snd_ctl_t *ctl; if (snd_ctl_open(&ctl, cn, 0)) continue;
    int dev = -1;
    while (!snd_ctl_rawmidi_next_device(ctl, &dev) && dev >= 0) {
      char name[32]; snprintf(name, sizeof name, "hw:%d,%d", card, dev);
      int i, slot = -1;
      for (i = 0; i < MAXP; i++) { if (port[i].h && !strcmp(port[i].name, name)) break; if (!port[i].h && slot < 0) slot = i; }
      if (i < MAXP || slot < 0) continue;
      if (!snd_rawmidi_open(&port[slot].h, NULL, name, SND_RAWMIDI_NONBLOCK)) {
        strcpy(port[slot].name, name); port[slot].run = port[slot].need = port[slot].n = 0; nopen++;
        { char *cnm = NULL; if (snd_card_get_name(card, &cnm) >= 0) { snprintf(port[slot].card, sizeof port[slot].card, "%s", cnm); free(cnm); } else strcpy(port[slot].card, name); }
        fprintf(stderr, "midi in: %s\n", name);
        unsigned char b; snd_rawmidi_read(port[slot].h, &b, 1);
      } else port[slot].h = NULL;
    }
    snd_ctl_close(ctl);
  }
}
static void feed(int i, unsigned char b) {
  if (b >= 0xF8) return;                                   /* realtime */
  if (b >= 0xF0) { port[i].run = 0; port[i].need = 0; return; }   /* system / sysex */
  if (b & 0x80) { port[i].run = b; port[i].n = 0; int t = b & 0xF0; port[i].need = (t == 0xC0 || t == 0xD0) ? 1 : 2; return; }
  if (!port[i].run) return;
  port[i].d[port[i].n++] = b;
  if (port[i].n >= port[i].need) { cb(port[i].run, port[i].d[0], port[i].need > 1 ? port[i].d[1] : 0); activity++; port[i].n = 0; }
}
static void *loop(void *u) {
  int tick = 0;
  while (running) {
    if (tick++ % 1500 == 0) scan();
    for (int i = 0; i < MAXP; i++) {
      if (!port[i].h) continue;
      unsigned char b[64]; ssize_t n = snd_rawmidi_read(port[i].h, b, sizeof b);
      if (n < 0 && n != -EAGAIN) { snd_rawmidi_close(port[i].h); port[i].h = NULL; nopen--; continue; }
      for (ssize_t k = 0; k < n; k++) feed(i, b[k]);
    }
    usleep(1000);
  }
  return NULL;
}
void midi_start(midi_fn fn) { cb = fn; running = 1; if (pthread_create(&th, NULL, loop, NULL)) running = 0; }
void midi_stop(void) { if (!running) return; running = 0; pthread_join(th, NULL); for (int i = 0; i < MAXP; i++) if (port[i].h) { snd_rawmidi_close(port[i].h); port[i].h = NULL; } }
int midi_ports(void) { return nopen; }
const char *midi_port_name(int k) { for (int i = 0; i < MAXP; i++) if (port[i].h && !k--) return port[i].card; return ""; }
volatile int *midi_activity(void) { return &activity; }
#else
static volatile int activity;
void midi_start(midi_fn fn) { (void)fn; }
void midi_stop(void) {}
int midi_ports(void) { return 0; }
const char *midi_port_name(int k) { (void)k; return ""; }
volatile int *midi_activity(void) { return &activity; }
#endif
