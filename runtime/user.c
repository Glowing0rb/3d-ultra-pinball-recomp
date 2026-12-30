/* USER32: small window manager on a virtual 640x480 screen.
 * All frame metrics are 0; the game window fills the screen. */
#include "rt.h"

#define MAXW 64
#define MAXC 48
typedef struct {
    u32 h, parent, style, ex, proc, inst, user;
    int cls, x, y, w, hh, vis, enabled, erase;
    int ul, ut, ur, ub; /* invalid region (empty: ur<=ul) */
    int sc[2][3];
    char title[128];
    u32 id, dlgproc, msgres, result; /* dialogs */
    int ended;
    int edit, limit, selall;         /* edit control */
} Win;
typedef struct { char name[80]; u32 style, proc, extra, wextra, inst, icon, cursor, brush, menu; } Cls;

static Win win[MAXW];
static int zo[MAXW], nz; /* topmost first */
static Cls cls[MAXC];
static int ncls;
static u32 next_h = 0x104;
static u32 capture, focus, active, mainw;
static u8 owner[SCR_W * SCR_H]; /* index+1 of the visible window per pixel */
static u8 keys[256], tapped[256];
static int mx = 320, my = 240;
static int app_active = 1, iconic;
static u32 cur_cursor = 1;
static int cursor_check; /* re-evaluate the cursor after a capture ends or the window under it changes */
static void set_cursor(u32 c);

typedef struct { u32 h, msg, wp, lp, t; int x, y; } Msg;
static Msg q[512];
static int qh, qt;
static int quit_flag;
static u32 quit_code;

static void put_rect(u32 p, int l, int t, int r, int b) { M32(p) = l, M32(p + 4) = t, M32(p + 8) = r, M32(p + 12) = b; }
static Win *W(u32 h)
{
    for (int i = 0; i < MAXW; i++) if (win[i].h == h && h) return &win[i];
    return NULL;
}
u32 main_hwnd(void) { return mainw; }
int user_covers(u32 h)
{
    Win *w = W(h);
    if (!w) return 0;
    for (int y = 0; y < SCR_H; y += 16)
        for (int x = 0; x < SCR_W; x += 16) if (owner[y * SCR_W + x] != w - win + 1) return 0;
    return 1;
}

static void origin(Win *w, int *x, int *y)
{
    *x = *y = 0;
    for (; w; w = W(w->parent)) { *x += w->x; *y += w->y; if (!(w->style & 0x40000000)) break; }
}
static int shown(Win *w)
{
    for (; w; w = W(w->parent)) { if (!w->vis) return 0; if (!(w->style & 0x40000000)) return 1; }
    return 1;
}
static void clip_rect(Win *w, int *l, int *t, int *r, int *b)
{
    *l = 0, *t = 0, *r = SCR_W, *b = SCR_H;
    for (; w; w = W(w->parent)) {
        int x, y;
        origin(w, &x, &y);
        if (x > *l) *l = x;
        if (y > *t) *t = y;
        if (x + w->w < *r) *r = x + w->w;
        if (y + w->hh < *b) *b = y + w->hh;
        if (!(w->style & 0x40000000)) break;
    }
}
static void inval(Win *w, int l, int t, int r, int b, int erase)
{
    if (l < 0) l = 0;
    if (t < 0) t = 0;
    if (r > w->w) r = w->w;
    if (b > w->hh) b = w->hh;
    if (r <= l || b <= t) return;
    if (w->ur <= w->ul) w->ul = l, w->ut = t, w->ur = r, w->ub = b;
    else {
        if (l < w->ul) w->ul = l;
        if (t < w->ut) w->ut = t;
        if (r > w->ur) w->ur = r;
        if (b > w->ub) w->ub = b;
    }
    if (erase) w->erase = 1;
}

/* Children are above parents; z-order only matters among siblings */
static void paint_owner(u32 parent, u8 *o)
{
    for (int i = nz - 1; i >= 0; i--) {
        Win *w = &win[zo[i]];
        int child = (w->style & 0x40000000) != 0;
        if (child ? w->parent != parent || !parent : parent != 0) continue;
        if (!shown(w)) continue;
        int l, t, r, b;
        clip_rect(w, &l, &t, &r, &b);
        for (int y = t; y < b; y++) if (r > l) memset(o + y * SCR_W + l, zo[i] + 1, r - l);
        paint_owner(w->h, o);
    }
}
static void relayout(void)
{
    static u8 o[SCR_W * SCR_H];
    memset(o, 0, sizeof o);
    paint_owner(0, o);
    int bx[MAXW + 1][4];
    for (int i = 0; i <= MAXW; i++) bx[i][0] = bx[i][1] = 9999, bx[i][2] = bx[i][3] = -1;
    for (int y = 0; y < SCR_H; y++)
        for (int x = 0; x < SCR_W; x++) {
            int n = o[y * SCR_W + x];
            if (n != owner[y * SCR_W + x]) {
                if (x == mx && y == my) cursor_check = 1;
                if (x < bx[n][0]) bx[n][0] = x;
                if (y < bx[n][1]) bx[n][1] = y;
                if (x > bx[n][2]) bx[n][2] = x;
                if (y > bx[n][3]) bx[n][3] = y;
                if (!n) g_fb[y * SCR_W + x] = 0;
            }
        }
    memcpy(owner, o, sizeof owner);
    for (int i = 1; i <= MAXW; i++)
        if (bx[i][2] >= 0) {
            int ox, oy;
            origin(&win[i - 1], &ox, &oy);
            inval(&win[i - 1], bx[i][0] - ox, bx[i][1] - oy, bx[i][2] + 1 - ox, bx[i][3] + 1 - oy, 1);
        }
    g_dirty = 1;
}

/* ---------------------------------------------------------------- Messages */
void post_msg(u32 h, u32 m, u32 wp, u32 lp)
{
    int n = (qt + 1) & 511;
    if (n == qh) return;
    q[qt] = (Msg){h, m, wp, lp, ticks(), mx, my};
    qt = n;
}
static u32 defproc(u32 h, u32 m, u32 wp, u32 lp);
static u32 editproc(Win *w, u32 m, u32 wp, u32 lp);
u32 send_msg(u32 h, u32 m, u32 wp, u32 lp)
{
    Win *w = W(h);
    if (!w) return 0;
    if (g_trace) rt_log("  msg %x: %x %x %x", h, m, wp, lp);
    if (w->edit) return editproc(w, m, wp, lp);
    if (w->dlgproc) { /* DefDlgProc */
        u32 a[4] = {h, m, wp, lp};
        u32 r = call_guest(w->dlgproc, 4, a);
        if (r || m == 0x110) return m == 0x14 || m == 0x110 || (m >= 0x132 && m <= 0x138) ? r : (w = W(h)) ? w->msgres : 0;
        if (m == 0x10) { post_msg(h, 0x111, 2, 0); return 0; }
        return defproc(h, m, wp, lp);
    }
    if (!w->proc) return defproc(h, m, wp, lp);
    u32 a[4] = {h, m, wp, lp};
    return call_guest(w->proc, 4, a);
}

