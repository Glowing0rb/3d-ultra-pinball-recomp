/* Menus and minigames without a mouse. All games keep a list of everything that can be clicked
 * (the same library, only at other addresses). */
#include "rt.h"
#include "game.h"

#define C_NEXT 0x00
#define C_ID 0x0c
#define C_TYPE 0x10
#define C_GROUP 0x14
#define C_X 0x1c
#define C_Y 0x20
#define C_W 0x24
#define C_H 0x28
#define C_PROC 0x30
#define C_FLAGS 0x34
#define C_PAGE 0x3c
#define P_WINDOW 0x08
#define P_X 0x10
#define P_Y 0x14
#define TYPE_BUTTON 6
#define DISABLED 8

/* The few things the list does not tell */
#ifdef ULTRA_PINBALL
#define KEYS_WANTED (has(0x4a3f) && M32(0x462670) < 4)                       /* waits for the new key of a function */
static const u16 firsts[] = {0x2713, 0x2ee9, 0};        /* selected at first: Play Pinball, OK of a new game */
static const u16 backs[] = {0x36b2, 0x3a99, 0x32ca, 0x2eea, 0x4a3a, 0}; /* what Escape presses: Cancel, No, OK of the scores */
static const u16 forget[] = {0x36b1, 0x3aa8, 0x2ee9, 0}; /* not selected again next time: OK, Reset of the scores */
#define IS_SWITCH(id) 0
#define SHOOTER 0
#define MEMORY 0
#define PICKER (has(0x2af9) && has(0x2afb))             /* choice of an award with the flipper keys */
#elif defined LOST_CONTINENT
#define KEYS_WANTED (has(0xb3b1) && M32(0x44e0a4) < 6)
static const u16 firsts[] = {0x2711, 0x2b01, 0};
static const u16 backs[] = {0x2ee5, 0x59df, 0x734a, 0xb3b2, 0x2b02, 0x4652, 0x4a3a, 0x4269, 0x80ec, 0x84d4, 0x88bc, 0};
static const u16 forget[] = {0x2ee4, 0x426a, 0x59de, 0x7349, 0xb3b1, 0x2b01, 0};
static int is_switch(u32 id) /* not buttons for the game: volume, skill, detail, keys */
{
    return (id >= 0x2ee1 && id <= 0x2ef4 && id != 0x2eeb && id != 0x2ef0) || (id >= 0x59d9 && id <= 0x59dd) ||
           (id >= 0x733d && id <= 0x7348) || (id >= 0xb3b3 && id <= 0xb3bd) || id == 0xb3c5;
}
#define IS_SWITCH(id) is_switch(id)
#define SHOOTER 0
#define MEMORY 0
#define PICKER 0
#else
#define KEYS_WANTED (has(0xb3b1) && M32(0x475738) < 6)
static const u16 firsts[] = {0x3a9b, 0x2b01, 0};
static const u16 backs[] = {0x2ee5, 0x59df, 0x734a, 0xb3b2, 0x2b02, 0x4652, 0x4a3a, 0x4269, 0};
static const u16 forget[] = {0x2ee4, 0x426a, 0x59de, 0x7349, 0xb3b1, 0x2b01, 0};
#define IS_SWITCH(id) (((id) >= 0x59d9 && (id) <= 0x59dd) || (id) == 0xb3c5) /* candles, not buttons for the game */
#define SHOOTER (has(0x3e80) || has(0x7918))            /* Shooting Gallery, Ghostaga: only one key */
#define MEMORY (has(0x9c41))                            /* the goblins: the game has its own selection */
#define PICKER 0
#define A_MEMORY_SEL 0x461394u
#define A_MEMORY_TURN 0x461360u
#endif

typedef struct { u32 id; int x, y, w, h; } Item;
static Item it[64];
static int nit, nall;
static u32 all[128];             /* everything in reach, also what cannot be selected */
static u32 sel, ctx, ctx_time;   /* ids: selection, first button of the dialog */
static int on, hidden, pressed, px_, py_;
static struct { u32 ctx, sel; } memo[16];
static int nmemo;

