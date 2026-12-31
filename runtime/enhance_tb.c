/* Optional improvements for NASCAR Pinball and Thrillride: more frames per second. (Widescreen only
 * continues the picture at the sides, see video.c.)
 *
 * These games already compute a step of their physics every 11 ms and show each one, flippers
 * included. But that fits no screen, and the balls are placed on whole pixels. Here images are shown
 * at the rate of the screen, with the balls between their last two positions and drawn in full
 * resolution. For that, the pixels under each ball are kept while the game draws its image. */
#include "rt.h"
#ifdef TB_ENGINE

#ifdef NASCAR
#define BALLS M32(0x4527b4)
#define NBALL 10
#define BALL_SIZE 0xccu
#define B_HEIGHT 0x88u           /* height above the table */
#define B_RECT 0xa4u             /* on the screen: ball, shadow (x, y, w, h) */
#define B_SHADOW 0xb4u
#define A_START 0x454490u        /* time of step 0, number of the last step, length of a step */
#define A_TICK 0x454494u
#define A_STEP_MS 0x45269cu
#define PAUSED (M32(0x453968) || M32(0x45396c))
#define START M32(A_START)
#define TICK M32(A_TICK)
#define TARGET M32(0x454d30)     /* surface that is drawn on */
#define DEPTH M32(0x454d38)      /* distance of every pixel of the table (i16) */
#define DEPTH_RECT (M32(0x453e04) + 0x30)
#define A_Z 0x454d3cu            /* distance of what is being drawn (i16) */
#define F_PROJECT 0x401ce0u
#define CAMERA M32(0x453e00)
#else
#define BALLS M32(0x47bb58)
#define NBALL 16
#define BALL_SIZE 0xf0u
#define B_HEIGHT 0x8cu
#define B_RECT 0xacu
#define B_SHADOW 0xbcu
#define A_STEP_MS 0x47b76cu
#define PAUSED (M8(0x47bb91) || M8(0x47bb92))
#define START R.ebp              /* registers of the main loop */
#define TICK R.edi
#define TARGET M32(0x47b120)
#define DEPTH M32(0x47b128)
#define DEPTH_RECT (M32(0x489408) + 0x34)
#define A_Z 0x47b12cu
#define F_PROJECT 0x401ed0u
#define CAMERA M32(M32(0x489408) + 0x50)
#endif
#define RADIUS 380
#define LARGEST 26               /* diameter of the first image of a ball, each further one is a pixel smaller */
#define EDGE 8                   /* around a ball, something could cover it there in the next image */
#define SIDE 48                  /* of a kept region */
#define MAXW 32                  /* of an image */
#define IDLE_STACK 72u           /* from the main loop to its PeekMessage */

int g_fps, g_vsync, g_wide, g_parts;
u32 g_frames;

typedef struct { int on; double p[3]; } Ball;
static Ball before[NBALL], now_[NBALL];
/* A ball or its shadow in the last image */
typedef struct {
    int ball, shadow, x, y, w, h, nominal; /* region, diameter in the image */
    int bw, bh;
    u16 under[SIDE * SIDE], drawn[SIDE * SIDE];
    u32 px[MAXW * MAXW];
    u8 ring[MAXW * MAXW]; /* outline of a ball behind something, its opacity */
} Part;
static Part part[2 * NBALL];
static int nparts, open_part, ready;
static struct { u32 at, plain, shown, was; } patch[2 * NBALL * SIDE * SIDE];
static int npatch;
static u8 cover[SCR_W * SCR_H]; /* something was drawn there after this many parts */
static u32 covered[2 * NBALL * SIDE * SIDE];
static int ncovered;
static int waiting, scene;
static u32 wait_esp, start, tick, last_frame;
static double next_frame, at;
static SDL_Texture *tex[2 * NBALL];

void enh_init(void)
{
    g_fps = port_int("FrameRate", 0);
    if (g_fps < 0) g_fps = -1;
    else if (g_fps && g_fps < 40) g_fps = 0;
    g_vsync = port_int("VSync", 0) != 0;
    g_wide = port_int("Widescreen", 0) != 0;
}
int enh_busy(void) { return 0; }
int enh_wide(void) { return 0; } /* there is no panel to be cut off */
int enh_stepping(void) { return 0; }
int enh_presents(void) { return g_fps && ready && SDL_GetTicks() - last_frame < 100; }