static void fill(Win *w, int l, int t, int r, int b, u32 c)
{
    int ox, oy, id = (int)(w - win) + 1;
    origin(w, &ox, &oy);
    for (int y = t + oy; y < b + oy; y++)
        for (int x = l + ox; x < r + ox; x++)
            if (x >= 0 && y >= 0 && x < SCR_W && y < SCR_H && owner[y * SCR_W + x] == id) g_fb[y * SCR_W + x] = c;
    g_dirty = 1;
}
u32 gdi_brush_color(u32 h);
u32 gdi_window_dc(u32 hwnd);
void gdi_free_dc(u32 dc);

static void set_active(int on)
{
    if (app_active == on) return;
    app_active = on;
    if (!mainw) return;
    send_msg(mainw, 0x1c, on, 0);
    send_msg(mainw, 0x06, on, 0);
    send_msg(mainw, on ? 7 : 8, 0, 0);
}

static u32 defproc(u32 h, u32 m, u32 wp, u32 lp)
{
    Win *w = W(h);
    (void)lp;
    if (!w) return 0;
    switch (m) {
    case 0x0f: w->ur = w->ul = 0; w->erase = 0; return 0;
    case 0x10: destroy_window(h); return 0;
    case 0x14: {
        u32 b = w->cls >= 0 ? cls[w->cls].brush : 0;
        if (!b) return 0;
        fill(w, 0, 0, w->w, w->hh, gdi_brush_color(b));
        return 1;
    }
    case 0x20: { /* WM_SETCURSOR: ask the parent first, otherwise use the class cursor */
        if ((w->style & 0x40000000) && W(w->parent) && send_msg(w->parent, m, wp, lp)) return 1;
        w = W(h);
        u32 c = w && w->cls >= 0 ? cls[w->cls].cursor : 0x11;
        if (c) set_cursor(c);
        return 0;
    }
    case 0x81: return 1;
    case 0x84: return 1;
    case 0x0c: if (lp) snprintf(w->title, sizeof w->title, "%s", GSTR(lp)); return 1;
    case 0x112:
        if ((wp & 0xfff0) == 0xf020) SDL_MinimizeWindow(g_win);
        else if ((wp & 0xfff0) == 0xf060) send_msg(h, 0x10, 0, 0);
        return 0;
    }
    return 0;
}

static int next_paint(Msg *o, int remove)
{
    (void)remove;
    for (int i = nz - 1; i >= 0; i--) {
        Win *w = &win[zo[i]];
        if (w->ur > w->ul && shown(w)) {
            *o = (Msg){w->h, 0x0f, 0, 0, ticks(), mx, my};
            return 1;
        }
    }
    return 0;
}
static u32 hit(int x, int y) /* also 0 over disabled windows */
{
    if (x < 0 || y < 0 || x >= SCR_W || y >= SCR_H) return 0;
    int o = owner[y * SCR_W + x];
    if (!o) return 0;
    for (Win *w = &win[o - 1]; w; w = W(w->parent)) {
        if (!w->enabled) return 0;
        if (!(w->style & 0x40000000)) break;
    }
    return win[o - 1].h;
}
static struct { u32 h, id, period, next; } timer[8];
HLE(SetTimer) /* callbacks are not used */
{
    int k = -1;
    for (int i = 7; i >= 0; i--) if (!timer[i].h || (timer[i].h == ARG(0) && timer[i].id == ARG(1))) k = i;
    if (k < 0) RET(4, 0);
    timer[k].h = ARG(0), timer[k].id = ARG(1), timer[k].period = ARG(2) < 10 ? 10 : ARG(2);
    timer[k].next = ticks() + timer[k].period;
    RET(4, 1);
}
HLE(KillTimer)
{
    for (int i = 0; i < 8; i++) if (timer[i].h == ARG(0) && timer[i].id == ARG(1)) timer[i].h = 0;
    RET(2, 1);
}
static int next_timer(Msg *o, int remove)
{
    for (int i = 0; i < 8; i++) {
        if (!timer[i].h || (i32)(ticks() - timer[i].next) < 0) continue;
        if (!W(timer[i].h)) { timer[i].h = 0; continue; }
        if (remove) timer[i].next = ticks() + timer[i].period;
        *o = (Msg){timer[i].h, 0x113, timer[i].id, 0, ticks(), mx, my};
        return 1;
    }
    return 0;
}
static int get_msg(Msg *o, int remove)
{
    if (cursor_check) {
        cursor_check = 0;
        u32 h = W(capture) ? 0 : hit(mx, my);
        if (h) send_msg(h, 0x20, h, 1 | 0x200u << 16);
        else if (!W(capture)) set_cursor(0x11);
    }
    while (qh != qt) {
        Msg m = q[qh];
        if (m.msg >= 0x200 && m.msg <= 0x209 && !m.h) { /* resolve the mouse target on retrieval */
            u32 h = W(capture) ? capture : hit(m.x, m.y);
            Win *w = W(h);
            if (!w) { set_cursor(0x11); qh = (qh + 1) & 511; continue; } /* disabled window: default cursor */
            int ox, oy;
            origin(w, &ox, &oy);
            m.h = h;
            m.lp = (u32)((m.x - ox) & 0xffff) | (u32)(m.y - oy) << 16;
            q[qh] = m;
            if (h != capture) send_msg(h, 0x20, h, 1 | m.msg << 16);
        }
        if (m.h && !W(m.h)) { qh = (qh + 1) & 511; continue; }
        if (remove) qh = (qh + 1) & 511;
        *o = m;
        return 1;
    }
    if (quit_flag) {
        *o = (Msg){0, 0x12, quit_code, 0, ticks(), mx, my};
        return 1;
    }
    return next_paint(o, remove) || next_timer(o, remove);
}
static void put_msg(u32 p, const Msg *m)
{
    M32(p) = m->h, M32(p + 4) = m->msg, M32(p + 8) = m->wp, M32(p + 12) = m->lp, M32(p + 16) = m->t;
    M32(p + 20) = m->x, M32(p + 24) = m->y;
}
HLE(PeekMessageA)
{
    Msg m;
    sys_pump();
    if (get_msg(&m, ARG(4) & 1)) { put_msg(ARG(0), &m); RET(5, 1); }
    if (enh_idle()) RET(5, 0);
    video_present(0);
    SDL_Delay(1); /* idle instead of 100 % CPU */
    RET(5, 0);
}
HLE(GetMessageA)
{
    Msg m;
    for (;;) {
        sys_pump();
        if (get_msg(&m, 1)) break;
        video_present(0);
        SDL_Delay(5);
    }
    put_msg(ARG(0), &m);
    RET(4, m.msg != 0x12);
}
HLE(TranslateMessage) { RET(1, 0); } /* WM_CHAR comes from SDL_TEXTINPUT */
HLE(TranslateAcceleratorA) { RET(3, 0); }
HLE(DispatchMessageA)
{
    u32 p = ARG(0), h = M32(p), r = 0;
    if (W(h)) r = send_msg(h, M32(p + 4), M32(p + 8), M32(p + 12));
    RET(1, r);
}
HLE(SendMessageA) { u32 r = send_msg(ARG(0), ARG(1), ARG(2), ARG(3)); RET(4, r); }
HLE(PostMessageA) { post_msg(ARG(0), ARG(1), ARG(2), ARG(3)); RET(4, 1); }
HLE(PostQuitMessage) { quit_flag = 1; quit_code = ARG(0); RET(1, 0); }
HLE(DefWindowProcA) { u32 r = defproc(ARG(0), ARG(1), ARG(2), ARG(3)); RET(4, r); }
HLE(GetMessageTime) { RET(0, ticks()); }

