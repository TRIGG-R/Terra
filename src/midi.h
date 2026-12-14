/* MIDI input: channel messages from every ALSA rawmidi port (USB, DIN adapters). */
#pragma once
typedef void (*midi_fn)(int status, int d1, int d2);
void midi_start(midi_fn fn);
void midi_stop(void);
int midi_ports(void);
const char *midi_port_name(int i);       /* card name of the i-th open port */
volatile int *midi_activity(void);       /* counter incremented on every message */
