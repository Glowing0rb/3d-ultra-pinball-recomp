/* Indeo Video 3 decoder for the two videos of 3-D Ultra Pinball.
 *
 * A frame has three planes (Y, V, U; the colours at a quarter of the resolution) with 7 bits per
 * pixel. A binary tree divides each plane into cells. A cell is either copied from the previous
 * frame or predicted, from there or from the line above it, and corrected with differences for
 * two pixels each ("dyads"), which come from a table. */
#include "rt.h"

/* Differences of the table sets 1 and 2 without the leading 0, 0. Each pair stands for several
 * entries, see tables(). The numbers are part of the format and were taken from FFmpeg's
 * indeo3data.h. Set 3 does not occur in the videos. */
#define MAXPAIR 60
static const i8 pairs[16][MAXPAIR * 2] = {
    {2, 2, -1, 3, 4, 4, 1, 5, -4, 4, -2, 6, 4, 9, 9, 9, 1, 10, -5, 8, 9, 15, -3, 12, 4, 16, 16, 16, 0, 18, -12, 12,
     -9, 16, 11, 27, 19, 28, -6, 22, 4, 29, 30, 30, -2, 33, -18, 23, -15, 30, 22, 46, 13, 47, 35, 49, -11, 41, 4, 51,
     54, 54, -34, 34, -29, 42, -6, 60, 27, 76, 43, 77, -24, 55, 14, 79, 63, 83, -20, 74, 2, 88, 93, 93, -52, 61,
     52, 120, -45, 75, 75, 125, 33, 122, -13, 103, -40, 96, -34, 127, -89, 89, -78, 105, 12, 12, 23, 23, 42, 42,
     73, 73},
    {3, 3, -1, 4, 7, 7, 2, 8, -2, 9, -6, 6, 6, 13, 13, 13, 1, 14, -8, 12, 14, 23, -5, 18, 6, 24, 24, 24, -1, 27,
     -17, 17, -13, 23, 16, 40, 28, 41, -9, 33, 6, 43, 46, 46, -4, 50, -27, 34, -22, 45, 34, 69, 19, 70, 53, 73,
     -17, 62, 5, 77, 82, 82, -51, 51, -43, 64, -10, 90, 41, 114, 64, 116, -37, 82, 22, 119, 95, 124, -30, 111,
     -78, 92, -68, 113, 18, 18, 34, 34, 63, 63, 109, 109},
    {4, 4, -1, 5, 3, 10, 9, 9, -7, 7, -3, 12, 8, 17, 17, 17, 1, 19, -11, 16, -6, 23, 18, 31, 8, 32, 33, 33, -1, 36,
     -23, 23, -17, 31, 21, 54, 37, 55, -12, 44, 8, 57, 61, 61, -5, 66, -36, 45, -29, 60, 45, 92, 25, 93, 71, 97,
     -22, 83, 7, 102, 109, 109, -68, 68, -57, 85, -13, 120, -49, 110, -104, 123, 24, 24, 46, 46, 84, 84},
    {5, 5, -2, 7, 11, 11, 3, 13, -9, 9, -4, 15, 11, 22, 21, 21, 2, 24, -14, 20, 23, 38, -8, 29, 11, 39, 41, 41,
     -1, 45, -29, 29, -22, 39, 27, 67, 47, 69, -15, 56, 11, 71, 76, 76, -6, 83, -45, 57, -36, 75, 56, 115, 31, 117,
     88, 122, -28, 104, -85, 85, -72, 106, 30, 30, 58, 58, 105, 105},
    {6, 6, -2, 8, 13, 13, 4, 15, -11, 11, -5, 18, 13, 26, 26, 26, 2, 29, -16, 24, 28, 46, -9, 35, 13, 47, 49, 49,
     -1, 54, -35, 35, -26, 47, 32, 81, 56, 83, -18, 67, 13, 86, 91, 91, -7, 99, -54, 68, -44, 90, -33, 124,
     -103, 103, -86, 127, 37, 37, 69, 69},
    {7, 7, -3, 10, 16, 16, 5, 18, -13, 13, -6, 21, 15, 30, 30, 30, 2, 34, -19, 28, 32, 54, -11, 41, 15, 55, 57, 57,
     -1, 63, -40, 40, -30, 55, 37, 94, 65, 96, -21, 78, 15, 100, 106, 106, -8, 116, -63, 79, -51, 105, -120, 120,
     43, 43, 80, 80},
    {8, 8, -3, 11, 18, 18, 5, 20, -15, 15, -7, 24, 17, 35, 34, 34, 3, 38, -22, 32, 37, 61, -13, 47, 17, 63, 65, 65,
     -1, 72, -46, 46, -35, 63, 43, 107, 75, 110, -24, 89, 17, 114, 121, 121, -72, 91, -58, 120, 49, 49, 92, 92},
    {9, 9, -3, 12, 20, 20, 6, 23, -17, 17, -7, 27, 19, 39, 39, 39, 3, 43, -24, 36, 42, 69, -14, 53, 19, 71, 73, 73,
     -2, 80, -52, 52, -39, 70, 48, 121, 84, 124, -27, 100, -81, 102, 55, 55, 104, 104},
    {2, 2, 0, 2, 4, 4, 0, 4, -4, 4, -2, 6, 4, 8, 8, 8, 0, 10, -4, 8, 8, 14, -2, 12, 4, 16, 16, 16, 0, 18, -12, 12,
     -8, 16, 10, 26, 18, 28, -6, 22, 4, 28, 30, 30, -2, 32, -18, 22, -14, 30, 22, 46, 12, 46, 34, 48, -10, 40, 4, 50,
     54, 54, -34, 34, -28, 42, -6, 60, 26, 76, 42, 76, -24, 54, 14, 78, 62, 82, -20, 74, 2, 88, 92, 92, -52, 60,
     52, 118, -44, 74, 74, 118, 32, 118, -12, 102, -40, 96, -34, 118, -88, 88, -78, 104, 12, 12, 22, 22, 42, 42,
     72, 72},
    {3, 3, 0, 3, 6, 6, 3, 9, -3, 9, -6, 6, 6, 12, 12, 12, 0, 15, -9, 12, 15, 24, -6, 18, 6, 24, 24, 24, 0, 27,
     -18, 18, -12, 24, 15, 39, 27, 42, -9, 33, 6, 42, 45, 45, -3, 51, -27, 33, -21, 45, 33, 69, 18, 69, 54, 72,
     -18, 63, 6, 78, 81, 81, -51, 51, -42, 63, -9, 90, 42, 114, 63, 117, -36, 81, 21, 120, 96, 123, -30, 111,
     -78, 93, -69, 114, 18, 18, 33, 33, 63, 63, 108, 108},
    {4, 4, 0, 4, 4, 8, 8, 8, -8, 8, -4, 12, 8, 16, 16, 16, 0, 20, -12, 16, -4, 24, 16, 32, 8, 32, 32, 32, 0, 36,
     -24, 24, -16, 32, 20, 52, 36, 56, -12, 44, 8, 56, 60, 60, -4, 64, -36, 44, -28, 60, 44, 92, 24, 92, 72, 96,
     -20, 84, 8, 100, 108, 108, -68, 68, -56, 84, -12, 120, -48, 108, -104, 124, 24, 24, 44, 44, 84, 84},
    {5, 5, 0, 5, 10, 10, 5, 15, -10, 10, -5, 15, 10, 20, 20, 20, 0, 25, -15, 20, 25, 40, -10, 30, 10, 40, 40, 40,
     0, 45, -30, 30, -20, 40, 25, 65, 45, 70, -15, 55, 10, 70, 75, 75, -5, 85, -45, 55, -35, 75, 55, 115, 30, 115,
     90, 120, -30, 105, -85, 85, -70, 105, 30, 30, 60, 60, 105, 105},
    {6, 6, 0, 6, 12, 12, 6, 12, -12, 12, -6, 18, 12, 24, 24, 24, 0, 30, -18, 24, 30, 48, -6, 36, 12, 48, 48, 48,
     0, 54, -36, 36, -24, 48, 30, 78, 54, 84, -18, 66, 12, 84, 90, 90, -6, 96, -54, 66, -42, 90, -30, 126, -102, 102,
     -84, 126, 36, 36, 66, 66},
    {7, 7, 0, 7, 14, 14, 7, 21, -14, 14, -7, 21, 14, 28, 28, 28, 0, 35, -21, 28, 35, 56, -14, 42, 14, 56, 56, 56,
     0, 63, -42, 42, -28, 56, 35, 91, 63, 98, -21, 77, 14, 98, 105, 105, -7, 119, -63, 77, -49, 105, -119, 119,
     42, 42, 77, 77},
    {8, 8, 0, 8, 16, 16, 8, 16, -16, 16, -8, 24, 16, 32, 32, 32, 0, 40, -24, 32, 40, 64, -16, 48, 16, 64, 64, 64,
     0, 72, -48, 48, -32, 64, 40, 104, 72, 112, -24, 88, 16, 112, 120, 120, -72, 88, -56, 120, 48, 48, 88, 88},
    {9, 9, 0, 9, 18, 18, 9, 27, -18, 18, -9, 27, 18, 36, 36, 36, 0, 45, -27, 36, 45, 72, -18, 54, 18, 72, 72, 72,
     0, 81, -54, 54, -36, 72, 45, 117, 81, 126, -27, 99, -81, 99, 54, 54, 108, 108},
};
static struct { int n, quads; u16 two[200]; u32 four[200]; } tab[16]; /* two pixels, the same doubled */
static u8 requant[8][128];