/* ---------------------------------------------------------------- Windows */
HLE(RegisterClassA)
{
    u32 p = ARG(0);
    const char *n = GSTR(M32(p + 36));
    for (int i = 0; i < ncls; i++) if (!SDL_strcasecmp(cls[i].name, n)) RET(1, 0);
    if (ncls == MAXC) RET(1, 0);
    Cls *c = &cls[ncls++];
    snprintf(c->name, sizeof c->name, "%s", n);
    c->style = M32(p), c->proc = M32(p + 4), c->extra = M32(p + 8), c->wextra = M32(p + 12), c->inst = M32(p + 16);
    c->icon = M32(p + 20), c->cursor = M32(p + 24), c->brush = M32(p + 28), c->menu = M32(p + 32);
    RET(1, 0xC000 + ncls);
}

static Win *new_win(int c, u32 style, u32 ex, int x, int y, int w, int h, u32 parent)
{
    for (int i = 0; i < MAXW; i++)
        if (!win[i].h) {
            Win *n = &win[i];
            memset(n, 0, sizeof *n);
            n->h = next_h;
            next_h += 4;
            n->cls = c, n->style = style, n->ex = ex, n->x = x, n->y = y, n->w = w, n->hh = h;
            n->parent = parent, n->enabled = 1;
            memmove(zo + 1, zo, sizeof(int) * nz++);
            zo[0] = i;
            return n;
        }
    rt_fatal("Too many windows");
    return NULL;
}
u32 create_plain_window(u32 parent, int w, int h)
{
    Win *n = new_win(-1, 0x56000000, 0, 0, 0, w, h, parent);
    n->vis = 1;
    relayout();
    return n->h;
}
int window_size(u32 h, int *w, int *hh)
{
    Win *n = W(h);
    if (!n) return 0;
    *w = n->w, *hh = n->hh;
    return 1;
}
static u32 mklp(int a, int b) { return (u32)(a & 0xffff) | (u32)b << 16; }

HLE(CreateWindowExA)
{
    const char *cn = GSTR(ARG(1));
    int c = -1;
    if (!SDL_strcasecmp(cn, "Edit")) {
        Win *w = new_win(-1, ARG(3), ARG(0), (i32)ARG(4), (i32)ARG(5), (i32)ARG(6), (i32)ARG(7), ARG(8));
        w->edit = 1, w->limit = 100, w->id = ARG(9), w->vis = (ARG(3) & 0x10000000) != 0;
        if (ARG(2)) snprintf(w->title, sizeof w->title, "%s", GSTR(ARG(2)));
        relayout();
        RET(12, w->h);
    }
    for (int i = 0; i < ncls; i++) if (!SDL_strcasecmp(cls[i].name, cn)) c = i;
    if (c < 0) { rt_log("CreateWindow: class %s missing", cn); RET(12, 0); }
    u32 st = ARG(3);
    Win *w = new_win(c, st, ARG(0), (i32)ARG(4), (i32)ARG(5), (i32)ARG(6), (i32)ARG(7), ARG(8));
    u32 h = w->h;
    w->proc = cls[c].proc, w->inst = ARG(10), w->id = ARG(9);
    if (ARG(2)) snprintf(w->title, sizeof w->title, "%s", GSTR(ARG(2)));
    rt_log("Window %x '%s' style=%x %d,%d %dx%d parent=%x", h, w->title, st, w->x, w->y, w->w, w->hh, ARG(8));
    if (!(st & 0x40000000) && !mainw) {
        mainw = active = focus = h;
        if (w->title[0]) SDL_SetWindowTitle(g_win, w->title);
    }
    /* CREATESTRUCT */
    u32 save = R.esp, args = R.esp + 4;
    R.esp -= 48;
    u32 cs = R.esp;
    M32(cs) = M32(args + 44), M32(cs + 4) = M32(args + 40), M32(cs + 8) = M32(args + 36), M32(cs + 12) = M32(args + 32);
    M32(cs + 16) = w->hh, M32(cs + 20) = w->w, M32(cs + 24) = w->y, M32(cs + 28) = w->x;
    M32(cs + 32) = st, M32(cs + 36) = M32(args + 8), M32(cs + 40) = M32(args + 4), M32(cs + 44) = M32(args);
    u32 ok = send_msg(h, 0x81, 0, cs);
    if (ok && (i32)send_msg(h, 0x01, 0, cs) == -1) ok = 0;
    R.esp = save;
    if (!ok) { if (W(h)) destroy_window(h); RET(12, 0); }
    w = W(h);
    if (w) {
        send_msg(h, 0x05, 0, mklp(w->w, w->hh));
        send_msg(h, 0x03, 0, mklp(w->x, w->y));
        if (st & 0x10000000) { w->vis = 1; send_msg(h, 0x18, 1, 0); relayout(); }
    }
    RET(12, W(h) ? h : 0);
}
void destroy_window(u32 h)
{
    Win *w = W(h);
    if (!w) return;
    if (w->vis) { w->vis = 0; relayout(); }
    for (int i = 0; i < MAXW; i++) if (win[i].h && win[i].parent == h) destroy_window(win[i].h);
    send_msg(h, 0x02, 0, 0);
    if (W(h)) send_msg(h, 0x82, 0, 0);
    w = W(h);
    if (!w) return;
    int k = (int)(w - win);
    for (int i = 0; i < nz; i++) if (zo[i] == k) { memmove(zo + i, zo + i + 1, sizeof(int) * (--nz - i)); break; }
    if (capture == h) capture = 0;
    if (focus == h) { focus = mainw; SDL_StopTextInput(); }
    if (mainw == h) mainw = active = focus = 0;
    w->h = 0;
    relayout();
}
HLE(DestroyWindow) { u32 h = ARG(0); int ok = W(h) != NULL; destroy_window(h); RET(1, ok); }

