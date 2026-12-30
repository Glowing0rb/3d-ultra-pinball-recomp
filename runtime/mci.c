/* mciSendString: MIDI sequencer and AVI playback (Cinepak, Indeo 3 and 5) */
#include "rt.h"

/* ---------------------------------------------------------------- Cinepak */
typedef struct { u8 y[4]; i8 u, v; } CB;
typedef struct { CB v1[256], v4[256]; } Strip;
static struct {
    u8 *buf;
    u32 *fo, *fs; /* frame offsets/sizes */
    int n, next, w, h, us;
    u32 *px;
    pcm_stream au;
    int open, playing, mapped, indeo;
    u32 t0, hwnd, notify;
    Strip st[4];
} mv;

static u32 be16(const u8 *p) { return p[0] << 8 | p[1]; }
static u32 rgb(int y, int u, int v)
{
    int r = y + 2 * v, g = y - u / 2 - v, b = y + 2 * u;
#define C8(x) ((x) < 0 ? 0 : (x) > 255 ? 255 : (x))
    return C8(r) << 16 | C8(g) << 8 | C8(b);
}
static void codebook(CB *c, u32 id, const u8 *p, const u8 *e)
{
    int n = id & 4 ? 4 : 6; /* 0x04: luma only */
    u32 m = 0, k = 0;
    for (int i = 0; i < 256; i++) {
        if (id & 1) {
            if (!k) { if (p + 4 > e) return; m = be16(p) << 16 | be16(p + 2); p += 4; k = 32; }
            k--;
            if (!(m >> k & 1)) continue;
        }
        if (p + n > e) return;
        memcpy(c[i].y, p, 4);
        c[i].u = n == 6 ? (i8)p[4] : 0, c[i].v = n == 6 ? (i8)p[5] : 0;
        p += n;
    }
}
static void put2(int x, int y, const CB *c) /* 2x2 pixels */
{
    for (int i = 0; i < 4; i++) {
        int X = x + (i & 1), Y = y + (i >> 1);
        if (X < mv.w && Y < mv.h) mv.px[Y * mv.w + X] = rgb(c->y[i], c->u, c->v);
    }
}
static void put4(int x, int y, const CB *c) /* V1: 2x2 scaled up to 4x4 */
{
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++)
            if (x + i < mv.w && y + j < mv.h) mv.px[(y + j) * mv.w + x + i] = rgb(c->y[(j >> 1) * 2 + (i >> 1)], c->u, c->v);
}
static void vectors(Strip *s, u32 id, const u8 *p, const u8 *e, int x0, int y0, int x1, int y1)
{
    u32 m = 0, k = 0;
#define BIT(o) do { if (!k) { if (p + 4 > e) return; m = be16(p) << 16 | be16(p + 2); p += 4; k = 32; } k--; o = m >> k & 1; } while (0)
    for (int y = y0; y < y1; y += 4)
        for (int x = x0; x < x1; x += 4) {
            int v4 = 0, on = 1;
            if (id == 0x31) BIT(on);
            if (!on) continue;
            if (id != 0x32) BIT(v4);
            if (v4) {
                if (p + 4 > e) return;
                put2(x, y, &s->v4[p[0]]), put2(x + 2, y, &s->v4[p[1]]);
                put2(x, y + 2, &s->v4[p[2]]), put2(x + 2, y + 2, &s->v4[p[3]]);
                p += 4;
            } else {
                if (p + 1 > e) return;
                put4(x, y, &s->v1[*p++]);
            }
        }
}
static void cinepak(const u8 *p, u32 n)
{
    if (n < 10) return;
    const u8 *e = p + n;
    int flags = p[0], ns = be16(p + 8), y = 0;
    p += 10;
    for (int i = 0; i < ns && i < 4 && p + 12 <= e; i++) {
        u32 sz = be16(p + 2);
        const u8 *q = p + 12, *se = p + sz;
        int y0 = be16(p + 4), x0 = be16(p + 6), y1 = be16(p + 8), x1 = be16(p + 10);
        if (sz < 12 || se > e) se = e;
        if (!y0) y0 = y, y1 += y;
        y = y1;
        if (i && !(flags & 1)) mv.st[i] = mv.st[i - 1];
        while (q + 4 <= se) {
            u32 id = q[0], cs = be16(q + 2);
            const u8 *ce = q + cs;
            if (cs < 4 || ce > se) break;
            if ((id & 0xf0) == 0x20) codebook(id & 2 ? mv.st[i].v1 : mv.st[i].v4, id, q + 4, ce);
            else if (id >= 0x30 && id <= 0x32) vectors(&mv.st[i], id, q + 4, ce, x0, y0, x1, y1);
            q = ce;
        }
        p = se;
    }
}

