#ifndef DSFL_SKIN_H
#define DSFL_SKIN_H

#include "gfx.h"

enum { SKIN_CLASSIC = 0, SKIN_DARK, SKIN_GAMEBOY, SKIN_CANDY, SKIN_MINE,
       SKIN_VAPOR, SKIN_SUNSET, SKIN_OCEAN, SKIN_MATRIX, SKIN_CHERRY, SKIN_COUNT };
enum { ROLE_BG = 0, ROLE_PANEL, ROLE_TEXT, ROLE_ACCENT, ROLE_STEPS, ROLE_METERS, ROLE_COUNT };

extern const char *const k_roleName[ROLE_COUNT];
#define SKIN_SWATCHES 32
extern const uint32_t k_swatch[SKIN_SWATCHES];

void skin_set(int id);
int skin_get(void);
int skin_is_light(void);
void skin_set_mine(int role, uint32_t rgb);
uint32_t skin_mine(int role);
void skin_copy_to_mine(int from);
Col skin_map(Col c);
int skin_apply(const Col *src, Col *dst, int n);

#endif