static void move_win(Win *w, int x, int y, int cx, int cy, int repaint)
{
    int mv = w->x != x || w->y != y, sz = w->w != cx || w->hh != cy;
    u32 h = w->h;
    if (w->h == mainw) x = y = 0, cx = SCR_W, cy = SCR_H; /* main window = screen */
    w->x = x, w->y = y, w->w = cx, w->hh = cy;
    if (mv || sz) relayout();
    if (mv) send_msg(h, 0x03, 0, mklp(x, y));
    if (sz) send_msg(h, 0x05, 0, mklp(cx, cy));
    w = W(h);
    if (w && repaint) inval(w, 0, 0, w->w, w->hh, 1);
}
HLE(MoveWindow)
{
    Win *w = W(ARG(0));
    if (w) move_win(w, (i32)ARG(1), (i32)ARG(2), (i32)ARG(3), (i32)ARG(4), ARG(5));
    RET(6, w != NULL);
}
HLE(ShowWindow)
{
    Win *w = W(ARG(0));
    u32 c = ARG(1), was = 0;
    if (w) {
        was = w->vis;
        int v = c != 0;
        if (c == 6 || c == 2 || c == 7) { if (w->h == mainw) SDL_MinimizeWindow(g_win); v = 1; }
        if (v != w->vis) {
            w->vis = v;
            relayout();
            send_msg(w->h, 0x18, v, 0);
        }
        if (c == 3 && W(ARG(0))) send_msg(ARG(0), 5, 2, mklp(SCR_W, SCR_H));
    }
    RET(2, was);
}
static void raise_(u32 h)
{
    Win *w = W(h);
    if (!w) return;
    int k = (int)(w - win);
    for (int i = 0; i < nz; i++)
        if (zo[i] == k) { memmove(zo + 1, zo, sizeof(int) * i); zo[0] = k; break; }
    relayout();
}
HLE(BringWindowToTop) { raise_(ARG(0)); RET(1, 1); }
HLE(SetForegroundWindow) { raise_(ARG(0)); RET(1, 1); }
HLE(IsIconic) { RET(1, ARG(0) == mainw && iconic); }
HLE(IsWindowVisible) { Win *w = W(ARG(0)); RET(1, w && shown(w)); }
HLE(IsChild)
{
    Win *w = W(ARG(1));
    int r = 0;
    while (w && (w->style & 0x40000000)) { if (w->parent == ARG(0)) { r = 1; break; } w = W(w->parent); }
    RET(2, r);
}
HLE(GetParent) { Win *w = W(ARG(0)); RET(1, w ? w->parent : 0); }
HLE(GetActiveWindow) { RET(0, app_active ? active : 0); }
HLE(GetFocus) { RET(0, app_active ? focus : 0); }
static void set_focus(u32 h)
{
    u32 o = focus;
    if (o == h || !W(h)) return;
    focus = h;
    if (W(h)->edit && W(h)->vis) SDL_StartTextInput(); /* opens the on-screen keyboard on the Steam Deck */
    else SDL_StopTextInput();
    if (W(o)) send_msg(o, 8, h, 0);
    if (W(h)) send_msg(h, 7, o, 0);
}
HLE(SetFocus) { u32 o = focus; set_focus(ARG(0)); RET(1, o); }
HLE(GetCapture) { RET(0, W(capture) ? capture : 0); }
HLE(SetCapture) { u32 o = capture; capture = ARG(0); if (o && !capture) cursor_check = 1; RET(1, o); }
HLE(ReleaseCapture) { if (capture) cursor_check = 1; capture = 0; RET(0, 1); }
HLE(FindWindowA) { RET(2, 0); }
HLE(GetLastActivePopup) { RET(1, ARG(0)); }
HLE(EnableWindow) { Win *w = W(ARG(0)); int o = w && !w->enabled; if (w) w->enabled = ARG(1) != 0; RET(2, o); }
HLE(EnumThreadWindows)
{
    u32 cb = ARG(1), lp = ARG(2);
    u32 hs[MAXW];
    int n = 0;
    for (int i = 0; i < nz; i++) if (!(win[zo[i]].style & 0x40000000)) hs[n++] = win[zo[i]].h;
    for (int i = 0; i < n; i++) { u32 a[2] = {hs[i], lp}; if (!call_guest(cb, 2, a)) break; }
    RET(3, 1);
}
static u32 sibling(u32 h, int cmd)
{
    Win *w = W(h);
    if (cmd == 5) { /* first child */
        for (int i = 0; i < nz; i++) if ((win[zo[i]].style & 0x40000000) && win[zo[i]].parent == h) return win[zo[i]].h;
        return 0;
    }
    if (!w) return 0;
    if (cmd == 4) return (w->style & 0x40000000) ? 0 : w->parent;
    u32 prev = 0, first = 0;
    int seen = 0;
    for (int i = 0; i < nz; i++) {
        Win *s = &win[zo[i]];
        if (s->parent != w->parent || ((s->style ^ w->style) & 0x40000000)) continue;
        if (!first) first = s->h;
        if (seen && cmd == 2) return s->h;
        if (s->h == h) { if (cmd == 3) return prev; seen = 1; }
        prev = s->h;
    }
    return cmd == 0 ? first : cmd == 1 ? prev : 0;
}
HLE(GetWindow) { RET(2, sibling(ARG(0), ARG(1))); }
HLE(GetTopWindow) { RET(1, sibling(ARG(0), 5)); }
HLE(GetClientRect) { Win *w = W(ARG(0)); if (w) put_rect(ARG(1), 0, 0, w->w, w->hh); RET(2, w != NULL); }
HLE(GetWindowRect)
{
    Win *w = W(ARG(0));
    int x, y;
    if (w) { origin(w, &x, &y); put_rect(ARG(1), x, y, x + w->w, y + w->hh); }
    RET(2, w != NULL);
}
HLE(GetWindowPlacement)
{
    Win *w = W(ARG(0));
    u32 p = ARG(1);
    M32(p + 4) = 0, M32(p + 8) = 1;
    M32(p + 12) = M32(p + 16) = M32(p + 20) = M32(p + 24) = 0;
    if (w) put_rect(p + 28, w->x, w->y, w->x + w->w, w->y + w->hh);
    RET(2, w != NULL);
}
HLE(SetWindowPlacement) { RET(2, 1); }
static u32 winlong(Win *w, i32 i, int set, u32 v)
{
    u32 *p = i == 0 && w->dlgproc ? &w->msgres : i == -16 ? &w->style : i == -20 ? &w->ex : i == -4 ? &w->proc : i == -21 ? &w->user : i == -6 ? &w->inst : NULL;
    if (!p) return 0;
    u32 o = *p;
    if (set) *p = v;
    return o;
}
HLE(GetWindowLongA) { Win *w = W(ARG(0)); RET(2, w ? winlong(w, ARG(1), 0, 0) : 0); }
HLE(SetWindowLongA) { Win *w = W(ARG(0)); RET(3, w ? winlong(w, ARG(1), 1, ARG(2)) : 0); }
/* Dialog buttons call the dialog class procedure directly */
HLE(DefDlgProcA) { u32 r = send_msg(ARG(0), ARG(1), ARG(2), ARG(3)); RET(4, r); }
HLE(GetClassLongA)
{
    Win *dw = W(ARG(0));
    if (dw && dw->dlgproc && (i32)ARG(1) == -24) {
        static u32 pr;
        if (!pr) pr = rt_register("DefDlgProcA", hle_DefDlgProcA);
        RET(2, pr);
    }

    Win *w = W(ARG(0));
    if (!w || w->cls < 0) RET(2, 0);
    Cls *c = &cls[w->cls];
    switch ((i32)ARG(1)) {
    case -10: RET(2, c->brush);
    case -12: RET(2, c->cursor);
    case -14: RET(2, c->icon);
    case -24: RET(2, c->proc);
    case -26: RET(2, c->style);
    }
    RET(2, 0);
}
HLE(SetWindowTextA)
{
    Win *w = W(ARG(0));
    if (w) { snprintf(w->title, sizeof w->title, "%s", GSTR(ARG(1))); if (w->h == mainw) SDL_SetWindowTitle(g_win, w->title); }
    RET(2, 1);
}
HLE(GetWindowTextA)
{
    Win *w = W(ARG(0));
    u32 n = ARG(2);
    if (n) snprintf(GSTR(ARG(1)), n, "%s", w ? w->title : "");
    RET(3, n ? strlen(GSTR(ARG(1))) : 0);
}
HLE(ClientToScreen) { int x, y; origin(W(ARG(0)), &x, &y); M32(ARG(1)) += x, M32(ARG(1) + 4) += y; RET(2, 1); }
HLE(ScreenToClient) { int x, y; origin(W(ARG(0)), &x, &y); M32(ARG(1)) -= x, M32(ARG(1) + 4) -= y; RET(2, 1); }
HLE(ChildWindowFromPoint)
{
    Win *p = W(ARG(0));
    int x = (i32)ARG(1), y = (i32)ARG(2);
    if (!p || x < 0 || y < 0 || x >= p->w || y >= p->hh) RET(3, 0);
    for (int i = 0; i < nz; i++) {
        Win *w = &win[zo[i]];
        if ((w->style & 0x40000000) && w->parent == p->h && x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + w->hh)
            RET(3, w->h);
    }
    RET(3, p->h);
}
HLE(ChildWindowFromPointEx)
{
    Win *p = W(ARG(0));
    int x = (i32)ARG(1), y = (i32)ARG(2);
    if (!p || x < 0 || y < 0 || x >= p->w || y >= p->hh) RET(4, 0);
    for (int i = 0; i < nz; i++) {
        Win *w = &win[zo[i]];
        if (!((ARG(3) & 1) && !w->vis) && !((ARG(3) & 2) && !w->enabled) && (w->style & 0x40000000) && w->parent == p->h && x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + w->hh)
            RET(4, w->h);
    }
    RET(4, p->h);
}
HLE(SetScrollRange)
{
    Win *w = W(ARG(0));
    int b = ARG(1) & 1;
    if (w) w->sc[b][0] = ARG(2), w->sc[b][1] = ARG(3);
    RET(5, 1);
}
HLE(GetScrollRange)
{
    Win *w = W(ARG(0));
    int b = ARG(1) & 1;
    M32(ARG(2)) = w ? w->sc[b][0] : 0, M32(ARG(3)) = w ? w->sc[b][1] : 0;
    RET(4, 1);
}
HLE(SetScrollPos)
{
    Win *w = W(ARG(0));
    int b = ARG(1) & 1, o = w ? w->sc[b][2] : 0;
    if (w) w->sc[b][2] = ARG(2);
    RET(4, o);
}
HLE(GetSystemMetrics) { RET(1, ARG(0) == 0 ? SCR_W : ARG(0) == 1 ? SCR_H : ARG(0) == 19 ? 1 : ARG(0) == 43 ? 3 : 0); }
HLE(GetDialogBaseUnits) { RET(0, 8 | 16 << 16); }

