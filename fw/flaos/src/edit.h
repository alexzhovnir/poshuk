#pragma once
/* Text editor that an app shows in its own canvas. The text is saved by itself. */
#include "lvgl.h"

void edit_start(lv_obj_t *view);                         /* when the app opens */
void edit_stop(void);                                    /* when the app closes: saves */
/* Empty name = new note, a name without a file = new file. Returns NULL or the reason in words. */
const char *edit_open(const char *dir, const char *name);
bool edit_on(void);                                      /* while true the app passes everything here */
const char *edit_name(void);                             /* file of the last text, may be empty */
void edit_draw(lv_layer_t *l);
void edit_key(lv_event_t *e);
void edit_click(int x, int y);