/* ---------------------------------------------------------------- AVI */
static void mv_close(void)
{
    stream_stop();
    indeo3_free(), indeo5_free();
    free(mv.buf), free(mv.fo), free(mv.fs), free(mv.px), free(mv.au.pcm);
    u32 h = mv.hwnd;
    memset(&mv, 0, sizeof mv);
    if (h) destroy_window(h);
}
static u32 le32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
/* Sound of the videos of The Lost Continent: Microsoft ADPCM, 4 bits per sample. The caller has
 * room for 2 samples per byte; returns the number of samples of all channels. */
static u32 adpcm(const u8 *p, u32 n, u32 block, int ch, i16 *out)
{
    static const int adapt[16] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};
    static const int c1[7] = {256, 512, 0, 192, 240, 460, 392}, c2[7] = {0, -256, 0, 64, 0, -208, -232};
    u32 o = 0, head = 7 * (u32)ch;
    for (; n >= head; p += block, n -= block) {
        u32 len = n < block ? n : block;
        int k[2] = {0}, delta[2] = {0}, a[2] = {0}, b[2] = {0};
#define LE16(q) (i16)((q)[0] | (q)[1] << 8)
        for (int c = 0; c < ch; c++) {
            k[c] = p[c] < 7 ? p[c] : 0;
            delta[c] = LE16(p + ch + 2 * c), a[c] = LE16(p + 3 * ch + 2 * c), b[c] = LE16(p + 5 * ch + 2 * c);
        }
        for (int c = 0; c < ch; c++) out[o++] = (i16)b[c];
        for (int c = 0; c < ch; c++) out[o++] = (i16)a[c];
        for (u32 i = 0; i < 2 * (len - head); i++) {
            int c = ch == 2 ? (int)(i & 1) : 0, v = p[head + i / 2] >> (i & 1 ? 0 : 4) & 15;
            int s = (a[c] * c1[k[c]] + b[c] * c2[k[c]]) / 256 + (v > 7 ? v - 16 : v) * delta[c];
            s = s > 32767 ? 32767 : s < -32768 ? -32768 : s;
            b[c] = a[c], a[c] = s;
            delta[c] = adapt[v] * delta[c] >> 8;
            if (delta[c] < 16) delta[c] = 16;
            out[o++] = (i16)s;
        }
        if (n <= block) break;
    }
    return o;
}
static int mv_open(const char *path, u32 parent)
{
    mv_close();
    FILE *f = guest_open(path, 0, 0);
    if (!f) { rt_log("Video missing: %s", path); return 0; }
    fseek(f, 0, SEEK_END);
    u32 n = (u32)ftell(f), cap = 0, acap = 0, abytes = 0;
    rewind(f);
    mv.buf = malloc(n + 16);
    n = (u32)fread(mv.buf, 1, n, f);
    fclose(f);
    u32 cc = 0;
    int stream = -1, vid = -1, aud = -1, abits = 16, tag = 1, block = 0;
    u8 *pcm = NULL;
    for (u32 p = 12; p + 8 <= n;) {
        const u8 *c = mv.buf + p;
        u32 id = le32(c), sz = le32(c + 4);
        if (id == 0x5453494c) { p += 12; continue; } /* LIST: descend */
        if (sz > n - p - 8) sz = n - p - 8;
        const u8 *d = c + 8;
        if (id == 0x68697661 && sz >= 40) mv.us = le32(d), mv.w = le32(d + 32), mv.h = le32(d + 36);
        else if (id == 0x68727473) { stream++; if (le32(d) == 0x73646976) vid = stream, cc = le32(d + 4); else if (le32(d) == 0x73647561) aud = stream; }
        else if (id == 0x66727473 && stream == vid && sz >= 40) { if (le32(d + 16)) cc = le32(d + 16); }
        else if (id == 0x66727473 && stream == aud && sz >= 16) tag = d[0] | d[1] << 8, block = d[12] | d[13] << 8, mv.au.ch = d[2], mv.au.rate = le32(d + 4), abits = d[14];
        else if (c[0] == '0' && c[2] == 'd' && c[1] - '0' == vid) {
            if ((u32)mv.n == cap) { cap = cap ? cap * 2 : 256; mv.fo = realloc(mv.fo, cap * 4); mv.fs = realloc(mv.fs, cap * 4); }
            mv.fo[mv.n] = p + 8, mv.fs[mv.n++] = sz;
        } else if (c[0] == '0' && c[2] == 'w' && c[1] - '0' == aud) {
            if (abytes + sz > acap) { acap = (abytes + sz) * 2; pcm = realloc(pcm, acap); }
            memcpy(pcm + abytes, d, sz);
            abytes += sz;
        }
        p += 8 + ((sz + 1) & ~1u);
    }
    mv.indeo = (cc | 0x20202020) == 0x32337669 ? 3 : (cc | 0x20202020) == 0x30357669 ? 5 : 0;
    if ((!mv.indeo && (cc | 0x20202020) != 0x64697663) || !mv.n || mv.w < 1 || mv.h < 1 || mv.w > 1024 || mv.h > 1024) {
        rt_log("Video %s: codec %08x is not supported", path, cc);
        free(pcm);
        mv_close();
        return 0;
    }
    if (pcm && tag == 2 && (mv.au.ch == 1 || mv.au.ch == 2) && abits == 4 && block > 14) {
        mv.au.pcm = malloc(abytes * 4 + 16);
        mv.au.frames = (int)adpcm(pcm, abytes, (u32)block, mv.au.ch, mv.au.pcm) / mv.au.ch;
    } else if (pcm && mv.au.ch && tag == 1 && (abits == 8 || abits == 16)) {
        u32 s = abytes / (abits / 8);
        mv.au.pcm = malloc(s * 2 + 2);
        for (u32 i = 0; i < s; i++) mv.au.pcm[i] = abits == 8 ? (i16)((pcm[i] - 128) * 256) : ((i16 *)pcm)[i];
        mv.au.frames = s / mv.au.ch;
    }
    else if (pcm) rt_log("Video %s: sound format %d is not supported", path, tag);
    free(pcm);
    mv.px = calloc(mv.w * mv.h, 4);
    if (parent != (u32)-1) mv.hwnd = create_plain_window(parent ? parent : main_hwnd(), mv.w, mv.h);
    mv.open = 1;
    rt_log("Video %s: %dx%d, %d frames, %d us", path, mv.w, mv.h, mv.n, mv.us);
    return 1;
}
void mci_poll(void)
{
    if (!mv.open || !mv.playing) return;
    int want = (int)((u64)(ticks() - mv.t0) * 1000 / (mv.us ? mv.us : 66667)), drawn = 0;
    while (mv.next < mv.n && mv.next <= want) {
        const u8 *p = mv.buf + mv.fo[mv.next];
        if (mv.indeo == 5) indeo5_frame(p, mv.fs[mv.next], mv.w, mv.h, mv.px);
        else if (mv.indeo) indeo3_frame(p, mv.fs[mv.next], mv.w, mv.h, mv.px);
        else if (mv.fs[mv.next]) cinepak(p, mv.fs[mv.next]);
        mv.next++;
        drawn = 1;
    }
    if (drawn) window_blit32(mv.hwnd, mv.px, mv.w, mv.h);
    if (want >= mv.n) {
        mv.playing = 0;
        if (mv.notify) post_msg(mv.notify, 0x3B9, 1, 1);
        mv.notify = 0;
    }
}

