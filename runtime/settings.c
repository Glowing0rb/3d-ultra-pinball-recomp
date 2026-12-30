/* Settings of the port. All games and the launcher share one PORT.INI. */
#include "port.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *load(const char *path)
{
    size_t n;
    return SDL_LoadFile(path, &n); /* ends with 0; NULL if there is none */
}
static void store(const char *path, const char *s)
{
    SDL_RWops *f = SDL_RWFromFile(path, "wb");
    if (!f) return;
    SDL_RWwrite(f, s, 1, strlen(s));
    SDL_RWclose(f);
}
static const char *ini(void)
{
    static char p[1200];
    if (!p[0]) snprintf(p, sizeof p, "%sPORT.INI", port_dir());
    return p;
}
const char *port_dir(void)
{
    static char dir[1100];
    if (dir[0]) return dir;
    const char *u = getenv("CN_USER");
    char *pref = u ? NULL : SDL_GetPrefPath("", "UltraPinballPorts");
    snprintf(dir, sizeof dir, u ? "%s/" : "%s", u ? u : pref ? pref : "./");
    SDL_free(pref);
    if (u) return dir;
    /* Before the launcher existed, each game had settings of its own: take over the first */
    static const char *const old[] = {"CreepNight", "UltraPinball", "LostContinent"};
    char *s = load(ini());
    for (int i = 0; i < 3 && !s; i++) {
        char p[1200];
        snprintf(p, sizeof p, "%s../%s/PORT.INI", dir, old[i]);
        if ((s = load(p))) store(ini(), s);
    }
    SDL_free(s);
    return dir;
}
/* The line with the key, NULL if there is none */
static char *find(char *b, const char *key)
{
    size_t n = strlen(key);
    for (char *p = b; p && *p; p += strspn(p, "\r\n")) {
        if (!SDL_strncasecmp(p, key, n) && p[n] == '=') return p;
        p += strcspn(p, "\r\n");
    }
    return NULL;
}
void port_get(const char *key, const char *def, char *out, size_t n)
{
    char *b = load(ini()), *p = find(b, key);
    if (p) p += strlen(key) + 1;
    if (p) snprintf(out, n, "%.*s", (int)strcspn(p, "\r\n"), p);
    else snprintf(out, n, "%s", def);
    SDL_free(b);
}
int port_int(const char *key, int def)
{
    char v[32];
    port_get(key, "", v, sizeof v);
    return v[0] ? atoi(v) : def;
}
void port_set(const char *key, const char *val)
{
    char *b = load(ini()), *p = find(b, key);
    size_t n = (b ? strlen(b) : 0) + strlen(key) + strlen(val) + 32;
    char *o = malloc(n);
    if (!o) return;
    if (p) snprintf(o, n, "%.*s%s=%s%s", (int)(p - b), b, key, val, p + strcspn(p, "\r\n"));
    else if (b && *b) snprintf(o, n, "%s%s%s=%s\r\n", b, b[strlen(b) - 1] == '\n' ? "" : "\r\n", key, val);
    else snprintf(o, n, "[Port]\r\n%s=%s\r\n", key, val);
    store(ini(), o);
    free(o);
    SDL_free(b);
}
void port_set_int(const char *key, int v)
{
    char b[16];
    snprintf(b, sizeof b, "%d", v);
    port_set(key, b);
}
int port_rate(int fps, int dir)
{
    static const int caps[] = {0, 60, 75, 90, 120, 144, 165, 240, -1};
    enum { N = sizeof caps / sizeof *caps };
    int i = 0; /* a cap of your own in PORT.INI continues with its neighbours */
    if (fps < 0) i = N - 1;
    else while (i < N - 2 && caps[i] < fps) i++;
    i = dir < 0 || caps[i] == fps || (i == N - 2 && caps[i] < fps) ? (i + dir + N) % N : i;
    return caps[i];
}
void port_rate_text(int fps, char *out, size_t n)
{
    if (fps > 0) snprintf(out, n, "up to %d fps", fps);
    else snprintf(out, n, "%s", fps ? "unlimited" : "original (40 fps)");
}
const char *port_rumble_text(int level)
{
    static const char *const t[] = {"off", "weak", "medium", "strong"};
    return t[level < 0 ? 0 : level > 3 ? 3 : level];
}
