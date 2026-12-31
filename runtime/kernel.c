/* KERNEL32/ADVAPI32: files, INI, time, memory */
#include "rt.h"
#include <ctype.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define strcasecmp _stricmp
#else
#include <dirent.h>
#include <strings.h>
#include <unistd.h>
#endif

u32 g_last_error;
int g_cs_depth;

/* ---------------------------------------------------------------- Paths */
static void to_rel(const char *g, char *rel, size_t n)
{
    /* C:\GAME\MID\X -> MID/X ; same for relative paths */
    if (g[0] && g[1] == ':') g += 2;
    while (*g == '\\' || *g == '/') g++;
    if (!SDL_strncasecmp(g, "GAME", 4) && (g[4] == '\\' || g[4] == '/' || !g[4])) g += 4;
    while (*g == '\\' || *g == '/') g++;
#ifdef TB_ENGINE /* the CD */
    if (!SDL_strncasecmp(g, CD_LABEL, sizeof CD_LABEL - 1) && strchr("\\/", g[sizeof CD_LABEL - 1])) g += sizeof CD_LABEL - 1;
    while (*g == '\\' || *g == '/') g++;
#endif
    size_t i = 0;
    for (; *g && i + 1 < n; g++) rel[i++] = *g == '\\' ? '/' : *g;
    rel[i] = 0;
    /* never escape from the two directories */
    if (strstr(rel, "..")) rel[0] = 0;
}

static int find_ci(const char *dir, const char *rel, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", dir, rel);
    if (utf8_exists(out)) return 1;
#ifdef _WIN32
    return 0;
#else
    char cur[1024], part[256];
    snprintf(cur, sizeof cur, "%s", dir);
    while (*rel) {
        size_t k = strcspn(rel, "/");
        if (k >= sizeof part) return 0;
        memcpy(part, rel, k);
        part[k] = 0;
        rel += k;
        while (*rel == '/') rel++;
        DIR *d = opendir(cur);
        if (!d) return 0;
        struct dirent *e;
        int hit = 0;
        while ((e = readdir(d)))
            if (!strcasecmp(e->d_name, part)) {
                size_t l = strlen(cur);
                snprintf(cur + l, sizeof cur - l, "/%s", e->d_name);
                hit = 1;
                break;
            }
        closedir(d);
        if (!hit) return 0;
    }
    snprintf(out, n, "%s", cur);
    return 1;
#endif
}

int guest_resolve(const char *g, char *out, size_t n, int write)
{
    char rel[512];
    to_rel(g, rel, sizeof rel);
    if (find_ci(g_user_dir, rel, out, n)) return 1;
    if (write) {
        for (char *p = rel; *p; p++) if (*p == '/') *p = '_';
        snprintf(out, n, "%s/%s", g_user_dir, rel);
        return 0;
    }
    return find_ci(g_data_dir, rel, out, n);
}

FILE *guest_open(const char *g, int write, int create)
{
    char p[1600];
    int have = guest_resolve(g, p, sizeof p, write);
    if (!write) return have ? fopen(p, "rb") : NULL;
    if (have && !create) return fopen(p, "r+b");
    if (!create) return NULL;
    return fopen(p, "w+b");
}

/* ---------------------------------------------------------------- INI */
static char *slurp(const char *file, size_t *len)
{
    FILE *f = guest_open(file, 0, 0);
    if (!f) { *len = 0; return calloc(1, 1); }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = calloc(1, n + 1);
    *len = fread(b, 1, n, f);
    fclose(f);
    return b;
}

static const char *basename_(const char *f)
{
    const char *a = strrchr(f, '\\');
    return a ? a + 1 : f;
}