/* ---------------------------------------------------------------- Commands */
#ifdef TB_ENGINE
/* "command TBAviN ...": the video plays in a window that the game names. 0: not for a video */
static int tb_video(char *c, u32 cb, char *r, size_t n, u32 *err)
{
    char *v = strstr(c, "TBAvi"), *al = strstr(c, " alias "), *file = c + 5;
    if (!v) return 0;
    *err = 0;
    if (!strncmp(c, "open ", 5) && al) {
        *al = 0;
        if (*file == '"') { file++; if (strchr(file, '"')) *strchr(file, '"') = 0; }
        *err = mv_open(file, (u32)-1) ? 0 : 277;
        return 1;
    }
    char *h = strstr(v, " handle ");
    if (!mv.open) *err = 263;
    else if (!strncmp(c, "window ", 7) && h) {
        int w = mv.w, hh = mv.h;
        u32 to = (u32)strtoul(h + 8, NULL, 10);
        if (mv.hwnd) destroy_window(mv.hwnd), mv.hwnd = 0;
        if (window_size(to, &w, &hh)) mv.hwnd = create_plain_window(to, w, hh);
    }
    else if (!strncmp(c, "where ", 6)) snprintf(r, n, "0 0 %d %d", mv.w, mv.h);
    else if (!strncmp(c, "play ", 5)) {
        mv.playing = 1, mv.next = 0, mv.t0 = ticks();
        mv.notify = strstr(c, "notify") ? cb : 0;
        if (mv.au.pcm) stream_start(&mv.au);
    }
    else if (!strncmp(c, "status ", 7)) { if (strstr(c, " mode")) snprintf(r, n, "%s", mv.playing ? "playing" : "stopped"); else *err = 274; }
    else if (!strncmp(c, "stop ", 5)) mv.playing = 0, stream_stop();
    else if (!strncmp(c, "close ", 6)) mv_close();
    return 1;
}
#endif
static int mid_open;
static const char *mode(int playing) { return playing ? "playing" : "stopped"; }
HLE(mciSendStringA)
{
    char c[600];
    snprintf(c, sizeof c, "%s", GSTR(ARG(0)));
    u32 out = ARG(1), n = ARG(2), cb = ARG(3), err = 0;
    char r[64] = "";
    if (g_trace) rt_log("mci: %s", c);
    mci_poll();
    char *al = strstr(c, " alias ");
#ifdef TB_ENGINE
    if (tb_video(c, cb, r, sizeof r, &err)) {
        if (out && n) snprintf(GSTR(out), n, "%s", r);
        RET(4, err);
    }
#endif
    if (strstr(c, "cdaudio")) err = 263; /* no CD drive: the game falls back to MIDI */
    else if (!strncmp(c, "open sequencer alias", 20)) err = 0;
    else if (!strncmp(c, "close jtpMidiTest", 17)) err = 0;
    else if (!strncmp(c, "open sequencer!", 15) && al) { *al = 0; mid_open = midi_open(c + 15); err = mid_open ? 0 : 275; }
    else if (!strcmp(c, "close jtpMidi")) { midi_close(); mid_open = 0; }
    else if (!strncmp(c, "play jtpMidi", 12)) midi_play();
    else if (!strcmp(c, "status jtpMidi mode")) { if (mid_open) snprintf(r, sizeof r, "%s", mode(midi_playing())); else err = 263; }
    else if (!strcmp(c, "open AVIVideo")) err = 0;
    else if (!strncmp(c, "open ", 5) && al && strstr(al + 1, "mov")) {
        char *p = strstr(al + 1, "parent ");
        u32 par = p ? (u32)atoi(p + 7) : 0;
        *al = 0;
        err = mv_open(c + 5, par) ? 0 : 277;
    }
    else if (!strcmp(c, "status mov window handle")) { if (mv.open) snprintf(r, sizeof r, "%u", mv.hwnd); else err = 263; }
    else if (!strcmp(c, "status mov palette handle")) err = 274;
    else if (!strncmp(c, "play mov", 8)) {
        if (mv.open) {
            mv.playing = 1, mv.next = 0, mv.t0 = ticks();
            mv.notify = strstr(c, "notify") ? cb : 0;
            if (mv.au.pcm) stream_start(&mv.au);
        } else err = 263;
    }
    else if (!strcmp(c, "status mov mode")) { if (mv.open) snprintf(r, sizeof r, "%s", mode(mv.playing)); else err = 263; }
    else if (!strcmp(c, "stop mov")) { mv.playing = 0; stream_stop(); }
    else if (!strcmp(c, "close mov")) mv_close();
    else { rt_log("mci unknown: %s", c); err = 261; }
    if (out && n) snprintf(GSTR(out), n, "%s", r);
    RET(4, err);
}
