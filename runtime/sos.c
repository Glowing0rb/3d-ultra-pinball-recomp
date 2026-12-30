/* HMI Sound Operating System: the part of its DLL that 3-D Ultra Pinball uses. Samples and
 * streams play straight from the memory of the game, songs go to the MIDI synthesizer. */
#include "rt.h"
#ifndef TB_ENGINE

/* Sample description, also used for streams (there without the reserved bytes 2..3 in front) */
#define S_DATA 0x00
#define S_LENGTH 0x10
#define S_VOLUME 0x30 /* left | right << 16, 0..0x7fff */
#define S_LOOPS 0x34  /* -1 = forever */
#define S_RATE 0x38
#define S_BITS 0x3c
#define S_CHANNELS 0x40
#define S_FORMAT 0x44 /* 0x8000 = unsigned */
/* Buffer of a stream */
#define B_DATA 0x02
#define B_LENGTH 0x0e
#define B_STREAM 0x14

#define NBUF 16
typedef struct { u32 at, len, header; } Buf;
typedef struct {
    int used, stream, playing;
    int rate, bits, ch, is_unsigned;
    float left, right;
    i32 loops;
    double pos;      /* in frames, within the first buffer */
    Buf buf[NBUF];
    int nbuf;
    u32 spent[NBUF]; /* headers of finished buffers, reported by sosDIGIUserService */
    int nspent, dry;
} Voice;
static Voice voice[32]; /* the handle is the index */
static u32 window, wave_message = 0xA000;

static void volume(Voice *v, u32 x) { v->left = (float)(x & 0xffff) / 0x7fff, v->right = (float)(x >> 16) / 0x7fff; }
static int open_voice(u32 s, int stream)
{
    for (int i = 1; i < 32; i++) {
        Voice *v = &voice[i];
        if (v->used) continue;
        int o = stream ? 2 : 0;
        memset(v, 0, sizeof *v);
        v->rate = (int)M32(s + S_RATE + o), v->bits = (int)M32(s + S_BITS + o), v->ch = (int)M32(s + S_CHANNELS + o);
        v->is_unsigned = (M32(s + S_FORMAT + o) & 0x8000) != 0;
        if (v->rate < 1000 || v->rate > 96000 || (v->bits != 8 && v->bits != 16) || v->ch < 1 || v->ch > 2) {
            rt_log("SOS: format %d Hz, %d bit, %d channels is not supported", v->rate, v->bits, v->ch);
            return 0;
        }
        volume(v, M32(s + S_VOLUME + o));
        v->used = 1, v->stream = stream;
        return i;
    }
    return 0;
}
static float value(const Voice *v, u32 at)
{
    if (v->bits == 16) { i16 x = (i16)M16(at); return (v->is_unsigned ? (i16)(x ^ 0x8000) : x) / 32768.f; }
    return (v->is_unsigned ? (int)M8(at) - 128 : (i8)M8(at)) / 128.f;
}
/* Runs in the audio thread */
void sos_mix(float *out, int n, int rate)
{
    for (int i = 1; i < 32; i++) {
        Voice *v = &voice[i];
        if (!v->used || !v->playing) continue;
        u32 size = (u32)(v->ch * v->bits / 8);
        for (int k = 0; k < n && v->nbuf; k++) {
            Buf *b = &v->buf[0];
            u32 total = b->len / size, p = (u32)v->pos;
            if (total) {
                u32 at = b->at + p * size, next = p + 1 < total ? at + size : v->nbuf > 1 ? v->buf[1].at : v->loops ? b->at : at;
                float t = (float)(v->pos - p);
                float l = value(v, at) * (1 - t) + value(v, next) * t;
                float r = v->ch == 1 ? l : value(v, at + size / 2) * (1 - t) + value(v, next + size / 2) * t;
                out[2 * k] += l * v->left, out[2 * k + 1] += r * v->right;
            }
            v->pos += (double)v->rate / rate;
            while (v->nbuf && v->pos >= b->len / size) {
                v->pos -= b->len / size;
                if (!v->stream && v->loops && b->len >= size) { if (v->loops > 0) v->loops--; continue; }
                if (v->nspent < NBUF) v->spent[v->nspent++] = b->header;
                memmove(v->buf, v->buf + 1, sizeof *v->buf * (size_t)--v->nbuf);
            }
        }
        if (!v->nbuf) {
            v->pos = 0;
            if (v->stream) v->dry = 1;
            v->playing = 0;
        }
    }
}

