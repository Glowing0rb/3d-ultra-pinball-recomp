/* Display via SDL_Renderer, event loop, script tests */
#include "rt.h"

u32 g_fb[SCR_W * SCR_H];
int g_dirty = 1;
SDL_Window *g_win;
static SDL_Renderer *ren;
static SDL_Texture *tex, *big;
static int fs, bigk;
static u32 last;

void video_init(int fullscreen)
{
    fs = fullscreen;
    char f[16];
    ini_get("PORT.INI", "Port", "Smooth", "1", f, sizeof f);
    int smooth = atoi(f);
    SDL_DisplayMode dm;
    int k = 1;
    if (!SDL_GetDesktopDisplayMode(0, &dm)) while ((k + 1) * SCR_W <= dm.w * 9 / 10 && (k + 1) * SCR_H <= dm.h * 9 / 10) k++;
    g_win = SDL_CreateWindow("Creep Night", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, SCR_W * k, SCR_H * k,
                             SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | (fs ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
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
    SDL_StopTextInput();
    SDL_RendererInfo ri;
    if (!SDL_GetRendererInfo(ren, &ri)) rt_log("Renderer: %s", ri.name);
}
void video_toggle_fullscreen(void)
{
    fs = !fs;
    SDL_SetWindowFullscreen(g_win, fs ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    ini_set("PORT.INI", "Port", "Fullscreen", fs ? "1" : "0");
    g_dirty = 1;
}
static SDL_Rect dest(int w, int h)
{
    SDL_Rect r;
    if (w * SCR_H > h * SCR_W) r.h = h, r.w = h * SCR_W / SCR_H;
    else r.w = w, r.h = w * SCR_H / SCR_W;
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
    *ly = (y - r.y) * SCR_H / r.h;
}
void video_warp(int lx, int ly)
{
    int w, h;
    if (!(SDL_GetWindowFlags(g_win) & SDL_WINDOW_INPUT_FOCUS)) return;
    SDL_GetWindowSize(g_win, &w, &h);
    SDL_Rect r = dest(w, h);
    SDL_WarpMouseInWindow(g_win, r.x + lx * r.w / SCR_W + r.w / SCR_W / 2, r.y + ly * r.h / SCR_H + r.h / SCR_H / 2);
}
static u32 *compose(void)
{
    static u32 px[SCR_W * SCR_H];
    memcpy(px, g_fb, sizeof px);
    overlay_draw(px);
    return px;
}
void video_present(int force)
{
    u32 t = SDL_GetTicks();
    if (!force && (!g_dirty || t - last < 7)) return;
    last = t;
    g_dirty = 0;
    SDL_UpdateTexture(tex, NULL, compose(), SCR_W * 4);
    int w, h;
    SDL_GetRendererOutputSize(ren, &w, &h);
    SDL_Rect r = dest(w, h);
    SDL_Texture *s = tex;
    if (big && (r.w % SCR_W || r.h % SCR_H)) {
        SDL_SetRenderTarget(ren, big);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_SetRenderTarget(ren, NULL);
        s = big;
    }
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, s, NULL, &r);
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
 * down/up <x> <y> | cmd <id> | char <c> | shot <bmp> | menu | nav <dx> <dy> <ok> <back> | log <text> | cursor <text> | poke <hex address> <value> | quit */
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
        else if (!strcmp(c, "poke")) { unsigned ad = 0, v = 0; if (sscanf(a, "%x %u", &ad, &v) == 2 && ad < GUEST_SIZE - 4) M32(ad) = v; }
        else if (!strcmp(c, "log")) rt_log("Script: %s", a);
        else if (!strcmp(c, "cursor")) rt_log("Cursor %s: %x", a, user_cursor());
        else if (!strcmp(c, "quit")) rt_exit(0);
    }
}

void sys_yield(void)
{
    static u32 lt;
    timers_run();
    u32 t = SDL_GetTicks();
    if (t - lt >= 15) {
        lt = t;
        video_present(0);
        SDL_PumpEvents();
    }
}
void sys_pump(void)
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
    pad_update();
    script_step();
    timers_run();
    mci_poll();
}
