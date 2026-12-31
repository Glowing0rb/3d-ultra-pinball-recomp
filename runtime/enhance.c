/* Optional improvements: more frames per second and a widescreen table view.
 *
 * Frame rate: the game computes and draws exactly one image per 25 ms step. Its physics stay
 * that way. While it waits for the next step, images in between are shown: the game's own code
 * lists the balls (placed between their last two positions) and what covers them, and those
 * sprites are drawn in full resolution on the last image without balls. Moving flippers are
 * blended from their neighbouring images. Afterwards everything the game touched is put back.
 *
 * Physics per image: optionally the balls are not shown between their last two positions, but the
 * game's own physics move them up to the time of each image, see "Physics in parts".
 *
 * Widescreen: the table only fills the upper 416 of 480 lines; the status panel below is cut off and
 * its contents (everything that differs from the empty panel) are drawn over the table. */
#include "rt.h"
#ifndef TB_ENGINE

#define STEP_MS 25

int g_fps, g_vsync, g_wide, g_parts; /* g_fps: 0 = as the original, -1 = unlimited, otherwise the cap */
u32 g_frames;
static int in_loop, waiting, have_balls, busy;
static int list0, list1;
static u32 layer_flags[256];
typedef struct { int on; int v[3], p[3]; } Ball;
static Ball prev[NBALL], cur[NBALL];
static u32 deadline, last_frame;
static int key_seen[2]; /* flipper keys as the last step saw them */
static double next_frame;
static int flush; /* forget the cached sprites before the next image */

void enh_init(void)
{
    g_fps = port_int("FrameRate", 0);
    if (g_fps < 0) g_fps = -1;
    else if (g_fps && g_fps < 40) g_fps = 0;
    g_vsync = port_int("VSync", 0) != 0;
    g_wide = port_int("Widescreen", 0) != 0;
    g_parts = port_int("FramePhysics", 0) != 0;
}

/* ---------------------------------------------------------------- Hooks in the main loop */
static int parts; /* "Physics in parts" is in use */
static void parts_step(void);
static void parts_end(void);
static u32 layers(void) { u32 n = M32(A_NLAYERS); return n < 256 ? n : 256; }

#ifdef ULTRA_PINBALL /* the mouse buttons also move the flippers */
static int flipper_key(int side) { return user_key_down(M32(A_FLIPPER_KEYS + 4 * (u32)side)) || user_key_down(1 + (u32)side); }
static int frozen(void) { return 0; }
#else
static int flipper_key(int side) { return user_key_down(M32(A_FLIPPER_KEYS + 4 * (u32)side)); }
static int frozen(void) { return M32(A_FROZEN) != 0; }
#endif

/* Read the keys at the last moment, so that this step already reacts to them */
void hook_step(void)
{
    in_loop = 1, waiting = 0, have_balls = 0;
    sys_events();
    for (u32 i = 0; i < 2; i++) key_seen[i] = flipper_key((int)i);
    parts_step();
}
static void read_balls(void)
{
    for (int i = 0; i < NBALL; i++) {
        u32 b = A_BALLS + i * BALL_SIZE;
        cur[i].on = M32(b + B_ON) && !M32(b + B_COUNTERS + 4);
        for (u32 k = 0; k < 3; k++) cur[i].v[k] = (i16)M16(b + 2 * k), cur[i].p[k] = (i16)M16(b + 6 + 2 * k);
    }
}
void hook_balls(void)
{
    list0 = M16(A_COUNT);
    for (u32 i = 0; i < layers(); i++) layer_flags[i] = M32(A_LAYERS + i * LAYER_SIZE + 0x10);
}
void hook_balls_done(void)
{
    list1 = M16(A_COUNT);
    memcpy(prev, cur, sizeof prev);
    read_balls();
    have_balls = 1;
    rumble_step();
}
void hook_wait(void)
{
    waiting = in_loop;
    user_keys_taken();
    deadline = M32(A_DEADLINE) + STEP_MS;
}
/* The game counts each step from the end of the previous one, so a frame that is shown a bit
 * late would slow it down. Count from the intended time instead. */
void hook_wait_done(void)
{
    if (waiting && g_fps && have_balls && ticks() - deadline < 100) M32(A_DEADLINE) = deadline;
    waiting = 0;
}
/* The next loop may be on another table */
void hook_loop_end(void) { in_loop = waiting = have_balls = 0, flush = 1; user_keys_taken(); parts_end(); rumble_reset(); }

#ifdef ULTRA_PINBALL
/* Windows with a title and a menu bar left only 423 lines for the table on a screen of 640x480,
 * so the game squeezed its 480 lines into them. Here both windows get the whole screen. */
void hook_main_window(void) { M32(0x46f634) = M32(0x46f638) = 0, M32(0x46f63c) = SCR_W, M32(0x46f640) = SCR_H; }
void hook_table_window(void) { M32(0x46f644) = M32(0x46f648) = 0, M32(0x46f64c) = SCR_W, M32(0x46f650) = SCR_H; }

/* One loop runs for the whole program, it also opens menus and other tables */
void hook_state(void) { if (M32(A_STATE)) hook_loop_end(); }
#endif

/* ---------------------------------------------------------------- Frames between two steps */
/* Balls that were moved elsewhere (tunnels, new ball) jump there instead of flying across */
static int moves(int i)
{
    if (parts || !prev[i].on || !cur[i].on) return 0;
    int d = 0, v = 0;
    for (int k = 0; k < 3; k++) {
        int a = abs(cur[i].p[k] - prev[i].p[k]), b = abs(prev[i].v[k]), c = abs(cur[i].v[k]);
        if (a > d) d = a;
        if (b > v) v = b;
        if (c > v) v = c;
    }
    return d <= 2 * v + 150;
}

static struct { u32 a, n; u8 *copy; } keep[16];
static int nkeep;
static void save(u32 a, u32 n)
{
    if (nkeep == 16) return;
    keep[nkeep].a = a, keep[nkeep].n = n;
    keep[nkeep].copy = realloc(keep[nkeep].copy, n);
    memcpy(keep[nkeep].copy, GP(a), n);
    nkeep++;
}
static u32 page_bits(u32 page) { u32 s = M32(M32(page) + 12); return s ? M32(s + 4) : 0; }

/* Calls a cdecl function of the game without leaving a trace in the registers */
static u32 gcall(u32 addr, int n, const u32 *args)
{
    cpu_t regs = R;
    for (int i = n - 1; i >= 0; i--) { R.esp -= 4; M32(R.esp) = args[i]; }
    R.esp -= 4;
    M32(R.esp) = 0xDEADBEEF;
    rt_call(addr);
    u32 r = R.eax;
    R = regs;
    return r;
}
static void restore(void) { for (int i = 0; i < nkeep; i++) memcpy(GP(keep[i].a), keep[i].copy, keep[i].n); nkeep = 0; }

/* The game only writes its high scores when it quits; do it after every change as well */
void hook_scores(void) { gcall(F_SAVE_SCORES, 0, NULL); }