/* ---------------------------------------------------------------- Digital sound */
#define VOICE(a) (&voice[(a) & 31])
static void ok0(void) { RET(0, 0); }
static void ok1(void) { RET(1, 0); }
static void ok2(void) { RET(2, 0); }
static void ok3(void) { RET(3, 0); }
static void digi_find(void)
{
    M16(ARG(0) + 0x4c) = 0xffff; /* supports every format */
    RET(1, 0);
}
static void digi_init(void) { M16(ARG(1)) = 1; RET(2, 0); }
static void digi_window(void) { window = ARG(1); RET(2, 0); }
static void digi_start(void)
{
    u32 s = ARG(1);
    audio_lock();
    int i = open_voice(s, 0);
    if (i) {
        Voice *v = &voice[i];
        v->loops = (i32)M32(s + S_LOOPS);
        v->buf[0] = (Buf){M32(s + S_DATA), M32(s + S_LENGTH), 0};
        if ((u64)v->buf[0].at + v->buf[0].len >= GUEST_SIZE) v->buf[0].len = 0;
        v->nbuf = v->playing = 1;
        M16(ARG(2)) = (u16)i;
    }
    audio_unlock();
    RET(3, i ? 0 : 10);
}
static void digi_stop(void)
{
    audio_lock();
    VOICE(ARG(1))->used = VOICE(ARG(1))->playing = 0;
    audio_unlock();
    RET(2, 0);
}
static void digi_stop_all(void)
{
    audio_lock();
    memset(voice, 0, sizeof voice);
    audio_unlock();
    RET(1, 0);
}
static void digi_done(void)
{
    Voice *v = VOICE(ARG(1));
    audio_lock();
    int done = !v->used || !v->playing;
    if (done && !v->stream) v->used = 0;
    audio_unlock();
    RET(2, done);
}
static void digi_volume(void)
{
    audio_lock();
    volume(VOICE(ARG(1)), ARG(2));
    audio_unlock();
    RET(3, 0);
}
static void digi_pause(void) { audio_pause(1); RET(1, 0); }
static void digi_resume(void) { audio_pause(0); RET(1, 0); }

/* ---- Streams: the game refills each buffer when it is told that it has been played */
static void stream_open(void)
{
    audio_lock();
    int i = open_voice(ARG(1), 1);
    audio_unlock();
    if (i) M16(ARG(2)) = (u16)i;
    RET(3, i ? 0 : 10);
}
static void stream_add(void)
{
    Voice *v = VOICE(ARG(1));
    u32 h = ARG(2);
    audio_lock();
    if (v->used && v->nbuf < NBUF) {
        M16(h + B_STREAM) = (u16)ARG(1);
        v->buf[v->nbuf++] = (Buf){M32(h + B_DATA), M32(h + B_LENGTH), h};
        v->playing = 1, v->dry = 0;
    }
    audio_unlock();
    RET(3, 0);
}
static void digi_service(void)
{
    for (u32 i = 1; i < 32; i++) {
        Voice *v = &voice[i];
        u32 spent[NBUF];
        if (!v->used || !v->stream) continue;
        audio_lock();
        int n = v->nspent;
        memcpy(spent, v->spent, sizeof spent);
        v->nspent = 0;
        audio_unlock();
        for (int k = 0; k < n && v->used; k++) send_msg(window, wave_message, 0xA000, spent[k]);
        audio_lock();
        int dry = v->used && v->dry && !v->nbuf;
        if (dry) v->dry = 0;
        audio_unlock();
        if (dry) send_msg(window, wave_message, 0xA002, i);
    }
    RET(1, 0);
}

