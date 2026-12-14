/* Audio output: "system" (SDL, stereo) or a multichannel USB card (direct ALSA). */
#pragma once
#define AOUT_MAXCH 16
typedef void (*aout_render)(float *out, int frames, int nch);    /* audio thread, lock held */
void aout_init(aout_render cb);
void aout_scan(void);                       /* rescans the connected cards */
int aout_count(void);                       /* at least 1: "system" */
const char *aout_dev(int i);
int aout_open(const char *name);            /* "" = system; falls back to system if missing. Do not hold the lock */
const char *aout_name(void);
int aout_channels(void);
void aout_poll(const char *wanted);         /* every frame: follows plug and unplug */
void aout_lock(void);
void aout_unlock(void);
void aout_close(void);