/* ---------------------------------------------------------------- Physics in parts
 * The physics function moves each ball by its velocity, finds everything it hits on the way and
 * keeps the used part of the step in percent (+0x18). So it can also move the balls by a part of
 * the step: between two steps it is called for each image, and the regular call does the rest.
 * Whatever happens once per step (gravity, magnets, countdowns, all game logic) stays in the
 * regular call, therefore speed and trajectories are those of the original.
 *
 * Flippers take one of three positions every 25 ms. Here these 25 ms start with the key instead of
 * the next step. The variables of the game keep the position it has drawn. */
static int part = 100, done;     /* percent: of the current call, already calculated of the next step */
static int early;                /* call between two steps */
static int rest[NBALL][4];       /* 1/100 units lost by rounding; last: on rails */
static u32 moment;               /* time in percent of a step */
static struct { int state, from, want, ring, drawn, before, moved; u32 last; } flip[2];
#ifdef ULTRA_PINBALL
static int flippers_enabled(void) { return !M32(0x46f19c) && !M32(0x46f1ec) && !M32(A_PAUSED); }
static int hidden_flipper(int i) { (void)i; return 0; }
#else
static int flippers_enabled(void)
{
    static const u32 a[3] = {A_NO_FLIPPERS};
    return !M32(a[0]) && !M32(a[1]) && M32(a[2]) != 0xffffffffu;
}
static int hidden_flipper(int i) { return i == 7 && M32(A_TABLE) == 1 && M32(A_HIDDEN_FLIPPER); } /* until it is earned */
#endif

static int nflippers(void);
static u32 fvar(int i, u32 o) { return A_FLIPPERS + (u32)i * FLIPPER_SIZE + o; }

static void parts_step(void)
{
    int on = g_parts && g_fps;
    if (on && !parts)
        for (int s = 0; s < 2; s++) {
            memset(&flip[s], 0, sizeof flip[s]);
            flip[s].state = flip[s].drawn = (int)M32(fvar(s, 12));
            flip[s].last = moment - 1000;
        }
    parts = on;
}
static void parts_end(void) { parts = done = 0, part = 100; }

/* Position the physics see: from is different while the flipper strikes */
static void put_flippers(void)
{
    for (int i = 0; i < MAX_FLIPPERS; i++) {
        int hidden = hidden_flipper(i);
        M32(fvar(i, 8)) = hidden ? 0 : (u32)flip[i & 1].from;
        M32(fvar(i, 12)) = hidden ? 0 : (u32)flip[i & 1].state;
    }
}
/* Each position is a layer of its own that can cover balls. The physics mark the one they have
 * used, but the game may only draw the one that is visible. */
static void mark_drawn_flippers(void)
{
    for (int i = 0; i < nflippers(); i++) {
        u32 l = A_LAYERS + M32(fvar(i, 4)) * LAYER_SIZE + 0x10, marks = 0;
        for (u32 k = 0; k < 3; k++) marks |= M32(l + k * LAYER_SIZE), M32(l + k * LAYER_SIZE) = 0;
        M32(l + M32(fvar(i, 12)) * LAYER_SIZE) = marks;
    }
}
static void flipper_sound(int side, int up)
{
#ifdef ULTRA_PINBALL
    if (up) gcall(F_SOUND, 1, (u32[]){0x2c});
#elif defined LOST_CONTINENT
    gcall(F_SOUND, 3, (u32[]){3003 - 2 * (u32)side + (u32)up, 0, 0});
#else
    if (up)
    gcall(F_SOUND, 3, (u32[]){3001, 0, 0});
#endif
    (void)side;
}
static void turn_flippers(void)
{
    for (int s = 0; s < 2; s++) {
        u32 t = moment - flip[s].last;
        flip[s].from = flip[s].state;
        if (frozen()) continue;
        if (!flip[s].want) M32(fvar(s, FLIPPER_HELD)) = 0;
        if (t < 100 || flip[s].moved || flip[s].state == (flip[s].want ? 2 : 0)) continue;
        flip[s].moved = 1; /* the game can only draw the next position */
        flip[s].last = t < 130 ? flip[s].last + 100 : moment;
        flip[s].state += flip[s].want ? 1 : -1;
        if (flip[s].state == (flip[s].want ? 2 : 0)) flipper_sound(s, flip[s].want);
        if (flip[s].want && flip[s].state == 2) flip[s].ring = 1;
    }
}

#ifdef ULTRA_PINBALL
/* The game turns the flippers in its main loop. Let it do that with two lowered ones: that only
 * tells whether they should be raised. */
