/* Launcher: starts the games, builds them from the original files with build.py and changes the
 * settings that all games share. Everything works with mouse, keyboard and gamepad. */
#include "../runtime/port.h"
#include "system.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 640
#define H 400
#ifdef _WIN32
#define SYSTEM "windows"
#define EXE ".exe"
#elif defined __APPLE__
#define SYSTEM "macos"
#define EXE ""
#else
#define SYSTEM "linux"
#define EXE ""
#endif

enum { ORANGE = 0xffa020, SAND = 0xe0b060, WHITE = 0xffffff, GREY = 0x9098a8, DIM = 0x606878, YELLOW = 0xffe060, GREEN = 0x60e080, RED = 0xff7060 };

static const struct { const char *title, *year, *program, *sub, *data; Uint32 color; } games[] = {
    {"3-D Ultra Pinball", "1995", "ultrapinball", "ultrapinball/", "game-ultrapinball", 0x4090e0},
    {"Creep Night", "1996", "creepnight", "creepnight/", "game-creepnight", 0x9050c0},
    {"The Lost Continent", "1997", "lostcontinent", "lostcontinent/", "game-lostcontinent", 0x50a040},
    {"NASCAR Pinball", "1998", "nascar", "nascar/", "game-nascar", 0xe0c030},
    {"Thrillride", "2000", "thrillride", "thrillride/", "game-thrillride", 0xe06030},
};
#define NGAMES 5

static SDL_Window *win;
static SDL_Renderer *ren;
static SDL_Texture *tex, *big;
static Uint32 px[W * H];
static int running = 1, dirty = 1;

/* ---------------------------------------------------------------- Drawing */
static void rect(int x, int y, int w, int h, Uint32 c)
{
    for (int j = y < 0 ? 0 : y; j < y + h && j < H; j++) for (int i = x < 0 ? 0 : x; i < x + w && i < W; i++) px[j * W + i] = c;
}
static void frame(int x, int y, int w, int h, Uint32 c)
{
    rect(x, y, w, 1, c), rect(x, y + h - 1, w, 1, c), rect(x, y, 1, h, c), rect(x + w - 1, y, 1, h, c);
}
static void text(int x, int y, Uint32 c, const char *fmt, ...)
{
    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    overlay_text(px, W, H, x, y, b, c);
}
static int length(const char *s) { int n = 0; for (; *s; s++) n += (*s & 0xC0) != 0x80; return n; }
static void ball(int cx, int cy, int r, Uint32 c)
{
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++) {
            int d = x * x + y * y, hx = x + r / 3, hy = y + r / 3;
            if (d > r * r) continue;
            int l = 256 - 190 * d / (r * r) + (hx * hx + hy * hy < r * r / 10 ? 200 : 0);
            Uint32 o = 0;
            for (int s = 0; s < 24; s += 8) {
                int v = (int)(c >> s & 255) * l / 200;
                o |= (Uint32)(v > 255 ? 255 : v) << s;
            }
            px[(cy + y) * W + cx + x] = o;
        }
}

/* ---------------------------------------------------------------- Buttons: every page lists its own again for each image */
typedef struct { int id, x, y, w, h, value; } Button; /* value: left and right change it */
static Button bt[64];
static int nbt, sel, mx = -1, my = -1;
static void add(int id, int x, int y, int w, int h, int value)
{
    if (nbt < 64) bt[nbt++] = (Button){id, x, y, w, h, value};
}
static Button *button(int id)
{
    for (int i = 0; i < nbt; i++) if (bt[i].id == id) return &bt[i];
    return NULL;
}
static void push(int id, int x, int y, int w, const char *label)
{
    int s = sel == id;
    add(id, x, y, w, 24, 0);
    rect(x, y, w, 24, s ? 0x805010 : 0x303848);
    frame(x, y, w, 24, s ? YELLOW : 0x505a70);
    text(x + (w - 8 * length(label)) / 2, y + 4, WHITE, "%s", label);
}

/* ---------------------------------------------------------------- Pages */
enum { P_MAIN, P_FILES, P_CONFIRM, P_BUILD, P_SETTINGS, P_MESSAGE };
enum { B_PLAY = 100, B_SETUP = 200, B_ADD = 300, B_SETTINGS, B_QUIT, B_OK, B_BACK, B_CANCEL, B_OPTION = 400, B_FILE = 1000 };
static int page, back_to, setup_game = -1;
static int only_play; /* nothing to build with: show only the games that are there */
static char root[1024], base[1024], source[1024], message[1600], message_title[64];

static void go(int p, int select) { page = p, sel = select, dirty = 1; }
static void show_message(const char *title, const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    vsnprintf(message, sizeof message, fmt, a);
    va_end(a);
    snprintf(message_title, sizeof message_title, "%s", title);
    back_to = P_MAIN;
    go(P_MESSAGE, B_OK);
}