static int has(u32 id) { for (int i = 0; i < nall; i++) if (all[i] == id) return 1; return 0; }
static Item *item(u32 id) { for (int i = 0; i < nit; i++) if (it[i].id == id) return &it[i]; return NULL; }
static int edit(void) { return user_editing(NULL); } /* a text field has the focus */
static void scan(void)
{
    nit = nall = 0;
    for (u32 c = M32(A_CONTROLS), n = 0; c && c < GUEST_SIZE - 0x100 && n < 512; c = M32(c + C_NEXT), n++) {
        u32 p = M32(c + C_PAGE), id = M32(c + C_ID), type = M32(c + C_TYPE);
        if (!p || p >= GUEST_SIZE - 0x100 || M32(c + C_FLAGS) & DISABLED) continue;
        int x = M32(c + C_X) - M32(p + P_X), y = M32(c + C_Y) - M32(p + P_Y), w = M32(c + C_W), h = M32(c + C_H), ox, oy;
        if (w < 1 || h < 1 || !user_window_at(M32(p + P_WINDOW), x + w / 2, y + h / 2, &ox, &oy)) continue;
        if (nall < 128) all[nall++] = id;
        if ((type == TYPE_BUTTON || IS_SWITCH(id)) && nit < 64) it[nit++] = (Item){id, x + ox, y + oy, w, h};
    }
}
static void remember(void)
{
    int i = 0;
    while (i < nmemo && memo[i].ctx != ctx) i++;
    if (i == 16) i = 0;
    if (i == nmemo) nmemo++;
    memo[i].ctx = ctx, memo[i].sel = sel;
    for (int k = 0; forget[k]; k++) if (sel == forget[k]) memo[i].sel = 0;
    for (int k = 0; backs[k]; k++) if (sel == backs[k]) memo[i].sel = 0;
}
/* The game itself highlights what is under the pointer */
static void point(void)
{
    Item *s = item(sel);
    if (s) user_mouse(0x200, s->x + s->w / 2, s->y + s->h / 2);
}
/* Look at the screen again: did another dialog open? */
static void refresh(void)
{
    u32 low = 0, old = sel, oldctx = ctx;
    scan();
    for (int i = 0; i < nit; i++) if (!low || it[i].id < low) low = it[i].id;
    if (!low && (SHOOTER || PICKER)) low = 1;
    if (low != ctx) {
        ctx = low, ctx_time = SDL_GetTicks(), sel = 0;
        for (int i = 0; i < nmemo; i++) if (memo[i].ctx == ctx) sel = memo[i].sel;
    }
    if (nit && !item(sel)) {
        sel = low;
        for (int i = 0; firsts[i]; i++) if (item(firsts[i])) sel = firsts[i];
    }
#ifdef A_MEMORY_SEL
    if (MEMORY) sel = (i32)M32(A_MEMORY_TURN) == -1 ? 0x9c41 + (M32(A_MEMORY_SEL) & 3) : 0;
#endif
    if (sel != old || ctx != oldctx) g_dirty = 1;
    if (on && ctx > 1 && ctx != oldctx) point();
    int hide = on && ctx > 1;
    if (hide != hidden) { hidden = hide; user_cursor_refresh(); g_dirty = 1; }
}
int nav_hides_cursor(void) { return hidden; }
static void turn(int v)
{
    if (on == v) return;
    on = v;
    refresh();
    g_dirty = 1;
}
void nav_pointer(void) { turn(0); }
void nav_gamepad(void) { on = 1; }
int nav_menu(void) { refresh(); return ctx != 0; }
int nav_in_menu(void) { return ctx != 0; }
int nav_shooter(void) { return SHOOTER; }