static int taken;
void hook_flippers(void)
{
    if (!parts) return;
    taken = 1;
    for (int s = 0; s < 2; s++) {
        int state = (int)M32(fvar(s, 12));
        if (state != flip[s].drawn) flip[s].state = state; /* set by the game */
        flip[s].before = state;
        M32(fvar(s, 12)) = 0;
    }
}
void hook_flippers_done(void)
{
    if (!parts || !taken) return;
    taken = 0;
    for (int s = 0; s < 2; s++) {
        u32 held = fvar(s, FLIPPER_HELD);
        flip[s].want = M32(fvar(s, 12)) != 0;
        M32(fvar(s, 8)) = M32(fvar(s, 12)) = (u32)flip[s].before;
        if (flip[s].want && flip[s].before == 2 && flip[s].state == 2 && (i32)M32(held) < 7) M32(held)++;
    }
}
#else
static u32 paused;
/* The game's own flipper function only runs as if paused */
void hook_flippers(void)
{
    if (!parts) return;
    for (int s = 0; s < 2; s++) {
        int state = (int)M32(fvar(s, 12));
        if (state != flip[s].drawn) flip[s].state = state; /* set by the game */
        flip[s].before = state;
    }
    paused = M32(A_PAUSED);
    M32(A_PAUSED) = 1;
}
void hook_flippers_done(void)
{
    if (!parts) return;
    M32(A_PAUSED) = paused;
    for (int s = 0; s < 2; s++) {
        flip[s].want = flippers_enabled() && M32(A_PRESSED + 4 * s);
        u32 held = fvar(s, FLIPPER_HELD), f = FLIPPER_RAISED;
        if (flip[s].want && flip[s].before == 2 && flip[s].state == 2 && (i32)M32(held) < 7) M32(held)++;
        if (flip[s].ring && f) gcall(f, 1, (u32[]){(u32)s}); /* the table reacts to a raised flipper */
        flip[s].ring = 0;
    }
}
#endif
static int physics_runs;
void hook_physics(void)
{
#ifdef ULTRA_PINBALL
    physics_runs = !M32(A_PAUSED);
    if (!physics_runs) return;
#else
    physics_runs = 1;
#endif
    part = 100 - done;
    if (!parts) return;
    moment += (u32)part;
    turn_flippers();
    for (int s = 0; s < 2; s++) {
        int state = (int)M32(fvar(s, 12));
        if (state != flip[s].before) flip[s].from = flip[s].before, flip[s].state = state; /* Auto Play */
    }
    put_flippers();
}
void hook_physics_done(void)
{
    if (!physics_runs) return;
    physics_runs = 0;
    part = 100, done = 0;
    if (!parts) return;
    for (int s = 0; s < 2; s++) flip[s].from = flip[s].before, flip[s].drawn = flip[s].state, flip[s].moved = 0;
    put_flippers();
    mark_drawn_flippers();
}
#ifdef ULTRA_PINBALL
static int wanted(int s) { return flip[s].want; } /* at the last step */
static void run_physics(void)
{
    cpu_t regs = R;
    R.esp -= 0x100, R.ebp = R.esp + 0x80, R.esi = 0x46cae0; /* as in the main loop */
    gcall(F_PHYSICS, 0, NULL);
    R = regs;
}
#else
static u32 magnet;
static int wanted(int s) { return M32(A_PRESSED + 4 * (u32)s) != 0; }
static void run_physics(void)
{
    magnet = 0xffffffffu;
    gcall(F_PHYSICS, 0, NULL);
    if (M32(A_MAGNET) == 0xffffffffu) M32(A_MAGNET) = magnet;
}
#endif
/* Between two steps: continue up to this percentage of the next one */
static void physics_until(int percent)
{
    u32 was[MAX_FLIPPERS][2];
#ifdef ULTRA_PINBALL
    if (M32(A_PAUSED)) return;
#endif
    for (u32 s = 0; s < 2; s++) {
        int down = flipper_key((int)s);
        flip[s].want = flippers_enabled() && (down != key_seen[s] ? down : wanted((int)s));
    }
    if (percent > 98) percent = 98; /* the regular call needs something to do */
    if (percent - done < 2) return;
    busy = early = 1;
    part = percent - done;
    moment += (u32)part;
    for (int i = 0; i < MAX_FLIPPERS; i++) was[i][0] = M32(fvar(i, 8)), was[i][1] = M32(fvar(i, 12));
    turn_flippers();
    put_flippers();
    for (u32 b = A_BALLS; b < A_BALLS + NBALL * BALL_SIZE; b += BALL_SIZE)
        for (u32 o = B_COUNTERS; M32(b + B_ON) && o <= B_COUNTERS + 8; o += 4) if (M32(b + o)) M32(b + o)++; /* counted down by the call */
    run_physics();
    for (int i = 0; i < MAX_FLIPPERS; i++) M32(fvar(i, 8)) = was[i][0], M32(fvar(i, 12)) = was[i][1];
    mark_drawn_flippers();
    done = percent;
    part = 100;
    busy = early = 0;
    rumble_step();
}

/* ---- Inside the physics function */
static int share(int v, int *r, int keep_rest)
{
    int n = v * part + *r;
    if (keep_rest) *r = n % 100;
    return n / 100;
}
static int *rest_of(u32 ball) { return rest[(ball - A_BALLS) / BALL_SIZE % NBALL]; }
void hook_move_begin(void)
{
    if (part == 100) { memset(rest, 0, sizeof rest); return; }
    for (u32 b = A_BALLS; b < A_BALLS + NBALL * BALL_SIZE; b += BALL_SIZE) if (M32(b + B_ON)) M32(b + B_TIME) = (u32)(100 - part);
}
/* A flipper hit gives the ball its whole time back */
void hook_move_restart(void) { M32(M32(A_BALL) + B_TIME) = (u32)(100 - part); }
/* Way of a ball until the end of this part */
void hook_move_length(void)
{
    u32 b = M32(A_BALL);
    if (part == 100 || M32(b + B_TIME) != (u32)(100 - part)) return;
    for (u32 k = 0; k < 3; k++) M16(b + B_WAY + 2 * k) = (u16)share((i16)M16(b + 2 * k), &rest_of(b)[k], 0);
}
void hook_move_rest(void)
{
    u32 b = M32(A_BALL);
    if (part == 100 || M32(b + B_TIME) != (u32)(100 - part)) return;
    for (u32 k = 0; k < 3; k++) M16(R.ebp - 8 + 2 * k) = (u16)share((i16)M16(b + 2 * k), &rest_of(b)[k], 1);
}
/* The game adds the time of a hit as a percentage of the way, edi is the time before */
void hook_move_hit(void)
{
    u32 b = M32(A_BALL);
    if (part < 100) M32(b + B_TIME) = R.edi + ((M32(b + B_TIME) - R.edi) * (u32)part + 50) / 100;
}
/* On rails a ball moves by a fixed distance per call */
void hook_move_rail(void)
{
    if (part < 100) M32(R.ebp - 0x30) = (u32)share((i32)M32(R.ebp - 0x34), &rest_of(M32(A_BALL))[3], 1);
}
void hook_move_forces(void)
{
    if (!early) return;
#ifdef ULTRA_PINBALL
    R.esi = R.edi = 0; /* gravity */
#else
    M32(R.ebp - 0xc) = M32(R.ebp - 0x10) = 0; /* gravity */
    magnet = M32(A_MAGNET);
    M32(A_MAGNET) = 0xffffffffu;
#endif
}

/* ---- Sprites of the game as textures. Drawn once by the game on two different backgrounds:
 * whatever is the same on both belongs to the sprite. */
typedef struct {
    u32 anim, index;
    int bitmap;          /* without a position of its own (balls) */
    int x, y, w, h;      /* used part, on the screen or from the corner of the bitmap */
    u32 *px;             /* ARGB, w x h */
    SDL_Texture *tex;    /* 3x with a border of one pixel, see video.c */
} Sprite;
static Sprite sprites[512];
static int nsprites;
static u32 sprite_pal[256];

static void sprites_flush(void)
{
    for (int i = 0; i < nsprites; i++) {
        free(sprites[i].px);
        if (sprites[i].tex) SDL_DestroyTexture(sprites[i].tex);
    }
    memset(sprites, 0, sizeof sprites);
    nsprites = 0;
}
static Sprite *sprite(u32 anim, u32 index, int bitmap)
{
    static u8 first[SCR_W * SCR_H];
    for (int i = 0; i < nsprites; i++)
        if (sprites[i].anim == anim && sprites[i].index == index && sprites[i].bitmap == bitmap) return sprites[i].px ? &sprites[i] : NULL;
    if (nkeep) return NULL; /* never while other state is put aside */
    if (nsprites == 512) { flush = 1; return NULL; } /* items still point to the others */
    Sprite *s = &sprites[nsprites++];
    s->anim = anim, s->index = index, s->bitmap = bitmap;
    u8 *page = GP(page_bits(A_PAGE));
    int off = bitmap ? 100 : 0;
    save(page_bits(A_PAGE), SCR_W * SCR_H);
    save(A_CLIP, 0x28);
    save(A_PAGES, 8);
    save(M32(A_PAGE), 0x40);
    for (int pass = 0; pass < 2; pass++) {
        memset(page, pass ? 255 : 0, SCR_W * SCR_H);
        gcall(F_SET_PAGE, 1, (u32[]){M32(A_PAGE)});
        gcall(F_SET_CLIP, 4, (u32[]){0, 0, SCR_W - 1, SCR_H - 1});
        if (bitmap) {
            u32 b = gcall(F_GET_BITMAP, 2, (u32[]){anim, index});
            if (b) gcall(F_DRAW_BITMAP, 4, (u32[]){b, off, off, 0});
        } else {
            gcall(F_DRAW_SPRITE, 5, (u32[]){anim, index, 0, 0, 0});
        }
        if (!pass) memcpy(first, page, sizeof first);
    }
    int x0 = SCR_W, y0 = SCR_H, x1 = -1, y1 = -1;
    for (int y = 0; y < SCR_H; y++)
        for (int x = 0; x < SCR_W; x++)
            if (first[y * SCR_W + x] == page[y * SCR_W + x]) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
    if (x1 >= 0) {
        s->x = x0 - off, s->y = y0 - off, s->w = x1 - x0 + 1, s->h = y1 - y0 + 1;
        s->px = malloc(s->w * s->h * 4);
        for (int y = 0; y < s->h; y++)
            for (int x = 0; x < s->w; x++) {
                int i = (y + y0) * SCR_W + x + x0;
                s->px[y * s->w + x] = first[i] == page[i] ? 0xff000000 | sprite_pal[page[i]] : 0;
            }
    }
    restore();
    return s->px ? s : NULL;
}