/* Finds a key; returns start/end of its line, otherwise the end of the section */
static int ini_find(char *b, const char *sec, const char *key, char **ls, char **le, char **se)
{
    int in = 0;
    *se = NULL;
    for (char *p = b; *p;) {
        char *e = p + strcspn(p, "\r\n"), *n = e;
        while (*n == '\r' || *n == '\n') n++;
        if (*p == '[') {
            in = !SDL_strncasecmp(p + 1, sec, strlen(sec)) && p[1 + strlen(sec)] == ']';
            if (in) *se = n;
        } else if (in) {
            size_t kl = strlen(key);
            *se = n;
            if (!SDL_strncasecmp(p, key, kl) && p[kl] == '=') { *ls = p; *le = e; return 1; }
        }
        p = n;
    }
    return 0;
}

void ini_get(const char *file, const char *sec, const char *key, const char *def, char *out, int n)
{
    file = basename_(file);
    if (n <= 0) return;
    if (!strcasecmp(file, "SIERRA.INI")) {
        /* install data: the game always lives in the virtual C:\GAME */
        const char *v = def;
        if (!strcasecmp(key, "InstallPath") || !strcasecmp(key, "CDPath")) v = GUEST_DIR;
        snprintf(out, n, "%s", v);
        return;
    }
    size_t l;
    char *b = slurp(file, &l), *ls, *le, *se;
    if (ini_find(b, sec, key, &ls, &le, &se)) {
        ls += strlen(key) + 1;
        snprintf(out, n, "%.*s", (int)(le - ls), ls);
    } else
        snprintf(out, n, "%s", def);
    free(b);
}

void ini_set(const char *file, const char *sec, const char *key, const char *val)
{
    file = basename_(file);
    if (!strcasecmp(file, "SIERRA.INI")) return;
    size_t l;
    char *b = slurp(file, &l), *ls, *le, *se;
    int have = ini_find(b, sec, key, &ls, &le, &se);
    char p[1600];
    snprintf(p, sizeof p, "%s/%s", g_user_dir, file);
    FILE *f = fopen(p, "wb");
    if (f) {
        if (have) fprintf(f, "%.*s%s=%s%s", (int)(ls - b), b, key, val, le);
        else if (se) fprintf(f, "%.*s%s%s=%s\r\n%s", (int)(se - b), b, se > b && se[-1] != '\n' ? "\r\n" : "", key, val, se);
        else fprintf(f, "%s%s[%s]\r\n%s=%s\r\n", b, l && b[l - 1] != '\n' ? "\r\n" : "", sec, key, val);
        fclose(f);
    }
    free(b);
}

HLE(GetPrivateProfileStringA)
{
    u32 out = ARG(3), n = ARG(4);
    char buf[1024];
    ini_get(GSTR(ARG(5)), GSTR(ARG(0)), GSTR(ARG(1)), ARG(2) ? GSTR(ARG(2)) : "", buf, sizeof buf);
    if (n) snprintf(GSTR(out), n, "%s", buf);
    RET(6, n ? strlen(GSTR(out)) : 0);
}
HLE(WritePrivateProfileStringA)
{
    if (ARG(1) && ARG(2)) ini_set(GSTR(ARG(3)), GSTR(ARG(0)), GSTR(ARG(1)), GSTR(ARG(2)));
    RET(4, 1);
}

/* ---------------------------------------------------------------- Files */
static FILE *fh[128];
#define FH0 0x200
static FILE *hfile(u32 h) { return h >= FH0 && h < FH0 + 128 ? fh[h - FH0] : NULL; }