static void add_dyad(int t, int a, int b)
{
    int n = tab[t].n++;
    tab[t].two[n] = (u16)(b * 256 + a);
    tab[t].four[n] = (u32)b * 0x1010000u + (u32)a * 0x101u;
}
static void tables(void)
{
    static const u8 quads[8] = {7, 9, 10, 11, 12, 12, 12, 13};
    static const i8 before[8] = {1, 1, 2, -3, -3, 3, 4, 4}, after[8] = {0, 1, 0, 4, 4, 1, 0, 1};
    if (tab[0].n) return;
    for (int t = 0; t < 16; t++) {
        tab[t].quads = quads[t & 7];
        add_dyad(t, 0, 0);
        for (int i = 0; i < MAXPAIR; i++) {
            int a = pairs[t][2 * i], b = pairs[t][2 * i + 1];
            if (!a && !b) break;
            add_dyad(t, a, b), add_dyad(t, -a, -b);
            if (a != b && a != -b) add_dyad(t, b, a), add_dyad(t, -b, -a);
        }
    }
    /* coarser values for the line above a cell, so that adding differences cannot overflow */
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 128; j++) requant[i][j] = (u8)((j + before[i]) / (i + 2) * (i + 2) + after[i]);
    requant[0][127] = 126, requant[1][119] = requant[1][120] = 118, requant[2][126] = requant[2][127] = 124;
    for (int j = 124; j < 128; j++) requant[6][j] = 120;
    requant[1][7] = requant[4][8] = 10;
}