/* ---- Flippers: three images each. Between two of them, both are sheared around the fixed end
 * to the angle in between (their sides stay vertical that way) and blended. */
typedef struct { double x0, y0, x1, y1; } Pose; /* centre line */
static double angle[MAX_FLIPPERS];          /* shown position of each flipper, 0..2 */

static int flipper_state(int i, int old) { return (i32)M32(A_FLIPPERS + i * FLIPPER_SIZE + (old ? 8 : 12)); }
static int nflippers(void) { u32 n = M32(A_NFLIPPERS); return n < MAX_FLIPPERS ? (int)n : MAX_FLIPPERS; }
static Sprite *flipper_sprite(int i, int k) { return sprite(M32(A_FLIPPER_ANIM), (u32)(3 * i + k + 1), 0); }

static int pose(const Sprite *s, Pose *p)
{
    double n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
    if (!s) return 0;
    for (int x = 0; x < s->w; x++) {
        int c = 0, t = 0;
        for (int y = 0; y < s->h; y++) if (s->px[y * s->w + x]) c++, t += y;
        if (!c) continue;
        double m = (double)t / c + .5, X = x + .5;
        n++, sx += X, sy += m, sxx += X * X, sxy += X * m;
    }
    double d = n * sxx - sx * sx;
    if (n < 4 || d == 0) return 0;
    double m = (n * sxy - sx * sy) / d, a = (sy - m * sx) / n;
    p->x0 = s->x, p->x1 = s->x + s->w;
    p->y0 = s->y + a, p->y1 = s->y + a + m * s->w;
    return 1;
}
static double lerp(double a, double b, double t) { return a + (b - a) * t; }

typedef struct { Sprite *s; Pose from, to; double alpha; } Shear;
/* The one or two images for flipper i at its current position */
static int flipper_images(int i, Shear out[2])
{
    int k = (int)angle[i];
    if (k > 1) k = 1;
    double t = angle[i] - k;
    Sprite *a = flipper_sprite(i, k), *b = flipper_sprite(i, k + 1);
    Pose pa, pb, p;
    if (!pose(a, &pa) || !pose(b, &pb)) return 0;
    double dl = hypot(pa.x0 - pb.x0, pa.y0 - pb.y0), dr = hypot(pa.x1 - pb.x1, pa.y1 - pb.y1);
    double la = hypot(pa.x1 - pa.x0, pa.y1 - pa.y0), lb = hypot(pb.x1 - pb.x0, pb.y1 - pb.y0);
    double w = lerp(atan2(pa.y1 - pa.y0, pa.x1 - pa.x0), atan2(pb.y1 - pb.y0, pb.x1 - pb.x0), t), l = lerp(la, lb, t);
    if (dl <= dr) {
        p.x0 = lerp(pa.x0, pb.x0, t), p.y0 = lerp(pa.y0, pb.y0, t);
        p.x1 = p.x0 + l * cos(w), p.y1 = p.y0 + l * sin(w);
    } else {
        p.x1 = lerp(pa.x1, pb.x1, t), p.y1 = lerp(pa.y1, pb.y1, t);
        p.x0 = p.x1 - l * cos(w), p.y0 = p.y1 - l * sin(w);
    }
    out[0] = t < .5 ? (Shear){a, pa, p, 1} : (Shear){b, pb, p, 1};
    out[1] = t < .5 ? (Shear){b, pb, p, t} : (Shear){a, pa, p, 1 - t};
    return 2;
}
static int flipper_shown[MAX_FLIPPERS]; /* the game hides one until it is earned */
static int flipper_moves(int i) { return flipper_shown[i] && fabs(angle[i] - flipper_state(i, 0)) > .001; }

/* The game takes one step per image. The shown flipper moves at the same speed, but starts
 * right when the key is pressed or released instead of at the next step. */
static void move_flippers(double now)
{
    static double last;
    double d = (now - last) / STEP_MS;
    last = now;
    int allowed = flippers_enabled();
    for (int i = 0; i < nflippers(); i++) {
        int state = flipper_state(i, 0), old = flipper_state(i, 1), side = i & 1;
        int down = flipper_key(side);
        double goal = state != 1 ? state : old == 0 ? 2 : old == 2 ? 0 : 1;
        if (allowed && down != key_seen[side]) goal = down ? 2 : 0;
        if (parts) goal = frozen() ? flip[side].state : flip[side].want ? 2 : 0;
        if (d < 0 || d > 4) angle[i] = goal;
        else if (angle[i] < goal) angle[i] = angle[i] + d > goal ? goal : angle[i] + d;
        else angle[i] = angle[i] - d < goal ? goal : angle[i] - d;
    }
}

/* ---- The image between two steps */
enum { SHADOW, FLIPPER, SPRITE };
typedef struct { int kind, flipper, clip; Sprite *s; double x, y, scale; SDL_FRect area; int depth; } Item;
static Item item[256];
static int nitem, scene;
static u32 plain[SCR_W * SCR_H]; /* the step without balls */
static u32 plain_step = ~0u;
typedef struct { double x, y; int on; } Point;
static Point shadow0[NBALL], shadow1[NBALL]; /* shadows at the last two steps */

static int ball_of(u32 entry) { u32 d = M32(entry + E_BALL) - A_BALLS; return d < NBALL * BALL_SIZE ? (int)(d / BALL_SIZE) : -1; }