/* ---------------------------------------------------------------- Hooks: what the game draws */
static u32 rgb555(u32 c) { return rgb565((c & 0x7fe0) << 1 | (c >> 4 & 0x20) | (c & 31)); }
static u16 *pixel(int x, int y)
{
    u32 s = TARGET;
    if (x < 0 || y < 0 || x >= (int)M32(s + 0x30) || y >= (int)M32(s + 0x34) || x >= SCR_W || y >= SCR_H) return NULL;
    return (u16 *)GP(M32(s + 0xc) + (u32)y * M32(s + 0x2c) + (u32)x * M32(s + 0x38));
}
static void copy_region(const Part *p, u16 *to)
{
    for (int y = 0; y < p->h; y++)
        for (int x = 0; x < p->w; x++) { u16 *s = pixel(p->x + x, p->y + y); to[y * SIDE + x] = s ? *s : 0; }
}
void hook_step(void) { nparts = 0, open_part = -1, ready = 0; }
void hook_physics(void)
{
    u32 b = BALLS;
    for (u32 i = 0; b && i < NBALL; i++, b += BALL_SIZE) {
        before[i].on = M32(b + 0x78) != 0;
        for (u32 k = 0; k < 3; k++) { float f; memcpy(&f, GP(b + 0xc + 4 * k), 4); before[i].p[k] = f; }
    }
}
static void begin(int shadow, int image)
{
    u32 b = R.ecx, r = b + (shadow ? B_SHADOW : B_RECT);
    open_part = -1;
    if (!g_fps || nparts == 2 * NBALL || M32(TARGET + 0x38) != 2) return;
    Part *p = &part[nparts];
    p->ball = (int)((b - BALLS) / BALL_SIZE), p->shadow = shadow;
    p->nominal = LARGEST - image;
    p->x = (int)M32(r) - EDGE, p->y = (int)M32(r + 4) - EDGE, p->w = (int)M32(r + 8) + 2 * EDGE, p->h = (int)M32(r + 12) + 2 * EDGE;
    if ((u32)p->ball >= NBALL || p->w < 1 || p->h < 1 || p->w > SIDE || p->h > SIDE || p->nominal < 1) return;
    copy_region(p, p->under);
    open_part = nparts;
}
static void done(u32 bitmap)
{
    if (open_part < 0) return;
    Part *p = &part[open_part];
    open_part = -1;
    p->bw = (i16)M16(bitmap), p->bh = (i16)M16(bitmap + 2);
    if (p->bw < 1 || p->bh < 1 || p->bw > MAXW || p->bh > MAXW) return;
    copy_region(p, p->drawn);
    for (int y = 0; y < p->bh; y++)
        for (int x = 0; x < p->bw; x++) {
            u32 c = M16(M32(bitmap + 8) + (u32)(x * (i16)M16(bitmap + 4) + y * (i16)M16(bitmap + 6))), v = 0;
            if (c && !p->shadow) v = 0xff000000 | rgb555(c);
#ifdef NASCAR
            else if (c) v = 0x80000000; /* half as bright */
#else
            else if (c) v = (u32)(255 - 255 * M8(0x46e290 + (c & 31)) / 32) << 24;
#endif
            p->px[y * p->bw + x] = v;
        }
    memset(p->ring, 0, sizeof p->ring);
#ifndef NASCAR
    u32 strength = M32(0x47b66c), list = M32(0x479b74) + (u32)(LARGEST - p->nominal) * 8;
    for (u32 i = 0; !p->shadow && strength <= 10 && i < M32(list) && i < 200; i++) {
        int x = (i8)M8(M32(list + 4) + 2 * i), y = (i8)M8(M32(list + 4) + 2 * i + 1);
        if (x >= 0 && y >= 0 && x < p->bw && y < p->bh) p->ring[y * p->bw + x] = (u8)(strength * 255 / 10);
    }
#endif
    nparts++;
}
void hook_shadow(void) { begin(1, (int)R.edx); }
void hook_shadow_done(void) { done(R.edi); }
void hook_ball(void) { begin(0, (int)R.edx); }
#ifdef NASCAR
void hook_ball_done(void) { done(R.ebx); }
#else
void hook_ball_done(void) { done(R.edi); }
#endif
/* The image is complete: what would it look like without the balls? */
void hook_drawn(void)
{
    static u16 plain[SCR_W * SCR_H], shown[SCR_W * SCR_H];
    if (!g_fps || ready) return;
    for (int i = 0; i < ncovered; i++) cover[covered[i]] = 0;
    npatch = ncovered = 0;
    for (int i = 0; i < nparts; i++)
        for (int y = 0; y < part[i].h; y++)
            for (int x = 0; x < part[i].w; x++) {
                u16 *s = pixel(part[i].x + x, part[i].y + y);
                if (s) { u32 a = (u32)((part[i].y + y) * SCR_W + part[i].x + x); plain[a] = shown[a] = *s; }
            }
    for (int i = nparts - 1; i >= 0; i--)
        for (int y = 0; y < part[i].h; y++)
            for (int x = 0; x < part[i].w; x++) {
                if (!pixel(part[i].x + x, part[i].y + y)) continue;
                u32 a = (u32)((part[i].y + y) * SCR_W + part[i].x + x);
                u16 u = part[i].under[y * SIDE + x], d = part[i].drawn[y * SIDE + x];
                if (plain[a] == d) plain[a] = u;
                else if (!cover[a]) cover[a] = (u8)(i + 1), covered[ncovered++] = a;
            }
    for (int i = 0; i < nparts; i++)
        for (int y = 0; y < part[i].h; y++)
            for (int x = 0; x < part[i].w; x++) {
                if (!pixel(part[i].x + x, part[i].y + y)) continue;
                u32 a = (u32)((part[i].y + y) * SCR_W + part[i].x + x);
                if (plain[a] == shown[a]) continue;
                patch[npatch].at = a, patch[npatch].plain = rgb555(plain[a]), patch[npatch++].shown = rgb555(shown[a]);
                shown[a] = plain[a]; /* only once */
            }
    u32 b = BALLS;
    for (u32 i = 0; b && i < NBALL; i++, b += BALL_SIZE) {
        now_[i].on = M32(b + 0x78) != 0;
        double d = 0, v = 0;
        for (u32 k = 0; k < 3; k++) {
            float f, g;
            memcpy(&f, GP(b + 0xc + 4 * k), 4), memcpy(&g, GP(b + 4 * k), 4);
            now_[i].p[k] = f;
            d += (f - before[i].p[k]) * (f - before[i].p[k]), v += g * g;
        }
        /* moved elsewhere or new: it jumps there */
        if (!before[i].on || sqrt(d) > 2 * sqrt(v) + RADIUS) before[i] = now_[i];
    }
    ready = 1;
}
void hook_wait(void) { waiting = 1, wait_esp = R.esp, start = START, tick = TICK; }
void hook_wait_done(void) { waiting = 0; }
void hook_loop_end(void) { waiting = ready = nparts = 0; rumble_reset(); }

