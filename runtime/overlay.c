/* Overlay menu (F10 / Start): replaces the Win32 menu bar and file dialogs */
#include "rt.h"
#if defined LOST_CONTINENT || defined TB_ENGINE
#define WIDE_LABEL "Widescreen      "
#else
#define WIDE_LABEL "Widescreen table"
#endif
#ifndef _WIN32
#include <dirent.h>
#endif
#include <time.h>

#define MAXI 128
typedef struct { char t[96]; int kind; /* 0 text, 1 selectable, 2 greyed */ int val, check; } Row;
static Row row[MAXI];
static int nrow, sel, top_, open_, result, first_sel, first_top, dir;
static char title_[96];

#define text(px, x, y, s, c) overlay_text(px, SCR_W, SCR_H, x, y, s, c)
#define VIS 20
#define OPTION 20000 /* values from here on also react to left/right */
int overlay_open(void) { return open_; }
void overlay_draw(u32 *px)
{
    if (!open_) return;
    for (int i = 0; i < SCR_W * SCR_H; i++) px[i] = px[i] >> 2 & 0x3f3f3f;
    text(px, 40, 24, title_, 0xffa020);
    for (int i = 0; i < VIS && top_ + i < nrow; i++) {
        Row *r = &row[top_ + i];
        int y = 56 + i * 19;
        if (top_ + i == sel && r->kind == 1)
            for (int Y = y - 2; Y < y + 17; Y++) for (int x = 32; x < SCR_W - 32; x++) px[Y * SCR_W + x] = 0x604010;
        text(px, r->kind ? 64 : 40, y, r->t, r->kind == 1 ? 0xffffff : r->kind == 2 ? 0x808080 : 0xe0b060);
        if (r->check) text(px, 44, y, "*", 0x60ff60);
    }
    text(px, 40, 452, "Arrows/D-pad: select   Enter/A: OK   Esc/B: back", 0xa0a0a0);
}
static void add(int kind, int val, int check, const char *t)
{
    if (nrow == MAXI) return;
    row[nrow].kind = kind, row[nrow].val = val, row[nrow].check = check;
    snprintf(row[nrow++].t, sizeof row[0].t, "%s", t);
}
static void step(int d)
{
    for (int i = sel + d; i >= 0 && i < nrow; i += d)
        if (row[i].kind == 1) { sel = i; break; }
    if (sel < top_ + 1) top_ = sel > 0 ? sel - 1 : 0;
    if (sel >= top_ + VIS) top_ = sel - VIS + 1;
    g_dirty = 1;
}
void overlay_nav(int dx, int dy, int ok, int back)
{
    if (!open_) return;
    dir = dx < 0 ? -1 : 1;
    if (dx && row[sel].kind == 1 && row[sel].val >= OPTION) { result = row[sel].val; open_ = 0; return; }
    if (dy) step(dy);
    if (ok && row[sel].kind == 1) { result = row[sel].val; open_ = 0; }
    if (back) { result = -1; open_ = 0; }
}
static void ev(const SDL_Event *e)
{
    int x, y;
    switch (e->type) {
    case SDL_QUIT: rt_exit(0);
    case SDL_WINDOWEVENT: g_dirty = 1; break;
    case SDL_KEYDOWN:
        switch (e->key.keysym.sym) {
        case SDLK_UP: overlay_nav(0, -1, 0, 0); break;
        case SDLK_DOWN: overlay_nav(0, 1, 0, 0); break;
        case SDLK_LEFT: overlay_nav(-1, 0, 0, 0); break;
        case SDLK_RIGHT: overlay_nav(1, 0, 0, 0); break;
        case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: overlay_nav(0, 0, 1, 0); break;
        case SDLK_ESCAPE: case SDLK_F10: overlay_nav(0, 0, 0, 1); break;
        case SDLK_F11: video_toggle_fullscreen(); break;
        }
        break;
    case SDL_CONTROLLERBUTTONDOWN:
        switch (e->cbutton.button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: overlay_nav(0, -1, 0, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: overlay_nav(0, 1, 0, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: overlay_nav(-1, 0, 0, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: overlay_nav(1, 0, 0, 0); break;
        case SDL_CONTROLLER_BUTTON_A: overlay_nav(0, 0, 1, 0); break;
        case SDL_CONTROLLER_BUTTON_B: case SDL_CONTROLLER_BUTTON_START: overlay_nav(0, 0, 0, 1); break;
        }
        break;
    case SDL_MOUSEWHEEL: overlay_nav(0, e->wheel.y > 0 ? -1 : 1, 0, 0); break;
    case SDL_MOUSEMOTION: case SDL_MOUSEBUTTONDOWN: {
        video_map_mouse(e->type == SDL_MOUSEMOTION ? e->motion.x : e->button.x, e->type == SDL_MOUSEMOTION ? e->motion.y : e->button.y, &x, &y);
        int i = (y - 54) / 19 + top_;
        if (y >= 54 && i < nrow && i < top_ + VIS && row[i].kind == 1) {
            if (sel != i) sel = i, g_dirty = 1;
            if (e->type == SDL_MOUSEBUTTONDOWN) overlay_nav(0, 0, 1, 0);
        }
        break;
    }
    }
}
/* Modal: the game stands still, and so does its clock */
static int modal(const char *title)
{
    if (open_) return -1;
    u32 t0 = SDL_GetTicks();
    int cur = SDL_ShowCursor(SDL_QUERY);
    snprintf(title_, sizeof title_, "%s", title);
    sel = -1, top_ = first_top, result = -1;
    for (int i = 0; i < nrow && sel < 0; i++) if (row[i].kind == 1) sel = i;
    if (sel < 0) sel = 0;
    if (first_sel > sel && first_sel < nrow) sel = first_sel;
    first_sel = first_top = 0;
    open_ = 1, g_dirty = 1;
    SDL_ShowCursor(SDL_ENABLE);
    audio_pause(1);
    while (open_) {
        SDL_Event e;
        while (open_ && SDL_PollEvent(&e)) ev(&e);
        script_step();
        video_present(0);
        SDL_Delay(8);
    }
    audio_pause(0);
    SDL_ShowCursor(cur);
    g_dirty = 1;
    ticks_skip(SDL_GetTicks() - t0);
    return result;
}

void overlay_help(void)
{
    nrow = 0;
    add(0, 0, 0, "Keyboard");
    add(2, 0, 0, "Left / right flipper        Ctrl / Shift");
    add(2, 0, 0, "Plunger                     Down arrow (hold)");
#ifdef ULTRA_PINBALL
    add(2, 0, 0, "Nudge                       Space");
#else
    add(2, 0, 0, "Nudge left/center/right     Z / Space / slash");
#endif
    add(2, 0, 0, "Menus                       Arrows, Enter, Esc");
    add(2, 0, 0, "Port menu                   F10");
    add(2, 0, 0, "Fullscreen                  F11 or Alt+Enter");
    add(0, 0, 0, "Gamepad / Steam Deck");
    add(2, 0, 0, "Flippers                    L1/L2 and R1/R2");
    add(2, 0, 0, "Plunger                     A or D-pad down");
    add(2, 0, 0, "Nudge                       X / Y / B");
    add(2, 0, 0, "Menus                       D-pad or left stick, A, B");
    add(2, 0, 0, "Pointer, click              Stick (menus: right stick), A");
    add(2, 0, 0, "Port menu / Escape          Start / Select");
    add(0, 0, 0, "");
    add(1, 0, 0, "OK");
    modal("Controls");
}

static void overlay_display(void)
{
    char b[96], v[32];
    int r;
    for (;;) {
        nrow = 0;
        port_rate_text(g_fps, v, sizeof v);
        snprintf(b, sizeof b, "Frame rate             < %s >", v);
        add(1, OPTION, 0, b);
        snprintf(b, sizeof b, "VSync                  < %s >", g_vsync ? "on" : "off");
        add(g_fps ? 1 : 2, OPTION + 1, 0, b);
        snprintf(b, sizeof b, WIDE_LABEL "       < %s >", g_wide ? "on" : "off");
        add(1, OPTION + 2, 0, b);
#ifndef TB_ENGINE /* their physics have 90 steps per second */
        snprintf(b, sizeof b, "Physics per image      < %s >", g_parts ? "on" : "off");
        add(g_fps ? 1 : 2, OPTION + 3, 0, b);
#endif
        add(0, 0, 0, "");
        add(2, 0, 0, "Higher frame rates smooth the movement of the balls.");
        add(2, 0, 0, "The speed of the game stays the same.");
#if defined LOST_CONTINENT || defined TB_ENGINE
        add(2, 0, 0, "Widescreen continues the picture at the sides.");
#else
        add(2, 0, 0, "Widescreen shows scores and messages on the table.");
#endif
#ifndef TB_ENGINE
        add(2, 0, 0, "Physics per image: flippers and balls react without delay.");
#endif
        add(0, 0, 0, "");
        add(1, 1, 0, "Back");
        r = modal("Display options");
        if (r < OPTION) return;
        first_sel = r - OPTION;
        if (r == OPTION) {
            g_fps = port_rate(g_fps, dir);
            port_set_int("FrameRate", g_fps);
        } else if (r == OPTION + 1) port_set_int("VSync", g_vsync = !g_vsync);
        else if (r == OPTION + 2) port_set_int("Widescreen", g_wide = !g_wide);
        else port_set_int("FramePhysics", g_parts = !g_parts);
        video_settings();
    }
}

void overlay_toggle(void)
{
    if (open_) { overlay_nav(0, 0, 0, 1); return; }
#ifdef TB_ENGINE
    send_msg(main_hwnd(), 0x116, 0, 0); /* WM_INITMENU: the game updates what can be chosen */
#endif
    char b[96];
    int r;
    for (;;) {
        nrow = 0;
        for (int i = 0; i < g_nmenu; i++) {
            menu_item *m = &g_menu[i];
            /* window mode and Windows help are handled by the port */
            if (m->id == 112 || m->id == 113 || m->id == 111 || (!m->popup && !m->text[0])) continue;
            if (m->popup && i + 1 < g_nmenu && g_menu[i + 1].id == 112) continue;
            if (m->popup) add(0, 0, 0, m->text);
            else add(m->flags & 3 ? 2 : 1, m->id, m->flags & 8, m->text);
        }
        add(0, 0, 0, "Port");
        add(1, 9001, 0, "Fullscreen / window");
        add(1, 9003, 0, "Display options");
        snprintf(b, sizeof b, "Vibration              < %s >", port_rumble_text(g_rumble));
        add(1, OPTION, 0, b);
        add(1, 9002, 0, "Show controls");
        r = modal(GAME_TITLE " - Menu");
        if (r != OPTION) break;
        rumble_change(dir);
        first_sel = sel, first_top = top_;
    }
    if (r == 9001) video_toggle_fullscreen();
    else if (r == 9002) overlay_help();
    else if (r == 9003) overlay_display();
    else if (r > 0) user_command(r);
}

static int cmp(const void *a, const void *b) { return -strcmp(((const Row *)a)->t, ((const Row *)b)->t); }
#ifdef _WIN32
static void saved_game(const char *name) { add(1, 0, 0, name); }
#endif
int overlay_pick_file(const char *title, const char *ext, int save, char *out, int n)
{
    nrow = 0;
    if (save) add(1, 1000, 0, "New save game");
    int first = nrow;
#ifdef _WIN32
    char pat[1100];
    snprintf(pat, sizeof pat, "%s/*%s", g_user_dir, ext);
    utf8_list(pat, saved_game);
#else
    DIR *d = opendir(g_user_dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        size_t l = strlen(e->d_name), k = strlen(ext);
        if (l > k && !SDL_strcasecmp(e->d_name + l - k, ext)) add(1, 0, 0, e->d_name);
    }
    if (d) closedir(d);
#endif
    qsort(row + first, nrow - first, sizeof(Row), cmp);
    for (int i = first; i < nrow; i++) row[i].val = i;
    if (!nrow) add(1, -1, 0, "(no saved games)");
    int r = modal(title);
    if (r == 1000) {
        time_t t = time(NULL);
        char b[64];
        strftime(b, sizeof b, "%Y-%m-%d_%H-%M-%S", localtime(&t));
        snprintf(out, n, "%s%s", b, ext);
        return 1;
    }
    if (r < 0) return 0;
    snprintf(out, n, "%s", row[r].t);
    return 1;
}