/* The program of a game: in dist/ of the project or next to the launcher */
static int find_game(int g, char *out, size_t n)
{
    static const char *const up[] = {"", "../", "../../", "dist/", "../dist/"};
    if (root[0]) {
        snprintf(out, n, "%sdist/%s" SYSTEM "/%s" EXE, root, games[g].sub, games[g].program);
        if (is_file(out)) return 1;
    }
    for (size_t i = 0; i < sizeof up / sizeof *up; i++) {
        snprintf(out, n, "%s%s%s" SYSTEM "/%s" EXE, base, up[i], games[g].sub, games[g].program);
        if (is_file(out)) return 1;
    }
    return 0;
}
static int find_data(int g, char *out, size_t n) /* imported files of an earlier build */
{
    snprintf(out, n, "%s%s", root, games[g].data);
    return root[0] && is_dir(out);
}

/* ---- Files */
typedef struct { char name[256]; int dir; } Entry;
static Entry *fe;
static int nfe, cfe, top_;
static char folder[1024]; /* empty: list of the drives */
#define ROWS 14
static void entry(const char *name, int dir)
{
    const char *e = strrchr(name, '.');
    if (!dir && (!e || (SDL_strcasecmp(e, ".iso") && SDL_strcasecmp(e, ".bin")))) return;
    if (strlen(name) >= sizeof fe->name || (!folder[0] && !is_dir(name))) return;
    if (nfe == cfe) {
        Entry *f = realloc(fe, (size_t)(cfe = cfe * 2 + 64) * sizeof *fe);
        if (!f) return;
        fe = f;
    }
    snprintf(fe[nfe].name, sizeof fe->name, "%s", name);
    fe[nfe++].dir = dir;
}
static int by_name(const void *a, const void *b)
{
    const Entry *x = a, *y = b;
    return x->dir != y->dir ? y->dir - x->dir : SDL_strcasecmp(x->name, y->name);
}
static void open_folder(const char *path)
{
    char p[1024];
    snprintf(p, sizeof p, "%s", path);
    for (char *c = p; *c; c++) if (*c == '\\') *c = '/';
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/' && p[n - 2] != ':') p[--n] = 0;
    snprintf(folder, sizeof folder, "%s", p);
    nfe = top_ = 0;
    if (folder[0]) list_dir(folder, entry);
    else list_roots(entry);
    if (folder[0]) qsort(fe, (size_t)nfe, sizeof *fe, by_name);
    go(P_FILES, B_FILE);
}
static void parent_folder(void)
{
    char p[1024], *s;
    snprintf(p, sizeof p, "%s", folder);
    size_t n = strlen(p);
    if (!strcmp(p, "/") || (n <= 3 && n > 1 && p[1] == ':')) p[0] = 0;
    else if ((s = strrchr(p, '/'))) s[s == p || s[-1] == ':'] = 0;
    else p[0] = 0;
    open_folder(p);
}
/* Row 0: up, row 1: use this folder, then the entries */
static int rows(void) { return folder[0] ? nfe + 2 : nfe; }
static void choose(const char *path)
{
    snprintf(source, sizeof source, "%s", path);
    go(P_CONFIRM, B_OK);
}
static void row(int i)
{
    char p[1300];
    if (folder[0]) {
        if (i == 0) { parent_folder(); return; }
        if (i == 1) { port_set("LastFolder", folder); choose(folder); return; }
        i -= 2;
    }
    if (i >= nfe) return;
    if (folder[0]) snprintf(p, sizeof p, "%s%s%s", folder, folder[strlen(folder) - 1] == '/' ? "" : "/", fe[i].name);
    else snprintf(p, sizeof p, "%s", fe[i].name);
    if (strlen(p) >= sizeof source) return;
    if (fe[i].dir) open_folder(p);
    else port_set("LastFolder", folder), choose(p);
}
static void start_files(void)
{
    char p[1024];
    if (!root[0]) {
        show_message("Building is not possible here", "The launcher did not find build.py. To build games from the original files, keep the launcher inside the project folder (dist/launcher/" SYSTEM "/) or copy it there. Games that are already built can be started from anywhere.");
        return;
    }
    port_get("LastFolder", "", p, sizeof p);
    if (!p[0] || !is_dir(p)) snprintf(p, sizeof p, "%s", root);
    open_folder(p);
}

