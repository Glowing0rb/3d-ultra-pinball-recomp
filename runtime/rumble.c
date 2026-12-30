/* Vibration of the gamepad: flippers, nudging and everything the ball bounces off.
 *
 * How hard a ball hits something is taken from the change of its velocity, which every game keeps
 * in front of its position. That also tells bumpers from walls: they make the ball faster.
 * The sound effects would not do, because many hits are silent and each table has its own. */
#include "rt.h"

#ifdef TB_ENGINE /* balls have a velocity of 3 floats; TOP is the highest speed */
#ifdef NASCAR
#define BALLS M32(0x4527b4)
#define SIZE 0xccu
#define COUNT 10
#define TOP 670
#else
#define BALLS M32(0x47bb58)
#define SIZE 0xf0u
#define COUNT 16
#define TOP 500
#endif
static int in_play(u32 b) { return M32(b + 0x78) != 0; }
static double velocity(u32 b, u32 k) { float f; memcpy(&f, GP(b + 4 * k), 4); return f; }
#else
#define BALLS A_BALLS
#define SIZE BALL_SIZE
#define COUNT NBALL
#define TOP 1000
static int in_play(u32 b) { return M32(b + B_ON) && !M32(b + B_COUNTERS + 4); }
static double velocity(u32 b, u32 k) { return (i16)M16(b + 2 * k); }
#endif

int g_rumble; /* 0 = off, 1 to 3 = strength */

static void play(double low, double high, u32 ms, int test)
{
    static double power;
    static u32 end;
    static const double gain[] = {0, .4, .7, 1};
    u32 now = SDL_GetTicks();
    if (!g_rumble || (!test && !pad_last())) return;
    /* a new effect replaces the current one, so a weaker one has to wait */
    if ((i32)(end - now) > 0 && low + high <= power) return;
    power = low + high, end = now + ms;
    double k = gain[g_rumble] * 65535;
    low = low > 1 ? 1 : low, high = high > 1 ? 1 : high;
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        SDL_GameController *c = SDL_IsGameController(i) ? SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i)) : NULL;
        if (c) SDL_GameControllerRumble(c, (Uint16)(low * k), (Uint16)(high * k), ms);
    }
}

void rumble_init(void)
{
    int v = port_int("Vibration", 0);
    g_rumble = v < 0 ? 0 : v > 3 ? 3 : v;
}
void rumble_change(int d)
{
    g_rumble = (g_rumble + d + 4) & 3;
    port_set_int("Vibration", g_rumble);
    play(.6, .6, 150, 1);
}

static struct { int on; double v[3]; } was[COUNT];
void rumble_reset(void) { memset(was, 0, sizeof was); }
/* After each step of the physics */
void rumble_step(void)
{
    u32 balls = BALLS;
    if (!g_rumble || !balls) { rumble_reset(); return; }
    for (u32 i = 0; i < COUNT; i++) {
        u32 b = balls + i * SIZE;
        int on = in_play(b), before = was[i].on;
        double hit = 0, v0 = 0, v1 = 0;
        for (u32 k = 0; k < 3; k++) {
            double o = was[i].v[k], n = velocity(b, k);
            hit += (n - o) * (n - o), v0 += o * o, v1 += n * n;
            was[i].v[k] = n;
        }
        was[i].on = on;
        if (!on || !before) continue;
        hit = sqrt(hit) / TOP;
        double gain = (sqrt(v1) - sqrt(v0)) / TOP;
        if (v1 == 0) hit /= 2; /* caught */
        if (hit < .2) continue; /* rolling, gravity, light contact */
        if (hit > 1) hit = 1;
        if (gain > .1) play(.4 + .6 * hit, .3 + .4 * hit, 110, 0); /* bumper, slingshot, plunger, flipper */
        else play(hit > .5 ? .6 * hit : 0, .15 + .6 * hit, (u32)(40 + 50 * hit), 0);
    }
}
void rumble_nudge(void)
{
    u32 balls = BALLS;
    for (u32 i = 0; balls && i < COUNT; i++) if (in_play(balls + i * SIZE)) { play(1, .3, 140, 0); return; }
}
/* The game plays a sound effect, even if they are switched off. The flippers have the same
 * numbers in most games, 3002 and 3004 when they are up. */
void hook_sound(void)
{
#ifdef TB_ENGINE
    u32 id = R.ecx;
#else
    u32 id = M32(R.esp + 4);
#endif
#ifdef ULTRA_PINBALL
    int up = id == 44;
#elif defined CREEP_NIGHT
    int up = id == 3001;
#else
    int up = id == 3002 || id == 3004;
#endif
    if (up) play(0, .45, 45, 0);
}