/* ---------------------------------------------------------------- Painting */

HLE(InvalidateRect)
{
    Win *w = W(ARG(0));
    if (w) {
        u32 r = ARG(1);
        if (r) inval(w, (i32)M32(r), (i32)M32(r + 4), (i32)M32(r + 8), (i32)M32(r + 12), ARG(2));
        else inval(w, 0, 0, w->w, w->hh, ARG(2));
    }
    RET(3, 1);
}
HLE(UpdateWindow)
{
    Win *w = W(ARG(0));
    if (w && w->ur > w->ul && shown(w)) send_msg(w->h, 0x0f, 0, 0);
    RET(1, 1);
}
HLE(RedrawWindow) /* (window, rect, region, flags) */
{
    Win *w = W(ARG(0));
    u32 r = ARG(1), f = ARG(3);
    if (w && (f & 1)) {
        if (r) inval(w, (i32)M32(r), (i32)M32(r + 4), (i32)M32(r + 8), (i32)M32(r + 12), f & 4);
        else inval(w, 0, 0, w->w, w->hh, f & 4);
    }
    if (w && (f & 0x100) && w->ur > w->ul && shown(w)) send_msg(w->h, 0x0f, 0, 0);
    RET(4, 1);
}
HLE(BeginPaint)
{
    Win *w = W(ARG(0));
    u32 p = ARG(1);
    if (!w) RET(2, 0);
    u32 h = w->h;
    int l = w->ul, t = w->ut, r = w->ur, b = w->ub, er = w->erase, left = 0;
    w->ul = w->ut = w->ur = w->ub = 0, w->erase = 0;
    u32 dc = gdi_window_dc(h);
    if (er) left = !send_msg(h, 0x14, dc, 0);
    M32(p) = dc, M32(p + 4) = left;
    put_rect(p + 8, l, t, r, b);
    RET(2, dc);
}
HLE(EndPaint) { gdi_free_dc(M32(ARG(1))); RET(2, 1); }
HLE(GetDC) { RET(1, gdi_window_dc(ARG(0))); }
HLE(ReleaseDC) { gdi_free_dc(ARG(1)); RET(2, 1); }

/* Output of a pixel block to a window (for gdi.c) */
int user_blit_begin(u32 hwnd, int *ox, int *oy, const u8 **own, int *id)
{
    Win *w = W(hwnd);
    if (!w || !shown(w)) return 0;
    origin(w, ox, oy);
    *own = owner;
    *id = (int)(w - win) + 1;
    g_dirty = 1;
    return 1;
}
void window_blit32(u32 h, const u32 *px, int sw, int sh)
{
    Win *w = W(h);
    int ox, oy, id;
    const u8 *own;
    if (!w || !user_blit_begin(h, &ox, &oy, &own, &id)) return;
    w->ur = w->ul = 0;
    for (int y = 0; y < w->hh; y++)
        for (int x = 0; x < w->w; x++) {
            int dx = x + ox, dy = y + oy;
            if (dx < 0 || dy < 0 || dx >= SCR_W || dy >= SCR_H || own[dy * SCR_W + dx] != id) continue;
            g_fb[dy * SCR_W + dx] = px[y * sh / w->hh * sw + x * sw / w->w];
        }
}

void user_origin(u32 h, int *x, int *y) { origin(W(h), x, y); }
u32 user_item(u32 dlg, u32 id)
{
    for (int i = 0; i < MAXW; i++) if (win[i].h && win[i].parent == dlg && win[i].id == id) return win[i].h;
    return 0;
}

/* Screen position of a window. Returns whether a click at this point (relative to it) reaches it */
int user_window_at(u32 h, int x, int y, int *ox, int *oy)
{
    Win *w = W(h);
    if (!w || !shown(w)) return 0;
    origin(w, ox, oy);
    return hit(x + *ox, y + *oy) == h;
}

/* Is there a text field to type in? Also returns its place on the screen */
int user_editing(int *y)
{
    Win *w = W(focus);
    int x, t;
    if (!w || !w->edit || !shown(w)) return 0;
    origin(w, &x, y ? y : &t);
    return 1;
}