/* ---- Building */
#define KEEP 400
static char lines_[KEEP][160];
static int nlines, cancelled, built_ok;
static char partial[1024], step_[64];
static float part;
static Uint32 started, ended;
static SDL_RWops *build_log;
static const char *const pythons[][2] = {
#ifdef _WIN32
    {"py", "-3"}, {"python", NULL}, {"python3", NULL},
#else
    {"python3", NULL}, {"python", NULL},
#endif
};
static int python(void) /* index of a usable one; the aliases of the Windows store fail here */
{
    for (int i = 0; i < (int)(sizeof pythons / sizeof *pythons); i++) {
        const char *a[8];
        int n = 0, code = 1;
        a[n++] = pythons[i][0];
        if (pythons[i][1]) a[n++] = pythons[i][1];
        a[n++] = "-c", a[n++] = "import sys; sys.exit(sys.version_info < (3, 9))", a[n] = NULL;
        if (!proc_start(a, NULL, 1)) continue;
        Uint32 t = SDL_GetTicks();
        while (!proc_done(&code) && SDL_GetTicks() - t < 10000) SDL_Delay(10);
        if (!code) return i;
        proc_kill();
        for (int k = 0; k < 100 && !proc_done(&code); k++) SDL_Delay(10);
    }
    return -1;
}
static void line(const char *s)
{
    if (s[0] == '@') { part = (float)atof(s + 1); return; }
    if (build_log) SDL_RWwrite(build_log, s, 1, strlen(s)), SDL_RWwrite(build_log, "\n", 1, 1);
    if (s[0] >= '1' && s[0] <= '4' && s[1] == '/') snprintf(step_, sizeof step_, "%s", s), part = 0;
    /* The files decide which game it was, not the button */
    if (strstr(s, "done:")) for (int g = 0; g < NGAMES; g++) {
        size_t a = strlen(s), b = strlen(games[g].program) + strlen(EXE);
        if (a > b && (s[a - b - 1] == '/' || s[a - b - 1] == '\\') && !strncmp(s + a - b, games[g].program, strlen(games[g].program))) setup_game = g;
    }
    if (nlines == KEEP) memmove(lines_[0], lines_[1], sizeof lines_ - sizeof lines_[0]), nlines--;
    snprintf(lines_[nlines++], sizeof lines_[0], "%s", s);
}
static void feed(void)
{
    char b[4096];
    int n;
    while ((n = proc_read(b, sizeof b)) > 0) {
        dirty = 1;
        for (int i = 0; i < n; i++) {
            size_t l = strlen(partial);
            if (b[i] == '\n' || l + 1 == sizeof partial) line(partial), partial[0] = 0;
            else if (b[i] != '\r' && b[i]) partial[l] = b[i], partial[l + 1] = 0;
        }
    }
}
static void build(void)
{
    int p = python();
    if (p < 0) {
        show_message("Python is missing", "Building needs Python 3.9 or newer. "
#ifdef _WIN32
            "Get it from python.org or the Microsoft Store, then try again."
#elif defined __APPLE__
            "Get it from python.org, then try again."
#else
            "Install the package python3 of your system, then try again."
#endif
            " Games that are already built do not need it.");
        return;
    }
    const char *a[12];
    char script[1100], logp[1200];
    int n = 0;
    snprintf(script, sizeof script, "%sbuild.py", root);
    a[n++] = pythons[p][0];
    if (pythons[p][1]) a[n++] = pythons[p][1];
    a[n++] = "-u", a[n++] = script, a[n++] = "--progress", a[n++] = "--target", a[n++] = SYSTEM, a[n++] = "--", a[n++] = source, a[n] = NULL;
    SDL_setenv("PYTHONUNBUFFERED", "1", 1);
    setup_game = -1;
    nlines = cancelled = built_ok = 0, part = 0, partial[0] = 0, ended = 0;
    snprintf(step_, sizeof step_, "Starting");
    snprintf(logp, sizeof logp, "%sbuild.log", port_dir());
    build_log = SDL_RWFromFile(logp, "wb");
    if (!proc_start(a, root, 1)) { show_message("Building failed", "Python could not be started."); return; }
    started = SDL_GetTicks();
    go(P_BUILD, B_CANCEL);
}
static void poll_build(void)
{
    int code = 1;
    if (page != P_BUILD || ended) return;
    if ((SDL_GetTicks() - started) % 500 < 20) dirty = 1; /* elapsed time */
    int done = proc_done(&code);
    feed();
    if (!done) return;
    if (partial[0]) line(partial), partial[0] = 0;
    if (build_log) SDL_RWclose(build_log);
    build_log = NULL;
    ended = SDL_GetTicks();
    built_ok = !code && !cancelled;
    go(P_BUILD, built_ok && setup_game >= 0 ? B_PLAY + setup_game : B_BACK);
}

/* ---- Playing */
static int playing = -1;
static void play(int g)
{
    char p[1300], dir[1300];
    const char *a[] = {p, NULL};
    if (!find_game(g, p, sizeof p)) return;
    snprintf(dir, sizeof dir, "%s", p);
    *strrchr(dir, '/') = 0;
    if (!proc_start(a, dir, 0)) { show_message("Start failed", "The game could not be started: %s", p); return; }
    playing = g;
    SDL_HideWindow(win);
}
static void poll_play(void)
{
    int code = 1;
    if (playing < 0 || !proc_done(&code)) return;
    int g = playing;
    playing = -1;
    SDL_ShowWindow(win);
    SDL_RaiseWindow(win);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_KEYDOWN, SDL_CONTROLLERBUTTONUP); /* meant for the game */
    go(P_MAIN, B_PLAY + g);
    if (code) show_message("The game ended with an error", "%s stopped with code %d. Its log.txt, next to the saved games, tells more.", games[g].title, code);
}