typedef struct { int w, h; u8 *px[2]; } Plane; /* both frames, with one line above */
static struct { int w, h, cur; Plane p[3]; } dec;
typedef struct { int x, y, w, h, inner; const i8 *mv; } Cell; /* in blocks of 4 pixels */
typedef struct {
    const u8 *p, *e; /* the bits of the tree are read bytewise between the data of the cells */
    u32 bits;
    int nbits, strip, offset;
    const i8 *mvs;
    u32 nmv;
    const u8 *alt;
    Plane *pl;
} Src;

void indeo3_free(void)
{
    for (int i = 0; i < 3; i++) for (int k = 0; k < 2; k++) free(dec.p[i].px[k]);
    memset(&dec, 0, sizeof dec);
}
static void size(int w, int h)
{
    if (dec.w == w && dec.h == h) return;
    indeo3_free();
    dec.w = w, dec.h = h;
    for (int i = 0; i < 3; i++) {
        Plane *p = &dec.p[i];
        p->w = i ? (w / 4 + 3) & ~3 : w, p->h = i ? (h / 4 + 3) & ~3 : h;
        for (int k = 0; k < 2; k++) {
            p->px[k] = calloc((size_t)p->w, (size_t)p->h + 1);
            memset(p->px[k], 0x40, (size_t)p->w);
        }
    }
}