HLE(CreateFileA)
{
    const char *p = GSTR(ARG(0));
    u32 acc = ARG(1), disp = ARG(4);
    int wr = (acc & 0x40000000u) != 0, create = 0;
    FILE *f = NULL;
    char tmp[1600];
    if (disp == 1 || disp == 2) create = 1;                         /* CREATE_NEW / CREATE_ALWAYS */
    if (disp == 1 && guest_resolve(p, tmp, sizeof tmp, 0)) { g_last_error = 80; RET(7, -1); }
    if (wr && !create) {
        f = guest_open(p, 1, 0);
        if (!f) {
            /* create a writable copy of the original file in the user directory */
            FILE *o = guest_open(p, 0, 0);
            if (o || disp == 4) {
                f = guest_open(p, 1, 1);
                int c;
                if (o && f) while ((c = fgetc(o)) != EOF) fputc(c, f);
                if (f) rewind(f);
            }
            if (o) fclose(o);
        }
    } else
        f = guest_open(p, wr || create, create);
    if (g_trace) rt_log("CreateFile %s acc=%x disp=%u -> %s", p, acc, disp, f ? "ok" : "missing");
    if (!f) { g_last_error = 2; RET(7, -1); }
    for (int i = 0; i < 128; i++)
        if (!fh[i]) { fh[i] = f; g_last_error = 0; RET(7, FH0 + i); }
    fclose(f);
    g_last_error = 4;
    RET(7, -1);
}
HLE(CloseHandle)
{
    FILE *f = hfile(ARG(0));
    if (f) { fclose(f); fh[ARG(0) - FH0] = NULL; }
    RET(1, 1);
}
HLE(ReadFile)
{
    FILE *f = hfile(ARG(0));
    u32 b = ARG(1), n = ARG(2), pn = ARG(3), got = 0;
    if (f && b < GUEST_SIZE && n <= GUEST_SIZE - b) {
        fseek(f, 0, SEEK_CUR);
        got = (u32)fread(GP(b), 1, n, f);
    }
    if (pn) M32(pn) = got;
    sys_yield();
    RET(5, f != NULL);
}
HLE(WriteFile)
{
    FILE *f = hfile(ARG(0));
    u32 b = ARG(1), n = ARG(2), pn = ARG(3), got = 0;
    if (f && b < GUEST_SIZE && n <= GUEST_SIZE - b) {
        fseek(f, 0, SEEK_CUR);
        got = (u32)fwrite(GP(b), 1, n, f);
    } else if (ARG(0) == 2 || ARG(0) == 1) {
        rt_log("Game output: %.*s", (int)n, GSTR(b));
        got = n;
    }
    if (pn) M32(pn) = got;
    RET(5, 1);
}
HLE(SetFilePointer)
{
    FILE *f = hfile(ARG(0));
    if (!f || fseek(f, (i32)ARG(1), ARG(3) == 0 ? SEEK_SET : ARG(3) == 1 ? SEEK_CUR : SEEK_END)) { g_last_error = 131; RET(4, -1); }
    g_last_error = 0;
    RET(4, ftell(f));
}
HLE(GetFileSize)
{
    FILE *f = hfile(ARG(0));
    if (!f) RET(2, -1);
    long c = ftell(f);
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, c, SEEK_SET);
    if (ARG(1)) M32(ARG(1)) = 0;
    RET(2, n);
}
/* 16-bit style file functions */
HLE(_lopen)
{
    FILE *f = guest_open(GSTR(ARG(0)), 0, 0); /* only used for reading */
    if (g_trace) rt_log("_lopen %s -> %s", GSTR(ARG(0)), f ? "ok" : "missing");
    for (int i = 0; f && i < 128; i++) if (!fh[i]) { fh[i] = f; RET(2, FH0 + i); }
    if (f) fclose(f);
    RET(2, -1);
}
HLE(_hread)
{
    FILE *f = hfile(ARG(0));
    u32 b = ARG(1), n = ARG(2);
    RET(3, f && b < GUEST_SIZE && n <= GUEST_SIZE - b ? (u32)fread(GP(b), 1, n, f) : (u32)-1);
}
HLE(_llseek)
{
    FILE *f = hfile(ARG(0));
    if (!f || fseek(f, (i32)ARG(1), ARG(2) == 0 ? SEEK_SET : ARG(2) == 1 ? SEEK_CUR : SEEK_END)) RET(3, -1);
    RET(3, ftell(f));
}
HLE(_lclose)
{
    FILE *f = hfile(ARG(0));
    if (f) { fclose(f); fh[ARG(0) - FH0] = NULL; }
    RET(1, 0);
}
HLE(FlushFileBuffers) { FILE *f = hfile(ARG(0)); if (f) fflush(f); RET(1, 1); }
HLE(GetFileType) { RET(1, hfile(ARG(0)) ? 1 : 2); }
HLE(DeleteFileA)
{
    char p[1600], rel[512];
    to_rel(GSTR(ARG(0)), rel, sizeof rel);
    RET(1, rel[0] && find_ci(g_user_dir, rel, p, sizeof p) && utf8_remove(p) == 0); /* user data only */
}
HLE(MoveFileA)
{
    char from[1600], to[1600], rel[512];
    to_rel(GSTR(ARG(0)), rel, sizeof rel);
    int ok = rel[0] && find_ci(g_user_dir, rel, from, sizeof from) && !guest_resolve(GSTR(ARG(1)), to, sizeof to, 1);
    RET(2, ok && utf8_rename(from, to) == 0);
}
HLE(GetFileAttributesA)
{
    char p[1600];
    if (guest_resolve(GSTR(ARG(0)), p, sizeof p, 0)) RET(1, 0x20);
    g_last_error = 2;
    RET(1, -1);
}
HLE(GetFullPathNameA)
{
    const char *s = GSTR(ARG(0));
    char b[600];
    if (s[0] && s[1] == ':') snprintf(b, sizeof b, "%s", s);
    else if (s[0] == '\\') snprintf(b, sizeof b, "C:%s", s);
    else snprintf(b, sizeof b, "%s\\%s", GUEST_DIR, s);
    u32 n = ARG(1), o = ARG(2), l = (u32)strlen(b);
    if (l >= n) RET(4, l + 1);
    strcpy(GSTR(o), b);
    if (ARG(3)) M32(ARG(3)) = o + (u32)(strrchr(b, '\\') + 1 - b);
    RET(4, l);
}
static u32 put_str(u32 o, u32 n, const char *s)
{
    if (strlen(s) < n) strcpy(GSTR(o), s);
    return (u32)strlen(s);
}
HLE(GetCurrentDirectoryA) { RET(2, put_str(ARG(1), ARG(0), GUEST_DIR)); }
HLE(SetCurrentDirectoryA) { RET(1, 1); }
HLE(GetWindowsDirectoryA) { RET(2, put_str(ARG(0), ARG(1), "C:\\WINDOWS")); }
HLE(GetModuleFileNameA)
{
    char p[300];
    snprintf(p, sizeof p, GUEST_DIR "\\%s", library_name(ARG(0)));
    RET(3, put_str(ARG(1), ARG(2), p));
}
#ifdef TB_ENGINE
HLE(GetLogicalDrives) { RET(0, 12); }
#else
HLE(GetLogicalDrives) { RET(0, 4); }
#endif