/* ---- Settings */
static const struct { const char *key, *label; int def; const char *help[2]; } options[] = {
    {"FrameRate", "Frame rate", 0, {"Higher frame rates smooth the movement of the balls.", "Original: 40 images per second, 90 in NASCAR and Thrillride."}},
    {"VSync", "VSync", 0, {"Waits for the screen, against torn images.", "Only together with a higher frame rate."}},
    {"FramePhysics", "Physics per image", 0, {"Flippers and balls react without delay, with a higher frame rate.", "Not needed in NASCAR Pinball and Thrillride."}},
    {"Widescreen", "Widescreen", 0, {"Creep Night, Ultra Pinball: scores on the table, not below it.", "Other games: the picture continues at the sides."}},
    {"Fullscreen", "Fullscreen", 1, {"Start the games in fullscreen. F11 changes it while playing.", ""}},
    {"Smooth", "Smooth scaling", 1, {"Even pixels at every window size.", "Off: sharp, but pixels can differ in size."}},
    {"Vibration", "Vibration", 0, {"The gamepad reacts to flippers, bumpers, hits and nudging.", ""}},
};
#define NOPT ((int)(sizeof options / sizeof *options))
/* Lets the new strength be felt */
static void shake(int level)
{
    Uint16 k = (Uint16)(level == 3 ? 39000 : level * 13000);
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        SDL_GameController *c = SDL_IsGameController(i) ? SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i)) : NULL;
        if (c) SDL_GameControllerRumble(c, k, k, 150);
    }
}
static void change(int i, int d)
{
    int v = port_int(options[i].key, options[i].def);
    int rumble = !strcmp(options[i].key, "Vibration");
    port_set_int(options[i].key, rumble ? (v + d + 4) & 3 : i ? !v : port_rate(v, d));
    if (rumble) shake((v + d + 4) & 3);
    dirty = 1;
}

