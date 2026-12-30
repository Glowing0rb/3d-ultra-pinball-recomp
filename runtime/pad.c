/* Gamepad/Steam Deck: buttons are mapped to the keys configured in the game */
#include "rt.h"

static float cx = -1, cy;
static i16 ax, ay, rx, ry;
static int trig[2], plung, used;
static u32 last;

void pad_init(void)
{
    rumble_init();
    for (int i = 0; i < SDL_NumJoysticks(); i++) if (SDL_IsGameController(i) && SDL_GameControllerOpen(i)) { used = 1; nav_gamepad(); }
}
/* Key set in the game: 3-D Ultra Pinball keeps it in memory, the others in an INI file */
static int vk_config(const char *key, int def)
{
#ifdef ULTRA_PINBALL
    int r = (int)M32(strstr(key, "NUDGE") ? A_NUDGE_KEY : strstr(key, "PLUNGER") ? A_PLUNGER_KEY : A_FLIPPER_KEYS + 4 * (key[0] == 'R'));
#elif defined TB_ENGINE
    int r = tb_key(key, def);
#else
    char d[16], v[16];
    snprintf(d, sizeof d, "%d", def);
    ini_get(INI_FILE, INI_SECTION, key, d, v, sizeof v);
    int r = atoi(v);
#endif
    return r > 0 && r < 256 ? r : def;
}
int pad_game_key(int k)
{
    static const struct { const char *cfg; int def; } K[] = {
        {0, 0}, {"LEFT_KEY", 17}, {"RIGHT_KEY", 16}, {"PLUNGER_KEY", 40}, {"LEFT_NUDGE_KEY", 90}, {"NUDGE_KEY", 32}, {"RIGHT_NUDGE_KEY", 191}, {0, 27}};
    return K[k].cfg ? vk_config(K[k].cfg, K[k].def) : K[k].def;
}
/* Remember pressed VKs so that the release matches even if the settings changed */
enum { S_TRIGGER = 24, S_STICK = 26, S_DIR };
static int held[32], clicked;
static u32 moved; /* time when the stick last moved the pointer */
static void key(int slot, int k, int down)
{
    if (held[slot]) { user_key(held[slot], 0); held[slot] = 0; }
    if (down && k) user_key(held[slot] = pad_game_key(k), 1);
    if (down && (k == PK_NUDGE_LEFT || k == PK_NUDGE || k == PK_NUDGE_RIGHT)) rumble_nudge();
}
static void click(int down)
{
    int x, y;
    if (!down && !clicked) return;
    clicked = down;
    user_cursor_pos(&x, &y);
    user_mouse(down ? 0x201 : 0x202, x, y);
}
int pad_last(void) { return used; }
void pad_unused(void) { used = 0; }
static void direction(int slot, int dx, int dy)
{
    int k = nav_pad(dx, dy, 0);
    key(slot, k, 1);
}
/* What a button does: in menus and minigames or on the table */
static void button(int slot, int b, int d)
{
    if (!d) {
        key(slot, 0, 0);
        if (b == SDL_CONTROLLER_BUTTON_A || b == SDL_CONTROLLER_BUTTON_B || b == SDL_CONTROLLER_BUTTON_BACK) nav_pad_release();
        if (b == SDL_CONTROLLER_BUTTON_A) click(0);
        return;
    }
    used = 1;
    int pointer = moved && SDL_GetTicks() - moved < 3000; /* the stick is used as a mouse */
    if (nav_menu()) {
        switch (b) {
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: {
            int k = nav_editing() ? 0 : nav_pad(b == SDL_CONTROLLER_BUTTON_LEFTSHOULDER ? -1 : 1, 0, nav_shooter());
            key(slot, k, 1);
            break;
        }
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: moved = 0; direction(slot, -1, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: moved = 0; direction(slot, 1, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP: moved = 0; direction(slot, 0, -1); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: moved = 0; direction(slot, 0, 1); break;
        case SDL_CONTROLLER_BUTTON_A:
            if (pointer) click(1);
            else { int k = nav_pad(0, 0, 1); key(slot, k, 1); }
            break;
        case SDL_CONTROLLER_BUTTON_X: case SDL_CONTROLLER_BUTTON_Y: if (nav_shooter()) key(slot, PK_PLUNGER, 1); break;
        case SDL_CONTROLLER_BUTTON_B:
            if (nav_editing()) nav_pad(-1, 0, 0);
            else if (nav_shooter()) key(slot, PK_PLUNGER, 1);
            else if (!nav_back()) key(slot, PK_ESCAPE, 1);
            break;
        case SDL_CONTROLLER_BUTTON_BACK: if (!nav_back()) key(slot, PK_ESCAPE, 1); break;
        }
        return;
    }
    if (!pointer) nav_gamepad();
    switch (b) {
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: key(slot, PK_LEFT, 1); break;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: key(slot, PK_RIGHT, 1); break;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: key(slot, PK_PLUNGER, 1); break;
    case SDL_CONTROLLER_BUTTON_A: if (pointer) click(1); else key(slot, PK_PLUNGER, 1); break;
    case SDL_CONTROLLER_BUTTON_X: key(slot, PK_NUDGE_LEFT, 1); break;
    case SDL_CONTROLLER_BUTTON_Y: key(slot, PK_NUDGE, 1); break;
    case SDL_CONTROLLER_BUTTON_B: key(slot, PK_NUDGE_RIGHT, 1); break;
    case SDL_CONTROLLER_BUTTON_BACK: key(slot, PK_ESCAPE, 1); break;
    }
}
void pad_event(const SDL_Event *e)
{
    if (e->type == SDL_CONTROLLERDEVICEADDED) SDL_GameControllerOpen(e->cdevice.which);
    if (e->type == SDL_CONTROLLERAXISMOTION) {
        int v = e->caxis.value;
        switch (e->caxis.axis) {
        case SDL_CONTROLLER_AXIS_LEFTX: ax = v; break;
        case SDL_CONTROLLER_AXIS_LEFTY: ay = v; break;
        case SDL_CONTROLLER_AXIS_TRIGGERLEFT: if ((v > 8000) != trig[0]) button(S_TRIGGER, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, trig[0] = v > 8000); break;
        case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: if ((v > 8000) != trig[1]) button(S_TRIGGER + 1, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, trig[1] = v > 8000); break;
        case SDL_CONTROLLER_AXIS_RIGHTX: rx = v; break;
        case SDL_CONTROLLER_AXIS_RIGHTY:
            ry = v;
            if ((v > 16000) != plung) { plung = v > 16000; key(S_STICK, PK_PLUNGER, plung && !nav_menu()); }
            break;
        }
    }
    if (e->type != SDL_CONTROLLERBUTTONDOWN && e->type != SDL_CONTROLLERBUTTONUP) return;
    if (e->cbutton.button < S_TRIGGER) button(e->cbutton.button, e->cbutton.button, e->type == SDL_CONTROLLERBUTTONDOWN);
}
/* Held D-pad and left stick repeat in menus */
static void repeat(void)
{
    static int px, py;
    static u32 next;
    int dx = 0, dy = 0;
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        SDL_GameController *c = SDL_IsGameController(i) ? SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i)) : NULL;
        if (!c) continue;
        dx += SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) - SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        dy += SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_DOWN) - SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_UP);
    }
    int stick = 0, lim = px || py ? 12000 : 18000;
    if (!dx && !dy && (abs(ax) > lim || abs(ay) > lim)) {
        stick = 1;
        if (abs(ax) > abs(ay)) dx = ax > 0 ? 1 : -1; else dy = ay > 0 ? 1 : -1;
    }
    u32 t = SDL_GetTicks();
    if (dx != px || dy != py) {
        px = dx, py = dy, next = t + 400;
        key(S_DIR, 0, 0);
        if (stick) used = 1, moved = 0, direction(S_DIR, dx, dy); /* the D-pad was an event */
    } else if ((dx || dy) && (i32)(t - next) >= 0) {
        next = t + 130;
        direction(S_DIR, dx, dy);
    }
}
void pad_update(void)
{
    u32 t = SDL_GetTicks(), dt = t - last;
    last = t;
#ifdef TB_ENGINE
    rumble_step(); /* called more often than there are steps */
#endif
    nav_update();
    int menu = nav_in_menu(), sx = ax, sy = ay;
    if (menu) { repeat(); sx = rx, sy = ry; } /* there the right stick moves the pointer */
    else if (held[S_DIR]) key(S_DIR, 0, 0);
    if (abs(sx) < 7000 && abs(sy) < 7000) { cx = -1; return; }
    if (dt > 50) dt = 50;
    int x, y;
    if (cx < 0) { user_cursor_pos(&x, &y); cx = x, cy = y; }
    float s = 0.55f * dt, fx = sx / 32768.f, fy = sy / 32768.f;
    if (fabsf(fx) > .2f) cx += fx * fabsf(fx) * s;
    if (fabsf(fy) > .2f) cy += fy * fabsf(fy) * s;
    cx = cx < 0 ? 0 : cx > 639 ? 639 : cx;
    cy = cy < 0 ? 0 : cy > 479 ? 479 : cy;
    moved = t, used = 1;
    nav_pointer();
    user_mouse(0x200, (int)cx, (int)cy);
    video_warp((int)cx, (int)cy);
}
HLE(joyGetPos) { RET(2, 167); }     /* gamepads are handled by pad.c */
HLE(joyGetNumDevs) { RET(0, 0); }
HLE(joyGetDevCapsA) { RET(3, 167); }
