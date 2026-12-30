/* Indeo Video 5 decoder for the videos of NASCAR Pinball and Thrillride.
 *
 * A frame has three planes (Y, V, U; the colours at a quarter of the resolution). Each plane is
 * divided into macroblocks of one or four blocks; a block is predicted from an earlier frame or
 * from the brightness of the block before it, and corrected with the coefficients of a slant
 * transform. The format also knows wavelet bands and tiles; no video of the games uses them. */
#include "rt.h"
#ifdef TB_ENGINE
#include "indeo5.h"

typedef struct { const u8 *p; u32 pos, end; } Bits; /* lowest bit first */
typedef struct { u8 n, x[16]; } Code; /* row i: i ones, a zero (not in the last row), x[i] bits */
typedef struct { i8 intra, cbp; i16 dq, mx, my; } MB;
typedef struct { int w, h, pitch, rows, mb, blk, half, nmb; i16 *px[2]; MB *mbs; } Plane;
static struct { Plane pl[3]; int w, h, cur, was_ref, ok; } dec;

static const Code mb_codes[8] = {
    {8, {0, 4, 5, 4, 4, 4, 6, 6}}, {12, {0, 2, 2, 3, 3, 3, 3, 5, 3, 2, 2, 2}}, {12, {0, 2, 3, 4, 3, 3, 3, 3, 4, 3, 2, 2}},
    {12, {0, 3, 4, 4, 3, 3, 3, 3, 3, 2, 2, 2}}, {13, {0, 4, 4, 3, 3, 3, 3, 2, 3, 3, 2, 1, 1}}, {9, {0, 4, 4, 4, 4, 3, 3, 3, 2}},
    {10, {0, 4, 4, 4, 4, 3, 3, 2, 2, 2}}, {12, {0, 4, 4, 4, 3, 3, 2, 3, 2, 2, 2, 2}}};
static const Code block_codes[8] = {
    {10, {1, 2, 3, 4, 4, 7, 5, 5, 4, 1}}, {11, {2, 3, 4, 4, 4, 7, 5, 4, 3, 3, 2}}, {12, {2, 4, 5, 5, 5, 5, 6, 4, 4, 3, 1, 1}},
    {13, {3, 3, 4, 4, 5, 6, 6, 4, 4, 3, 2, 1, 1}}, {11, {3, 4, 4, 5, 5, 5, 6, 5, 4, 2, 2}}, {13, {3, 4, 5, 5, 5, 5, 6, 4, 3, 3, 2, 1, 1}},
    {13, {3, 4, 5, 5, 5, 6, 5, 4, 3, 3, 2, 1, 1}}, {9, {3, 4, 4, 5, 5, 5, 6, 5, 5}}};
