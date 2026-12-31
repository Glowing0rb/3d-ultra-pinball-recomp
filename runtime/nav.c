/* Menus and minigames without a mouse. All games keep a list of everything that can be clicked
 * (the same library, only at other addresses). */
#include "rt.h"
#include "game.h"

#ifdef TB_ENGINE /* the newer library: the same list with other fields */
#define C_NEXT 0x14
#define C_ID 0x20
#define C_X 0x04
#define C_Y 0x08
#define C_W 0x0c
#define C_H 0x10
#define C_PROC 0x00
#define C_FLAGS 0x30
#define C_TYPE 0x24
#define C_GROUP 0x28
#define C_PAGE 0x3c
#define P_X 0x3c
#define P_Y 0x40
#define ACTIVE(f) (((f) & 0x8c) == 0x80) /* can be clicked, neither hidden nor disabled */
#else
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
#endif

/* The few things the list does not tell */
#ifdef TB_ENGINE
#define KEYS_WANTED (M32(A_KEY_WANTED) != 0)
static const u16 firsts[] = {0x2711, 0x2af9, 0};
static const u16 backs[] = {0x65, 0x64, 0x2eff, 0x2afa + (GAME_IS_NASCAR), 0x4269, 0x5209, 0x9c41, 0x2716, 0};
static const u16 forget[] = {0x64, 0x65, 0x2efe, 0x426a, 0x2af9, 0};
#define NAMES (has(0x2b0b) || has(0x2b0d))              /* names of the players, the game has its own text fields */
#define SHOOTER 0
#define MEMORY 0
#define PICKER 0
#elif defined ULTRA_PINBALL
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
#ifndef NAMES
#define NAMES 0
#endif

typedef struct { u32 id; int x, y, w, h; } Item;
static Item it[64];
static int nit, nall;
static u32 all[128];             /* everything in reach, also what cannot be selected */
static u32 sel, ctx, ctx_time;   /* ids: selection, first button of the dialog */
static int on, hidden, pressed, px_, py_;
static struct { u32 ctx, sel; } memo[16];
static int nmemo;

#ifdef TB_ENGINE
/* NASCAR, before a game: each player has a name, two small arrows and the picture of the driver.
 * The arrows only do the same as the picture, which would be hard to reach behind them. */
