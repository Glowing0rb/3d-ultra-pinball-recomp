/* DirectSound replacement, mixer and MIDI synthesizer */
#include "rt.h"
#define TSF_IMPLEMENTATION
#include "../third_party/tsf.h"
#define TML_IMPLEMENTATION
#include "../third_party/tml.h"

#define RATE 44100
typedef struct { u32 mem; int refs; } Data;
typedef struct {
    int used, refs, data; /* data: index into dat[] */
    u32 size;
    int rate, base, ch, bits, playing, loop;
    int vol, pan;
    double pos; /* in samples */
    float gl, gr;
    char fmt[18];
} SB;
#define MAXS 1024
static SB sb[MAXS];
static Data dat[MAXS];
static u32 objs, vt_ds, vt_sb;
static SDL_AudioDeviceID dev;
static pcm_stream *strm;
static tsf *synth;
static tml_message *song, *cur;
static double song_ms;
static int song_on;
static tml_message *song_again; /* where a song starts over, NULL = plays once */
static double song_from, song_to;
static float song_vol = 1;

static void gains(SB *s)
{
    float g = s->vol <= -10000 ? 0 : powf(10, s->vol / 2000.f);
    s->gl = g * (s->pan > 0 ? powf(10, -s->pan / 2000.f) : 1);
    s->gr = g * (s->pan < 0 ? powf(10, s->pan / 2000.f) : 1);
}

static void midi_render(float *o, int n)
{
    static float b[2 * 64];
    while (n > 0) {
        int k = n > 64 ? 64 : n;
        if (song_on) {
            song_ms += k * 1000.0 / RATE;
            for (; cur && song_ms >= cur->time; cur = cur->next) {
                switch (cur->type) {
                case TML_PROGRAM_CHANGE: tsf_channel_set_presetnumber(synth, cur->channel, cur->program, cur->channel == 9); break;
                case TML_NOTE_ON: tsf_channel_note_on(synth, cur->channel, cur->key, cur->velocity / 127.f); break;
                case TML_NOTE_OFF: tsf_channel_note_off(synth, cur->channel, cur->key); break;
                case TML_PITCH_BEND: tsf_channel_set_pitchwheel(synth, cur->channel, cur->pitch_bend); break;
                case TML_CONTROL_CHANGE: tsf_channel_midi_control(synth, cur->channel, cur->control, cur->control_value); break;
                }
            }
            if (song_again && song_ms >= song_to) {
                tsf_note_off_all(synth);
                cur = song_again, song_ms = song_from;
            } else if (!cur && !song_again) song_on = 0;
        }
        tsf_render_float(synth, b, k, 0);
        for (int i = 0; i < 2 * k; i++) o[i] += b[i] * song_vol;
        o += 2 * k, n -= k;
    }
}

static void SDLCALL mix(void *u, Uint8 *out, int len)
{
    static float f[2 * 8192];
    (void)u;
    int n = len / 4;
    if (n > 8192) n = 8192;
    memset(f, 0, n * 8);
    for (int i = 0; i < MAXS; i++) {
        SB *s = &sb[i];
        if (!s->used || !s->playing || !s->size) continue;
        int bps = s->ch * s->bits / 8, total = s->size / bps;
        const u8 *m = GP(dat[s->data].mem);
        double st = (double)s->rate / RATE;
        for (int k = 0; k < n; k++) {
            int p = (int)s->pos, q = p + 1 < total ? p + 1 : s->loop ? 0 : p;
            float t = (float)(s->pos - p), l, r;
            if (s->bits == 16) {
                const i16 *d = (const i16 *)m;
                l = d[p * s->ch] * (1 - t) + d[q * s->ch] * t;
                r = s->ch == 2 ? d[p * 2 + 1] * (1 - t) + d[q * 2 + 1] * t : l;
            } else {
                l = ((m[p * s->ch] - 128) * (1 - t) + (m[q * s->ch] - 128) * t) * 256;
                r = s->ch == 2 ? ((m[p * 2 + 1] - 128) * (1 - t) + (m[q * 2 + 1] - 128) * t) * 256 : l;
            }
            f[2 * k] += l * s->gl / 32768;
            f[2 * k + 1] += r * s->gr / 32768;
            s->pos += st;
            if (s->pos >= total) {
                if (s->loop) s->pos -= total;
                else { s->playing = 0; s->pos = 0; break; }
            }
        }
    }
    pcm_stream *v = strm;
    if (v && v->playing)
        for (int k = 0; k < n; k++) {
            int p = (int)v->pos;
            if (p >= v->frames) { v->playing = 0; break; }
            f[2 * k] += v->pcm[p * v->ch] / 32768.f;
            f[2 * k + 1] += v->pcm[p * v->ch + v->ch - 1] / 32768.f;
            v->pos += (double)v->rate / RATE;
        }
    sos_mix(f, n, RATE);
    if (synth) midi_render(f, n);
    i16 *o = (i16 *)out;
    for (int i = 0; i < 2 * n; i++) {
        float x = f[i];
        if (x > .8f) x = .8f + .2f * tanhf((x - .8f) * 5); /* soft limiter */
        else if (x < -.8f) x = -.8f + .2f * tanhf((x + .8f) * 5);
        o[i] = (i16)(x * 32767);
    }
}

