/* RGB LEDs of the TrimUI following the grain activity (sysfs). */
#pragma once
extern volatile float fx_level;      /* 0..1, set by the interface */
void fx_start(void);
void fx_stop(void);                  /* gives the LEDs back to NextUI */
