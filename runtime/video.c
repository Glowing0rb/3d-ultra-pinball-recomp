/* Display via SDL_Renderer, event loop, script tests */
#include "rt.h"
#if defined LOST_CONTINENT || defined TB_ENGINE
#define SIDES /* the picture goes on beside the table */
#endif

#ifdef TB_ENGINE
#define STEPS 0
#else
#define STEPS M32(A_STEP)
#endif
u32 g_fb[SCR_W * SCR_H];
int g_dirty = 1;
SDL_Window *g_win;
static SDL_Renderer *ren;
static SDL_Texture *tex, *big;
static int fs, bigk;
static u32 last;
static int wide;     /* the last image showed the table only */
static int win_wide; /* the window was sized for the widescreen table */
static SDL_Texture *panel;
#ifdef SIDES
static int wide_width(int h) { return h * 16 / 9; }
#else
static int wide_width(int h) { return h * SCR_W / TABLE_H; }
#endif

void video_init(int fullscreen)
{
    fs = fullscreen;
    int smooth = port_int("Smooth", 1);
    SDL_DisplayMode dm;
    int k = 1;
    if (!SDL_GetDesktopDisplayMode(0, &dm)) while ((k + 1) * SCR_W <= dm.w * 9 / 10 && (k + 1) * SCR_H <= dm.h * 9 / 10) k++;
    g_win = SDL_CreateWindow(GAME_TITLE, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                             g_wide ? wide_width(SCR_H * k) : SCR_W * k, SCR_H * k,
                             SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | (fs ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
    win_wide = g_wide;
    if (!g_win) rt_fatal("Window: %s", SDL_GetError());
    ren = SDL_CreateRenderer(g_win, -1, 0);
    if (!ren) ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_SOFTWARE);
    if (!ren) rt_fatal("Renderer: %s", SDL_GetError());
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, SCR_W, SCR_H);
    /* "sharp bilinear": integer scaling first, then linear to the target size */
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, smooth ? "1" : "0");
    if (SDL_RenderTargetSupported(ren)) {
        bigk = 3;
        big = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_TARGET, SCR_W * bigk, SCR_H * bigk);
    }
    panel = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, SCR_W, PANEL_H);
    SDL_SetTextureBlendMode(panel, SDL_BLENDMODE_BLEND);
    SDL_RenderSetVSync(ren, g_fps && g_vsync);
    SDL_StopTextInput();
    SDL_RendererInfo ri;
    if (!SDL_GetRendererInfo(ren, &ri)) rt_log("Renderer: %s", ri.name);
}
void video_toggle_fullscreen(void)
{
    fs = !fs;
    SDL_SetWindowFullscreen(g_win, fs ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    port_set_int("Fullscreen", fs);
    g_dirty = 1;
}
void video_settings(void)
{
    int w, h;
    SDL_RenderSetVSync(ren, g_fps && g_vsync);
    if (win_wide != g_wide && !(SDL_GetWindowFlags(g_win) & (SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_MAXIMIZED))) {
        SDL_GetWindowSize(g_win, &w, &h); /* no borders around the table */
        SDL_SetWindowSize(g_win, g_wide ? wide_width(h) : h * SCR_W / SCR_H, h);
    }
    win_wide = g_wide;
    g_dirty = 1;
}
#ifndef VIEW_TOP
#define VIEW_TOP 0
#define VIEW_BOTTOM TABLE_H
#endif
/* Visible lines of the picture. A wide screen shows the table without the status panel and, as far as
 * balls and flippers do not get there, without some lines above and below. */
static int top, nlines = SCR_H;
static int lines(void) { return nlines; }
static void set_view(int w, int h)
{
    top = 0, nlines = SCR_H;
    if (!wide) return;
    int least = VIEW_BOTTOM - VIEW_TOP, below = TABLE_H - VIEW_BOTTOM;
    nlines = w > 0 ? (SCR_W * h + w - 1) / w : TABLE_H;
    if (nlines < least) nlines = least;
    if (nlines > TABLE_H) nlines = TABLE_H;
    if (VIEW_TOP + below > 0) top = (TABLE_H - nlines) * VIEW_TOP / (VIEW_TOP + below);
}
static SDL_Rect dest(int w, int h)
{
    SDL_Rect r;
    if (w * lines() > h * SCR_W) r.h = h, r.w = h * SCR_W / lines();
    else r.w = w, r.h = w * lines() / SCR_W;
    r.x = (w - r.w) / 2, r.y = (h - r.h) / 2;
    return r;
}
void video_map_mouse(int x, int y, int *lx, int *ly)
{
    int w, h;
    SDL_GetWindowSize(g_win, &w, &h);
    SDL_Rect r = dest(w, h);
    if (r.w < 1) r.w = 1;
    if (r.h < 1) r.h = 1;
    *lx = (x - r.x) * SCR_W / r.w;
    *ly = (y - r.y) * lines() / r.h + top;
}
void video_warp(int lx, int ly)
{
    int w, h;
    if (!(SDL_GetWindowFlags(g_win) & SDL_WINDOW_INPUT_FOCUS)) return;
    SDL_GetWindowSize(g_win, &w, &h);
    SDL_Rect r = dest(w, h);
    SDL_WarpMouseInWindow(g_win, r.x + lx * r.w / SCR_W + r.w / SCR_W / 2, r.y + (ly - top) * r.h / lines() + r.h / lines() / 2);
}
/* Script test: the window contents as they are shown */
static char shot_path[300];
static void save_window(void)
{
    int w, h;
    SDL_GetRendererOutputSize(ren, &w, &h);
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGB888);
    if (s && !SDL_RenderReadPixels(ren, NULL, SDL_PIXELFORMAT_RGB888, s->pixels, s->pitch)) SDL_SaveBMP(s, shot_path);
    SDL_FreeSurface(s);
    shot_path[0] = 0;
}
static u32 px[SCR_W * SCR_H];
static u32 *compose(void)
{
    memcpy(px, g_fb, sizeof px);
#ifdef THRILLRIDE
    if (wide) enh_cover(px);
#endif
    nav_draw(px);
    overlay_draw(px);
    return px;
}
#ifdef SIDES
/* A part of the status panel, k = pixels of the window for one of the panel */
static void put(double k, int x, int y, int w, int h, double to_x, double to_y)
{
    SDL_Rect from = {x, y, w, h};
    SDL_FRect to = {(float)to_x, (float)to_y, (float)(w * k), (float)(h * k)};
    SDL_RenderCopyF(ren, panel, &from, &to);
}
#endif
/* The contents of the status panel smaller, over the table */
static void draw_panel(SDL_Rect r)
{
    static u32 px[SCR_W * PANEL_H];
    enh_panel(px);
    SDL_UpdateTexture(panel, NULL, px, SCR_W * 4);
#ifdef SIDES
    double unit = r.w / (double)SCR_W, bottom = r.y + r.h - 4 * unit, edge = r.x < 100 * unit ? r.x : 100 * unit; /* into the sides, but not far away */
    double left = r.x - edge + 6 * unit, right = r.x + r.w + edge - 6 * unit;
#ifdef LOST_CONTINENT
#define PLACE(i, k) ((int)M32(A_STATUS + 16 * (i) + 4 * (k)))
    double k = unit * 3 / 4;
    if (M32(A_MESSAGE) == 1 || M32(A_MESSAGE) == 3) {
        int x = PLACE(0, 0), w = PLACE(0, 2);
        if (x < 0 || w < 1 || x + w > SCR_W) return;
        put(k, x, 0, w, PANEL_H, r.x + (x + w / 2.) * unit - w * k / 2, bottom - PANEL_H * k);
        return;
    }
    int n = (int)M32(A_NPLAYERS), x = PLACE(1, 0), y = PLACE(1, 1) - PANEL_Y, w = PLACE(1, 2), h = PANEL_H - y;
    if (x < 0 || y < 0 || w < 1 || h < 1 || x + w > SCR_W) return;
    put(k, x, y, w, h, r.x + (x + w / 2.) * unit - w * k / 2, bottom - h * k);
    for (int i = 0; i < n && i < 4; i++) {
        x = PLACE(7 + i, 0), y = PLACE(7 + i, 1) - PANEL_Y, w = PLACE(7 + i, 2) - (i > 1 ? 18 : 0), h = PLACE(7 + i, 3);
        int middle = PLACE(1, 0) + PLACE(1, 2) / 2; /* the balls are between the lower ones */
        if (i == 1 && x + w > middle - 38) w = middle - 38 - x;
        if (i == 3 && x < middle + 38) w -= middle + 38 - x, x = middle + 38;
        if (x < 0 || y < 0 || w < 1 || h < 1 || x + w > SCR_W || y + h > PANEL_H) continue;
        int below = i % 2 == 0 && n > i + 1; /* another player */
        put(k, x, y, w, h, i > 1 ? right - w * k : left, bottom - (below ? 2 : 1) * h * k);
    }
#elif defined NASCAR /* narrow enough for the space between the plungers of the tables */
    double k = (top + nlines - 2 - FLIPPERS_END) / 72.;
    k = unit * (k > 0.66 ? 0.66 : k < 0.5 ? 0.5 : k), bottom += 2 * unit;
    (void)left, (void)right;
    put(k, 38, 4, 724, 72, r.x + r.w / 2. - 362 * k, bottom - 72 * k);
#else /* pictures on the left, texts on the right, where no flipper is */
    double k = unit * 0.8;
    int w = 300;
    put(k, 0, 0, FIELD_W, PANEL_H, left, bottom - PANEL_H * k);
    for (int x = 180; x < 250; x++) /* long texts are smaller: white or yellow, centred */
        for (int y = 56; y < 98 && w == 300; y++) {
            u32 c = px[y * SCR_W + x], d = px[y * SCR_W + SCR_W - 1 - x];
            if (((c >> 16 & 255) > 230 && (c >> 8 & 255) > 230) || ((d >> 16 & 255) > 230 && (d >> 8 & 255) > 230)) w = SCR_W - 2 * x + 16;
        }
    k *= 300. / w;
    put(k, (SCR_W - w) / 2, 50, w, 50, right - w * k, bottom - 50 * k);
#endif
#else
    int w = r.w * 3 / 4, h = PANEL_H * w / SCR_W, y = r.y + r.h - h;
#ifdef ULTRA_PINBALL /* balls and player on the left, score on the right */
    int left = w * 300 / SCR_W, right = w * 340 / SCR_W;
    SDL_Rect a = {0, 0, 300, PANEL_H}, b = {300, 0, 340, PANEL_H};
    SDL_Rect da = {r.x, y, left, h}, db = {r.x + r.w - right, y, right, h};
    SDL_RenderCopy(ren, panel, &a, &da);
    SDL_RenderCopy(ren, panel, &b, &db);
#else
    int message = M32(0x475258) != 0;
    if (message) {
        SDL_Rect d = {r.x + (r.w - w) / 2, y, w, h};
        SDL_RenderCopy(ren, panel, NULL, &d);
        return;
    }
    int side = w * 3 / 8, mid = w / 4;
    SDL_Rect sl = {0, 0, 240, PANEL_H}, sm = {240, 0, 160, PANEL_H}, sr = {400, 0, 240, PANEL_H};
    SDL_Rect dl = {r.x, y, side, h}, dm = {r.x + (r.w - mid) / 2, y, mid, h}, dr = {r.x + r.w - side, y, side, h};
    SDL_RenderCopy(ren, panel, &sl, &dl);
    SDL_RenderCopy(ren, panel, &sm, &dm);
    SDL_RenderCopy(ren, panel, &sr, &dr);
#endif
#endif
}
#ifdef SIDES
/* These tables are still narrower than a wide screen. Their edges go on at the sides: mirrored,
 * more and more blurred and darker. */
