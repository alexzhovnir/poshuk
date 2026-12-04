#pragma once
#include <stdint.h>

typedef struct {
    const char *id;            /* same id as the app */
    const int8_t (*edge)[6];   /* wireframe: x1 y1 z1 x2 y2 z2, y goes down, z goes away */
    uint16_t edges;
    const int8_t (*icon)[4];   /* icon lines, 5 units = 1 px of a 24 px icon */
    uint16_t lines;
} model_t;

extern const model_t models[]; /* ends with id = NULL */
