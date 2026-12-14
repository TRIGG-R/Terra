#include "fx.h"
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define LEDS "/sys/class/led_anim/"
#define NLED 22
static const char *EFF[] = {"effect_m", "effect_lr", "effect_rear", "effect_f1", "effect_f2", "effect_l", "effect_r"};
#define NEFF (int)(sizeof EFF / sizeof *EFF)
static char saved[NEFF][16], saved_enable[16];
static volatile int run;
static pthread_t th;
volatile float fx_level;

static void wr(const char *path, const char *s) { int f = open(path, O_WRONLY); if (f < 0) return; if (write(f, s, strlen(s)) < 0) {} close(f); }
static void rd(const char *path, char *o, int n) { int f = open(path, O_RDONLY); o[0] = 0; if (f < 0) return; int k = (int)read(f, o, n - 1); o[k > 0 ? k : 0] = 0; close(f); }
static void color(int r, int g, int b) {
  char s[NLED * 7 + 1];
  for (int i = 0; i < NLED; i++) snprintf(s + i * 7, 8, "%02X%02X%02X ", r, g, b);
  wr(LEDS "frame_hex", s);
}
static void *loop(void *u) {
  int last = -1;
  wr(LEDS "effect_enable", "0");
  while (run) {
    float l = fx_level; if (l > 1) l = 1; l = l * l;
    int r = (int)(255 * l), g = (int)(70 * l), b = (int)(12 * l), c = r << 16 | g << 8 | b;
    if (c != last) { color(r, g, b); last = c; }
    usleep(33000);
  }
  color(0, 0, 0); wr(LEDS "effect_enable", saved_enable[0] ? saved_enable : "1");
  for (int i = 0; i < NEFF; i++) if (saved[i][0]) { char p[80]; snprintf(p, sizeof p, LEDS "%s", EFF[i]); wr(p, saved[i]); }
  return NULL;
}
void fx_start(void) {
  rd(LEDS "effect_enable", saved_enable, sizeof saved_enable);
  for (int i = 0; i < NEFF; i++) { char p[80]; snprintf(p, sizeof p, LEDS "%s", EFF[i]); rd(p, saved[i], sizeof saved[i]); }
  run = 1; if (pthread_create(&th, NULL, loop, NULL)) run = 0;
}
void fx_stop(void) { if (!run) return; run = 0; pthread_join(th, NULL); }