#define SIDE_W (SCR_W / 4)
#define SIDE_H (SCR_H / 4)
static void draw_sides(SDL_Rect r)
{
    static SDL_Texture *t[2];
    static u16 sharp[SIDE_H][SIDE_W][3], soft[SIDE_H][SIDE_W][3], h[SIDE_H][SIDE_W][3];
    static u32 out[SIDE_H][SIDE_W];
    enum { R = 5 };
    const u32 *fb = wide ? px : g_fb;
    for (int y = 0; y < SIDE_H; y++)
        for (int x = 0; x < SIDE_W; x++)
            for (int c = 0; c < 3; c++) {
                int v = 0;
                for (int j = 0; j < 4; j++) {
                    int line = 4 * y + j < nlines ? top + 4 * y + j : top + nlines - 1;
                    for (int i = 0; i < 4; i++) v += fb[line * SCR_W + 4 * x + i] >> 8 * c & 255;
                }
                sharp[y][x][c] = (u16)(v / (overlay_open() ? 64 : 16));
            }
#define AT(i, n) ((i) < 0 ? 0 : (i) >= (n) ? (n) - 1 : (i))
    for (int y = 0; y < SIDE_H; y++)
        for (int x = 0; x < SIDE_W; x++)
            for (int c = 0; c < 3; c++) {
                int v = 0;
                for (int i = -R; i <= R; i++) v += sharp[y][AT(x + i, SIDE_W)][c];
                h[y][x][c] = (u16)(v / (2 * R + 1));
            }
    for (int y = 0; y < SIDE_H; y++)
        for (int x = 0; x < SIDE_W; x++)
            for (int c = 0; c < 3; c++) {
                int v = 0;
                for (int i = -R; i <= R; i++) v += h[AT(y + i, SIDE_H)][x][c];
                soft[y][x][c] = (u16)(v / (2 * R + 1));
            }
    int n = (r.x * SIDE_W + r.w - 1) / r.w;
    if (n > SIDE_W) n = SIDE_W;
    for (int s = 0; s < 2; s++) {
        for (int y = 0; y < SIDE_H; y++)
            for (int d = 0; d < n; d++) { /* distance from the table */
                int from = s ? SIDE_W - 1 - d : d, blur = d < 12 ? d : 12, light = d < 60 ? 190 - 2 * d : 70;
                u32 p = 0;
                for (int c = 0; c < 3; c++)
                    p |= (u32)((sharp[y][from][c] * (12 - blur) + soft[y][from][c] * blur) / 12 * light / 256) << 8 * c;
                out[y][s ? d : SIDE_W - 1 - d] = p;
            }
        if (!t[s]) {
            t[s] = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, SIDE_W, SIDE_H);
            SDL_SetTextureScaleMode(t[s], SDL_ScaleModeLinear);
        }
        SDL_UpdateTexture(t[s], NULL, out, SIDE_W * 4);
        SDL_Rect a = {s ? 0 : SIDE_W - n, 0, n, lines() / 4};
        int w = n * r.w / SIDE_W;
        SDL_Rect to = {s ? r.x + r.w : r.x - w, r.y, w, r.h};
        SDL_RenderCopy(ren, t[s], &a, &to);
    }
}
#endif
void video_present(int force)
{
    u32 t = SDL_GetTicks();
    if (!force && (!g_dirty || t - last < 7)) return;
    last = t;
    g_dirty = 0;
    int w, h;
    wide = enh_wide();
    SDL_GetRendererOutputSize(ren, &w, &h);
    set_view(w, h);
    SDL_UpdateTexture(tex, NULL, compose(), SCR_W * 4);
    SDL_Rect r = dest(w, h);
    SDL_Texture *s = tex;
    SDL_Rect src = {0, top, SCR_W, lines()};
    if (big && (r.w % SCR_W || r.h % lines())) {
        SDL_SetRenderTarget(ren, big);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_SetRenderTarget(ren, NULL);
        s = big;
        src.y *= bigk, src.w *= bigk, src.h *= bigk;
    }
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
#ifdef SIDES
    if (g_wide && r.x > 0) draw_sides(r);
#endif
    SDL_RenderCopy(ren, s, &src, &r);
    int above = (int)((double)top * r.h / nlines + 0.5); /* the balls expect the picture from line 0 */
    enh_render(ren, (SDL_Rect){r.x, r.y - above, r.w, r.h + above});
    if (wide) draw_panel(r);
    if (shot_path[0]) save_window();
    SDL_RenderPresent(ren);
}
void video_save_bmp(const char *p)
{
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(compose(), SCR_W, SCR_H, 32, SCR_W * 4, SDL_PIXELFORMAT_RGB888);
    SDL_SaveBMP(s, p);
    SDL_FreeSurface(s);
}

