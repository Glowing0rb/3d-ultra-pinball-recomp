/* GDI32: DIB sections, palettes and blits to the virtual screen */
#include "rt.h"

int user_blit_begin(u32 hwnd, int *ox, int *oy, const u8 **own, int *id);

enum { O_FREE, O_DC, O_BMP, O_PAL, O_BRUSH };
typedef struct {
    int type;
    u32 hwnd, bmp, pal;               /* DC */
    u32 bits; int w, h, topdown, bpp; /* bitmap */
    u32 tab[256];                     /* colour table / palette (0xRRGGBB) */
    u32 color, fg, bg;
} Obj;
static Obj obj[256];
#define H0 0x4000
static u32 syspal[256];

static const u32 st20[20] = {
    0x000000,0x800000,0x008000,0x808000,0x000080,0x800080,0x008080,0xC0C0C0,0xC0DCC0,0xA6CAF0,
    0xFFFBF0,0xA0A0A4,0x808080,0xFF0000,0x00FF00,0xFFFF00,0x0000FF,0xFF00FF,0x00FFFF,0xFFFFFF};

static Obj *O(u32 h, int t)
{
    if (h < H0 || h >= H0 + 256) return NULL;
    Obj *o = &obj[h - H0];
    return o->type && (!t || o->type == t) ? o : NULL;
}
static u32 newobj(int t)
{
    for (int i = 8; i < 256; i++)
        if (!obj[i].type) { memset(&obj[i], 0, sizeof obj[i]); obj[i].type = t; return H0 + i; }
    rt_log("Out of GDI objects");
    return 0;
}
static u32 defpal(void)
{
    if (!obj[1].type) {
        obj[1].type = O_PAL;
        for (int i = 0; i < 10; i++) obj[1].tab[i] = st20[i], obj[1].tab[246 + i] = st20[10 + i];
        memcpy(syspal, obj[1].tab, sizeof syspal);
    }
    return H0 + 1;
}
u32 gdi_window_dc(u32 hwnd)
{
    u32 h = newobj(O_DC);
    if (h) { O(h, 0)->hwnd = hwnd; O(h, 0)->pal = defpal(); O(h, 0)->bg = 0xffffff; }
    return h;
}
void gdi_free_dc(u32 h) { Obj *o = O(h, O_DC); if (o && o->hwnd) o->type = 0; }

u32 gdi_brush_color(u32 h)
{
    Obj *o = O(h, O_BRUSH);
    if (o) return o->color;
    if (h >= 0x51 && h <= 0x56) { static const u32 s[6] = {0xffffff,0xc0c0c0,0x808080,0x404040,0,0}; return s[h - 0x51]; }
    return 0;
}
const u32 *gdi_colors(u32 bits)
{
    for (int i = 8; i < 256; i++) if (obj[i].type == O_BMP && obj[i].bits == bits) return obj[i].tab;
    return NULL;
}
static u32 bgr(u32 c) { return (c & 0xff) << 16 | (c & 0xff00) | (c >> 16 & 0xff); }

HLE(GetStockObject) { RET(1, ARG(0) == 15 ? defpal() : 0x51 + ARG(0)); }
HLE(CreateSolidBrush) { u32 h = newobj(O_BRUSH); if (h) O(h, 0)->color = bgr(ARG(0)); RET(1, h); }
HLE(DeleteObject)
{
    Obj *o = O(ARG(0), 0);
    if (o && ARG(0) >= H0 + 8) { if (o->type == O_BMP) gfree(o->bits); o->type = 0; }
    RET(1, 1);
}
HLE(CreateCompatibleDC) { u32 h = newobj(O_DC); if (h) O(h, 0)->pal = defpal(); RET(1, h); }
HLE(DeleteDC) { Obj *o = O(ARG(0), O_DC); if (o) o->type = 0; RET(1, 1); }

