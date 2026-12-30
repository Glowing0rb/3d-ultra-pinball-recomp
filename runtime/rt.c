/* Loader, call dispatch, guest heap, program start */
#include "rt.h"
#include "sha256.h"
#include <stdarg.h>

int g_trace;
char g_data_dir[1024], g_user_dir[1024], g_sf2_path[1024];
static FILE *logf_;

void rt_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (logf_) { vfprintf(logf_, fmt, ap); fputc('\n', logf_); fflush(logf_); }
    va_end(ap);
}

/* Shut SDL down first, then exit without atexit handlers: graphics drivers clean up in
 * their own handlers, which would otherwise run before us (crash on Linux/OpenGL). */
void rt_exit(int code)
{
    audio_shutdown();
    SDL_Quit();
    fflush(NULL);
    _Exit(code);
}
void rt_fatal(const char *fmt, ...)
{
    char b[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    rt_log("FATAL: %s", b);
    fprintf(stderr, "%s\n", b);
    if (!getenv("CN_SCRIPT")) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, GAME_TITLE, b, g_win);
    rt_exit(1);
}

/* ---------------------------------------------------------------- Heap */
#define HEAP_LO 0x01000000u
#define PAGES ((GUEST_SIZE - HEAP_LO) >> 12)
static u8 pg[PAGES];      /* 0 free, 1 start of block, 2 continuation */
static u32 pg_hint;

u32 galloc(u32 size)
{
    u32 n = (size + 4095) >> 12, run = 0;
    if (!n) n = 1;
    for (int pass = 0; pass < 2; pass++) {
        run = 0;
        for (u32 i = pass ? 0 : pg_hint; i < PAGES; i++) {
            if (!run && (i & 15)) continue; /* 64 KB granularity like Windows */
            run = pg[i] ? 0 : run + 1;
            if (run == n) {
                u32 s = i + 1 - n;
                memset(pg + s, 2, n);
                pg[s] = 1;
                pg_hint = i + 1;
                memset(g_mem + HEAP_LO + (s << 12), 0, (size_t)n << 12);
                return HEAP_LO + (s << 12);
            }
        }
    }
    rt_log("galloc(%u) failed", size);
    return 0;
}

void gfree(u32 a)
{
    if (a < HEAP_LO || a >= GUEST_SIZE) return;
    u32 i = (a - HEAP_LO) >> 12;
    if (pg[i] != 1) return;
    pg[i++] = 0;
    while (i < PAGES && pg[i] == 2) pg[i++] = 0;
    pg_hint = 0;
}

u32 galloc_size(u32 a)
{
    if (a < HEAP_LO || a >= GUEST_SIZE) return 0;
    u32 i = (a - HEAP_LO) >> 12, n = 1;
    while (i && pg[i] == 2) i--;
    if (pg[i] != 1) return 0;
    while (i + n < PAGES && pg[i + n] == 2) n++;
    return n << 12;
}

/* ---------------------------------------------------------------- Calls */
#define CODE_LO 0x401000u
static u32 code_n;
static void (**ftab)(void);
static struct { const char *name; void (*fn)(void); } hle[512];
static int nhle;

u32 rt_register(const char *name, void (*fn)(void))
{
    for (int i = 0; i < nhle; i++) if (hle[i].fn == fn && !strcmp(hle[i].name, name)) return HLE_BASE + 16 * (u32)i;
    if (nhle >= 512) rt_fatal("Too many runtime functions");
    hle[nhle].name = name;
    hle[nhle].fn = fn;
    return HLE_BASE + 16 * nhle++;
}

void rt_call(u32 a)
{
    if (a >= CODE_LO && a - CODE_LO < code_n && ftab[a - CODE_LO]) {
        ftab[a - CODE_LO]();
        return;
    }
    if (a >= HLE_BASE && (a - HLE_BASE) / 16 < (u32)nhle) {
        if (g_trace > 1) rt_log("HLE %s", hle[(a - HLE_BASE) / 16].name);
        hle[(a - HLE_BASE) / 16].fn();
        return;
    }
    rt_fatal("Unknown jump target %08x (esp=%08x ret=%08x)", a, R.esp, M32(R.esp));
}

void rt_bad(u32 a) { rt_fatal("Code not recompiled at %08x (esp=%08x)", a, R.esp); }
void rt_div0(u32 a) { rt_fatal("Division by zero at %08x", a); }

u32 call_guest(u32 addr, int n, const u32 *args)
{
    u32 esp = R.esp, ebx = R.ebx, ebp = R.ebp, esi = R.esi, edi = R.edi;
    for (int i = n - 1; i >= 0; i--) { R.esp -= 4; M32(R.esp) = args[i]; }
    R.esp -= 4;
    M32(R.esp) = 0xDEADBEEF;
    rt_call(addr);
    if (R.esp != esp) rt_log("Stack after callback %08x: %+d", addr, (int)(R.esp - esp));
    R.esp = esp, R.ebx = ebx, R.ebp = ebp, R.esi = esi, R.edi = edi;
    return R.eax;
}