/* ---------------------------------------------------------------- Input */
void user_cursor_pos(int *x, int *y) { *x = mx, *y = my; }
void user_mouse(int msg, int x, int y)
{
    mx = x < 0 ? 0 : x >= SCR_W ? SCR_W - 1 : x;
    my = y < 0 ? 0 : y >= SCR_H ? SCR_H - 1 : y;
    if (msg == 0x201 || msg == 0x203) keys[1] = 1;
    if (msg == 0x202) keys[1] = 0;
    if (msg == 0x204) keys[2] = 1;
    if (msg == 0x205) keys[2] = 0;
    u32 mk = keys[1] | keys[2] << 1 | keys[16] << 2 | keys[17] << 3;
    if (msg == 0x200 && qh != qt) { /* merge movements */
        Msg *l = &q[(qt - 1) & 511];
        if (l->msg == 0x200 && !l->h) { l->x = mx, l->y = my, l->wp = mk; return; }
    }
    post_msg(0, msg, mk, 0);
}
void user_key(int vk, int down)
{
    if (vk <= 0 || vk > 255) return;
    int was = keys[vk];
    keys[vk] = down != 0;
    if (down && enh_stepping()) tapped[vk] = 1;
    if (W(focus)) post_msg(focus, down ? 0x100 : 0x101, vk, down ? 1 | (was ? 1u << 30 : 0) : 0xC0000001u);
}
void user_char(int c) { if (W(focus)) post_msg(focus, 0x102, c, 1); }
void user_command(u32 id) { if (mainw) post_msg(mainw, 0x111, id, 0); }
int user_key_down(u32 vk) { return keys[vk & 255] || tapped[vk & 255]; }
void user_keys_taken(void) { memset(tapped, 0, sizeof tapped); }
HLE(GetAsyncKeyState) { u32 k = ARG(0) & 255; RET(1, user_key_down(k) ? 0xffff8000u : 0); }
HLE(GetKeyState) { u32 k = ARG(0) & 255; RET(1, keys[k] ? 0xffff8000u : 0); }
HLE(GetCursorPos) { M32(ARG(0)) = mx, M32(ARG(0) + 4) = my; RET(1, 1); }
HLE(SetCursorPos)
{
    mx = (i32)ARG(0), my = (i32)ARG(1);
    if (!nav_hides_cursor()) video_warp(mx, my);
    user_mouse(0x200, mx, my);
    RET(2, 1);
}
static SDL_Cursor *cur_arrow, *cur_wait;
HLE(LoadCursorA) { RET(2, ARG(0) ? 0 : ARG(1) == 0x7f02 ? 0x12 : 0x11); }
u32 user_cursor(void) { return cur_cursor; }
static void set_cursor(u32 c)
{
    if (c == cur_cursor && cur_arrow) return;
    cur_cursor = c;
    if (!cur_arrow) {
        cur_arrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
        cur_wait = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_WAIT);
    }
    if (cur_cursor) SDL_SetCursor(cur_cursor == 0x12 ? cur_wait : cur_arrow);
    user_cursor_refresh();
}
void user_cursor_refresh(void) { SDL_ShowCursor(cur_cursor && !nav_hides_cursor() ? SDL_ENABLE : SDL_DISABLE); }
HLE(SetCursor) { u32 o = cur_cursor; set_cursor(ARG(0)); RET(1, o); }
HLE(LoadIconA) { RET(2, 0x21); }

static void release_keys(void)
{
    for (int i = 3; i < 256; i++) if (keys[i]) user_key(i, 0);
    user_keys_taken();
}

/* Physical key position -> virtual key code (US layout) */
static int vk_of(SDL_Scancode s)
{
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return 'A' + s - SDL_SCANCODE_A;
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) return '1' + s - SDL_SCANCODE_1;
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F12) return 0x70 + s - SDL_SCANCODE_F1;
    if (s >= SDL_SCANCODE_KP_1 && s <= SDL_SCANCODE_KP_9) return 0x61 + s - SDL_SCANCODE_KP_1;
    switch (s) {
    case SDL_SCANCODE_0: return '0';
    case SDL_SCANCODE_KP_0: return 0x60;
    case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: return 17;
    case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: return 16;
    case SDL_SCANCODE_LALT: case SDL_SCANCODE_RALT: return 18;
    case SDL_SCANCODE_SPACE: return 32;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return 13;
    case SDL_SCANCODE_ESCAPE: return 27;
    case SDL_SCANCODE_BACKSPACE: return 8;
    case SDL_SCANCODE_TAB: return 9;
    case SDL_SCANCODE_LEFT: return 37;
    case SDL_SCANCODE_UP: return 38;
    case SDL_SCANCODE_RIGHT: return 39;
    case SDL_SCANCODE_DOWN: return 40;
    case SDL_SCANCODE_PAGEUP: return 33;
    case SDL_SCANCODE_PAGEDOWN: return 34;
    case SDL_SCANCODE_END: return 35;
    case SDL_SCANCODE_HOME: return 36;
    case SDL_SCANCODE_INSERT: return 45;
    case SDL_SCANCODE_DELETE: return 46;
    case SDL_SCANCODE_PAUSE: return 19;
    case SDL_SCANCODE_CAPSLOCK: return 20;
    case SDL_SCANCODE_SEMICOLON: return 0xBA;
    case SDL_SCANCODE_EQUALS: return 0xBB;
    case SDL_SCANCODE_COMMA: return 0xBC;
    case SDL_SCANCODE_MINUS: return 0xBD;
    case SDL_SCANCODE_PERIOD: return 0xBE;
    case SDL_SCANCODE_SLASH: return 0xBF;
    case SDL_SCANCODE_GRAVE: return 0xC0;
    case SDL_SCANCODE_LEFTBRACKET: return 0xDB;
    case SDL_SCANCODE_BACKSLASH: return 0xDC;
    case SDL_SCANCODE_RIGHTBRACKET: return 0xDD;
    case SDL_SCANCODE_APOSTROPHE: return 0xDE;
    case SDL_SCANCODE_NONUSBACKSLASH: return 0xE2;
    case SDL_SCANCODE_KP_MULTIPLY: return 0x6A;
    case SDL_SCANCODE_KP_PLUS: return 0x6B;
    case SDL_SCANCODE_KP_MINUS: return 0x6D;
    case SDL_SCANCODE_KP_PERIOD: return 0x6E;
    case SDL_SCANCODE_KP_DIVIDE: return 0x6F;
    default: return 0;
    }
}