static void build_plain(void)
{
    static u32 fb[SCR_W * SCR_H];
    u32 list = M32(A_LIST), old = M32(A_LIST_OLD), n = M16(A_COUNT_OLD);
    const u32 *pal = gdi_colors(page_bits(A_PAGE));
    if (pal && memcmp(pal, sprite_pal, sizeof sprite_pal)) { sprites_flush(); memcpy(sprite_pal, pal, sizeof sprite_pal); }
    for (int i = 0; i < nflippers(); i++) {
        Sprite *s = flipper_sprite(i, flipper_state(i, 0));
        int all = 0, same = 0;
        for (int y = 0; s && y < s->h; y++)
            for (int x = 0; x < s->w; x++) {
                u32 c = s->px[y * s->w + x];
                if (c) all++, same += (g_fb[(y + s->y) * SCR_W + x + s->x] & 0xffffff) == (c & 0xffffff);
            }
        flipper_shown[i] = same * 3 > all;
    }
    memcpy(shadow0, shadow1, sizeof shadow0);
    memset(shadow1, 0, sizeof shadow1);
    for (u32 e = old + list0 * ENTRY; e < old + list1 * ENTRY; e += ENTRY) {
        int b = ball_of(e);
        if (b >= 0 && (M32(e + E_FLAGS) & FL_SHADOW)) shadow1[b] = (Point){(i32)M32(e + E_X), (i32)M32(e + E_Y), 1};
    }
    memcpy(fb, g_fb, sizeof fb);
    save(A_LIST, 0x14);
    save(list, 150 * ENTRY);
    save(page_bits(A_PAGE), SCR_W * SCR_H);
    save(page_bits(A_BACK), SCR_W * SCR_H);
    memcpy(GP(list), GP(old), list0 * ENTRY);
    memcpy(GP(list + list0 * ENTRY), GP(old + list1 * ENTRY), (n - list1) * ENTRY);
    M16(A_COUNT) = (u16)(list0 + n - list1);
#ifdef ULTRA_PINBALL
    save(0x46f16c, 0x9c);
    save(A_BALL, 4);
    save(A_FLIPPERS, MAX_FLIPPERS * FLIPPER_SIZE);
    save(A_PAGE, 0x10);
    if (M32(0x46f16c)) { /* the marker drawn after the list: once more as it is */
        M32(0x46f178) = (M32(0x46f178) + 11) % 12;
        M32(0x46f17c) = 9;
    }
#elif defined LOST_CONTINENT
    save(A_FLIPPERS - 0x10, MAX_FLIPPERS * FLIPPER_SIZE);
    save(A_BALL, 4);
    save(0x43d0b8, 4); /* distance of the ball that is being drawn */
    save(0x4426d0, 4);
#endif
    gcall(F_DRAW_LIST, 0, NULL);
    memcpy(plain, g_fb, sizeof plain);
    restore();
    memcpy(g_fb, fb, sizeof fb);
}

/* Rectangles the game keeps with the bitmaps of both pages: clipping, last sprite */
static void page_rects(int put_back)
{
    static u8 was[4][16];
    u32 b0 = M32(M32(A_PAGE) + 12), b1 = M32(M32(A_BACK) + 12), rect[4] = {M32(b0) + 0x30, b0 + 0x18, M32(b1) + 0x30, b1 + 0x18};
    for (int i = 0; i < 4; i++)
        if (put_back) memcpy(GP(rect[i]), was[i], 16);
        else memcpy(was[i], GP(rect[i]), 16);
}
/* Once per step, before anything of the next one is calculated */
static void prepare(void)
{
    if (!flush && plain_step == M32(A_STEP)) return;
    cpu_t regs = R;
    page_rects(0);
    busy = 1;
    if (flush) sprites_flush(), flush = 0;
    build_plain();
    plain_step = M32(A_STEP);
    page_rects(1);
    busy = 0;
    R = regs;
}

static void add_flipper(int i, SDL_FRect area, int clip)
{
    if (nitem < 256) item[nitem++] = (Item){FLIPPER, i, clip, NULL, 0, 0, 1, area, 0};
}
static void add_sprite(int kind, Sprite *s, double x, double y, double scale, SDL_FRect area, int clip)
{
    if (s && nitem < 256) item[nitem++] = (Item){kind, 0, clip, s, x, y, scale, area, 0};
}
/* Colours of a sprite with a border of one pixel, three times as large */
static u32 *enlarged(const Sprite *s)
{
    int w = (s->w + 2) * 3, h = (s->h + 2) * 3;
    u32 *t = malloc(w * h * 4);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int X = x / 3 - 1, Y = y / 3 - 1, best = 99;
            u32 c = 0;
            if (X >= 0 && Y >= 0 && X < s->w && Y < s->h) c = s->px[Y * s->w + X];
            for (int j = -1; !(c >> 24) && j <= 1; j++) /* colour under transparent edges, for filtering */
                for (int i = -1; i <= 1; i++) {
                    int u = X + i, v = Y + j;
                    if (u < 0 || v < 0 || u >= s->w || v >= s->h || !s->px[v * s->w + u] || i * i + j * j >= best) continue;
                    best = i * i + j * j;
                    c = s->px[v * s->w + u] & 0xffffff;
                }
            t[y * w + x] = c;
        }
    return t;
}
#ifdef LOST_CONTINENT
/* The game paints the reflection of the table into the bitmap of the ball, so it changes all the time */
static void update_ball(Sprite *s)
{
    u32 b = s ? gcall(F_GET_BITMAP, 2, (u32[]){s->anim, s->index}) : 0, im = b ? M32(b + 8) : 0;
    if (!im) return;
    u32 pitch = M32(im + 8), bits = M32(im + 0x14);
    int changed = 0;
    for (int y = 0; y < s->h; y++)
        for (int x = 0; x < s->w; x++) {
            u32 *d = &s->px[y * s->w + x], c = sprite_pal[M8(bits + (u32)(y + s->y) * pitch + (u32)(x + s->x))] | 0xff000000;
            if (*d && *d != c) *d = c, changed = 1;
        }
    if (changed && s->tex) {
        u32 *t = enlarged(s);
        SDL_UpdateTexture(s->tex, NULL, t, (s->w + 2) * 12);
        free(t);
    }
}
#else
static void update_ball(Sprite *s) { (void)s; }
#endif
/* The last item is a ball or its shadow: parts of the table can be in front of it */
static void set_depth(int before, u32 depth)
{
    if (nitem > before) item[before].depth = (i16)depth;
}
static int overlaps(SDL_FRect a, const Sprite *s, double x, double y)
{
    x += s->x, y += s->y;
    return x < a.x + a.w && x + s->w > a.x && y < a.y + a.h && y + s->h > a.y;
}

/* Exact version of the game's projection, which cuts everything to whole pixels: corner and size
 * of the ball (it is centred with its real size, but only drawn with 14 to 20 pixels) */