/* ---------------------------------------------------------------- Input */
static void press(int id, int d)
{
    char p[1100], q[1300];
    dirty = 1;
    if (id >= B_FILE) row(id - B_FILE);
    else if (id >= B_OPTION) change(id - B_OPTION, d ? d : 1);
    else if (id >= B_PLAY && id < B_PLAY + NGAMES) play(id - B_PLAY);
    else if (id >= B_SETUP && id < B_SETUP + NGAMES) {
        setup_game = id - B_SETUP;
        if (find_data(setup_game, p, sizeof p) && find_game(setup_game, q, sizeof q)) choose(p);
        else start_files();
    } else if (id == B_ADD) setup_game = -1, start_files();
    else if (id == B_SETTINGS) go(P_SETTINGS, B_OPTION);
    else if (id == B_QUIT) running = 0;
    else if (id == B_CANCEL) cancelled = 1, proc_kill();
    else if (id == B_OK && page == P_CONFIRM) build();
    else if (id == B_OK || id == B_BACK) go(page == P_MESSAGE ? back_to : P_MAIN, B_PLAY);
}
static void escape(void)
{
    if (page == P_BUILD && !ended) return; /* not by accident: there is a button */
    if (page == P_FILES && folder[0]) parent_folder();
    else if (page != P_MAIN) go(P_MAIN, page == P_SETTINGS ? B_SETTINGS : B_PLAY);
}
static int gap(int a, int la, int b, int lb) { return a + la < b ? b - a - la : b + lb < a ? a - b - lb : 0; }
static void move(int dx, int dy)
{
    Button *s = button(sel), *best = NULL;
    dirty = 1;
    if (!s) return;
    if (dx && s->value) { press(s->id, dx); return; }
    if (dy && page == P_FILES && sel >= B_FILE) { /* the list is longer than the screen */
        int i = sel - B_FILE + dy;
        if (i >= 0 && i < rows()) {
            sel = B_FILE + i;
            if (i < top_) top_ = i;
            if (i >= top_ + ROWS) top_ = i - ROWS + 1;
            return;
        }
    }
    int min = 1 << 30;
    for (int i = 0; i < nbt; i++) {
        Button *t = &bt[i];
        int x = t->x + t->w / 2 - s->x - s->w / 2, y = t->y + t->h / 2 - s->y - s->h / 2;
        int ahead = dx ? x * dx : y * dy, side = abs(dx ? y : x), off = dx ? gap(s->y, s->h, t->y, t->h) : gap(s->x, s->w, t->x, t->w);
        if (t == s || ahead < 8 || (dx && off)) continue;
        int score = ahead + 2 * off + side / 4;
        if (score < min) min = score, best = t;
    }
    if (best) sel = best->id;
}
static void scroll(int d)
{
    int max = rows() - ROWS;
    if (page != P_FILES) return;
    top_ += d;
    if (top_ > max) top_ = max;
    if (top_ < 0) top_ = 0;
    if (sel >= B_FILE) sel = B_FILE + SDL_clamp(sel - B_FILE, top_, top_ + ROWS - 1);
    dirty = 1;
}
static SDL_Rect dest(void)
{
    int w, h;
    SDL_GetRendererOutputSize(ren, &w, &h);
    SDL_Rect r = {0, 0, w, w * H / W};
    if (r.h > h) r.h = h, r.w = h * W / H;
    r.x = (w - r.w) / 2, r.y = (h - r.h) / 2;
    return r;
}
static void pointer(int x, int y)
{
    int w, h, ow, oh;
    SDL_GetWindowSize(win, &w, &h);
    SDL_GetRendererOutputSize(ren, &ow, &oh);
    SDL_Rect r = dest();
    if (!w || !h || !r.w || !r.h) return;
    mx = (x * ow / w - r.x) * W / r.w, my = (y * oh / h - r.y) * H / r.h;
    for (int i = 0; i < nbt; i++)
        if (mx >= bt[i].x && mx < bt[i].x + bt[i].w && my >= bt[i].y && my < bt[i].y + bt[i].h && sel != bt[i].id) sel = bt[i].id, dirty = 1;
}
static int inside(int id)
{
    Button *b = button(id);
    return b && mx >= b->x && mx < b->x + b->w && my >= b->y && my < b->y + b->h;
}
static void fullscreen(void)
{
    SDL_SetWindowFullscreen(win, SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
}
static int stick_x, stick_y;
static void event(const SDL_Event *e)
{
    if (e->type == SDL_CONTROLLERDEVICEADDED) SDL_GameControllerOpen(e->cdevice.which);
    if (playing >= 0) return;
    switch (e->type) {
    case SDL_QUIT: running = 0; break;
    case SDL_WINDOWEVENT: dirty = 1; break;
    case SDL_MOUSEMOTION: pointer(e->motion.x, e->motion.y); break;
    case SDL_MOUSEBUTTONDOWN:
        pointer(e->button.x, e->button.y);
        if (e->button.button == SDL_BUTTON_LEFT && inside(sel)) press(sel, button(sel)->value && mx > 230 && mx < 320 ? -1 : 1);
        break;
    case SDL_MOUSEWHEEL: scroll(-3 * e->wheel.y); break;
    case SDL_DROPFILE:
        if (page != P_BUILD || ended) {
            if (!root[0]) start_files(); /* explains why not */
            else if (strlen(e->drop.file) < sizeof source) choose(e->drop.file);
        }
        SDL_free(e->drop.file);
        break;
    case SDL_KEYDOWN:
        switch (e->key.keysym.sym) {
        case SDLK_LEFT: move(-1, 0); break;
        case SDLK_RIGHT: move(1, 0); break;
        case SDLK_UP: move(0, -1); break;
        case SDLK_DOWN: move(0, 1); break;
        case SDLK_PAGEUP: scroll(-ROWS); break;
        case SDLK_PAGEDOWN: scroll(ROWS); break;
        case SDLK_F11: fullscreen(); break;
        case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE:
            if (e->key.repeat) break;
            if (e->key.keysym.mod & KMOD_ALT) fullscreen();
            else if (button(sel)) press(sel, 0);
            break;
        case SDLK_ESCAPE: case SDLK_BACKSPACE: if (!e->key.repeat) escape(); break;
        }
        break;
    case SDL_CONTROLLERBUTTONDOWN:
        switch (e->cbutton.button) {
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: move(-1, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: move(1, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP: move(0, -1); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: move(0, 1); break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: scroll(-ROWS); break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: scroll(ROWS); break;
        case SDL_CONTROLLER_BUTTON_A: case SDL_CONTROLLER_BUTTON_START: if (button(sel)) press(sel, 0); break;
        case SDL_CONTROLLER_BUTTON_B: case SDL_CONTROLLER_BUTTON_BACK: escape(); break;
        }
        break;
    case SDL_CONTROLLERAXISMOTION: {
        int v = e->caxis.value, *s = e->caxis.axis == SDL_CONTROLLER_AXIS_LEFTX ? &stick_x : e->caxis.axis == SDL_CONTROLLER_AXIS_LEFTY ? &stick_y : NULL;
        if (s) *s = abs(v) > (*s ? 12000 : 18000) ? (v > 0 ? 1 : -1) : 0;
        break;
    }
    }
}
/* A held stick or D-pad repeats */
static void repeat(void)
{
    static int ox, oy, was_stick;
    static Uint32 next;
    int x = stick_x, y = stick_y, stick = x || y;
    for (int i = 0; i < SDL_NumJoysticks() && !stick; i++) {
        SDL_GameController *c = SDL_IsGameController(i) ? SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i)) : NULL;
        if (!c) continue;
        x += SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) - SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        y += SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_DOWN) - SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_UP);
    }
    if (x && y) y = 0;
    Uint32 t = SDL_GetTicks();
    if (x != ox || y != oy || stick != was_stick) {
        ox = x, oy = y, was_stick = stick, next = t + 400;
        if (stick) move(x, y); /* the D-pad has already moved with its event */
    } else if ((x || y) && SDL_TICKS_PASSED(t, next)) next = t + 90, move(x, y);
}