/* ---------------------------------------------------------------- Script test
 * CN_SCRIPT=file, lines: <ms> key <vk> <0|1> | click <x> <y> | move <x> <y> |
 * down/up <x> <y> | cmd <id> | char <c> | shot <bmp> | winshot <bmp> | size <w> <h> | menu | nav <dx> <dy> <ok> <back> | log <text> | cursor <text> | poke <hex address> <value> | controls <text> |
 * press <0|1> <key name> | pad <button> <0|1> | axis <axis> <value> | quit */
static FILE *scr;
static int scr_init;
static u32 scr_t;
static char scr_line[300];
void script_step(void)
{
    if (!scr_init) {
        scr_init = 1;
        if (getenv("CN_SCRIPT")) scr = fopen(getenv("CN_SCRIPT"), "r");
        if (scr && !fgets(scr_line, sizeof scr_line, scr)) scr = NULL;
    }
    while (scr) {
        char c[32] = "", a[200] = "";
        int n = 0;
        if (sscanf(scr_line, "%u %31s %n", &scr_t, c, &n) < 2) rt_exit(0);
        if (SDL_GetTicks() < scr_t) return;
        snprintf(a, sizeof a, "%s", scr_line + n);
        a[strcspn(a, "\r\n")] = 0;
        int x = 0, y = 0, u = 0, v = 0;
        sscanf(a, "%d %d %d %d", &x, &y, &u, &v);
        char *more = fgets(scr_line, sizeof scr_line, scr);
        if (!more) scr = NULL;
        if (!strcmp(c, "key")) user_key(x, y);
        else if (!strcmp(c, "char")) user_char(a[0]);
        else if (!strcmp(c, "move")) user_mouse(0x200, x, y);
        else if (!strcmp(c, "down")) user_mouse(0x201, x, y);
        else if (!strcmp(c, "up")) user_mouse(0x202, x, y);
        else if (!strcmp(c, "click")) { user_mouse(0x200, x, y); user_mouse(0x201, x, y); user_mouse(0x202, x, y); }
        else if (!strcmp(c, "cmd")) user_command(x);
        else if (!strcmp(c, "menu")) overlay_toggle();
        else if (!strcmp(c, "nav")) overlay_nav(x, y, u, v);
        else if (!strcmp(c, "shot")) video_save_bmp(a);
        else if (!strcmp(c, "winshot")) { snprintf(shot_path, sizeof shot_path, "%s", a); g_dirty = 1; }
        else if (!strcmp(c, "size")) { SDL_SetWindowSize(g_win, x, y); g_dirty = 1; }
        else if (!strcmp(c, "poke")) { unsigned ad = 0, v = 0; if (sscanf(a, "%x %u", &ad, &v) == 2 && ad < GUEST_SIZE - 4) M32(ad) = v; }
        else if (!strcmp(c, "log")) rt_log("Script: %s (time %u, step %u, frames %u)", a, ticks(), STEPS, g_frames);
        else if (!strcmp(c, "cursor")) rt_log("Cursor %s: %x", a, user_cursor());
        else if (!strcmp(c, "controls")) nav_dump(a);
        else if (!strcmp(c, "press")) {
            SDL_Event e = {.type = x ? SDL_KEYDOWN : SDL_KEYUP};
            e.key.keysym.scancode = SDL_GetScancodeFromName(a + 2);
            e.key.keysym.sym = SDL_GetKeyFromScancode(e.key.keysym.scancode);
            SDL_PushEvent(&e);
        }
        else if (!strcmp(c, "pad")) {
            SDL_Event e = {.type = y ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP};
            e.cbutton.button = x;
            SDL_PushEvent(&e);
        }
        else if (!strcmp(c, "axis")) {
            SDL_Event e = {.type = SDL_CONTROLLERAXISMOTION};
            e.caxis.axis = x, e.caxis.value = y;
            SDL_PushEvent(&e);
        }
        else if (!strcmp(c, "quit")) rt_exit(0);
    }
}

void sys_yield(void)
{
    static u32 lt;
    if (enh_busy()) return;
    timers_run();
    u32 t = SDL_GetTicks();
    if (t - lt >= 15) {
        lt = t;
        if (!enh_presents()) video_present(0);
        SDL_PumpEvents();
    }
}
void sys_events(void)
{
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_KEYDOWN && !e.key.repeat &&
            (e.key.keysym.sym == SDLK_F11 || (e.key.keysym.sym == SDLK_RETURN && (e.key.keysym.mod & KMOD_ALT)))) {
            video_toggle_fullscreen();
            continue;
        }
        if ((e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_F10 && !e.key.repeat) ||
            (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_START)) {
            overlay_toggle();
            continue;
        }
        pad_event(&e);
        user_sdl_event(&e);
    }
}
void sys_pump(void)
{
    sys_events();
    pad_update();
    script_step();
    timers_run();
    mci_poll();
}