static u32 get32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u32 rd32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static void wr32(u8 *p, u32 v) { memcpy(p, &v, 4); }
static void add2(u8 *d, const u8 *s, u16 v)
{
    v = (u16)((s[0] | s[1] << 8) + v);
    d[0] = v & 0x7f, d[1] = v >> 8 & 0x7f;
}
static void add4(u8 *d, u32 s, u32 v) { wr32(d, (s + v) & 0x7f7f7f7f); }
static u32 twice(u32 v) { v &= 0x00ff00ff; return v | v << 8; } /* every second pixel, doubled */
static void average(u8 *d, const u8 *a, const u8 *b, int n) { for (int i = 0; i < n; i++) d[i] = (a[i] + b[i]) >> 1 & 0x7f; }

static int code2(Src *s)
{
    if (!s->nbits) {
        if (s->p >= s->e) return -1;
        s->bits = *s->p++, s->nbits = 8;
    }
    s->nbits -= 2;
    return s->bits >> s->nbits & 3;
}
/* Position in the previous frame, NULL if outside */
static const u8 *moved(const Src *s, const Cell *c)
{
    const Plane *p = s->pl;
    int x = c->x * 4 + c->mv[1], y = c->y * 4 + c->mv[0];
    if (x < 0 || y < 0 || x + c->w * 4 > p->w || y + c->h * 4 > p->h) return NULL;
    return p->px[!dec.cur] + (y + 1) * p->w + x;
}
static int copy_cell(Src *s, const Cell *c)
{
    const u8 *r = moved(s, c);
    u8 *d = s->pl->px[dec.cur] + (c->y * 4 + 1) * s->pl->w + c->x * 4;
    if (!r) return 0;
    for (int y = 0; y < c->h * 4; y++, d += s->pl->w, r += s->pl->w) memcpy(d, r, (size_t)c->w * 4);
    return 1;
}

/* Lines without differences. Copied one by one: without a previous frame, r is the line above d. */
static void repeat(u8 *d, const u8 *r, int pitch, int n) { for (; n > 0; n--, d += pitch, r += pitch) memmove(d, r, 4); }
static void repeat8(u8 *d, const u8 *r, int pitch, int n, int top)
{
    u32 a = rd32(r), b = rd32(r + 4);
    if (top) a = twice(a), b = twice(b);
    for (int i = top; i < n; i++) wr32(d + i * pitch, a), wr32(d + i * pitch + 4, b);
    if (top) average(d, r, d + pitch, 8);
}