/* ---------------------------------------------------------------- Loading */
/* Loads the program or one of its DLLs and moves it to its address */
void rt_load_image(const char *file, const char *sha256, u32 to)
{
    char path[300];
    snprintf(path, sizeof path, GUEST_DIR "\\%s", file);
    FILE *f = guest_open(path, 0, 0);
    if (!f)
        rt_fatal("%s not found in:\n%s\n\nPlease run build.py with your own game CD first, "
                 "or pass the data folder as an argument.", file, g_data_dir);
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = malloc(n);
    if (fread(b, 1, n, f) != (size_t)n) rt_fatal("%s is not readable", file);
    fclose(f);
    char hex[65];
    sha256_hex(b, n, hex);
    if (strcmp(hex, sha256)) rt_fatal("%s does not match this recompilation.\nFound:    %s\nExpected: %s", file, hex, sha256);
    u32 pe = *(u32 *)(b + 0x3c);
    u32 nsec = *(u16 *)(b + pe + 6), opt = *(u16 *)(b + pe + 20), base = *(u32 *)(b + pe + 52);
    memcpy(GP(to), b, 0x400);
    for (u32 i = 0; i < nsec; i++) {
        u8 *s = b + pe + 24 + opt + 40 * i;
        u32 va = *(u32 *)(s + 12), rs = *(u32 *)(s + 16), ro = *(u32 *)(s + 20);
        u32 vs = *(u32 *)(s + 8);
        if (!memcmp(s, ".debug", 6)) continue;
        if (vs > rs) memset(GP(to + va + rs), 0, vs - rs);
        if (ro + rs <= (u32)n) memcpy(GP(to + va), b + ro, rs);
    }
    if (to != base) /* relocate */
        for (u32 r = to + *(u32 *)(b + pe + 160), e = r + *(u32 *)(b + pe + 164); r < e && M32(r + 4) > 8; r += M32(r + 4))
            for (u32 i = 8; i + 1 < M32(r + 4); i += 2)
                if (M16(r + i) >> 12 == 3) M32(to + M32(r) + (M16(r + i) & 0xfff)) += to - base;
    free(b);
    for (const rt_import *m = rt_imports; m->fn; m++)
        if (m->iat >= to && m->iat - to < M32(to + pe + 80)) M32(m->iat) = rt_register(m->name, m->fn);
}


static int exists(const char *d, const char *f)
{
    char p[1200];
    snprintf(p, sizeof p, "%s/%s", d, f);
    FILE *h = fopen(p, "rb");
    if (h) fclose(h);
    return h != NULL;
}

int main(int argc, char **argv)
{
    int fs = -1;
    SDL_SetMainReady();
    const char *data = getenv("CN_DATA");
    static char arg[1024];
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--window")) fs = 0;
        else if (!strcmp(argv[i], "--fullscreen")) fs = 1;
        else if (argv[i][0] != '-') { utf8_argument(argv[i], arg, sizeof arg); data = arg; }
    }
    if (getenv("CN_TRACE")) g_trace = atoi(getenv("CN_TRACE"));
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER) &&
        SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER))
        rt_fatal("SDL: %s", SDL_GetError());
    char *base = SDL_GetBasePath();
    if (data) snprintf(g_data_dir, sizeof g_data_dir, "%s", data);
    else {
        snprintf(g_data_dir, sizeof g_data_dir, "%sgame", base ? base : "./");
        if (!exists(g_data_dir, GAME_EXE) && exists("game", GAME_EXE)) strcpy(g_data_dir, "game");
    }
    snprintf(g_sf2_path, sizeof g_sf2_path, "%ssoundfont.sf2", base ? base : "./");
    FILE *sf = fopen(g_sf2_path, "rb");
    if (sf) fclose(sf);
    else snprintf(g_sf2_path, sizeof g_sf2_path, "%s../../soundfont.sf2", base ? base : "./"); /* shared, see bundle.py */
    if (getenv("CN_SF2")) snprintf(g_sf2_path, sizeof g_sf2_path, "%s", getenv("CN_SF2"));
    const char *u = getenv("CN_USER");
    char *pref = u ? NULL : SDL_GetPrefPath("", GAME_USER_DIR);
    if (u) utf8_argument(u, g_user_dir, sizeof g_user_dir);
    else snprintf(g_user_dir, sizeof g_user_dir, "%s", pref ? pref : "./");
    size_t ul = strlen(g_user_dir);
    while (ul > 1 && (g_user_dir[ul - 1] == '/' || g_user_dir[ul - 1] == '\\')) g_user_dir[--ul] = 0;
    char lp[1200];
    snprintf(lp, sizeof lp, "%s/log.txt", g_user_dir);
    logf_ = fopen(lp, "w");
    rt_log("Data: %s\nUser: %s", g_data_dir, g_user_dir);

    g_mem = calloc(1, (size_t)GUEST_SIZE + 65536);
    for (const rt_func *f = rt_funcs; f->fn; f++) if (f->addr - CODE_LO >= code_n) code_n = f->addr - CODE_LO + 1;
    ftab = calloc(code_n, sizeof *ftab);
    if (!g_mem || !ftab) rt_fatal("Not enough memory");
    rt_load_image(GAME_EXE, rt_exe_sha256, 0x400000);
    for (const rt_func *f = rt_funcs; f->fn; f++) ftab[f->addr - CODE_LO] = f->fn;

    if (fs < 0) fs = port_int("Fullscreen", 1);
    enh_init();
    video_init(fs);
    audio_init();
    pad_init();

    /* TEB: empty SEH chain, stack limits */
    M32(FS_BASE) = 0xffffffffu;
    M32(FS_BASE + 4) = 0x900000;
    M32(FS_BASE + 8) = 0x500000;
    M32(FS_BASE + 0x18) = FS_BASE;
    R.esp = 0x8ff000;
    R.df = 1;
    R.fcw = 0x37f;
    R.esp -= 4;
    M32(R.esp) = 0xDEADBEEF;
    rt_call(rt_entry);
    rt_exit(0);
    return 0;
}