/* ---------------------------------------------------------------- Images between two steps */
/* The game's own projection: position on the screen and distance */
static int project(const double p[3], double out[3])
{
    static u32 v;
    if (!v) v = galloc(16);
    for (u32 k = 0; k < 3; k++) { float f = (float)p[k]; memcpy(GP(v + 4 * k), &f, 4); }
    cpu_t regs = R;
    R.ecx = CAMERA;
    call_guest(F_PROJECT, 1, &v);
    u32 r = R.eax;
    R = regs;
#ifndef NASCAR
    if (r) r = v;
#endif
    if (!r) return 0;
    for (u32 k = 0; k < 3; k++) { float f; memcpy(&f, GP(r + 4 * k), 4); out[k] = f; }
    return 1;
}
static float height(int i) { float f; memcpy(&f, GP(BALLS + (u32)i * BALL_SIZE + B_HEIGHT), 4); return f; }
enum { VISIBLE, HIDDEN, BEHIND }; /* behind a part of the table */
static int hidden(int i, int x, int y, int z)
{
    if (x < 0 || y < 0 || x >= SCR_W || y >= SCR_H || cover[y * SCR_W + x] > i) return HIDDEN;
    u32 r = DEPTH_RECT, map = DEPTH;
    int u = x - (int)M32(r), v = y - (int)M32(r + 4), w = (int)M32(r + 8);
    if (u < 0 || v < 0 || u >= w || v >= (int)M32(r + 12)) return HIDDEN;
    return z && map && z > (i16)M16(map + 2 * (u32)(v * w + u)) ? BEHIND : VISIBLE;
}
static void draw_part(SDL_Renderer *ren, SDL_Rect r, int i)
{
    enum { T = (MAXW + 2) * 3 };
    static u32 t[T * T];
    const Part *p = &part[i];
    double q[3], s[3], e[3];
    for (int k = 0; k < 3; k++) q[k] = before[p->ball].p[k] + (now_[p->ball].p[k] - before[p->ball].p[k]) * at;
    if (!project(q, s)) return;
    double side[3] = {q[0] + 2 * RADIUS, q[1], q[2]};
    if (!project(side, e)) return;
    double size = fabs(e[0] - s[0]);
    size = size < 14 ? 14 : size > LARGEST ? LARGEST : size;
    double scale = p->shadow ? 1 : size / p->nominal, x, y;
    if (p->shadow) {
        q[2] -= (height(p->ball) - RADIUS) / 4;
        if (!project(q, s)) return;
        x = s[0] - p->nominal / 2, y = s[1] - p->nominal / 4;
    } else x = s[0] - size / 2, y = s[1] - size / 2;
    x -= .5, y -= .5; /* the game cuts off fractions */
    int w = (p->bw + 2) * 3, h = (p->bh + 2) * 3;
    for (int v = 0; v < h; v++)
        for (int u = 0; u < w; u++) {
            int X = u / 3 - 1, Y = v / 3 - 1, best = 99;
            u32 c = 0;
            if (X >= 0 && Y >= 0 && X < p->bw && Y < p->bh) c = p->px[Y * p->bw + X];
            for (int j = -1; !(c >> 24) && j <= 1; j++) /* colour under transparent edges, for filtering */
                for (int k = -1; k <= 1; k++) {
                    int a = X + k, b = Y + j;
                    if (a < 0 || b < 0 || a >= p->bw || b >= p->bh || !p->px[b * p->bw + a] || k * k + j * j >= best) continue;
                    best = k * k + j * j;
                    c = p->px[b * p->bw + a] & 0xffffff;
                }
            u32 ring = X >= 0 && Y >= 0 && X < p->bw && Y < p->bh ? p->ring[Y * p->bw + X] : 0;
            if (c >> 24 || ring) {
                int how = hidden(i, (int)floor(x + ((u + .5) / 3 - 1) * scale), (int)floor(y + ((v + .5) / 3 - 1) * scale), (int)s[2]);
                if (how == BEHIND && ring) c = ring << 24 | 0xffffff;
                else if (how) c &= 0xffffff;
            }
            t[v * T + u] = c;
        }
    if (!tex[i]) {
        tex[i] = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, T, T);
        if (!tex[i]) return;
        SDL_SetTextureBlendMode(tex[i], SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex[i], SDL_ScaleModeLinear);
    }
    SDL_Rect from = {0, 0, w, h};
    SDL_UpdateTexture(tex[i], &from, t, T * 4);
    double k = r.w / (double)SCR_W;
    SDL_FRect to = {(float)(r.x + (x - scale) * k), (float)(r.y + (y - scale) * k), (float)((p->bw + 2) * scale * k), (float)((p->bh + 2) * scale * k)};
    SDL_RenderCopyF(ren, tex[i], &from, &to);
}
void enh_render(SDL_Renderer *ren, SDL_Rect r)
{
    if (!scene) return;
    SDL_RenderSetClipRect(ren, &r);
    for (int i = 0; i < nparts; i++) draw_part(ren, r, i);
    SDL_RenderSetClipRect(ren, NULL);
}
/* Called when the game has nothing to do; returns 1 if it took care of display and waiting */
int enh_idle(void)
{
    if (!g_fps || !waiting || !ready || R.esp + IDLE_STACK != wait_esp || PAUSED || !BALLS || !user_covers(main_hwnd())) return 0;
    double step = M32(A_STEP_MS), t = fine_ticks(), left = (double)start + (tick + 1) * step - t;
    if (left > 2 * step || left < -500) return 0;
    if (g_fps > 0 && t < next_frame) {
        double w = next_frame - t;
        if (left < w) w = left;
        SDL_Delay(w > 2 ? 1 : 0);
        return 1;
    }
    if (left <= 0) return 1;
    if (g_fps > 0) {
        next_frame += 1000. / g_fps;
        if (next_frame < t || next_frame > t + 1000) next_frame = t + 1000. / g_fps;
    }
    at = 1 - left / step;
    if (at < 0) at = 0;
    for (int i = 0; i < npatch; i++) {
        u32 *p = &g_fb[patch[i].at];
        patch[i].was = *p;
        if (*p == patch[i].shown) *p = patch[i].plain;
    }
    scene = 1;
    video_present(1);
    scene = 0;
    for (int i = 0; i < npatch; i++) g_fb[patch[i].at] = patch[i].was;
    last_frame = SDL_GetTicks();
    g_frames++;
    return 1;
}
#endif