void audio_init(void)
{
    SDL_AudioSpec w = {0}, h;
    w.freq = RATE, w.format = AUDIO_S16SYS, w.channels = 2, w.samples = 512, w.callback = mix;
    dev = SDL_OpenAudioDevice(NULL, 0, &w, &h, 0);
    if (!dev) rt_log("Audio: %s", SDL_GetError());
    synth = tsf_load_filename(g_sf2_path);
#ifndef _WIN32
    static const char *alt[] = {"/usr/share/soundfonts/default.sf2", "/usr/share/soundfonts/FluidR3_GM.sf2", "/usr/share/sounds/sf2/FluidR3_GM.sf2", "/usr/share/sounds/sf2/default-GM.sf2"};
    for (int i = 0; !synth && i < 4; i++) synth = tsf_load_filename(alt[i]);
#endif
    if (synth) {
        tsf_set_output(synth, TSF_STEREO_INTERLEAVED, RATE, -8);
        tsf_set_max_voices(synth, 128);
    } else
        rt_log("No soundfont (%s): music stays silent", g_sf2_path);
    if (dev) SDL_PauseAudioDevice(dev, 0);
}
void audio_shutdown(void) { if (dev) SDL_CloseAudioDevice(dev); dev = 0; }
void audio_pause(int on) { if (dev && !getenv("CN_SCRIPT")) SDL_PauseAudioDevice(dev, on); }
#define LOCK() SDL_LockAudioDevice(dev)
#define UNLOCK() SDL_UnlockAudioDevice(dev)
void audio_lock(void) { LOCK(); }
void audio_unlock(void) { UNLOCK(); }
void stream_start(pcm_stream *s) { LOCK(); s->pos = 0; s->playing = 1; strm = s; UNLOCK(); }
void stream_stop(void) { LOCK(); strm = NULL; UNLOCK(); }