void user_sdl_event(const SDL_Event *e)
{
    static int no_text; /* the key was used for the selection in a menu */
    static int way;
    int x, y;
    switch (e->type) {
    case SDL_QUIT: {
        static int n;
        if (!mainw || ++n > 2) rt_exit(0); /* closing repeatedly always quits */
        post_msg(mainw, 0x112, 0xf060, 0);
        break;
    }
    case SDL_WINDOWEVENT:
        if (e->window.event == SDL_WINDOWEVENT_FOCUS_LOST) { release_keys(); set_active(0); audio_pause(1); }
        else if (e->window.event == SDL_WINDOWEVENT_FOCUS_GAINED) { set_active(1); audio_pause(0); }
        else if (e->window.event == SDL_WINDOWEVENT_MINIMIZED) iconic = 1;
        else if (e->window.event == SDL_WINDOWEVENT_RESTORED || e->window.event == SDL_WINDOWEVENT_MAXIMIZED) iconic = 0;
        g_dirty = 1;
        break;
    case SDL_KEYDOWN:
        if (e->key.repeat && vk_of(e->key.keysym.scancode) == 0) break;
        pad_unused();
        x = vk_of(e->key.keysym.scancode), y = nav_key(x, 1, e->key.repeat);
        user_key(y, 1);
        if (x != y) { no_text = 1; break; }
        no_text = 0;
        if (focus) {
            SDL_Keycode k = e->key.keysym.sym;
            if (k == SDLK_RETURN || k == SDLK_KP_ENTER) post_msg(focus, 0x102, 13, 1);
            else if (k == SDLK_BACKSPACE) post_msg(focus, 0x102, 8, 1);
            else if (k == SDLK_ESCAPE) post_msg(focus, 0x102, 27, 1);
            else if (k == SDLK_TAB) post_msg(focus, 0x102, 9, 1);
            else if (!SDL_IsTextInputActive() && k >= 32 && k < 127) post_msg(focus, 0x102, (e->key.keysym.mod & KMOD_SHIFT) ? SDL_toupper(k) : k, 1);
        }
        break;
    case SDL_KEYUP: user_key(nav_key(vk_of(e->key.keysym.scancode), 0, 0), 0); break;
    case SDL_TEXTINPUT:
        if (no_text) break;
        for (const u8 *p = (const u8 *)e->text.text; *p && focus; p++) {
            u32 c = *p;
            if (c >= 0xC2 && c <= 0xC3 && p[1]) c = (c & 3) << 6 | (*++p & 0x3f); /* Latin-1 */
            else if (c >= 0x80) continue;
            post_msg(focus, 0x102, c, 1);
        }
        break;
    case SDL_MOUSEMOTION:
        if (nav_hides_cursor()) { /* a bump against the table is not enough */
            if ((way += abs(e->motion.xrel) + abs(e->motion.yrel)) < 12) break;
        }
        way = 0;
        nav_pointer();
        video_map_mouse(e->motion.x, e->motion.y, &x, &y);
        user_mouse(0x200, x, y);
        break;
    case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP: {
        int up = e->type == SDL_MOUSEBUTTONUP, b = e->button.button;
        if (b != SDL_BUTTON_LEFT && b != SDL_BUTTON_RIGHT) break;
        nav_pointer();
        video_map_mouse(e->button.x, e->button.y, &x, &y);
        int m = b == SDL_BUTTON_LEFT ? 0x201 : 0x204;
        user_mouse(up ? m + 1 : e->button.clicks == 2 ? m + 2 : m, x, y);
        break;
    }
    }
}

/* ---------------------------------------------------------------- Menu */
menu_item g_menu[96];
int g_nmenu;

/* Finds a resource (type, name) in the image of the EXE */
static u32 find_menu(const char *name, u32 *size)
{
    u32 b = 0x400000, pe = b + M32(b + 0x3c), rs = b + M32(pe + 0x88);
    int n = M16(rs + 12) + M16(rs + 14);
    for (int i = 0; i < n; i++) {
        if (M32(rs + 16 + 8 * i) != 4) continue;
        u32 d = rs + (M32(rs + 20 + 8 * i) & 0x7fffffff);
        int m = M16(d + 12) + M16(d + 14);
        for (int j = 0; j < m; j++) {
            u32 nm = M32(d + 16 + 8 * j);
            if (!(nm & 0x80000000)) continue;
            u32 s = rs + (nm & 0x7fffffff);
            size_t l = M16(s), k = 0;
            while (k < l && name[k] && (name[k] & ~0x20) == (M16(s + 2 + 2 * (u32)k) & ~0x20)) k++;
            if (k != l || name[k]) continue;
            u32 t = rs + (M32(d + 20 + 8 * j) & 0x7fffffff), de = rs + M32(t + 20);
            *size = M32(de + 4);
            return b + M32(de);
        }
    }
    return 0;
}
HLE(LoadMenuA)
{
    u32 sz, p = ARG(1) > 0xffff ? find_menu(GSTR(ARG(1)), &sz) : 0;
    if (!p) RET(2, 0);
    u32 e = p + sz;
    p += 4 + M16(p + 2);
    int end[8] = {0}, lev = 0;
    g_nmenu = 0;
    while (p < e && g_nmenu < 96) {
        menu_item *m = &g_menu[g_nmenu++];
        memset(m, 0, sizeof *m);
        u32 fl = M16(p);
        p += 2;
        m->popup = (fl & 0x10) != 0;
        m->flags = fl & 0x0b;
        m->level = lev;
        if (!m->popup) { m->id = M16(p); p += 2; }
        size_t k = 0;
        for (; M16(p); p += 2) if (M16(p) != '&' && k + 1 < sizeof m->text) m->text[k++] = (char)M16(p);
        p += 2;
        if (m->popup) { end[lev] = (fl & 0x80) != 0; if (lev < 7) lev++; }
        else if (fl & 0x80) { do lev--; while (lev > 0 && end[lev]); if (lev < 0) break; }
    }
    RET(2, 0x31);
}
static menu_item *item(u32 id)
{
    for (int i = 0; i < g_nmenu; i++) if (!g_menu[i].popup && g_menu[i].id == id) return &g_menu[i];
    return NULL;
}
HLE(DestroyMenu) { RET(1, 1); }
HLE(GetMenu) { RET(1, g_nmenu ? 0x31 : 0); }
HLE(DrawMenuBar) { RET(1, 1); }
HLE(CheckMenuItem) { menu_item *m = item(ARG(1)); if (m) m->flags = (m->flags & ~8) | (ARG(2) & 8); RET(3, 0); }
HLE(EnableMenuItem) { menu_item *m = item(ARG(1)); if (m) m->flags = (m->flags & ~3) | (ARG(2) & 3); RET(3, 0); }
HLE(LoadAcceleratorsA) { RET(2, 0); }