/* ---------------------------------------------------------------- Process */
static u32 static_str(u32 *slot, const char *s, u32 n)
{
    if (!*slot) { *slot = galloc(n); memcpy(GP(*slot), s, n); }
    return *slot;
}
HLE(GetCommandLineA) { static u32 s; RET(0, static_str(&s, GUEST_DIR "\\" GAME_EXE, sizeof GUEST_DIR "\\" GAME_EXE + 1)); }
HLE(GetEnvironmentStrings) { static u32 s; RET(0, static_str(&s, "PATH=C:\\\0\0", 10)); }
HLE(GetStartupInfoA) { memset(GP(ARG(0)), 0, 68); M32(ARG(0)) = 68; RET(1, 0); }
HLE(GetModuleHandleA) { RET(1, ARG(0) ? 0x0F000000 : 0x400000); }
HLE(LoadLibraryA)
{
    u32 m = library_load(GSTR(ARG(0)));
    RET(1, m ? m : sos_library(GSTR(ARG(0))));
}
HLE(FreeLibrary) { library_free(ARG(0)); RET(1, 1); }
HLE(GetProcAddress)
{
    if (ARG(0) == SOS_MODULE) RET(2, sos_function(GSTR(ARG(1))));
#ifdef TB_ENGINE
    if (ARG(0) >= SYSTEM_MODULE && ARG(0) < SYSTEM_MODULE + 0x10000) RET(2, tb_function(ARG(0), GSTR(ARG(1))));
#endif
    if (ARG(1) > 0xffff && ARG(0) < 0x0F000000) {
        u32 f = library_function(ARG(0), GSTR(ARG(1)));
        if (f) RET(2, f);
    }
    if (ARG(1) > 0xffff)
        for (const rt_import *m = rt_imports; m->fn; m++) if (!strcmp(m->name, GSTR(ARG(1)))) RET(2, M32(m->iat));
    RET(2, 0);
}
HLE(GetVersion) { RET(0, 0xC0000004u); } /* Windows 95 */
HLE(GetVersionExA)
{
    u32 p = ARG(0);
    M32(p + 4) = 4, M32(p + 8) = 0, M32(p + 12) = 950, M32(p + 16) = 1, M8(p + 20) = 0;
    RET(1, 1);
}
HLE(GlobalMemoryStatus)
{
    u32 p = ARG(0), m = 128u << 20;
    M32(p) = 32, M32(p + 4) = 10, M32(p + 8) = m, M32(p + 12) = m - (16u << 20), M32(p + 16) = m, M32(p + 20) = m;
    M32(p + 24) = 0x7fff0000, M32(p + 28) = 0x70000000;
#ifdef CREEP_NIGHT
    /* Performance rating the game never sets but checks right after this call:
     * from 4 up it picks the 640x480 videos (Cinepak) instead of the small Indeo ones */
    M32(0x46c964) = 4;
#endif
    RET(1, 0);
}
HLE(ExitProcess)
{
    u32 code = ARG(0);
    rt_log("ExitProcess(%u)", code);
#ifdef ULTRA_PINBALL
    if (code == 1) code = 0; /* what this game always returns, it is not an error */
#endif
    rt_exit((int)code);
}
HLE(GetLastError) { RET(0, g_last_error); }
HLE(SetLastError) { g_last_error = ARG(0); RET(1, 0); }
HLE(GetCurrentThreadId) { RET(0, 1); }
HLE(GetStdHandle) { RET(1, ARG(0) == (u32)-10 ? 0 : ARG(0) == (u32)-11 ? 1 : 2); }
HLE(SetHandleCount) { RET(1, ARG(0)); }
HLE(SetConsoleCtrlHandler) { RET(2, 1); }
HLE(UnhandledExceptionFilter) { rt_fatal("Unhandled exception in the game"); }
HLE(RaiseException) { rt_fatal("Exception %08x in the game (from %08x)", ARG(0), M32(R.esp)); }
HLE(RtlUnwind) { rt_fatal("RtlUnwind is not supported"); }
HLE(CreateMutexA) { g_last_error = 0; RET(3, 0x100); }
HLE(ReleaseMutex) { RET(1, 1); }
HLE(WaitForSingleObject) { RET(2, 0); }
HLE(InitializeCriticalSection) { RET(1, 0); }
HLE(DeleteCriticalSection) { RET(1, 0); }
HLE(EnterCriticalSection) { g_cs_depth++; RET(1, 0); }
HLE(LeaveCriticalSection) { if (g_cs_depth) g_cs_depth--; RET(1, 0); }