/* ---------------------------------------------------------------- Pages: drawing */
static int paragraph(int x, int y, int cols, Uint32 c, const char *s)
{
    while (*s) {
        int n = 0, cut = 0;
        const char *p = s;
        while (*p && *p != '\n' && n < cols) { if (*p == ' ') cut = (int)(p - s); p++; while ((*p & 0xC0) == 0x80) p++; n++; }
        int len = (int)(p - s);
        if (*p && *p != '\n' && *p != ' ' && cut) len = cut;
        text(x, y, c, "%.*s", len, s);
        y += 19, s += len;
        while (*s == ' ') s++;
        if (*s == '\n') s++;
    }
    return y;
}
/* The end of a path says more than its start */
static void path_text(int x, int y, int cols, Uint32 c, const char *s)
{
    int n = length(s), cut = n > cols ? n - cols + 3 : 0;
    const char *p = s;
    for (int i = 0; i < cut; i++) { p++; while ((*p & 0xC0) == 0x80) p++; }
    text(x, y, c, "%s%s", cut ? "..." : "", p);
}
static void draw(void)
{
    char p[1300], v[40];
    int list[NGAMES], n = 0;
    for (int y = 0; y < H; y++) rect(0, y, W, 1, (Uint32)(16 + y * 14 / H) << 16 | (Uint32)(20 + y * 16 / H) << 8 | (Uint32)(36 + y * 28 / H));
    nbt = 0;
    const char *hint = "Arrows/D-pad: select   Enter/A: OK   Esc/B: back   F11: fullscreen";
    switch (page) {
    case P_MAIN:
        text(24, 16, ORANGE, "3-D Ultra Pinball - Launcher");
        for (int g = 0; g < NGAMES; g++) if (!only_play || find_game(g, p, sizeof p)) list[n++] = g;
        for (int i = 0; i < n; i++) {
            int g = list[i], have = find_game(g, p, sizeof p), step = n <= 3 ? 88 : 264 / n, h = step - (n <= 3 ? 12 : 6), y = 48 + i * step;
            rect(24, y, W - 48, h, 0x202838);
            frame(24, y, W - 48, h, 0x404a60);
            ball(66, y + h / 2, h > 60 ? 26 : h / 2 - 4, have ? games[g].color : 0x505868);
            text(112, y + h / 2 - 19, have ? WHITE : GREY, "%s", games[g].title);
            text(112, y + h / 2 + 2, have ? GREEN : DIM, only_play ? "%s" : have ? "%s   ready to play" : "%s   not set up yet", games[g].year);
            if (only_play) push(B_PLAY + g, 460, y + h / 2 - 12, 136, "Play");
            else if (have) {
                push(B_PLAY + g, 376, y + h / 2 - 12, 104, "Play");
                push(B_SETUP + g, 492, y + h / 2 - 12, 104, "Rebuild");
            } else push(B_SETUP + g, 376, y + h / 2 - 12, 220, "Choose original files...");
        }
        if (!n) paragraph(24, 64, 74, WHITE, "There are no games next to the launcher. To build games from the original files, keep the launcher in the project folder with build.py.");
        if (!only_play) push(B_ADD, 24, 324, 220, "Add from CD image...");
        push(B_SETTINGS, only_play ? 24 : 256, 324, 220, "Settings for all games");
        push(B_QUIT, 488, 324, 128, "Quit");
        if (!button(sel) && nbt) { /* the first game */
            sel = bt[0].id, dirty = 1;
            draw();
            return;
        }
        break;
    case P_FILES: {
        text(24, 16, ORANGE, "Choose the CD image (.iso, .bin) or the folder of the game");
        path_text(24, 38, 74, SAND, folder[0] ? folder : "Places");
        int n = rows();
        rect(24, 60, W - 48, ROWS * 19 + 6, 0x181e2c);
        for (int i = top_; i < n && i < top_ + ROWS; i++) {
            int y = 63 + (i - top_) * 19, k = folder[0] ? i - 2 : i, s = sel == B_FILE + i;
            add(B_FILE + i, 26, y, W - 58, 19, 0);
            if (s) rect(26, y, W - 58, 19, 0x805010);
            if (k == -2) text(32, y + 1, WHITE, "..  (up)");
            else if (k == -1) text(32, y + 1, YELLOW, "Use this folder (installed game or files from the CD)");
            else text(32, y + 1, fe[k].dir ? SAND : WHITE, fe[k].dir && folder[0] ? "%.68s/" : "%.68s", fe[k].name);
        }
        if (n > ROWS) rect(W - 30, 62 + top_ * (ROWS * 19) / n, 4, ROWS * ROWS * 19 / n, 0x707c94);
        push(B_BACK, 24, 340, 104, "Cancel");
        text(144, 344, GREY, "You can also drop a file or folder on this window.");
        break;
    }
    case P_CONFIRM: {
        text(24, 16, ORANGE, "Build a game from the original files");
        text(24, 48, GREY, "Source");
        path_text(24, 68, 74, WHITE, source);
        int y = paragraph(24, 104, 74, WHITE,
            "The launcher finds out which game this is, translates its program and builds it for this computer. This can take a few minutes.\n"
            "The first time, the compiler and other tools are downloaded from the internet, up to 150 MB. Every download is checked against a fixed checksum.\n"
            "The original files are only read. The result contains parts of the game, so please do not pass it on.");
        push(B_OK, 24, y + 14, 160, "Start");
        push(B_BACK, 196, y + 14, 160, "Cancel");
        break;
    }
    case P_BUILD: {
        Uint32 s = ((ended ? ended : SDL_GetTicks()) - started) / 1000;
        text(24, 16, ORANGE, !ended ? "Building..." : built_ok ? "Done" : cancelled ? "Cancelled" : "Building failed");
        text(W - 24 - 40, 16, GREY, "%2u:%02u", s / 60, s % 60);
        int at = step_[1] == '/' ? step_[0] - '1' : 0;
        if (built_ok) at = 4;
        for (int i = 0; i < 4; i++) {
            float f = i < at ? 1 : i > at || ended ? 0 : part;
            rect(24 + i * 149, 44, 145, 10, 0x181e2c);
            rect(24 + i * 149, 44, (int)(145 * f), 10, ORANGE);
        }
        text(24, 62, WHITE, "%s", built_ok ? (setup_game >= 0 ? games[setup_game].title : "The game is ready.") : step_);
        rect(24, 88, W - 48, 236, 0x181e2c);
        /* the last lines that fit, long ones wrapped */
        int show = 0, used = 0;
        while (show < nlines) {
            int need = (paragraph(0, -9999, 72, 0, lines_[nlines - 1 - show]) + 9999) / 19; /* only counts */
            if (used + (need ? need : 1) > 12) break;
            used += need ? need : 1, show++;
        }
        for (int i = nlines - show, y = 92; i < nlines; i++) {
            int n = length(lines_[i]), bad = !strncmp(lines_[i], "ERROR", 5);
            if (n <= 72) text(32, y, bad ? RED : GREY, "%s", lines_[i]), y += 19;
            else y = paragraph(32, y, 72, bad ? RED : GREY, lines_[i]);
        }
        if (!ended) push(B_CANCEL, 24, 336, 160, cancelled ? "Stopping..." : "Cancel");
        else {
            if (built_ok && setup_game >= 0) push(B_PLAY + setup_game, 24, 336, 160, "Play now");
            push(B_BACK, built_ok && setup_game >= 0 ? 196 : 24, 336, 160, "Back");
            if (!built_ok && !cancelled) text(200, 340, GREY, "The whole output is in build.log.");
        }
        break;
    }
    case P_SETTINGS: {
        int fps = port_int("FrameRate", 0);
        text(24, 16, ORANGE, "Settings for all games");
        for (int i = 0; i < NOPT; i++) {
            int y = 54 + i * 28, s = sel == B_OPTION + i, val = port_int(options[i].key, options[i].def);
            add(B_OPTION + i, 24, y, W - 48, 26, 1);
            if (s) rect(24, y, W - 48, 26, 0x805010);
            text(36, y + 5, (i == 1 || i == 2) && !fps ? DIM : WHITE, "%s", options[i].label);
            if (!strcmp(options[i].key, "Vibration")) snprintf(v, sizeof v, "%s", port_rumble_text(val));
            else if (i) snprintf(v, sizeof v, "%s", val ? "on" : "off");
            else port_rate_text(val, v, sizeof v);
            text(236, y + 5, SAND, "<");
            text(320 - 4 * length(v), y + 5, WHITE, "%s", v);
            text(396, y + 5, SAND, ">");
        }
        if (sel >= B_OPTION && sel < B_OPTION + NOPT) for (int k = 0; k < 2; k++) text(36, 258 + k * 19, GREY, "%s", options[sel - B_OPTION].help[k]);
        push(B_BACK, 24, 324, 160, "Back");
        text(200, 328, GREY, "Also in each game: F10 / Start, Display options");
        break;
    }
    case P_MESSAGE:
        text(24, 16, ORANGE, "%s", message_title);
        push(B_OK, 24, paragraph(24, 56, 74, WHITE, message) + 14, 160, "OK");
        break;
    }
    text(24, H - 28, DIM, "%s", hint);
    if (!button(sel) && nbt) { /* e.g. the game of the old selection is not set up */
        sel = bt[0].id;
        draw();
    }
}
static void present(void)
{
    SDL_Rect r = dest();
    draw();
    SDL_UpdateTexture(tex, NULL, px, W * 4);
    if (big) {
        SDL_SetRenderTarget(ren, big);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_SetRenderTarget(ren, NULL);
    }
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, big ? big : tex, NULL, &r);
    SDL_RenderPresent(ren);
}