static int gap(int a, int la, int b, int lb) { return a + la < b ? b - a - la : b + lb < a ? a - b - lb : 0; }
static void move(int dx, int dy)
{
    if (!on) { turn(1); return; } /* the first press only shows the selection */
    Item *s = item(sel), *best = NULL;
    if (!s) return;
    int cx = 2 * s->x + s->w, cy = 2 * s->y + s->h, min = 1 << 30;
    for (int wrap = 0; wrap < 2 && !best; wrap++)
        for (int i = 0; i < nit; i++) {
            Item *t = &it[i];
            if (t == s) continue;
            int x = 2 * t->x + t->w - cx, y = 2 * t->y + t->h - cy;
            int ahead = (dx ? x * dx : y * dy) / 2, side = abs(dx ? y : x) / 2;
            int off = dx ? gap(s->y, s->h, t->y, t->h) : gap(s->x, s->w, t->x, t->w);
            if (wrap) { if (ahead >= 0 || off) continue; } /* the other end of the same row */
            else if (ahead < 8 || off > 2 * ahead) continue;
            int score = ahead + 3 * off + side / 3;
            if (score < min) min = score, best = t;
        }
    if (!best) return;
    sel = best->id;
    point();
    remember();
    g_dirty = 1;
}
static void press(int down, u32 id)
{
    if (!down) {
        if (pressed) user_mouse(0x202, px_, py_);
        pressed = 0;
        return;
    }
    Item *s = item(id);
    if (!s || pressed || SDL_GetTicks() - ctx_time < 300) return; /* not by accident when a dialog pops up */
    if (id == sel) remember();
    px_ = s->x + s->w / 2, py_ = s->y + s->h / 2, pressed = 1;
    user_mouse(0x200, px_, py_);
    user_mouse(0x201, px_, py_);
}

int nav_back(void)
{
    if (edit()) return 0;
    for (int i = 0; backs[i]; i++) if (item(backs[i])) { press(1, backs[i]); return 1; }
    return 0;
}

/* ---------------------------------------------------------------- Name for the high scores, letter by letter */
static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 .-'";
static char name_[16];
static int nname;
static u32 name_ctx;
static void spell(int dx, int dy)
{
    if (name_ctx != ctx_time) name_ctx = ctx_time, nname = 0;
    if (dx < 0) { user_char(8); if (nname) nname--; return; }
    if (dx > 0 || !nname) {
        if (nname == sizeof name_) return;
        user_char(name_[nname] = !nname || name_[nname - 1] == ' ' ? 'A' : 'a');
        nname++;
        return;
    }
    int n = sizeof letters - 1, i = (int)(strchr(letters, name_[nname - 1]) - letters);
    name_[nname - 1] = letters[(i - dy + n) % n];
    user_char(8);
    user_char(name_[nname - 1]);
}

/* ---------------------------------------------------------------- Input */
/* Keyboard. Returns the key for the game, 0 = used up here */
int nav_key(int vk, int down, int repeat)
{
    static int sent[256]; /* what a held key became, so that the release matches; -1 = nothing, -2 = click */
    if (vk <= 0 || vk > 255) return vk;
    if (!down) {
        int s = sent[vk];
        sent[vk] = 0;
        if (s == -2) press(0, 0);
        return s < 0 ? 0 : s ? s : vk;
    }
    if (repeat && sent[vk] != -1) return sent[vk] == -2 ? 0 : sent[vk] ? sent[vk] : vk;
    int dx = (vk == 39) - (vk == 37), dy = (vk == 40) - (vk == 38), ok = vk == 13 || vk == 32;
    if (!dx && !dy && !ok && vk != 27) return vk;
    refresh();
    if (!ctx || edit() || KEYS_WANTED) return vk;
    if (vk == 27) {
        if (!nav_back()) return vk;
        sent[vk] = -2;
        return 0;
    }
    if (SHOOTER) return ok ? sent[vk] = pad_game_key(PK_PLUNGER) : vk;
    if (MEMORY || PICKER) {
        if (!dx && !ok) return vk;
        turn(1);
        return sent[vk] = pad_game_key(ok ? PK_PLUNGER : dx < 0 ? PK_LEFT : PK_RIGHT);
    }
    if (ok) {
        if (!on) return vk;
        sent[vk] = -2;
        press(1, sel);
        return 0;
    }
    sent[vk] = -1;
    move(dx, dy);
    return 0;
}
/* Gamepad: direction or confirm. Returns the game key to press instead (PK_...), 0 = used up here */
int nav_pad(int dx, int dy, int ok)
{
    if (SHOOTER) return ok ? PK_PLUNGER : 0;
    if (MEMORY || PICKER) { turn(1); return ok ? PK_PLUNGER : dx < 0 ? PK_LEFT : dx > 0 ? PK_RIGHT : 0; }
    if (ok) { if (!on) turn(1); else press(1, sel); }
    else if (edit()) { turn(1); spell(dx, dy); }
    else move(dx, dy);
    return 0;
}
void nav_pad_release(void) { press(0, 0); }
int nav_editing(void) { return edit(); }