HLE(CreateDIBSection)
{
    u32 bi = ARG(1), pb = ARG(3);
    int w = (i32)M32(bi + 4), h = (i32)M32(bi + 8), bpp = M16(bi + 14);
    if (bpp != 8 || w <= 0 || !h) { rt_log("CreateDIBSection %dx%dx%d", w, h, bpp); RET(6, 0); }
    u32 hb = newobj(O_BMP);
    Obj *o = O(hb, 0);
    if (!o) RET(6, 0);
    o->w = w, o->h = abs(h), o->topdown = h < 0, o->bpp = bpp;
    o->bits = galloc(((w + 3) & ~3) * o->h);
    if (ARG(2) == 0) for (int i = 0; i < 256; i++) o->tab[i] = M32(bi + 40 + 4 * i) & 0xffffff;
    else memcpy(o->tab, obj[defpal() - H0].tab, sizeof o->tab);
    if (pb) M32(pb) = o->bits;
    RET(6, hb);
}
HLE(SelectObject)
{
    Obj *d = O(ARG(0), O_DC);
    u32 h = ARG(1), old = 0;
    if (d && O(h, O_BMP)) { old = d->bmp ? d->bmp : H0 + 2; d->bmp = h; }
    else if (d && h == H0 + 2) { old = d->bmp; d->bmp = 0; } /* placeholder bitmap */
    else old = 0x51;
    RET(2, old);
}
HLE(SetDIBColorTable)
{
    Obj *d = O(ARG(0), O_DC), *b = d ? O(d->bmp, O_BMP) : NULL;
    u32 s = ARG(1), n = ARG(2), p = ARG(3);
    if (!b) RET(4, 0);
    for (u32 i = 0; i < n && s + i < 256; i++) b->tab[s + i] = M32(p + 4 * i) & 0xffffff;
    RET(4, n);
}
HLE(GetDIBColorTable)
{
    Obj *d = O(ARG(0), O_DC), *b = d ? O(d->bmp, O_BMP) : NULL;
    u32 s = ARG(1), n = ARG(2), p = ARG(3);
    if (!b) RET(4, 0);
    for (u32 i = 0; i < n && s + i < 256; i++) M32(p + 4 * i) = b->tab[s + i];
    RET(4, n);
}
HLE(CreatePalette)
{
    u32 p = ARG(0), h = newobj(O_PAL), n = M16(p + 2);
    Obj *o = O(h, 0);
    if (o) for (u32 i = 0; i < n && i < 256; i++) o->tab[i] = bgr(M32(p + 4 + 4 * i));
    RET(1, h);
}
HLE(SelectPalette)
{
    Obj *d = O(ARG(0), O_DC);
    u32 old = d ? d->pal : 0;
    if (d && O(ARG(1), O_PAL)) d->pal = ARG(1);
    RET(3, old);
}
HLE(RealizePalette)
{
    Obj *d = O(ARG(0), O_DC), *p = d ? O(d->pal, O_PAL) : NULL;
    defpal();
    if (p && d->pal != H0 + 1) memcpy(syspal + 10, p->tab + 10, 236 * 4);
    RET(1, 0);
}
HLE(GetSystemPaletteEntries)
{
    u32 s = ARG(1), n = ARG(2), p = ARG(3);
    defpal();
    for (u32 i = 0; p && i < n && s + i < 256; i++) M32(p + 4 * i) = bgr(syspal[s + i]);
    RET(4, n);
}
HLE(GetSystemPaletteUse) { RET(1, 1); }
HLE(SetTextColor) { Obj *d = O(ARG(0), O_DC); if (d) d->fg = bgr(ARG(1)); RET(2, 0); }
HLE(SetBkColor) { Obj *d = O(ARG(0), O_DC); if (d) d->bg = bgr(ARG(1)); RET(2, 0xffffff); }

/* Text of an edit control */
void gdi_text(u32 dc, int x, int y, const char *s, int caret, int sel, int w, int h)
{
    Obj *d = O(dc, O_DC);
    int ox, oy, id;
    const u8 *own;
    if (!d || w <= 0 || h <= 0 || w > SCR_W || h > SCR_H || !user_blit_begin(d->hwnd, &ox, &oy, &own, &id)) return;
    static u32 b[SCR_W * SCR_H];
    int n = (int)strlen(s) * 8;
    for (int i = 0; i < w * h; i++) b[i] = sel && i % w >= x && i % w < x + n ? d->fg : d->bg;
    if (n + 4 > w) x = w - n - 4;
    overlay_text(b, w, h, x, y, s, sel ? d->bg : d->fg);
    for (int j = 0; caret && !sel && j < 16; j++) if (y + j >= 0 && y + j < h && x + n < w) b[(y + j) * w + x + n] = d->fg;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int X = i + ox, Y = j + oy;
            if (X >= 0 && Y >= 0 && X < SCR_W && Y < SCR_H && own[Y * SCR_W + X] == id) g_fb[Y * SCR_W + X] = b[j * w + i];
        }
}

static int blit(u32 hd, int dx, int dy, int dw, int dh, u32 hs, int sx, int sy, int sw, int sh, u32 rop)
{
    Obj *d = O(hd, O_DC), *s = O(hs, O_DC), *sb = s ? O(s->bmp, O_BMP) : NULL;
    if (!d || dw <= 0 || dh <= 0) return 0;
    Obj *db = O(d->bmp, O_BMP);
    int ox = 0, oy = 0, id = 0, W = 0, H = 0;
    const u8 *own = NULL;
    if (d->hwnd) {
        if (!user_blit_begin(d->hwnd, &ox, &oy, &own, &id)) return 1;
        W = SCR_W, H = SCR_H;
    } else if (db) W = db->w, H = db->h;
    else return 0;
    if (rop != 0x00CC0020 || !sb) {
        if (rop != 0x42 && rop != 0xFF0062) return 0;
    }
    int spitch = sb ? (sb->w + 3) & ~3 : 0;
    for (int y = 0; y < dh; y++) {
        int Y = dy + y + oy;
        if (Y < 0 || Y >= H) continue;
        const u8 *sp = NULL;
        if (sb) {
            int v = sy + (sh == dh ? y : y * sh / dh);
            if (v < 0 || v >= sb->h) continue;
            sp = GP(sb->bits + (sb->topdown ? v : sb->h - 1 - v) * spitch);
        }
        for (int x = 0; x < dw; x++) {
            int X = dx + x + ox, u = 0;
            if (X < 0 || X >= W) continue;
            if (sb) {
                u = sx + (sw == dw ? x : x * sw / dw);
                if (u < 0 || u >= sb->w) continue;
            }
            if (own) {
                if (own[Y * SCR_W + X] == id) g_fb[Y * SCR_W + X] = sb ? sb->tab[sp[u]] : rop == 0x42 ? 0 : 0xffffff;
            } else
                M8(db->bits + (db->topdown ? Y : db->h - 1 - Y) * ((db->w + 3) & ~3) + X) = sb ? sp[u] : rop == 0x42 ? 0 : 255;
        }
    }
    return 1;
}
HLE(BitBlt)
{
    int r = blit(ARG(0), ARG(1), ARG(2), ARG(3), ARG(4), ARG(5), ARG(6), ARG(7), ARG(3), ARG(4), ARG(8));
    RET(9, r);
}
HLE(StretchBlt)
{
    int r = blit(ARG(0), ARG(1), ARG(2), ARG(3), ARG(4), ARG(5), ARG(6), ARG(7), ARG(8), ARG(9), ARG(10));
    RET(11, r);
}