HLE(VirtualAlloc)
{
    u32 a = ARG(0), n = ARG(1);
    if (a) RET(4, a); /* commit inside an already reserved range */
    RET(4, galloc(n));
}
HLE(VirtualFree)
{
    if (ARG(2) & 0x8000) gfree(ARG(0));
    RET(3, 1);
}

/* Handles are the addresses themselves */
HLE(GlobalAlloc) { RET(2, galloc(ARG(1))); }
HLE(GlobalLock) { RET(1, ARG(0)); }
HLE(GlobalUnlock) { RET(1, 0); }
HLE(GlobalHandle) { RET(1, ARG(0)); }
HLE(GlobalFree) { gfree(ARG(0)); RET(1, 0); }
HLE(GetEnvironmentVariableA) { RET(3, 0); }
/* Only used to start the help viewer */
HLE(CreateProcessA)
{
    rt_log("CreateProcess %s %s", ARG(0) ? GSTR(ARG(0)) : "", ARG(1) ? GSTR(ARG(1)) : "");
    memset(GP(ARG(9)), 0, 16);
    overlay_help();
    RET(10, 1);
}

/* ---------------------------------------------------------------- Time */
HLE(GetLocalTime)
{
    time_t t = time(NULL);
    struct tm *l = localtime(&t);
    u32 p = ARG(0);
    M16(p) = l->tm_year + 1900, M16(p + 2) = l->tm_mon + 1, M16(p + 4) = l->tm_wday, M16(p + 6) = l->tm_mday;
    M16(p + 8) = l->tm_hour, M16(p + 10) = l->tm_min, M16(p + 12) = l->tm_sec, M16(p + 14) = 0;
    RET(1, 0);
}
HLE(GetTimeZoneInformation) { memset(GP(ARG(0)), 0, 172); RET(1, 0); }