int midi_open(const char *path)
{
    midi_close();
    FILE *f = guest_open(path, 0, 0);
    if (!f) { rt_log("MIDI missing: %s", path); return 0; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    void *b = malloc(n);
    n = (long)fread(b, 1, n, f);
    fclose(f);
    tml_message *m = tml_load_memory(b, (int)n);
    free(b);
    rt_log("MIDI %s: %s", path, m ? "ok" : "unreadable");
    song = m;
    return m != NULL;
}
void midi_play(void)
{
    if (!synth) return;
    LOCK();
    tsf_reset(synth);
    tsf_channel_set_bank_preset(synth, 9, 128, 0);
    cur = song, song_ms = 0, song_on = song != NULL;
#ifndef ULTRA_PINBALL
    char v[16];
    ini_get("PINBALL2.INI", "PINBALL2", "MUSIC_VOLUME", "65", v, sizeof v);
    midi_volume(atoi(v) / 65.f);
#endif
    UNLOCK();
}
void midi_stop(void) { LOCK(); song_on = 0; if (synth) tsf_note_off_all(synth); UNLOCK(); }
void midi_close(void)
{
    LOCK();
    song_on = 0, cur = song_again = NULL;
    if (synth) tsf_note_off_all(synth);
    tml_free(song);
    song = NULL;
    UNLOCK();
}

/* ---- Songs in the format of HMI: tracks like in a MIDI file, but each note comes with its
 * length, the time counts in fractions of a second and there are commands for loops */
typedef struct { tml_message *m; int n, cap; } Events;
static void put_event(Events *e, double ms, int type, int ch, int a, int b)
{
    if (e->n == e->cap) e->m = realloc(e->m, sizeof *e->m * (size_t)(e->cap = e->cap ? 2 * e->cap : 1024));
    tml_message *m = &e->m[e->n];
    memset(m, 0, sizeof *m);
    m->time = (u32)ms, m->type = (u8)type, m->channel = (u8)ch;
    if (type == TML_PITCH_BEND) m->pitch_bend = (unsigned short)(a | b << 7);
    else m->key = (char)a, m->velocity = (char)b;
    m->next = (tml_message *)(size_t)e->n++; /* keeps the order while sorting */
}
static int by_time(const void *a, const void *b)
{
    const tml_message *x = a, *y = b;
    if (x->time != y->time) return x->time < y->time ? -1 : 1;
    int k = (x->type != TML_NOTE_OFF) - (y->type != TML_NOTE_OFF);
    return k ? k : (size_t)x->next < (size_t)y->next ? -1 : 1;
}
static u32 number(const u8 **p, const u8 *e)
{
    u32 v = 0;
    while (*p < e) { v = v << 7 | (**p & 127); if (!(*(*p)++ & 128)) break; }
    return v;
}
#define HMI32(o) ((u32)(s[o] | s[(o) + 1] << 8 | s[(o) + 2] << 16) | (u32)s[(o) + 3] << 24)
void midi_start(const void *data, u32 n)
{
    const u8 *s = data;
    Events e = {0};
    midi_close();
    if (n < 0x172 || memcmp(s, "HMI-MIDISONG", 12)) { rt_log("Song is not in HMI format"); return; }
    u32 tracks = HMI32(0xe4), table = HMI32(0xe8), rate = s[0xd4] | (u32)s[0xd5] << 8;
    double from = -1, to = -1;
    if (tracks > 32 || !rate || table > n || n - table < 4 * tracks) return;
    for (u32 t = 0; t < tracks; t++) {
        u32 o = HMI32(table + 4 * t), devices = 0, wanted = 0, state = 0;
        if (o > n || n - o < 0x100 || HMI32(o + 0x57) > n - o) continue;
        for (u32 k = 0; k < 8; k++) { /* sound cards this track is meant for */
            u32 d = s[o + 0x99 + 2 * k] | (u32)s[o + 0x9a + 2 * k] << 8;
            devices += d != 0, wanted += d == 0xA000 || d == 0xA001;
        }
        if (devices && !wanted) continue;
        const u8 *p = s + o + HMI32(o + 0x57), *end = s + n;
        double ms = 0;
        while (p + 4 < end) {
            ms += number(&p, end) * 1000. / rate;
            if (p + 4 >= end) break;
            u32 c = *p;
            if (c == 0xff) {
                if (p[1] == 0x2f) break;
                p += 2;
                u32 k = number(&p, end);
                p = k < (u32)(end - p) ? p + k : end;
            } else if (c == 0xf0 || c == 0xf7) {
                p++;
                u32 k = number(&p, end);
                p = k < (u32)(end - p) ? p + k : end;
            } else if (c == 0xfe) {
                if (p[1] == 0x14 && from < 0) from = ms;
                if (p[1] == 0x15) to = ms;
                if (p[1] == 0x10) p += p[4] + 9;
                else if (p[1] == 0x12 || p[1] == 0x14) p += 4;
                else if (p[1] == 0x13) p += 12;
                else if (p[1] == 0x15) p += 8;
                else break;
            } else {
                if (c & 128) state = c, p++;
                if (!state) break;
                int ch = state & 15, a = p[0] & 127, b = p[1] & 127;
                p += (state >> 4) == 12 || (state >> 4) == 13 ? 1 : 2;
                switch (state >> 4) {
                case 9: {
                    double len = number(&p, end) * 1000. / rate;
                    if (!b) break;
                    put_event(&e, ms, TML_NOTE_ON, ch, a, b);
                    put_event(&e, ms + (len < 1 ? 1 : len), TML_NOTE_OFF, ch, a, 0);
                    break;
                }
                case 11: put_event(&e, ms, TML_CONTROL_CHANGE, ch, a, b); break;
                case 12: put_event(&e, ms, TML_PROGRAM_CHANGE, ch, a, 0); break;
                case 14: put_event(&e, ms, TML_PITCH_BEND, ch, a, b); break;
                }
            }
        }
    }
    if (!e.n) return;
    qsort(e.m, (size_t)e.n, sizeof *e.m, by_time);
    tml_message *again = NULL;
    for (int i = 0; i < e.n; i++) {
        e.m[i].next = i + 1 < e.n ? &e.m[i + 1] : NULL;
        if (!again && from >= 0 && to > from + 100 && e.m[i].time >= (u32)from) again = &e.m[i];
    }
    rt_log("Song: %d events, %.1f s, loop from %.1f to %.1f s", e.n, e.m[e.n - 1].time / 1000., from / 1000, to / 1000);
    LOCK();
    song = e.m, song_again = again, song_from = from, song_to = to;
    UNLOCK();
}
int midi_playing(void) { return song_on; }
void midi_volume(float v) { song_vol = v; }

/* ---------------------------------------------------------------- DirectSound */
static SB *self(void) { return &sb[M32(ARG(0) + 4) % MAXS]; }
static u32 obj_of(int i) { return objs + 8 * i; }
#define OK(n) RET(n, 0)

static int new_sb(void)
{
    for (int i = 1; i < MAXS; i++) if (!sb[i].used) { memset(&sb[i], 0, sizeof sb[i]); sb[i].used = 1; sb[i].refs = 1; return i; }
    return 0;
}
static void s_qi(void) { RET(3, 0x80004002u); }
static void s_addref(void) { SB *s = self(); RET(1, ++s->refs); }
static void s_release(void)
{
    SB *s = self();
    int r = --s->refs;
    if (r <= 0) {
        LOCK();
        s->used = s->playing = 0;
        Data *d = &dat[s->data];
        if (--d->refs == 0) { gfree(d->mem); d->mem = 0; }
        UNLOCK();
    }
    RET(1, r < 0 ? 0 : r);
}
static void s_getcaps(void) { u32 p = ARG(1); M32(p + 4) = 0xE8, M32(p + 8) = self()->size, M32(p + 12) = 0, M32(p + 16) = 0; OK(2); }
static void s_getpos(void)
{
    SB *s = self();
    u32 p = s->bits ? (u32)s->pos * (s->ch * s->bits / 8) : 0;
    if (ARG(1)) M32(ARG(1)) = p;
    if (ARG(2)) M32(ARG(2)) = p;
    OK(3);
}
static void s_getfmt(void) { u32 n = ARG(2) < 18 ? ARG(2) : 18; if (ARG(1)) memcpy(GP(ARG(1)), self()->fmt, n); if (ARG(3)) M32(ARG(3)) = n; OK(4); }
static void s_getvol(void) { M32(ARG(1)) = self()->vol; OK(2); }
static void s_getpan(void) { M32(ARG(1)) = self()->pan; OK(2); }
static void s_getfreq(void) { M32(ARG(1)) = self()->rate; OK(2); }
static void s_status(void) { SB *s = self(); M32(ARG(1)) = s->playing ? 1 | (s->loop ? 4 : 0) : 0; OK(2); }
static void s_init(void) { OK(3); }
static void s_lock(void)
{
    SB *s = self();
    u32 off = ARG(1), n = ARG(2), m = dat[s->data].mem;
    if (!m) RET(8, 0x88780032u);
    if (n > s->size) n = s->size;
    if (off >= s->size) off = 0;
    u32 a = n < s->size - off ? n : s->size - off;
    M32(ARG(3)) = m + off, M32(ARG(4)) = a;
    if (ARG(5)) M32(ARG(5)) = n > a ? m : 0;
    if (ARG(6)) M32(ARG(6)) = n - a;
    OK(8);
}
static void s_play(void) { SB *s = self(); LOCK(); s->loop = ARG(3) & 1; s->playing = 1; UNLOCK(); OK(4); }
static void s_setpos(void) { SB *s = self(); LOCK(); s->pos = s->bits ? ARG(1) / (s->ch * s->bits / 8) : 0; UNLOCK(); OK(2); }
static void s_setfmt(void) { OK(2); }
static void s_setvol(void) { SB *s = self(); s->vol = (i32)ARG(1); gains(s); OK(2); }
static void s_setpan(void) { SB *s = self(); s->pan = (i32)ARG(1); gains(s); OK(2); }
static void s_setfreq(void) { SB *s = self(); s->rate = ARG(1) ? (int)ARG(1) : s->base; OK(2); }
static void s_stop(void) { self()->playing = 0; OK(1); }
static void s_unlock(void) { OK(5); }
static void s_restore(void) { OK(1); }

static void d_addref(void) { RET(1, 1); }
static void d_release(void) { RET(1, 0); }
static void d_create(void)
{
    u32 d = ARG(1), fl = M32(d + 4), n = M32(d + 8), wf = M32(d + 16);
    int i = new_sb();
    if (!i) RET(4, 0x8007000Eu);
    SB *s = &sb[i];
    s->ch = 2, s->bits = 16, s->rate = s->base = 22050;
    if (wf) {
        memcpy(s->fmt, GP(wf), 16);
        s->ch = M16(wf + 2), s->rate = s->base = M32(wf + 4), s->bits = M16(wf + 14);
        if (s->ch < 1 || s->ch > 2 || (s->bits != 8 && s->bits != 16) || M16(wf) != 1) { s->used = 0; RET(4, 0x88780064u); }
    }
    s->data = i;
    dat[i].refs = 1;
    if (!(fl & 1)) { s->size = n; dat[i].mem = galloc(n + 16); if (!dat[i].mem) { s->used = 0; RET(4, 0x8007000Eu); } }
    gains(s);
    M32(obj_of(i)) = vt_sb, M32(obj_of(i) + 4) = i;
    M32(ARG(2)) = obj_of(i);
    OK(4);
}
static void d_dup(void)
{
    SB *o = &sb[M32(ARG(1) + 4) % MAXS];
    int i = new_sb();
    if (!i) RET(3, 0x8007000Eu);
    LOCK();
    sb[i] = *o;
    sb[i].refs = 1, sb[i].playing = 0, sb[i].pos = 0;
    dat[o->data].refs++;
    UNLOCK();
    M32(obj_of(i)) = vt_sb, M32(obj_of(i) + 4) = i;
    M32(ARG(2)) = obj_of(i);
    OK(3);
}
static void d_caps(void) { u32 p = ARG(1), n = M32(p); if (n > 4 && n <= 96) memset(GP(p + 4), 0, n - 4); M32(p + 4) = 0xF5F; OK(2); }
static void d_coop(void) { OK(3); }
static void d_compact(void) { OK(1); }
static void d_spk(void) { OK(2); }

HLE(DirectSoundCreate)
{
    if (!dev) RET(3, 0x88780078u); /* DSERR_NODRIVER */
    if (!objs) {
        static void (*const ds[])(void) = {s_qi, d_addref, d_release, d_create, d_caps, d_dup, d_coop, d_compact, d_spk, d_spk, d_spk};
        static void (*const bf[])(void) = {s_qi, s_addref, s_release, s_getcaps, s_getpos, s_getfmt, s_getvol, s_getpan, s_getfreq, s_status, s_init,
                                           s_lock, s_play, s_setpos, s_setfmt, s_setvol, s_setpan, s_setfreq, s_stop, s_unlock, s_restore};
        objs = galloc(8 * MAXS);
        vt_ds = galloc(4096);
        vt_sb = vt_ds + 256;
        for (int i = 0; i < 11; i++) M32(vt_ds + 4 * i) = rt_register("DirectSound", ds[i]);
        for (int i = 0; i < 21; i++) M32(vt_sb + 4 * i) = rt_register("DirectSoundBuffer", bf[i]);
        M32(objs) = vt_ds;
    }
    M32(ARG(1)) = objs;
    OK(3);
}