static int decode_cell(Src *s, const Cell *c)
{
    int pitch = s->pl->w, inter = c->mv != NULL;
    u8 *d = s->pl->px[dec.cur] + (c->y * 4 + 1) * pitch + c->x * 4;
    const u8 *r = d - pitch;
    if (s->p >= s->e) return 0;
    int mode = *s->p >> 4, vq = *s->p & 15, t[2];
    s->p++;
    if (inter) {
        if (mode >= 10) { if (!copy_cell(s, c)) return 0; r = d; }
        else if (!(r = moved(s, c))) return 0;
    }
    if (mode == 1 || mode == 4) t[1] = (s->alt[vq] >> 4) + s->offset, t[0] = (s->alt[vq] & 15) + s->offset;
    else t[0] = t[1] = vq += s->offset;
    if (t[0] > 15 || t[1] > 15) { rt_log("Indeo 3: table %d, %d", t[0], t[1]); return 0; }
    if (mode != 0 && mode != 1 && mode != 3 && mode != 4 && mode != 10 && mode != 11) return 0;
    if (inter ? mode == 3 || mode == 4 : mode == 11) return 0;
    if (vq >= 8) {
        u8 *q = (u8 *)r; /* also in the previous frame, like the original decoder */
        for (int x = 0; x < c->w * 4; x++) q[x] = requant[vq & 7][q[x] & 127];
    }

    int wide = mode == 10, high = mode >= 3, big = mode == 10 && !inter, skip = 0, blocks = 0;
    if ((high && c->h & 1) || (wide && c->w & 1)) return 0;
    for (int y = 0; y < c->h; y += 1 + high) {
        for (int x = 0; x < c->w; x += 1 + wide) {
            u8 *D = d + y * 4 * pitch + x * 4;
            const u8 *R = r + y * 4 * pitch + x * 4;
            if (blocks > 0) {
                blocks--;
                if (mode <= 4) { if (inter || !skip) repeat(D, R, pitch, 4 << high); }
                else if (big && !skip) repeat8(D, R, pitch, 8, !y);
                continue;
            }
            for (int line = 0, n; line < 4; line += n, D += (n << high) * pitch, R += (n << high) * pitch) {
                int top = !y && !line, k = mode <= 4 ? t[line & 1] : t[1];
                n = 1;
                if (s->p >= s->e) return 0;
                int b = *s->p++, a;
                if (b < 0xf8) {
                    if (b < tab[k].n) {
                        if (s->p >= s->e || (a = *s->p++) >= tab[k].n) return 0;
                    } else {
                        b -= tab[k].n;
                        a = b / tab[k].quads, b %= tab[k].quads;
                    }
                    if (mode <= 4) {
                        u8 *e = D + (high ? pitch : 0);
                        add2(e, R, tab[k].two[a]), add2(e + 2, R + 2, tab[k].two[b]);
                        if (high) { if (top && !c->y) memcpy(D, e, 4); else average(D, R, e, 4); }
                    } else if (big) {
                        u8 *e = D + pitch;
                        u32 u = rd32(R), v = rd32(R + 4);
                        if (top) u = twice(u), v = twice(v);
                        add4(e, u, tab[k].four[a]), add4(e + 4, v, tab[k].four[b]);
                        if (top && !c->y) memcpy(D, e, 8); else average(D, R, e, 8);
                    } else if (wide) {
                        for (u8 *e = D; e <= D + pitch; e += pitch)
                            add4(e, rd32(e), tab[k].four[a]), add4(e + 4, rd32(e + 4), tab[k].four[b]);
                    } else {
                        for (u8 *e = D; e <= D + pitch; e += pitch)
                            add2(e, e, tab[k].two[a]), add2(e + 2, e + 2, tab[k].two[b]);
                    }
                    continue;
                }
                int same = 1; /* no differences for the next lines */
                if (b == 0xf8) return 0;
                if (b >= 0xfc) {
                    if (b == 0xfc) skip = 0, blocks = 1, b = 0xfd;
                    n = 257 - b - line;
                    if (n <= 0) return 0;
                } else if (b == 0xfb) {
                    if (s->p >= s->e || (b = *s->p++) > 63 || !(b & 31)) return 0;
                    blocks = (b & 31) - 1, skip = b & 32, n = 4 - line;
                    same = inter || !skip;
                } else {
                    if (line) return 0;
                    if (b == 0xf9) skip = 1, blocks = 1;
                    n = 4, same = inter;
                }
                if (!same) continue;
                if (mode <= 4) repeat(D, R, pitch, n << high);
                else if (big) repeat8(D, R, pitch, n << 1, top);
            }
        }
    }
    return 1;
}