/* ---------------------------------------------------------------- Script test
 * CN_SCRIPT=file, lines: <ms> key <name> | pad <button> | click <x> <y> | drop <path> | shot <bmp> | wait (until a build has ended) | quit */
static void script(void)
{
    static SDL_RWops *f;
    static char l[600];
    static int init;
    static Uint32 off;
    if (!init) draw(), init = 1, f = getenv("CN_SCRIPT") ? SDL_RWFromFile(getenv("CN_SCRIPT"), "rb") : NULL;
    while (f && playing < 0) {
        if (!l[0]) {
            int n = 0;
            char c;
            while (SDL_RWread(f, &c, 1, 1) == 1 && c != '\n') if (n < (int)sizeof l - 1 && c != '\r') l[n++] = c;
            l[n] = 0;
            if (!n) { SDL_RWclose(f); f = NULL; return; }
        }
        unsigned t;
        char cmd[16], a[512] = "";
        if (sscanf(l, "%u %15s %511[^\n]", &t, cmd, a) < 2) { l[0] = 0; continue; }
        if (SDL_GetTicks() - off < t) return;
        if (!strcmp(cmd, "wait")) {
            if (page == P_BUILD && !ended) return;
            off = SDL_GetTicks() - t;
        }
        l[0] = 0;
        SDL_Event e = {0};
        if (!strcmp(cmd, "key")) e.type = SDL_KEYDOWN, e.key.keysym.sym = SDL_GetKeyFromName(a), event(&e);
        else if (!strcmp(cmd, "pad")) e.type = SDL_CONTROLLERBUTTONDOWN, e.cbutton.button = (Uint8)atoi(a), event(&e);
        else if (!strcmp(cmd, "drop")) e.type = SDL_DROPFILE, e.drop.file = SDL_strdup(a), event(&e);
        else if (!strcmp(cmd, "click")) {
            SDL_Rect r = dest();
            int x = 0, y = 0;
            sscanf(a, "%d %d", &x, &y);
            e.type = SDL_MOUSEBUTTONDOWN, e.button.button = SDL_BUTTON_LEFT, e.button.x = r.x + x * r.w / W + 1, e.button.y = r.y + y * r.h / H + 1, event(&e);
        } else if (!strcmp(cmd, "shot")) {
            draw();
            SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(px, W, H, 32, W * 4, SDL_PIXELFORMAT_RGB888);
            SDL_SaveBMP(s, a);
            SDL_FreeSurface(s);
        } else if (!strcmp(cmd, "quit")) running = 0;
        draw(); /* the buttons of the new page */
    }
}

