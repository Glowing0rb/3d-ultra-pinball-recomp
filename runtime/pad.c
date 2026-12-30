/* Gamepad/Steam Deck: buttons are mapped to the keys configured in the game */
#include "rt.h"

static float cx = -1, cy;
static i16 ax, ay;
static int trig[2], plung;
static u32 last;

void pad_init(void)
{
    for (int i = 0; i < SDL_NumJoysticks(); i++) if (SDL_IsGameController(i)) SDL_GameControllerOpen(i);
}
/* Key set in the game: Creep Night keeps it in its INI file, 3-D Ultra Pinball in memory */
static int vk_config(const char *key, int def)
{
#ifdef ULTRA_PINBALL
    int r = (int)M32(strstr(key, "NUDGE") ? A_NUDGE_KEY : strstr(key, "PLUNGER") ? A_PLUNGER_KEY : A_FLIPPER_KEYS + 4 * (key[0] == 'R'));
#else
    char d[16], v[16];
    snprintf(d, sizeof d, "%d", def);
    ini_get("PINBALL2.INI", "PINBALL2", key, d, v, sizeof v);
    int r = atoi(v);
#endif
    return r > 0 && r < 256 ? r : def;
}
/* Remember pressed VKs so that the release matches even if the settings changed */
static int held[32];
static void key(int slot, const char *cfg, int def, int down)
{
    if (down) { held[slot] = cfg ? vk_config(cfg, def) : def; user_key(held[slot], 1); }
    else if (held[slot]) { user_key(held[slot], 0); held[slot] = 0; }
}
static void click(int down)
{
    int x, y;
    user_cursor_pos(&x, &y);
    user_mouse(down ? 0x201 : 0x202, x, y);
}
void pad_event(const SDL_Event *e)
{
    if (e->type == SDL_CONTROLLERDEVICEADDED) SDL_GameControllerOpen(e->cdevice.which);
    if (e->type == SDL_CONTROLLERAXISMOTION) {
        int v = e->caxis.value;
        switch (e->caxis.axis) {
        case SDL_CONTROLLER_AXIS_LEFTX: ax = v; break;
        case SDL_CONTROLLER_AXIS_LEFTY: ay = v; break;
        case SDL_CONTROLLER_AXIS_TRIGGERLEFT: if ((v > 8000) != trig[0]) key(0, "LEFT_KEY", 17, trig[0] = v > 8000); break;
        case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: if ((v > 8000) != trig[1]) key(1, "RIGHT_KEY", 16, trig[1] = v > 8000); break;
        case SDL_CONTROLLER_AXIS_RIGHTY: if ((v > 16000) != plung) key(2, "PLUNGER_KEY", 40, plung = v > 16000); break;
        }
    }
    if (e->type != SDL_CONTROLLERBUTTONDOWN && e->type != SDL_CONTROLLERBUTTONUP) return;
    int d = e->type == SDL_CONTROLLERBUTTONDOWN;
    switch (e->cbutton.button) {
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: key(3, "LEFT_KEY", 17, d); break;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: key(4, "RIGHT_KEY", 16, d); break;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: key(5, "PLUNGER_KEY", 40, d); break;
    case SDL_CONTROLLER_BUTTON_A: key(6, "PLUNGER_KEY", 40, d); click(d); break;
    case SDL_CONTROLLER_BUTTON_X: key(7, "LEFT_NUDGE_KEY", 90, d); break;
    case SDL_CONTROLLER_BUTTON_Y: key(8, "NUDGE_KEY", 32, d); break;
    case SDL_CONTROLLER_BUTTON_B: key(9, "RIGHT_NUDGE_KEY", 191, d); break;
    case SDL_CONTROLLER_BUTTON_BACK: key(10, NULL, 27, d); break;
    }
}
void pad_update(void)
{
    u32 t = SDL_GetTicks(), dt = t - last;
    last = t;
    if (abs(ax) < 7000 && abs(ay) < 7000) { cx = -1; return; }
    if (dt > 50) dt = 50;
    int x, y;
    if (cx < 0) { user_cursor_pos(&x, &y); cx = x, cy = y; }
    float s = 0.55f * dt, fx = ax / 32768.f, fy = ay / 32768.f;
    if (fabsf(fx) > .2f) cx += fx * fabsf(fx) * s;
    if (fabsf(fy) > .2f) cy += fy * fabsf(fy) * s;
    cx = cx < 0 ? 0 : cx > 639 ? 639 : cx;
    cy = cy < 0 ? 0 : cy > 479 ? 479 : cy;
    user_mouse(0x200, (int)cx, (int)cy);
    video_warp((int)cx, (int)cy);
}
HLE(joyGetPos) { RET(2, 167); }     /* gamepads are handled by pad.c */
HLE(joyGetNumDevs) { RET(0, 0); }
HLE(joyGetDevCapsA) { RET(3, 167); }