static u32 skipped;
void ticks_skip(u32 ms) { skipped += ms; }
u32 ticks(void) { return SDL_GetTicks() - skipped + 100000; }
/* Game clock with fractions of a millisecond, in step with ticks() */
double fine_ticks(void)
{
    static u64 base;
    static u32 ms;
    if (!base) {
        u32 t = SDL_GetTicks();
        while ((ms = SDL_GetTicks()) == t) {}
        base = SDL_GetPerformanceCounter();
    }
    double e = (double)(SDL_GetPerformanceCounter() - base) * 1000 / (double)SDL_GetPerformanceFrequency();
    return e + (double)(u32)(ticks() - (SDL_GetTicks() - ms));
}

static struct { u32 id, cb, user, period, next; int periodic; } tm_[8];
static u32 tm_id;
static int tm_busy;

/* Multimedia timers run cooperatively at safe points instead of in a thread */
void timers_run(void)
{
    if (tm_busy || g_cs_depth) return;
    tm_busy = 1;
    for (int i = 0; i < 8; i++) {
        if (!tm_[i].id || (i32)(ticks() - tm_[i].next) < 0) continue;
        u32 a[5] = {tm_[i].id, 0, tm_[i].user, 0, 0};
        tm_[i].next += tm_[i].period;
        if ((i32)(ticks() - tm_[i].next) > 500) tm_[i].next = ticks() + tm_[i].period;
        u32 cb = tm_[i].cb;
        if (!tm_[i].periodic) tm_[i].id = 0;
        cpu_t s = R;
        call_guest(cb, 5, a);
        R = s;
    }
    tm_busy = 0;
}
HLE(timeGetTime) { sys_yield(); RET(0, ticks()); }
HLE(timeBeginPeriod) { RET(1, 0); }
HLE(timeEndPeriod) { RET(1, 0); }
HLE(timeSetEvent)
{
    for (int i = 0; i < 8; i++)
        if (!tm_[i].id) {
            tm_[i].id = ++tm_id;
            tm_[i].period = ARG(0) ? ARG(0) : 1;
            tm_[i].cb = ARG(2), tm_[i].user = ARG(3), tm_[i].periodic = ARG(4) & 1;
            tm_[i].next = ticks() + tm_[i].period;
            RET(5, tm_[i].id);
        }
    RET(5, 0);
}
HLE(timeKillEvent)
{
    for (int i = 0; i < 8; i++) if (tm_[i].id == ARG(0)) tm_[i].id = 0;
    RET(1, 0);
}

/* ---------------------------------------------------------------- Registry */
#ifndef TB_ENGINE
HLE(RegOpenKeyExA) { RET(5, 2); }
HLE(RegQueryValueExA) { RET(6, 2); }
HLE(RegCloseKey) { RET(1, 0); }
#endif