static int is_arrow(u32 id) { return GAME_IS_NASCAR && id - 0x2b01 < 8; }
static int is_driver(u32 id) { return GAME_IS_NASCAR && id - 0x2b09 < 4; }
#else
#define is_driver(id) 0
#endif
static int has(u32 id) { for (int i = 0; i < nall; i++) if (all[i] == id) return 1; return 0; }
static Item *item(u32 id) { for (int i = 0; i < nit; i++) if (it[i].id == id) return &it[i]; return NULL; }
static int edit(void) { return user_editing(NULL); } /* a text field has the focus */
static void scan(void)
{
    nit = nall = 0;
    for (u32 c = M32(A_CONTROLS), n = 0; c && c < GUEST_SIZE - 0x100 && n < 512; c = M32(c + C_NEXT), n++) {
#ifndef TB_ENGINE
        u32 p = M32(c + C_PAGE), id = M32(c + C_ID), type = M32(c + C_TYPE);
        if (!p || p >= GUEST_SIZE - 0x100 || M32(c + C_FLAGS) & DISABLED) continue;
        int x = M32(c + C_X) - M32(p + P_X), y = M32(c + C_Y) - M32(p + P_Y), w = M32(c + C_W), h = M32(c + C_H), ox, oy;
        if (w < 1 || h < 1 || !user_window_at(M32(p + P_WINDOW), x + w / 2, y + h / 2, &ox, &oy)) continue;
        if (nall < 128) all[nall++] = id;
        if ((type == TYPE_BUTTON || IS_SWITCH(id)) && nit < 64) it[nit++] = (Item){id, x + ox, y + oy, w, h};
#else
        u32 p = M32(c + C_PAGE), id = M32(c + C_ID);
        if (!p || p >= GUEST_SIZE - 0x100 || !ACTIVE(M32(c + C_FLAGS))) continue;
        int x = (i32)M32(c + C_X) - (i32)M32(p + P_X), y = (i32)M32(c + C_Y) - (i32)M32(p + P_Y), w = M32(c + C_W), h = M32(c + C_H), ox, oy;
        if (w < 1 || h < 1 || !user_window_at(M32(p + P_WINDOW), x + w / 2, y + h / 2, &ox, &oy)) continue;
        if (nit && id < 0x100 && it[0].id >= 0x100) nit = nall = 0; /* a question covers everything else */
        if (nit && id >= 0x100 && it[0].id < 0x100) continue;
        if (nall < 128) all[nall++] = id;
        if (is_arrow(id)) continue;
        if (nit < 64) it[nit++] = (Item){id, x + ox, y + oy, w, h};
#endif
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
    /* A page that is still opening may miss it, so say it again for a while */
    static u32 pointed;
    u32 now = SDL_GetTicks();
    if (on && ctx > 1 && !pressed && (ctx != oldctx || (now - ctx_time < 1500 && now - pointed > 200))) pointed = now, point();
    int hide = on && ctx > 1;
    if (hide != hidden) { hidden = hide; user_cursor_refresh(); g_dirty = 1; }
}
int nav_hides_cursor(void) { return hidden; }
static void turn(int v)
{
    if (on == v) return;
    on = v;
    refresh();
    if (v) point();
    g_dirty = 1;
}
void nav_pointer(void) { turn(0); }
void nav_gamepad(void) { if (ctx) turn(1); else on = 1; }
int nav_menu(void) { refresh(); return ctx != 0; }
int nav_in_menu(void) { return ctx != 0; }
int nav_shooter(void) { return SHOOTER; }

/* Which button is next in a direction? First what lies straight ahead, then what lies a bit
 * beside it, above and below simply the nearest one, so that everything can be reached. Last the
 * other end of the same row or column. */
static int gap(int a, int la, int b, int lb) { return a + la < b ? b - a - la : b + lb < a ? a - b - lb : 0; }
static int common(int a, int la, int b, int lb) /* shared part in percent of the shorter one */
{
    int from = a > b ? a : b, to = a + la < b + lb ? a + la : b + lb;
    return to > from ? 100 * (to - from) / (la < lb ? la : lb) : 0;
}
static Item *next(const Item *s, int dx, int dy)
{
    Item *best = NULL;
    int min = 1 << 30, best_rank = 9;
    for (int i = 0; i < nit; i++) {
        Item *t = &it[i];
        int x = t->x + t->w / 2 - s->x - s->w / 2, y = t->y + t->h / 2 - s->y - s->h / 2;
        int along = dx ? common(s->x, s->w, t->x, t->w) : common(s->y, s->h, t->y, t->h);
        int across = dx ? common(s->y, s->h, t->y, t->h) : common(s->x, s->w, t->x, t->w);
        int off = dx ? gap(s->y, s->h, t->y, t->h) : gap(s->x, s->w, t->x, t->w);
        int ahead = dx ? x * dx : y * dy, side = abs(dx ? y : x), rank, score;
        if (t->id == s->id || along > 50) continue; /* beside it, not ahead */
        if (ahead > 0) {
            rank = across >= 25 ? 0 : (dx ? 3 * off : off) < ahead ? 1 : 2;
            if (rank == 2 && dx) continue;
            score = ahead + 2 * off + side / 3;
        } else {
            if (side > (dx ? s->h < t->h ? s->h : t->h : s->w < t->w ? s->w : t->w) / 2) continue;
            rank = 3, score = ahead;
        }
        if (rank < best_rank || (rank == best_rank && score < min)) best_rank = rank, min = score, best = t;
    }
    return best;
}
/* Down from the last name or driver: always to Play, not to what is nearest (Cancel) or to where it came from */
static int names_done(u32 from, u32 to)
{
#ifdef TB_ENGINE
    int inside = from - A_NAME_ID < 4 || is_driver(from), stays = to - A_NAME_ID < 4 || is_driver(to);
    return inside && !stays && item(firsts[1]);
#else
    (void)from, (void)to;
    return 0;
#endif
}
static void move(int dx, int dy)
{
    static struct { u32 ctx, from, to; int dx, dy; } last;
    if (!on) { turn(1); return; } /* the first press only shows the selection */
    Item *s = item(sel), *t = NULL;
    if (!s) return;
    if (last.ctx == ctx && last.to == sel && last.dx == -dx && last.dy == -dy) t = item(last.from); /* and back again */
    if (!t || (dy > 0 && names_done(sel, t->id))) t = next(s, dx, dy);
    if (t && dy > 0 && names_done(sel, t->id)) t = item(firsts[1]);
    if (!t) return;
    last.ctx = ctx, last.from = sel, last.to = t->id, last.dx = dx, last.dy = dy;
    sel = t->id;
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

#ifdef TB_ENGINE
/* The newer games ask for the names before a game, in text fields of their own. A on a field starts
 * the same input. The letters go through the key routine of the field, which knows its limits. */
static u32 field, to_end; /* id of the field, 0 = no input; time when the cursor goes to the end */
static u32 find(u32 id)
{
    for (u32 c = M32(A_CONTROLS), n = 0; c && c < GUEST_SIZE - 0x200 && n < 512; c = M32(c + C_NEXT), n++) if (M32(c + C_ID) == id) return c;
    return 0;
}
static int is_name(u32 id) { return id - A_NAME_ID < 4; }
static int spelling(void)
{
    if (field && (!on || !pad_last() || sel != field || !item(field))) field = 0, g_dirty = 1;
    return field != 0;
}
static const char *text(u32 c, int *n)
{
    u32 t = M32(c + F_TEXT);
    const char *s = t && t < GUEST_SIZE - 0x100 ? GSTR(t) : "";
    *n = (int)strlen(s);
    return s;
}
static void type(u32 c, u32 vk, u32 ch)
{
    cpu_t regs = R;
    u32 a[3] = {vk, ch, 0};
#ifdef A_SHIFT_STATE
    u32 shift = M32(A_SHIFT_STATE);
    M32(A_SHIFT_STATE) = 0;
#endif
    R.ecx = c;
    call_guest(F_FIELD_KEY, FIELD_ARGS, a);
#ifdef A_SHIFT_STATE
    M32(A_SHIFT_STATE) = shift;
#endif
    R = regs;
}
static void spell_field(int dx, int dy)
{
    u32 c = find(field);
    int n, m;
    if (!c) return;
    g_dirty = 1;
    type(c, 0x23, 0); /* End */
    const char *s = text(c, &n);
    char was = n ? s[n - 1] : ' ';
    if (dx < 0) { if (n) type(c, 8, 8); return; }
    if (dx > 0 || !n) { type(c, 0, was == ' ' || GAME_IS_NASCAR ? 'A' : 'a'); return; }
    const char *p = strchr(letters, was);
    int k = sizeof letters - 1, i = p ? (int)(p - letters) : 0;
    if (GAME_IS_NASCAR && i >= 26 && i < 52) i -= 26; /* its font has capitals only */
    if (p) do i = (i - dy + k) % k; while (GAME_IS_NASCAR && i >= 26 && i < 52);
    type(c, 8, 8);
    type(c, 0, (u8)letters[i]);
    text(c, &m);
    if (m < n) type(c, 0, (u8)was); /* too wide for the field */
}
static void field_start(void) { field = sel, to_end = 0, g_dirty = 1; }
static void field_released(void) { if (field && !to_end) to_end = SDL_GetTicks() + 100; }
static void field_update(void) /* the click has put the cursor somewhere in the name */
{
    if (!spelling() || !to_end || (i32)(SDL_GetTicks() - to_end) < 0 || to_end == 1) return;
    u32 c = find(field);
    if (c) type(c, 0x23, 0);
    to_end = 1;
}
static void field_end(void) /* on to the next name or to Play */
{
    u32 to = item(field + 1) && is_name(field + 1) ? field + 1 : firsts[1];
    field = 0, g_dirty = 1;
    if (item(to)) sel = to, point(), remember();
}
#else
#define is_name(id) 0
#define spelling() 0
#define spell_field(dx, dy) (void)0
#define field_start() (void)0
#define field_end() (void)0
#define field_released() (void)0
#define field_update() (void)0
#endif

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
        if (!on || (NAMES && vk == 32)) return vk;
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
    if (ok && spelling()) { field_end(); return 0; }
    if (ok) { if (!on) turn(1); else { press(1, sel); if (pressed && is_name(sel)) field_start(); } }
    else if (spelling()) spell_field(dx, dy);
    else if (edit()) { turn(1); spell(dx, dy); }
    else move(dx, dy);
    return 0;
}
void nav_pad_release(void) { press(0, 0); field_released(); }
int nav_editing(void) { return edit() || spelling(); }

void nav_update(void)
{
    static u32 t;
    if (SDL_GetTicks() - t < 30) return;
    t = SDL_GetTicks();
    refresh();
    field_update();
}
/* The games highlight what is under the pointer by the colour of its text. The newer ones do not do
 * that for names and the current choice (number of players, keyboard or gamepad), so change
 * the colours in the same way here. Without such text nothing happens. */
#ifdef TB_ENGINE
static u32 rgb(int r, int g, int b) { return (u32)(r < 0 ? 0 : r) << 16 | (u32)(g < 0 ? 0 : g) << 8 | (u32)(b < 0 ? 0 : b); }
/* The driver: his name, the arrows beside him and the line that explains it */
static void recolour(u32 *px, int x0, int y0, int w, int h, int what)
{
    for (int y = y0 < 0 ? 0 : y0; y < y0 + h && y < SCR_H; y++)
        for (int x = x0 < 0 ? 0 : x0; x < x0 + w && x < SCR_W; x++) {
            u32 *p = &px[y * SCR_W + x];
            int r = *p >> 16 & 255, g = *p >> 8 & 255, b = *p & 255, low = r < g ? r : g;
            low = b < low ? b : low;
            int white = low > 60 ? (low - 60) * 255 / 195 : 0;
            if (what == 0) *p = rgb(r - white, g, b - white);                              /* white: green */
            else if (what == 1) *p = rgb(r, g, b - white);                                 /* white: yellow */
            else if (what == 2) { if (r > 120 && 2 * b < g) *p = rgb(0, g, b); }           /* yellow: green */
            else if (r > 120 && 3 * g < 2 * r) *p = rgb(g, 120 * (255 - g) / 255 + g, b);  /* red on yellow: green */
        }
}
static void highlight_driver(u32 *px, const Item *s)
{
    u32 back = px[(s->y + 6) * SCR_W + s->x + 80];
    int r = back >> 16 & 255, g = back >> 8 & 255, yellow = r > 180 && g > 180, green = g > 90 && r < 90;
    recolour(px, s->x + 77, s->y, 129, s->h, yellow ? 3 : green); /* between the picture and the number */
    for (u32 c = M32(A_CONTROLS), n = 0; c && c < GUEST_SIZE - 0x100 && n < 512; c = M32(c + C_NEXT), n++) {
        u32 id = M32(c + C_ID), p = M32(c + C_PAGE);
        int row = s->id - 0x2b09, arrow = id - 0x2b01 < 8 && (int)(id - 0x2b01) / 2 == row;
        if (!p || p >= GUEST_SIZE - 0x100 || (!arrow && id != 0x2b1b)) continue;
        recolour(px, (i32)M32(c + C_X) - (i32)M32(p + P_X), (i32)M32(c + C_Y) - (i32)M32(p + P_Y), M32(c + C_W), M32(c + C_H), arrow ? 2 : 0);
    }
}
static void highlight(u32 *px, const Item *s)
{
    if (is_driver(s->id)) { highlight_driver(px, s); return; }
    int name = s->id - (GAME_IS_NASCAR ? 0x2b0d : 0x2b0b) < 4, players = s->id - (0x2afc + GAME_IS_NASCAR) < 4;
    if (!name && !players && s->id != 0x2ef2 && s->id != 0x2ef3) return;
    u32 ball = px[(s->y + s->h / 2) * SCR_W + s->x + s->w / 4];
    for (int y = s->y < 0 ? 0 : s->y; y < s->y + s->h && y < SCR_H; y++)
        for (int x = s->x < 0 ? 0 : s->x; x < s->x + s->w && x < SCR_W; x++) {
            u32 *p = &px[y * SCR_W + x];
            int r = *p >> 16 & 255, g = *p >> 8 & 255, b = *p & 255;
            int low = r < g ? r : g, high = r > g ? r : g;
            low = b < low ? b : low, high = b > high ? b : high;
            int white = low > 60 ? (low - 60) * 255 / 195 : 0;
            if (GAME_IS_NASCAR) {
                if (name) { if (high - low < 100) *p = rgb(low, 150 + low * 105 / 255, low); } /* dark on white: green */
                else if (r > 90 && 2 * g < r && 2 * b < r) *p = rgb(g, r, b);                 /* red: green */
            } else if (players) /* white: a darker tone of the ball */
                *p = rgb(r - white + (int)(ball >> 16 & 255) * white / 420, g - white + (int)(ball >> 8 & 255) * white / 420, b - white + (int)(ball & 255) * white / 420);
            else if (name) *p = rgb(r, g, b - white);                     /* white: yellow */
            else if (g > 90 && 2 * r < g && 2 * b < g) *p = rgb(g, g, b); /* green: yellow */
        }
}
#elif defined CREEP_NIGHT
/* The candles do not change either, so the green text to the left of them turns yellow */
static void highlight(u32 *px, const Item *s)
{
    if (!IS_SWITCH(s->id)) return;
    for (int y = s->y < 0 ? 0 : s->y; y < s->y + s->h && y < SCR_H; y++)
        for (int x = s->x < 380 ? 0 : s->x - 380; x < s->x && x < SCR_W; x++) {
            u32 *p = &px[y * SCR_W + x];
            int r = *p >> 16 & 255, g = *p >> 8 & 255, b = *p & 255;
            if (g > r + 40 && g > b + 40) *p = (u32)(g * 5 / 4 > 255 ? 255 : g * 5 / 4) << 16 | (u32)g << 8 | (u32)b;
        }
}
#else
#define highlight(px, s) (void)(s)
#endif
void nav_draw(u32 *px)
{
    Item *s = on && ctx > 1 ? item(sel) : NULL;
    if (!s) return;
    highlight(px, s);
    int driver = pad_last() && is_driver(sel), name = driver || (pad_last() && is_name(sel));
    if ((edit() && pad_last()) || name) {
        const char *hint = driver ? "A: next driver" : name && !spelling() ? "A: change the name" : "D-pad: up/down letter, right next, left delete   A: OK";
        int x = (SCR_W - 8 * (int)strlen(hint)) / 2, y;
        if (name) y = SCR_H - 24;
        else user_editing(&y), y += 100;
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