static const u8 zigzag[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
static const u8 scan4[16] = {0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15};

/* ---------------------------------------------------------------- Bits and codes */
static u32 bits(Bits *b, int n)
{
    u32 r = 0;
    for (int i = 0; i < n; i++, b->pos++) if (b->pos < b->end) r |= (u32)(b->p[b->pos >> 3] >> (b->pos & 7) & 1) << i;
    return r;
}
static void align(Bits *b) { b->pos = (b->pos + 7) & ~7u; }
static u32 symbol(Bits *b, const Code *c)
{
    u32 base = 0, v = 0;
    int i = 0;
    for (; i < c->n - 1 && bits(b, 1); i++) base += 1u << c->x[i];
    for (int k = 0; k < c->x[i]; k++) v = v << 1 | bits(b, 1);
    return base + v;
}
static int sign(u32 v) { return v & 1 ? (int)(v >> 1) + 1 : -(int)(v >> 1); }
static int code(Bits *b, int coded, const Code *std, Code *c)
{
    u32 k = coded ? bits(b, 3) : 7;
    if (!coded || k != 7) { *c = std[k]; return 1; }
    c->n = (u8)bits(b, 4);
    for (int i = 0; i < c->n; i++) c->x[i] = (u8)bits(b, 4);
    return c->n > 0;
}

/* ---------------------------------------------------------------- Slant transform */
static void turn(int *a, int *b) { int s = *a + *b; *b = *a - *b, *a = s; }
static void reflect(int *a, int *b) { int s = ((*a + 2 * *b + 2) >> 2) + *a; *b = ((2 * *a - *b + 2) >> 2) - *b, *a = s; }
static void slant8(int *v, int step)
{
    int a = v[0], d = v[step], h = v[2 * step], e = v[3 * step], b = v[4 * step], f = v[5 * step], c = v[6 * step], g = v[7 * step];
    int t = e + ((4 * d - e + 4) >> 3);
    e = d + ((-d - 4 * e + 4) >> 3), d = t;
    turn(&a, &e), turn(&b, &f), turn(&g, &c), turn(&d, &h);
    turn(&a, &b), reflect(&d, &c), turn(&e, &f), reflect(&h, &g);
    turn(&a, &d), turn(&b, &c), turn(&e, &h), turn(&f, &g);
    v[0] = a, v[step] = b, v[2 * step] = c, v[3 * step] = d, v[4 * step] = e, v[5 * step] = f, v[6 * step] = g, v[7 * step] = h;
}
static void slant4(int *v, int step)
{
    int a = v[0], d = v[step], b = v[2 * step], c = v[3 * step];
    turn(&a, &b), reflect(&d, &c);
    turn(&a, &d), turn(&b, &c);
    v[0] = a, v[step] = b, v[2 * step] = c, v[3 * step] = d;
}

/* ---------------------------------------------------------------- Planes */
void indeo5_free(void)
{
    for (int i = 0; i < 3; i++) free(dec.pl[i].px[0]), free(dec.pl[i].px[1]), free(dec.pl[i].mbs);
    memset(&dec, 0, sizeof dec);
}
/* Header of a key frame: the layout of this frame and all that follow */
static int layout(Bits *b, int w, int h)
{
    static const u8 sizes[15][2] = {{160, 120}, {80, 60}, {40, 30}, {176, 120}, {88, 60}, {88, 72}, {44, 36}, {60, 45}, {160, 60}, {176, 60}, {20, 15}, {22, 18}};
    u32 flags = bits(b, 8), i;
    if (flags & 1) bits(b, 16);
    if (flags & 0x62 || bits(b, 3)) return 0; /* password, tiles, other colour format, wavelet bands */
    i = bits(b, 4);
    int ph = i == 15 ? (int)bits(b, 13) : sizes[i][1] * 4, pw = i == 15 ? (int)bits(b, 13) : sizes[i][0] * 4;
    if (pw != w || ph != h) return 0;
    if (dec.w != w || dec.h != h) indeo5_free();
    dec.w = w, dec.h = h;
    for (int p = 0; p < 2; p++) {
        int half = (int)bits(b, 1), single = (int)bits(b, 1), blk = 8 >> bits(b, 1), mb = single ? blk : 2 * blk;
        if (bits(b, 1) || blk != (p ? 4 : 8) || bits(b, 2)) return 0;
        for (int q = p; q < (p ? 3 : 1); q++) {
            Plane *l = &dec.pl[q];
            int a = p ? 8 : 16;
            l->half = half, l->blk = blk;
            if (l->mb == mb) continue;
            l->mb = mb, l->w = p ? (w + 3) >> 2 : w, l->h = p ? (h + 3) >> 2 : h;
            l->pitch = (l->w + a - 1) & -a, l->rows = (l->h + a - 1) & -a;
            l->nmb = ((l->w + mb - 1) / mb) * ((l->h + mb - 1) / mb);
            free(l->mbs), l->mbs = calloc((size_t)l->nmb, sizeof(MB));
            for (int k = 0; k < 2; k++) free(l->px[k]), l->px[k] = calloc((size_t)(l->pitch * l->rows), 2);
        }
    }
    if (dec.pl[1].nmb != dec.pl[0].nmb) return 0; /* the colours take over the vectors of the brightness */
    if (flags & 8) { bits(b, 3); if (bits(b, 1)) bits(b, 24); }
    align(b);
    bits(b, 23);
    if (bits(b, 1)) while (b->pos < b->end && bits(b, 16) & 0x8000) {}
    align(b);
    return 1;
}
/* A block of the reference, moved by a vector in whole or half pixels, is added */
static int predict(const Plane *l, i16 *out, const i16 *ref, int x, int y, int mx, int my)
{
    int hx = l->half & mx, hy = l->half & my, n = l->blk;
    x += mx >> l->half, y += my >> l->half;
    if (x < 0 || y < 0 || x + n + hx > l->pitch || y + n + hy > l->rows) return 0;
    const i16 *r = ref + y * l->pitch + x, *d = r + (hy ? l->pitch : 0);
    for (int j = 0; j < n; j++, out += l->pitch, r += l->pitch, d += l->pitch)
        for (int i = 0; i < n; i++)
            out[i] = (i16)(out[i] + (hx && hy ? (r[i] + r[i + 1] + d[i] + d[i + 1]) >> 2 : hx ? (r[i] + r[i + 1]) >> 1 : hy ? (r[i] + d[i]) >> 1 : r[i]));
    return 1;
}
static int take_vector(int v, int s) { return s ? (v + (v > 0) + s - 1) >> s : v; }

static int plane(Bits *b, int num, int key, u32 frame_flags, const Code *mbc)
{
    Plane *l = &dec.pl[num];
    const MB *from = num ? dec.pl[0].mbs : NULL;
    i16 *px = l->px[dec.cur];
    const i16 *ref = l->px[!dec.cur];
    u32 flags = bits(b, 8);
    if (flags & 1) return 0;
    if (frame_flags & 0x80) bits(b, 24);
    int take_mv = flags & 2 && from, has_dq = flags & 4, take_dq = flags & 8 || !has_dq;
    u8 run[256], swaps[2 * 61];
    i8 value[256];
    u32 nswap = 0, sum = 0;
    if (flags & 0x10) {
        nswap = bits(b, 8);
        if (nswap > 61) return 0;
        for (u32 i = 0; i < 2 * nswap; i++) swaps[i] = (u8)bits(b, 8);
    }
    int sel = flags & 0x40 ? (int)bits(b, 3) : 8;
    u32 end = symbols[sel].end, escape = symbols[sel].escape;
    memcpy(run, symbols[sel].run, 256), memcpy(value, symbols[sel].value, 256);
    for (u32 i = 0; i < nswap; i++) {
        u32 p = swaps[2 * i], q = swaps[2 * i + 1];
        u8 r = run[p]; run[p] = run[q], run[q] = r;
        i8 v = value[p]; value[p] = value[q], value[q] = v;
        if (p != q) end = end == p ? q : end == q ? p : end, escape = escape == p ? q : escape == q ? p : escape;
    }
    Code c;
    if (!code(b, flags & 0x80, block_codes, &c)) return 0;
    int checked = (int)bits(b, 1);
    if (checked) sum = bits(b, 16);
    int quant = (int)bits(b, 5);
    if (flags & 0x20) { align(b); for (u32 n; (n = bits(b, 8)) && b->pos < b->end;) b->pos += 8 * n; }
    align(b);

    int n = l->blk, nblk = l->mb == n ? 1 : 4, scale = (dec.pl[0].mb >> 3) - (l->mb >> 3), empty = (int)bits(b, 1);
    if (!empty) { if (bits(b, 1) && bits(b, 8) == 255) bits(b, 24); align(b); }
    /* First all macroblocks, then all blocks */
    int mx = 0, my = 0;
    for (int i = 0; i < l->nmb; i++) {
        MB *m = &l->mbs[i];
        if (empty) {
            m->intra = 0, m->cbp = 0;
            if (!has_dq && !num) m->dq = (i16)quant, m->mx = m->my = 0;
            if (from && take_dq) m->dq = from[i].dq;
            if (take_mv) m->mx = (i16)take_vector(from[i].mx, scale), m->my = (i16)take_vector(from[i].my, scale);
            continue;
        }
        int skip = (int)bits(b, 1), always = !num && frame_flags & 8;
        if (skip && key) return 0;
        m->intra = !skip && (take_mv ? from[i].intra : key || !bits(b, 1));
        m->cbp = skip ? 0 : (i8)bits(b, nblk);
        m->dq = m->mx = m->my = 0;
        if (skip ? always : has_dq && !take_dq && (m->cbp || always)) m->dq = (i16)sign(symbol(b, mbc));
        else if (!skip && has_dq && take_dq && from) m->dq = from[i].dq;
        if (m->intra) continue;
        if (take_mv) m->mx = (i16)take_vector(from[i].mx, scale), m->my = (i16)take_vector(from[i].my, scale);
        else if (!skip) my += sign(symbol(b, mbc)), mx += sign(symbol(b, mbc)), m->mx = (i16)mx, m->my = (i16)my;
    }
    align(b);

    int dc = 0, x = 0, y = 0;
    for (int i = 0; i < l->nmb; i++) {
        const MB *m = &l->mbs[i];
        int q = quant + (empty ? 0 : m->dq), inter = !m->intra;
        q = q < 0 ? 0 : q > 23 ? 23 : q;
        q = n == 8 ? level8[inter][q] : level4[inter][q];
        for (int k = 0; k < nblk; k++) {
            int bx = x + (k & 1) * n, by = y + (k >> 1) * n, v[64] = {0};
            i16 *out = px + by * l->pitch + bx;
            if (m->cbp >> k & 1) {
                for (int at = -1;;) {
                    u32 s = symbol(b, &c);
                    int val;
                    if (s == end) break;
                    if (b->pos >= b->end || s > 255) return 0;
                    if (s == escape) {
                        at += (int)symbol(b, &c) + 1;
                        u32 lo = symbol(b, &c);
                        val = sign(symbol(b, &c) << 6 | lo);
                    } else at += run[s], val = value[s];
                    if (at < 0 || at >= n * n) return 0;
                    int pos = n == 8 ? zigzag[at] : scan4[at], f = ((n == 8 ? base8[inter][pos] : base4[inter][pos]) * q) >> 9;
                    if (f > 1) val = val * f + (val > 0 ? 1 : val < 0 ? -1 : 0) * (((f ^ 1) - 1) >> 1);
                    v[pos] = val;
                }
            }
            if (!inter) v[0] = dc += v[0];
            if (m->cbp >> k & 1) {
                for (int j = 0; j < n; j++) n == 8 ? slant8(v + j, 8) : slant4(v + j, 4);
                for (int j = 0; j < n; j++) n == 8 ? slant8(v + 8 * j, 1) : slant4(v + 4 * j, 1);
                for (int j = 0; j < n * n; j++) out[j / n * l->pitch + j % n] = (i16)((v[j] + 1) >> 1);
            } else for (int j = 0; j < n * n; j++) out[j / n * l->pitch + j % n] = (i16)((v[0] + 1) >> 1);
            if (inter && !predict(l, out, ref, bx, by, m->mx, m->my)) return 0;
        }
        if ((x += l->mb) >= l->w) x = 0, y += l->mb;
    }
    align(b);
    if (checked) {
        u32 s = 0;
        for (int j = 0; j < l->h; j++) for (int i = 0; i < l->w; i++) s += (u32)px[j * l->pitch + i];
        if ((s & 0xffff) != sum) { rt_log("Indeo 5: checksum of plane %d is wrong", num); return 0; }
    }
    return 1;
}

#define CLIP(v) ((v) < 0 ? 0 : (v) > 255 ? 255 : (v))
/* One frame -> w x h pixels, 0xRRGGBB. 0: nothing decoded, the last image stays. */
int indeo5_frame(const u8 *p, u32 n, int w, int h, u32 *out)
{
    Bits b = {p, 0, n * 8};
    if (!n) return 0;
    if (bits(&b, 5) != 31) return 0;
    u32 type = bits(&b, 3); /* 0 key frame, 1 normal, 3 no other frame refers to it, 4 empty */
    bits(&b, 8);
    if (type == 4) return 0;
    if (type == 0) { if (!(dec.ok = layout(&b, w, h))) { rt_log("Indeo 5: this layout is not supported"); return 0; } }
    if (!dec.ok || (type != 0 && type != 1 && type != 3)) return 0;
    u32 flags = bits(&b, 8);
    if (flags & 1) bits(&b, 24);
    if (flags & 0x10) bits(&b, 16);
    if (flags & 0x20) for (u32 k; (k = bits(&b, 8)) && b.pos < b.end;) b.pos += 8 * k;
    Code c;
    if (!code(&b, flags & 0x40, mb_codes, &c)) return 0;
    bits(&b, 3);
    align(&b);
    if (dec.was_ref) dec.cur ^= 1; /* keep the last image as the reference */
    dec.was_ref = type != 3;
    for (int i = 0; i < 3; i++) if (!plane(&b, i, type == 0, flags, &c)) { rt_log("Indeo 5: damaged frame (plane %d)", i); return 0; }
    const Plane *l = dec.pl;
    const i16 *Y = l[0].px[dec.cur], *V = l[1].px[dec.cur], *U = l[2].px[dec.cur];
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int cp = y / 4 * l[1].pitch + x / 4, u = U[cp], v = V[cp], c0 = Y[y * l[0].pitch + x] + 112;
            int k = (c0 < 0 ? 0 : c0 > 239 ? 239 : c0) * 298;
            int r = (k + 409 * v + 128) >> 8, g = (k - 100 * u - 208 * v + 128) >> 8, bl = (k + 516 * u + 128) >> 8;
            out[y * w + x] = (u32)(CLIP(r) << 16 | CLIP(g) << 8 | CLIP(bl));
        }
    return 1;
}
#else
int indeo5_frame(const u8 *p, u32 n, int w, int h, u32 *out) { (void)p, (void)n, (void)w, (void)h, (void)out; return 0; }
void indeo5_free(void) {}
#endif
