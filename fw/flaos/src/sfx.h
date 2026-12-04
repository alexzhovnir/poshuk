#pragma once
/* Simple game sounds */
void sfx(int delay, int freq, int slide, int ms, int volume); /* ms and Hz; slide = Hz per second; freq 0 = noise */
void sfx_run(void);                     /* call it often: sends what is due to the speaker */
void sfx_stop(void);