void nav_update(void)
{
    static u32 t;
    if (SDL_GetTicks() - t < 30) return;
    t = SDL_GetTicks();
    refresh();
}
static void frame(u32 *px, Item *s, int d, u32 c)
{
    int x0 = s->x - d, y0 = s->y - d, x1 = s->x + s->w + d - 1, y1 = s->y + s->h + d - 1;
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0, x1 = x1 >= SCR_W ? SCR_W - 1 : x1, y1 = y1 >= SCR_H ? SCR_H - 1 : y1;
    for (int x = x0; x <= x1; x++) px[y0 * SCR_W + x] = px[y1 * SCR_W + x] = c;
    for (int y = y0; y <= y1; y++) px[y * SCR_W + x0] = px[y * SCR_W + x1] = c;
}
void nav_draw(u32 *px)
{
    Item *s = on && ctx > 1 ? item(sel) : NULL;
    if (!s) return;
    frame(px, s, 4, 0);
    frame(px, s, 3, 0xffe060);
    frame(px, s, 2, 0xffe060);
    frame(px, s, 1, 0);
    if (edit() && pad_last()) {
        static const char hint[] = "D-pad: up/down letter, right next, left delete   A: OK";
        int x = (SCR_W - 8 * (int)(sizeof hint - 1)) / 2, y;
        user_editing(&y);
        y += 100;
        for (int j = y - 4; j < y + 20 && j < SCR_H; j++) for (int i = x - 8; i < SCR_W - x + 8; i++) px[j * SCR_W + i] = 0x101010;
        overlay_text(px, SCR_W, SCR_H, x, y, hint, 0xffe060);
    }
}

/* Script test: list everything */
void nav_dump(const char *name)
{
    rt_log("Controls %s", name);
    for (u32 c = M32(A_CONTROLS), n = 0; c && n < 256; c = M32(c + C_NEXT), n++) {
        u32 p = M32(c + C_PAGE);
        int ox = 0, oy = 0, free_ = p ? user_window_at(M32(p + P_WINDOW), 0, 0, &ox, &oy) : -1;
        rt_log("  %x type %d group %d  %d,%d %dx%d  flags %x proc %x page %x window %x at %d,%d (%d) page offset %d,%d  %x %x %x %x", M32(c + C_ID), M32(c + C_TYPE), M32(c + C_GROUP),
               M32(c + C_X), M32(c + C_Y), M32(c + C_W), M32(c + C_H), M32(c + C_FLAGS), M32(c + C_PROC), p, p ? M32(p + P_WINDOW) : 0, ox, oy, free_,
               p ? M32(p + P_X) : 0, p ? M32(p + P_Y) : 0, M32(c + 0x40), M32(c + 0x44), M32(c + 0x48), M32(c + 0x4c));
    }
}
