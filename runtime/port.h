/* What the games and the launcher have in common: port settings and text */
#pragma once
#define SDL_MAIN_HANDLED
#include <SDL.h>

/* PORT.INI is shared by all games (settings.c) */
const char *port_dir(void);                                  /* its folder, UTF-8, with a separator at the end */
void port_get(const char *key, const char *def, char *out, size_t n);
int port_int(const char *key, int def);
void port_set(const char *key, const char *val);
void port_set_int(const char *key, int v);
int port_rate(int fps, int dir);                             /* next choice of the frame rate */
void port_rate_text(int fps, char *out, size_t n);
const char *port_rumble_text(int level);                     /* 0 to 3 */

void overlay_text(Uint32 *px, int pw, int ph, int x, int y, const char *s, Uint32 c); /* 8 x 16 per character */