enum { SPLIT_H, SPLIT_V, LEAF_A, LEAF_B };
/* The tree: outside decides between intra and inter, inside between empty and coded */
static int tree(Src *s, int split, Cell *from, int depth)
{
    Cell c = *from;
    if (depth > 20) return 0;
#define HALF(n) ((n) > 2 ? ((n) + 2) >> 2 << 1 : 1)
    if (split == SPLIT_H) {
        c.h = HALF(from->h);
        from->y += c.h, from->h -= c.h;
    } else if (split == SPLIT_V) {
        c.w = c.w > s->strip ? (c.w <= 2 * s->strip ? 1 : 2) * s->strip : HALF(from->w);
        from->x += c.w, from->w -= c.w;
    }
    if (c.w <= 0 || c.h <= 0) return 0;
    for (;;) {
        int k = code2(s);
        if (k < 0) return 0;
        if (k <= SPLIT_V) { if (!tree(s, k, &c, depth + 1)) return 0; }
        else if (!c.inner) {
            c.inner = 1;
            if (k == LEAF_B) {
                if (s->p >= s->e || *s->p >= s->nmv) return 0;
                c.mv = s->mvs + 2 * *s->p++;
            }
        } else if (k == LEAF_A) {
            k = code2(s);
            if (k == 1) return 1; /* unchanged */
            return !k && c.mv && copy_cell(s, &c);
        } else return decode_cell(s, &c);
        if (c.w <= 0 || c.h <= 0) return 0;
    }
}

#define CLIP(v) ((v) < 0 ? 0 : (v) > 255 ? 255 : (v))
/* One frame -> w x h pixels, 0xRRGGBB. 0: nothing decoded, the last image stays. */
int indeo3_frame(const u8 *p, u32 n, int w, int h, u32 *out)
{
    if (n < 64 || (get32(p) ^ get32(p + 4) ^ get32(p + 8) ^ get32(p + 12)) != 0x46524d48) return 0; /* "FRMH" */
    p += 16, n -= 16;
    u32 flags = p[2] | p[3] << 8;
    if ((p[0] | p[1] << 8) != 32 || get32(p + 4) == 128 || (p[12] | p[13] << 8) != h || (p[14] | p[15] << 8) != w) return 0;
    tables();
    size(w, h);
    dec.cur = flags >> 9 & 1;
    int ok = 1;
    for (int i = 0; i < 3 && ok; i++) {
        u32 o = get32(p + 16 + 4 * i);
        if (o > n - 4) return 0;
        Src s = {.p = p + o + 4, .e = p + n, .strip = i ? 10 : 40, .offset = p[8], .mvs = (const i8 *)p + o + 4, .nmv = get32(p + o), .alt = p + 32, .pl = &dec.p[i]};
        if (s.nmv > 256 || s.nmv * 2 > n - o - 4) return 0;
        s.p += s.nmv * 2;
        Cell c = {0, 0, dec.p[i].w / 4, dec.p[i].h / 4, 0, NULL};
        ok = tree(&s, -1, &c, 0);
        if (!ok) rt_log("Indeo 3: damaged frame (plane %d)", i);
    }
    const u8 *Y = dec.p[0].px[dec.cur] + w, *V = dec.p[1].px[dec.cur] + dec.p[1].w, *U = dec.p[2].px[dec.cur] + dec.p[2].w;
    int cw = dec.p[1].w;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int l = (Y[y * w + x] * 2 - 16) * 298, u = U[y / 4 * cw + x / 4] * 2 - 128, v = V[y / 4 * cw + x / 4] * 2 - 128;
            int r = (l + 409 * v + 128) >> 8, g = (l - 100 * u - 208 * v + 128) >> 8, b = (l + 516 * u + 128) >> 8;
            out[y * w + x] = (u32)(CLIP(r) << 16 | CLIP(g) << 8 | CLIP(b));
        }
    return ok;
}