#ifdef LOST_CONTINENT
static void view(const double p[3], double *x, double *y)
{
    u32 c = M32(A_CAMERA);
    double v[3] = {0};
    for (u32 k = 0; k < 3; k++)
        for (u32 j = 0; j < 3; j++) v[k] += (p[j] - (i16)M16(c + 8 + 2 * j)) * (i16)M16(c + 0x20 + 6 * j + 2 * k) / 16384.;
    double s = v[2] < 0 ? (i16)M16(c + 0x34) / -v[2] : 0;
    *x = (i16)M16(c + 0x36) + v[0] * s;
    *y = (i16)M16(c + 0x38) - v[1] * s;
}
#endif
static void project(int i, const double p[3], double *x, double *y, double *size)
{
#ifdef LOST_CONTINENT
    double edge[3] = {2 * (i16)M16(A_BALLS + (u32)i * BALL_SIZE + 0x14), p[1], p[2]}, cy;
    view(edge, size, &cy);
    *size = fabs(SCR_W / 2 - *size);
    view(p, x, y);
    *x -= *size / 2, *y -= *size / 2;
#else
    double v[3], s = 1 << (M16(A_VIEW_SHIFT) & 15);
    for (u32 k = 0; k < 3; k++) {
        v[k] = (i32)M32(A_VIEW + 0x4c + 4 * k);
        for (u32 j = 0; j < 3; j++) v[k] += p[j] * (i16)M16(A_VIEW + 4 + 6 * j + 2 * k) / 16384.;
    }
    u32 r = M32(A_BALLS + (u32)i * BALL_SIZE + 0x14);
    *size = (2 * r + (r >> 1)) * s / v[1];
    *x = v[0] * s / v[1] + (i16)M16(A_VIEW_SHIFT + 2) - *size / 2;
    *y = (i16)M16(A_VIEW_SHIFT + 4) - v[2] * s / v[1] - *size / 2;
#endif
#if defined ULTRA_PINBALL || defined LOST_CONTINENT
    *x -= 1, *y -= 1; /* the bitmap has a border */
#endif
    if (*x < 0) *x = 0;
    *size = *size < 14 ? 14 : *size > 20 ? 20 : *size;
}

/* The game puts shadows on whole pixels. Their distance to the ball changes slowly, so smooth that. */
static Point shadow_way[NBALL];
static void follow(Point *w, double *x, double *y, double bx, double by, double passed)
{
    double dx = *x - bx, dy = *y - by, k = 1 - exp(-passed / 40);
    if (!w->on || fabs(dx - w->x) > 3 || fabs(dy - w->y) > 3) *w = (Point){dx, dy, 1};
    w->x += (dx - w->x) * k, w->y += (dy - w->y) * k;
    *x = bx + w->x, *y = by + w->y;
}

static void draw_between(double f, double passed)
{
    static u32 fb[SCR_W * SCR_H];
    static u8 entries[150 * ENTRY];
    struct { double x, y, size; int seen; SDL_FRect area; } ball[NBALL] = {0};
    u32 list = M32(A_LIST), old = M32(A_LIST_OLD), n = M16(A_COUNT_OLD), count = 0;
    cpu_t regs = R;
    page_rects(0);
    busy = 1;
    if (parts) read_balls();

    /* the game lists the balls and what covers them */
    save(A_LIST, 0x14);
    save(list, 150 * ENTRY);
#ifdef ULTRA_PINBALL
    save(A_BALLS, NBALL * BALL_SIZE);
    save(A_BALL, 4);
    save(0x46cac0, 0x30);
    save(0x46f16c, 0x9c);
    save(A_PAGE, 0x10);
#else
    save(A_BALL_STATE, A_BALLS + NBALL * BALL_SIZE - A_BALL_STATE);
#endif
    save(A_LAYERS, layers() * LAYER_SIZE);
#ifdef LOST_CONTINENT
    save(0x449ccc, 4);   /* a ball is near the score */
    save(0x445314, 8);   /* result of the projection */
#else
    save(A_VIEW, 0x80);
#endif
    for (u32 i = 0; i < layers(); i++) {
        u32 l = A_LAYERS + i * LAYER_SIZE + 0x10;
        M32(l) = layer_flags[i] | (parts ? M32(l) : 0);
    }
    double pos[NBALL][3];
    for (int i = 0; i < NBALL; i++)
        for (int k = 0, m = moves(i); k < 3; k++) {
            pos[i][k] = m ? lerp(prev[i].p[k], cur[i].p[k], f) : cur[i].p[k];
            if (m) M16(A_BALLS + i * BALL_SIZE + 6 + 2 * k) = (u16)(i16)lrint(pos[i][k]);
        }
    M16(A_COUNT) = 0;
    call_guest(F_DRAW_BALLS, 0, NULL);
    count = M16(A_COUNT);
    if (count > 150) count = 0;
    memcpy(entries, GP(list), count * ENTRY);
    for (int i = 0; i < NBALL; i++) if (cur[i].on) project(i, pos[i], &ball[i].x, &ball[i].y, &ball[i].size);
    restore();
    R = regs;

#define E32(e, o) (*(mu32 *)(entries + (e) * ENTRY + (o))).v
#ifdef E_DEPTH
#define DEPTH(e) E32(e, E_DEPTH)
#else
#define DEPTH(e) 0
#endif
    nitem = 0;
    for (u32 e = 0; e < count; e++) {
        int b = (int)((E32(e, E_BALL) - A_BALLS) / BALL_SIZE);
        if (b < 0 || b >= NBALL || !E32(e, E_BITMAP)) continue;
        double x = (i32)E32(e, E_X), y = (i32)E32(e, E_Y), w = E32(e, E_W), h = E32(e, E_H);
        if (E32(e, E_FLAGS) & FL_SHADOW) {
            if (moves(b) && shadow0[b].on && shadow1[b].on && hypot(shadow1[b].x - shadow0[b].x, shadow1[b].y - shadow0[b].y) < 80)
                x = lerp(shadow0[b].x, shadow1[b].x, f), y = lerp(shadow0[b].y, shadow1[b].y, f);
            if (parts) follow(&shadow_way[b], &x, &y, ball[b].x, ball[b].y, passed);
            int at = nitem;
            add_sprite(SHADOW, sprite(E32(e, E_BITMAP), E32(e, E_SIZE), 1), x, y, 1, (SDL_FRect){0}, 0);
            set_depth(at, DEPTH(e));
        } else {
            w = h = ball[b].size;
            x = ball[b].x, y = ball[b].y;
        }
        SDL_FRect r = {(float)x - 1, (float)y - 1, (float)w + 3, (float)h + 3};
        if (ball[b].seen) SDL_UnionFRect(&ball[b].area, &r, &ball[b].area);
        else ball[b].area = r;
        ball[b].seen = 1;
    }
    for (int i = 0; i < nflippers(); i++) if (flipper_moves(i)) add_flipper(i, (SDL_FRect){0}, 0);
    u32 fanim = M32(A_FLIPPER_ANIM), nf = (u32)nflippers();
    for (u32 e = 0; e < count; e++) {
        int b = (int)((E32(e, E_BALL) - A_BALLS) / BALL_SIZE);
        u32 index = E32(e, E_INDEX), fl = E32(e, E_FLAGS), an = E32(e, E_ANIM);
        if (b < 0 || b >= NBALL || !ball[b].seen || (fl & FL_SHADOW)) continue;
        if (E32(e, E_BITMAP)) {
            u32 z = E32(e, E_SIZE);
            int at = nitem;
            Sprite *s = sprite(E32(e, E_BITMAP), z, 1);
            update_ball(s);
            add_sprite(SPRITE, s, ball[b].x, ball[b].y, ball[b].size / (20 - (int)z), (SDL_FRect){0}, 0);
            set_depth(at, DEPTH(e));
        } else if (an == fanim && index - 1 < 3 * nf) { if (flipper_shown[(index - 1) / 3]) add_flipper((int)(index - 1) / 3, ball[b].area, 1); }
        else if (E32(e, E_USED)) add_sprite(SPRITE, sprite(an, index, 0), fl & FL_PLACED ? (i32)E32(e, E_X) : 0, fl & FL_PLACED ? (i32)E32(e, E_Y) : 0, 1, ball[b].area, 1);
    }
    /* whatever the game draws after the balls */
    for (u32 e = old + list1 * ENTRY; e < old + n * ENTRY; e += ENTRY) {
        u32 an = M32(e + E_ANIM), index = M32(e + E_INDEX), fl = M32(e + E_FLAGS);
        if (!M32(e + E_USED) || (fl & FL_SKIP)) continue;
        double x = fl & FL_PLACED ? (i32)M32(e + E_X) : 0, y = fl & FL_PLACED ? (i32)M32(e + E_Y) : 0; /* otherwise at its own place */
        for (int b = 0; b < NBALL; b++) {
            if (!ball[b].seen) continue;
            if (an == fanim && index - 1 < 3 * nf) { if (flipper_shown[(index - 1) / 3]) add_flipper((int)(index - 1) / 3, ball[b].area, 1); }
            else { Sprite *s = sprite(an, index, 0); if (s && overlaps(ball[b].area, s, x, y)) add_sprite(SPRITE, s, x, y, 1, ball[b].area, 1); }
        }
    }

    memcpy(fb, g_fb, sizeof fb);
    memcpy(g_fb, plain, sizeof plain);
    const u8 *back = GP(page_bits(A_BACK));
    for (int i = 0; i < nflippers(); i++) {
        Sprite *s = flipper_sprite(i, flipper_state(i, 0));
        int gone = flipper_moves(i);
        for (int y = 0; s && y < s->h; y++)
            for (int x = 0; x < s->w; x++) {
                u32 c = s->px[y * s->w + x], *d = &g_fb[(y + s->y) * SCR_W + x + s->x], clean = sprite_pal[back[(y + s->y) * SCR_W + x + s->x]];
                if (!c) continue;
                if (gone && *d == (c & 0xffffff)) *d = clean;
                else if (!gone && flipper_shown[i] && *d == clean) *d = c & 0xffffff; /* erased along with a ball */
            }
    }
    scene = 1;
    video_present(1);
    scene = 0;
    memcpy(g_fb, fb, sizeof fb);
    page_rects(1);
    R = regs;
    busy = 0;
}