int main(int argc, char **argv)
{
    (void)argc, (void)argv;
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Launcher", SDL_GetError(), NULL);
        return 1;
    }
    char *b = SDL_GetBasePath();
    snprintf(base, sizeof base, "%s", b ? b : "./");
    SDL_free(b);
    for (char *c = base; *c; c++) if (*c == '\\') *c = '/';
    /* The project folder is one of the folders above */
    char mark[1100];
    snprintf(mark, sizeof mark, "%splay-only", base); /* written by bundle.py */
    snprintf(root, sizeof root, "%s", is_file(mark) ? "" : base);
    for (int i = 0; i < 5 && root[0]; i++) {
        char p[1100];
        snprintf(p, sizeof p, "%sbuild.py", root);
        if (is_file(p)) break;
        size_t n = strlen(root);
        if (n) root[n - 1] = 0;
        char *s = i < 4 ? strrchr(root, '/') : NULL;
        if (s) s[1] = 0; else root[0] = 0;
    }
    only_play = !root[0];

    SDL_DisplayMode dm;
    int k = 1;
    if (!SDL_GetDesktopDisplayMode(0, &dm)) while ((k + 1) * W <= dm.w * 7 / 10 && (k + 1) * H <= dm.h * 7 / 10) k++;
    const char *desk = getenv("XDG_CURRENT_DESKTOP");
    int deck = getenv("SteamGamepadUI") || (desk && !strcmp(desk, "gamescope")); /* game mode of the Steam Deck */
    win = SDL_CreateWindow("3-D Ultra Pinball Launcher", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W * k, H * k,
                           SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | (deck ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
    ren = win ? SDL_CreateRenderer(win, -1, 0) : NULL;
    if (win && !ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!ren) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Launcher", SDL_GetError(), NULL);
        return 1;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, W, H);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_RenderTargetSupported(ren)) big = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_TARGET, W * 3, H * 3);
    SDL_StopTextInput();
    go(P_MAIN, B_PLAY);

    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) event(&e);
        if (playing < 0) repeat();
        poll_play();
        poll_build();
        script();
        if (dirty && playing < 0) dirty = 0, present();
        SDL_Delay(playing < 0 ? 10 : 100);
    }
    int code;
    if (page == P_BUILD && !ended) { /* do not leave a compiler behind */
        proc_kill();
        for (int i = 0; i < 100 && !proc_done(&code); i++) SDL_Delay(20);
    }
    SDL_Quit();
    return 0;
}