/* ---------------------------------------------------------------- Miscellaneous */
HLE(MessageBoxA)
{
    const char *t = ARG(1) ? GSTR(ARG(1)) : "", *c = ARG(2) ? GSTR(ARG(2)) : GAME_TITLE;
    rt_log("MessageBox [%s] %s", c, t);
    if (!getenv("CN_SCRIPT")) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, c, t, g_win);
    u32 k = ARG(3) & 15;
    RET(4, k == 0 ? 1 : k == 4 || k == 3 ? 7 : 2); /* OK / No / Cancel */
}
HLE(WinHelpA) { if (ARG(2) != 2) overlay_help(); RET(4, 1); }
HLE(DialogBoxParamA) { rt_log("DialogBox %s is not supported", GSTR(ARG(1))); RET(5, -1); }
/* Modal dialogs from an in-memory DLGTEMPLATE (frame only; the game draws the contents) */
HLE(DialogBoxIndirectParamA)
{
    u32 t = ARG(1), own = ARG(2), proc = ARG(3), param = ARG(4), save = R.esp;
    int x = (i16)M16(t + 10) * 2, y = (i16)M16(t + 12) * 2, cx = (i16)M16(t + 14) * 2, cy = (i16)M16(t + 16) * 2;
    u32 st = M32(t);
    Win *w = new_win(-1, st & ~0x40000000u, M32(t + 4), x, y, cx, cy, own);
    u32 h = w->h, oldf = focus, olda = active, oldc = capture;
    w->dlgproc = proc;
    rt_log("Dialog %x style=%x %d,%d %dx%d", h, st, x, y, cx, cy);
    capture = 0;
    Win *o = W(own);
    int was = o ? o->enabled : 0;
    if (o) o->enabled = 0;
    send_msg(h, 0x05, 0, mklp(cx, cy));
    focus = active = h;
    send_msg(h, 0x110, h, param);
    if ((w = W(h)) && !w->ended && !w->vis) { w->vis = 1; send_msg(h, 0x18, 1, 0); relayout(); }
    int idle = 0;
    while ((w = W(h)) && !w->ended) {
        Msg m;
        sys_pump();
        if (!get_msg(&m, 1)) {
            video_present(0);
            SDL_Delay(1);
            if (!idle && !(st & 0x100)) { idle = 1; send_msg(own, 0x121, 0, h); }
            continue;
        }
        if (m.msg == 0x12) break;
        if (m.msg == 0x121) SDL_Delay(1); /* the game forwards WM_ENTERIDLE to itself */
        idle = 0;
        Win *f = W(m.h);
        if (m.msg == 0x100 && f && (m.wp == 13 || m.wp == 27)) { /* IsDialogMessage */
            send_msg(h, 0x111, m.wp == 13 ? 1 : 2, 0);
            continue;
        }
        if (f) send_msg(m.h, m.msg, m.wp, m.lp);
    }
    u32 res = w ? w->result : 0;
    if ((o = W(own))) o->enabled = was;
    destroy_window(h);
    focus = W(oldf) ? oldf : mainw, active = W(olda) ? olda : mainw, capture = W(oldc) ? oldc : 0;
    R.esp = save;
    RET(5, res);
}
HLE(EndDialog)
{
    Win *w = W(ARG(0));
    if (w) { w->ended = 1; w->result = ARG(1); w->vis = 0; relayout(); }
    RET(2, w != NULL);
}
HLE(GetDlgItem)
{
    for (int i = 0; i < MAXW; i++) if (win[i].h && win[i].parent == ARG(0) && win[i].id == ARG(1)) RET(2, win[i].h);
    RET(2, 0);
}
HLE(GetDlgCtrlID) { Win *w = W(ARG(0)); RET(1, w ? w->id : 0); }

/* Single-line edit control (high score and player names) */
void gdi_text(u32 dc, int x, int y, const char *s, int caret, int sel, int w, int h);
static void edit_notify(Win *w, int code) { send_msg(w->parent, 0x111, (w->id & 0xffff) | code << 16, w->h); }
static u32 editproc(Win *w, u32 m, u32 wp, u32 lp)
{
    size_t n = strlen(w->title);
    switch (m) {
    case 0x07: w->selall = 1; inval(w, 0, 0, w->w, w->hh, 1); edit_notify(w, 0x100); return 0;
    case 0x08: inval(w, 0, 0, w->w, w->hh, 1); edit_notify(w, 0x200); return 0;
    case 0x0c: snprintf(w->title, sizeof w->title, "%s", lp ? GSTR(lp) : ""); inval(w, 0, 0, w->w, w->hh, 1); return 1;
    case 0x0d: if (wp) snprintf(GSTR(lp), wp, "%s", w->title); return (u32)strlen(w->title);
    case 0x0e: return (u32)n;
    case 0xb1: w->selall = (i32)lp < 0 || lp >= n; inval(w, 0, 0, w->w, w->hh, 1); return 0;
    case 0xb2: put_rect(lp, 0, 0, w->w, w->hh); return 0;
    case 0xc5: w->limit = wp && wp < sizeof w->title ? (int)wp : (int)sizeof w->title - 1; return 0;
    case 0x201: set_focus(w->h); return 0;
    case 0x102:
        if (wp == 8) { if (w->selall) w->title[0] = 0; else if (n) w->title[n - 1] = 0; }
        else if (wp >= 32) {
            if (w->selall) w->title[0] = 0, n = 0;
            if ((int)n < w->limit && n + 1 < sizeof w->title) w->title[n] = (char)wp, w->title[n + 1] = 0;
        } else return 0;
        w->selall = 0;
        inval(w, 0, 0, w->w, w->hh, 1);
        edit_notify(w, 0x300);
        return 0;
    case 0x0f: {
        w->ur = w->ul = 0, w->erase = 0;
        u32 h = w->h, dc = gdi_window_dc(h);
        u32 br = send_msg(w->parent, 0x133, dc, h);
        if (!(w = W(h))) return 0;
        (void)br;
        gdi_text(dc, 2, (w->hh - 16) / 2, w->title, focus == h, w->selall && focus == h, w->w, w->hh);
        gdi_free_dc(dc);
        return 0;
    }
    }
    return 0;
}

HLE(wsprintfA) /* cdecl */
{
    char *o = GSTR(ARG(0));
    const char *f = GSTR(ARG(1));
    int a = 2;
    size_t n = 0;
    while (*f && n < 1000) {
        if (*f != '%') { o[n++] = *f++; continue; }
        char spec[16];
        int k = 0;
        spec[k++] = *f++;
        while (*f && strchr("-0123456789.#+ ", *f) && k < 12) spec[k++] = *f++;
        if (*f == 'l' || *f == 'h') f++;
        char c = *f ? *f++ : '%';
        spec[k++] = c;
        spec[k] = 0;
        if (c == '%') { o[n++] = '%'; continue; }
        u32 v = ARG(a);
        a++;
        if (c == 's') n += snprintf(o + n, 1024 - n, spec, GSTR(v));
        else n += snprintf(o + n, 1024 - n, spec, v);
    }
    o[n] = 0;
    R.eax = (u32)n;
    R.esp += 4;
}

/* OPENFILENAMEA: +8.. fields in Win32 layout */
static u32 file_dialog(int save)
{
    u32 p = ARG(0), buf = M32(p + 28), n = M32(p + 32);
    char out[300];
    if (!overlay_pick_file(save ? "Save game" : "Load game", ".sav", save, out, sizeof out)) return 0;
    char full[400];
    snprintf(full, sizeof full, GUEST_DIR "\\%s", out);
    if (strlen(full) >= n) return 0;
    strcpy(GSTR(buf), full);
    M16(p + 56) = (u16)strlen(GUEST_DIR) + 1;
    M16(p + 58) = (u16)(strrchr(full, '.') + 1 - full);
    if (M32(p + 36)) snprintf(GSTR(M32(p + 36)), M32(p + 40), "%s", out);
    return 1;
}
HLE(GetOpenFileNameA) { u32 r = file_dialog(0); RET(1, r); }
HLE(GetSaveFileNameA) { u32 r = file_dialog(1); RET(1, r); }