static SDL_Texture *texture(SDL_Renderer *ren, Sprite *s)
{
    if (s->tex) return s->tex;
    int w = (s->w + 2) * 3, h = (s->h + 2) * 3;
    u32 *t = enlarged(s);
    s->tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (s->tex) {
        SDL_UpdateTexture(s->tex, NULL, t, w * 4);
        SDL_SetTextureBlendMode(s->tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(s->tex, SDL_ScaleModeLinear);
    }
    free(t);
    return s->tex;
}
#ifdef A_DEPTH
/* The same without the pixels that are behind something, NULL if there are none.
 * The game compares the distance of the ball with that of every pixel of the table. */
static SDL_Texture *visible_part(SDL_Renderer *ren, const Item *t)
{
    static SDL_Texture *tex[2 * NBALL];
    static int next;
    const Sprite *s = t->s;
    int w = (s->w + 2) * 3, h = (s->h + 2) * 3, hidden = 0;
    u32 map = M32(A_DEPTH);
    if (!t->depth || !map || w > 96 || h > 96) return NULL;
    u32 *px = enlarged(s);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int u = (int)floor(t->x + (s->x - 1 + (x + .5) / 3) * t->scale), v = (int)floor(t->y + (s->y - 1 + (y + .5) / 3) * t->scale);
            if (u < 0 || v < 0 || u >= SCR_W || v >= SCR_H || (i16)M16(map + (u32)(v * SCR_W + u) * 2) > t->depth) continue;
            hidden += px[y * w + x] >> 24 != 0;
            px[y * w + x] &= 0xffffff;
        }
    SDL_Texture **x = &tex[next];
    if (hidden) {
        next = (next + 1) % (2 * NBALL);
        if (!*x && (*x = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 96, 96))) {
            SDL_SetTextureBlendMode(*x, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(*x, SDL_ScaleModeLinear);
        }
        if (*x) SDL_UpdateTexture(*x, &(SDL_Rect){0, 0, w, h}, px, w * 4);
    }
    free(px);
    return hidden ? *x : NULL;
}
#endif
static void render_flipper(SDL_Renderer *ren, SDL_Rect r, double k, int i)
{
    static const int tri[6] = {0, 1, 2, 2, 1, 3};
    Shear im[2];
    int n = flipper_images(i, im);
    for (int m = 0; m < n; m++) {
        const Pose *a = &im[m].from, *b = &im[m].to;
        Sprite *s = im[m].s;
        if (im[m].alpha <= 0) continue;
        SDL_Vertex v[4];
        for (int c = 0; c < 4; c++) {
            /* corners of the texture: position along the centre line, distance from it */
            double sx = c & 1 ? s->x + s->w + 1 : s->x - 1, sy = c & 2 ? s->y + s->h + 1 : s->y - 1;
            double q = (sx - a->x0) / (a->x1 - a->x0);
            double dx = lerp(b->x0, b->x1, q), dy = lerp(b->y0, b->y1, q) + sy - lerp(a->y0, a->y1, q);
            v[c].position = (SDL_FPoint){(float)(r.x + dx * k), (float)(r.y + dy * k)};
            v[c].color = (SDL_Color){255, 255, 255, (u8)lrint(255 * im[m].alpha)};
            v[c].tex_coord = (SDL_FPoint){c & 1 ? 1.f : 0.f, c & 2 ? 1.f : 0.f};
        }
        SDL_RenderGeometry(ren, texture(ren, s), v, 4, tri, 6);
    }
}
/* Balls and flippers at their exact positions; r is the table on the screen */
void enh_render(SDL_Renderer *ren, SDL_Rect r)
{
    double k = r.w / (double)SCR_W;
    if (!scene) return;
    for (int i = 0; i < nitem; i++) {
        Item *t = &item[i];
        SDL_Rect c = {r.x, r.y, r.w, (int)(TABLE_H * k)};
        if (t->clip) {
            SDL_Rect a = {r.x + (int)floor(t->area.x * k), r.y + (int)floor(t->area.y * k), (int)ceil(t->area.w * k) + 1, (int)ceil(t->area.h * k) + 1};
            if (!SDL_IntersectRect(&a, &c, &c)) continue;
        }
        SDL_RenderSetClipRect(ren, &c);
        if (t->kind == FLIPPER) { render_flipper(ren, r, k, t->flipper); continue; }
        Sprite *s = t->s;
        SDL_FRect d = {(float)(r.x + (t->x + (s->x - 1) * t->scale) * k), (float)(r.y + (t->y + (s->y - 1) * t->scale) * k),
                       (float)((s->w + 2) * t->scale * k), (float)((s->h + 2) * t->scale * k)};
#ifdef A_DEPTH
        SDL_Texture *part = visible_part(ren, t);
        if (part) { SDL_RenderCopyF(ren, part, &(SDL_Rect){0, 0, (s->w + 2) * 3, (s->h + 2) * 3}, &d); continue; }
#endif
        SDL_RenderCopyF(ren, texture(ren, s), NULL, &d);
    }
    SDL_RenderSetClipRect(ren, NULL);
}

