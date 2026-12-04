#pragma once
/* What the expansion modules can do (docs/n1/modules.md). A part of the board: board_demo.c plays them all. */
#include <stdbool.h>
#include <stdint.h>

extern const char mod_note[];           /* shown under the module apps, empty for real modules */

typedef struct { double lat, lon; float height, speed; int satellites; } gps_t; /* m, km/h */
bool mod_gps(gps_t *g);                 /* false = the place is not known yet */

typedef struct { float value[6]; } sensors_t;   /* °C, %, mm Hg, lux, tilt to the side, tilt forward */
bool mod_sensors(sensors_t *s);

const char *mod_nfc(void);              /* kind and number of the card at the antenna, NULL = none */

typedef enum { IR_NEC, IR_SAMSUNG } ir_t;
bool mod_ir(ir_t protocol, uint8_t address, uint8_t command);

#define RADIO_MAX 200                   /* bytes in one message */
const char *mod_radio_name(void);       /* how the others see this device */
bool mod_radio_send(const char *text);
bool mod_radio_get(char text[RADIO_MAX + 1]);