/* ---------------------------------------------------------------- Songs */
static void midi_find(void)
{
    M16(ARG(0) + 0x50) = 0xffff; /* the MIDI mapper: ends the search */
    M16(ARG(0) + 0x58) = 0xA001; /* General MIDI: needs no instruments from the game */
    RET(1, 0);
}
static void song_init(void)
{
    u32 a = M32(ARG(0)), h = galloc_size(a), at = a & 0xffff0000u;
    midi_start(GP(a), h > a - at ? h - (a - at) : 0);
    M16(ARG(1)) = 1;
    RET(2, 0);
}
static void song_start(void) { midi_play(); RET(1, 0); }
static void song_stop(void) { midi_stop(); RET(1, 0); }
static void song_uninit(void) { midi_close(); RET(1, 0); }
static void song_stop_all(void) { midi_close(); RET(0, 0); }
static void song_done(void) { RET(1, !midi_playing()); }
static void song_volume(void) { midi_volume((float)(ARG(1) & 0x7f) / 127); RET(2, 0); }

static const struct { const char *name; void (*fn)(void); } table[] = {
    {"sosDIGIInitSystem", ok2}, {"sosDIGIUnInitSystem", ok0}, {"sosDIGIInitDriver", digi_init}, {"sosDIGIUnInitDriver", ok1},
    {"sosDIGIDetectInit", ok1}, {"sosDIGIDetectUnInit", ok0}, {"sosDIGIDetectFindFirst", digi_find},
    {"sosDIGISetActiveWindow", digi_window}, {"sosDIGIUserService", digi_service},
    {"sosDIGIAcquireDriver", digi_resume}, {"sosDIGIReleaseDriver", digi_pause},
    {"sosDIGIStartSample", digi_start}, {"sosDIGIStopSample", digi_stop}, {"sosDIGIStopAllSamples", digi_stop_all},
    {"sosDIGISampleDone", digi_done}, {"sosDIGISetSampleVolume", digi_volume},
    {"sosDIGIStreamAcquire", stream_open}, {"sosDIGIStreamRelease", digi_stop}, {"sosDIGIStreamStop", digi_stop},
    {"sosDIGIStreamPrepareBuffer", ok3}, {"sosDIGIStreamUnPrepareBuffer", ok3}, {"sosDIGIStreamAddBuffer", stream_add},
    {"sosTIMERInitSystem", ok1}, {"sosTIMERUnInitSystem", ok0},
    {"sosMIDIInitSystem", ok2}, {"sosMIDIUnInitSystem", ok0}, {"sosMIDIInitDriver", digi_init}, {"sosMIDIUnInitDriver", ok1},
    {"sosMIDIResetDriver", ok1}, {"sosMIDISetActiveWindow", ok2}, {"sosMIDISetInsData", ok3},
    {"sosMIDIDetectInit", ok1}, {"sosMIDIDetectUnInit", ok0}, {"sosMIDIDetectFindFirst", midi_find}, {"sosMIDIDetectFindNext", midi_find},
    {"sosMIDIInitSong", song_init}, {"sosMIDIUnInitSong", song_uninit}, {"sosMIDIStartSong", song_start}, {"sosMIDIStopSong", song_stop},
    {"sosMIDIStopAllSongs", song_stop_all}, {"sosMIDISongDone", song_done}, {"sosMIDISetSongVolume", song_volume},
};
u32 sos_library(const char *name) { return SDL_strcasecmp(name, "sos9502.dll") ? 0 : SOS_MODULE; }
u32 sos_function(const char *name) /* the game asks for all functions, but calls only these */
{
    for (size_t i = 0; i < sizeof table / sizeof *table; i++) if (!strcmp(table[i].name, name)) return rt_register(table[i].name, table[i].fn);
    return 0;
}
#endif