int enh_stepping(void) { return in_loop; }
int enh_busy(void) { return busy; }

/* True while enh_idle() decides when an image is shown */
int enh_presents(void) { return g_fps && in_loop && have_balls && SDL_GetTicks() - last_frame < 100; }

/* Called when the game has nothing to do; returns 1 if it took care of display and waiting */
int enh_idle(void)
{
    u32 n = M16(A_COUNT_OLD);
    if (!g_fps || !waiting || !have_balls || busy) return 0;
    if (list1 < list0 || (u32)list1 > n || n > 110 || !page_bits(A_PAGE) || !page_bits(A_BACK)) return 0;
    if (!user_covers(M32(M32(A_PAGE) + 8))) return 0; /* a dialog is in front */
    double now = fine_ticks(), left = (double)deadline - now;
    if (g_fps > 0 && now < next_frame) {
        double w = next_frame - now;
        if (left < w) w = left;
        SDL_Delay(w > 2 ? 1 : 0);
        return 1;
    }
    if (left <= 0) return 1;
    if (g_fps > 0) {
        next_frame += 1000. / g_fps;
        if (next_frame < now || next_frame > now + 1000) next_frame = now + 1000. / g_fps;
    }
    double f = 1 - left / STEP_MS;
    if (f < 0) f = 0;
    prepare();
    if (parts) physics_until((int)(f * 100));
    move_flippers(now);
    static double last_draw;
    draw_between(f, now - last_draw);
    last_draw = now;
    last_frame = SDL_GetTicks();
    g_frames++;
    return 1;
}

/* ---------------------------------------------------------------- Widescreen */
/* Only while the table is visible, not for menus, dialogs and videos */
int enh_wide(void)
{
    return g_wide && in_loop && !overlay_open() && M32(A_PAGE) && user_covers(M32(M32(A_PAGE) + 8));
}

/* Text has a soft shadow, which is darkened stone: grey and not brighter than the empty panel */
static int stone(u32 c, u32 empty)
{
    int v[2][3], hi = 0, lo = 255;
    for (int k = 0; k < 3; k++) {
        v[0][k] = c >> 8 * k & 255, v[1][k] = empty >> 8 * k & 255;
        if (v[0][k] > hi) hi = v[0][k];
        if (v[0][k] < lo) lo = v[0][k];
    }
    return hi - lo < 40 && v[0][0] + v[0][1] + v[0][2] <= v[1][0] + v[1][1] + v[1][2] + 60;
}
/* Contents of the status panel as ARGB, SCR_W x PANEL_H */
void enh_panel(u32 *out)
{
    static u8 solid[PANEL_H][SCR_W];
    u32 bits = page_bits(A_BACK);
    const u32 *pal = bits ? gdi_colors(page_bits(A_PAGE)) : NULL;
#ifdef ULTRA_PINBALL
    (void)bits, (void)stone;
#endif
    int count = 0;
    memset(out, 0, SCR_W * PANEL_H * 4);
    if (!pal) return;
#ifdef LOST_CONTINENT /* everything that is not table. Moving parts of the table do not reach the texts, only their rectangles do */
    const u8 *page = GP(page_bits(A_PAGE));
    (void)stone, (void)count;
    for (int i = 0; i < PANEL_H * SCR_W; i++) solid[i / SCR_W][i % SCR_W] = i < (PANEL_H - 2) * SCR_W && page[PANEL_Y * SCR_W + i] != M8(bits + PANEL_Y * SCR_W + i);
    for (u32 k = 0; k < 2; k++) {
        u32 e = M32(k ? A_LIST_OLD : A_LIST), n = M16(k ? A_COUNT_OLD : A_COUNT);
        for (; n && n < 150; n--, e += ENTRY) {
            int x0 = (i32)M32(e + E_X), y0 = (i32)M32(e + E_Y) - PANEL_Y, x1 = x0 + (i32)M32(e + E_W), y1 = y0 + (i32)M32(e + E_H);
            int right = M32(A_NPLAYERS) > 2 && ball_of(e) < 0 ? (int)M32(A_STATUS + 0x90) : SCR_W; /* scores on the right stay */
            for (int y = y0 < 0 ? 0 : y0; y < y1 && y < PANEL_H; y++) for (int x = x0 < 0 ? 0 : x0; x < x1 && x < right; x++) solid[y][x] = 0;
        }
    }
#else
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < SCR_W; x++) {
            u32 i = (u32)(y + PANEL_Y) * SCR_W + x;
            #ifdef ULTRA_PINBALL /* the panel is black, unlit parts of the digits are dark */
            u32 c = g_fb[i];
            count += solid[y][x] = (c & 255) + (c >> 8 & 255) + (c >> 16 & 255) > 150;
#else
            count += solid[y][x] = x >= 4 && x < SCR_W - 4 && y < PANEL_H - 3 && g_fb[i] != pal[M8(bits + i)];
#endif
        }
    if (count > SCR_W * PANEL_H / 2) return; /* panel is just being replaced */
#ifndef ULTRA_PINBALL
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < SCR_W; x++) {
            u32 i = (u32)(y + PANEL_Y) * SCR_W + x;
            if (solid[y][x] && stone(g_fb[i], pal[M8(bits + i)])) solid[y][x] = 0; /* the outline below replaces it */
        }
#endif
#endif
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < SCR_W; x++) {
            if (solid[y][x]) { out[y * SCR_W + x] = 0xff000000 | g_fb[(y + PANEL_Y) * SCR_W + x]; continue; }
            int best = 99; /* dark outline for legibility */
            for (int j = -2; j <= 2; j++)
                for (int i = -2; i <= 2; i++)
                    if (y + j >= 0 && y + j < PANEL_H && x + i >= 0 && x + i < SCR_W && solid[y + j][x + i] && i * i + j * j < best) best = i * i + j * j;
            if (best <= 5) out[y * SCR_W + x] = best <= 2 ? 0xe0000000 : 0x80000000;
        }
}
#endif
