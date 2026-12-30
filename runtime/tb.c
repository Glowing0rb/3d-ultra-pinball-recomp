/* What 3-D Ultra NASCAR Pinball and Thrillride need beyond the older games: both are built with
 * Visual C++ on a newer engine that uses the heap of Windows, the registry and DirectDraw. */
#include "rt.h"
#ifdef TB_ENGINE
#include <ctype.h>

/* ---------------------------------------------------------------- Heap: size classes, large blocks from galloc */
#define SMALL 0x8000u
static u32 free_[32], chunk, chunk_end;
static int class_of(u32 n) /* 16, 24, 32, 48, 64, 96 ... */
{
    int c = 0;
    for (u32 s = 16; ; s *= 2) {
        if (n <= s) return c;
        if (n <= s + s / 2) return c + 1;
        c += 2;
    }
}
static u32 class_size(int c) { return (16u << c / 2) + (c & 1 ? 8u << c / 2 : 0); }
/* In front of a block: its size and a mark */
static u32 halloc(u32 n, int zero)
{
    u32 p;
    if (n > SMALL) {
        p = galloc(n + 16);
        if (!p) return 0;
        M32(p + 8) = n, M32(p + 12) = 0x4c415247;
        return p + 16;
    }
    int c = class_of(n);
    u32 s = class_size(c);
    if (free_[c]) p = free_[c], free_[c] = M32(p);
    else {
        if (chunk_end - chunk < s + 8) {
            if (!(chunk = galloc(1 << 20))) return 0;
            chunk_end = chunk + (1 << 20);
        }
        p = chunk + 8, chunk += s + 8;
    }
    M32(p - 8) = n, M32(p - 4) = 0x534d0000u | (u32)c;
    if (zero) memset(GP(p), 0, s);
    return p;
}
static void hfree(u32 p)
{
    if (!p) return;
    u32 mark = M32(p - 4);
    if (mark == 0x4c415247) { gfree(p - 16); return; }
    if (mark >> 16 != 0x534d) { rt_log("HeapFree of a bad block %08x", p); return; }
    M32(p - 4) = 0;
    M32(p) = free_[mark & 31], free_[mark & 31] = p;
}
HLE(HeapCreate) { RET(3, 0x500000); }
HLE(HeapDestroy) { RET(1, 1); }
HLE(HeapAlloc) { RET(3, halloc(ARG(2), ARG(1) & 8)); }
HLE(HeapFree) { hfree(ARG(2)); RET(3, 1); }
HLE(HeapSize) { RET(3, M32(ARG(2) - 8)); }
HLE(HeapReAlloc)
{
    u32 p = ARG(2), n = ARG(3), old = M32(p - 8), mark = M32(p - 4);
    if (mark >> 16 == 0x534d && n <= class_size(mark & 31)) {
        if ((ARG(1) & 8) && n > old) memset(GP(p + old), 0, n - old);
        M32(p - 8) = n;
        RET(4, p);
    }
    if (ARG(1) & 0x10) RET(4, 0); /* only in place */
    u32 q = halloc(n, ARG(1) & 8);
    if (q) memcpy(GP(q), GP(p), old < n ? old : n), hfree(p);
    RET(4, q);
}

/* ---------------------------------------------------------------- Process */
static u32 tls[64], tls_used;
HLE(TlsAlloc) { if (tls_used == 64) RET(0, -1); RET(0, tls_used++); }
HLE(TlsFree) { RET(1, 1); }
HLE(TlsGetValue) { g_last_error = 0; RET(1, tls[ARG(0) & 63]); }
HLE(TlsSetValue) { tls[ARG(0) & 63] = ARG(1); RET(2, 1); }
HLE(InterlockedIncrement) { RET(1, ++M32(ARG(0))); }
HLE(InterlockedDecrement) { RET(1, --M32(ARG(0))); }
HLE(GetCurrentProcess) { RET(0, -1); }
HLE(TerminateProcess) { rt_log("TerminateProcess(%u)", ARG(1)); rt_exit((int)ARG(1)); }
HLE(SetUnhandledExceptionFilter) { RET(1, 0); }
HLE(IsBadReadPtr) { RET(2, ARG(0) < 0x1000); }
HLE(IsBadWritePtr) { RET(2, ARG(0) < 0x1000); }
HLE(IsBadCodePtr) { RET(1, ARG(0) < 0x1000); }
HLE(DisableThreadLibraryCalls) { RET(1, 1); }
HLE(SetStdHandle) { RET(2, 1); }
HLE(SetErrorMode) { RET(1, 0); }
HLE(FreeEnvironmentStringsA) { RET(1, 1); }
HLE(FreeEnvironmentStringsW) { RET(1, 1); }
HLE(GetEnvironmentStringsW) { RET(0, 0); }
HLE(GetSystemInfo)
{
    u32 p = ARG(0);
    memset(GP(p), 0, 36);
    M32(p + 4) = 4096, M32(p + 8) = 0x10000, M32(p + 12) = 0x7ffeffff, M32(p + 16) = M32(p + 20) = 1;
    M32(p + 24) = 586, M32(p + 28) = 0x10000;
    RET(1, 0);
}
HLE(Sleep)
{
    u32 end = ticks() + ARG(0);
    do { sys_yield(); SDL_Delay(1); } while ((i32)(end - ticks()) > 0);
    RET(1, 0);
}
HLE(QueryPerformanceFrequency) { M64(ARG(0)) = 1000000; RET(1, 1); }
HLE(QueryPerformanceCounter) { M64(ARG(0)) = SDL_GetPerformanceCounter() / (SDL_GetPerformanceFrequency() / 1000000. ); RET(1, 1); }
HLE(FindAtomA) { RET(1, 0); } /* the game is not running yet */
HLE(AddAtomA) { RET(1, 0xC001); }
HLE(ShellExecuteA) { rt_log("ShellExecute %s", ARG(2) ? GSTR(ARG(2)) : ""); RET(6, 33); }

/* ---- Characters: Latin-1 is enough */
HLE(GetACP) { RET(0, 1252); }
HLE(GetOEMCP) { RET(0, 437); }
HLE(GetCPInfo) { memset(GP(ARG(1)), 0, 18); M32(ARG(1)) = 1, M8(ARG(1) + 4) = '?'; RET(2, 1); }
static u16 ctype1(u32 c)
{
    if (c >= 0xC0 && c < 0x100 && c != 0xD7 && c != 0xF7) return 0x100 | (c < 0xDF ? 1 : 2);
    if (c >= 128) return 0;
    return (u16)((isupper((int)c) ? 1 : 0) | (islower((int)c) ? 2 : 0) | (isdigit((int)c) ? 4 : 0) | (isspace((int)c) ? 8 : 0) |
                 (ispunct((int)c) ? 16 : 0) | (iscntrl((int)c) ? 32 : 0) | (c == ' ' || c == 9 ? 64 : 0) |
                 (isxdigit((int)c) ? 128 : 0) | (isalpha((int)c) ? 256 : 0));
}
static u32 change_case(u32 c, u32 how)
{
    u16 t = c < 256 ? ctype1(c) : 0;
    if ((how & 0x100) && (t & 1)) return c + 32;
    if ((how & 0x200) && (t & 2) && c != 0xDF && c != 0xFF) return c - 32;
    return c;
}
HLE(GetStringTypeA) /* (locale, type, text, length, out) */
{
    u32 s = ARG(2), n = ARG(3) == (u32)-1 ? (u32)strlen(GSTR(s)) + 1 : ARG(3);
    for (u32 i = 0; i < n; i++) M16(ARG(4) + 2 * i) = ARG(1) == 1 ? ctype1(M8(s + i)) : 0;
    RET(5, 1);
}
static u32 wlen(u32 s) { u32 n = 0; while (M16(s + 2 * n)) n++; return n + 1; }
HLE(GetStringTypeW) /* (type, text, length, out) */
{
    u32 s = ARG(1), n = ARG(2) == (u32)-1 ? wlen(s) : ARG(2);
    for (u32 i = 0; i < n; i++) M16(ARG(3) + 2 * i) = ARG(0) == 1 ? ctype1(M16(s + 2 * i)) : 0;
    RET(4, 1);
}
HLE(LCMapStringA)
{
    u32 s = ARG(2), n = ARG(3) == (u32)-1 ? (u32)strlen(GSTR(s)) + 1 : ARG(3), d = ARG(4), m = ARG(5);
    if (!m) RET(6, n);
    if (n > m) n = m;
    for (u32 i = 0; i < n; i++) M8(d + i) = (u8)change_case(M8(s + i), ARG(1));
    RET(6, n);
}
HLE(LCMapStringW)
{
    u32 s = ARG(2), n = ARG(3) == (u32)-1 ? wlen(s) : ARG(3), d = ARG(4), m = ARG(5);
    if (!m) RET(6, n);
    if (n > m) n = m;
    for (u32 i = 0; i < n; i++) M16(d + 2 * i) = (u16)change_case(M16(s + 2 * i), ARG(1));
    RET(6, n);
}
HLE(MultiByteToWideChar)
{
    u32 s = ARG(2), n = ARG(3) == (u32)-1 ? (u32)strlen(GSTR(s)) + 1 : ARG(3), d = ARG(4), m = ARG(5);
    if (!m) RET(6, n);
    if (n > m) n = m;
    for (u32 i = 0; i < n; i++) M16(d + 2 * i) = M8(s + i);
    RET(6, n);
}
HLE(WideCharToMultiByte)
{
    u32 s = ARG(2), n = ARG(3) == (u32)-1 ? wlen(s) : ARG(3), d = ARG(4), m = ARG(5);
    if (ARG(7)) M32(ARG(7)) = 0;
    if (!m) RET(8, n);
    if (n > m) n = m;
    for (u32 i = 0; i < n; i++) M8(d + i) = M16(s + 2 * i) < 256 ? (u8)M16(s + 2 * i) : '?';
    RET(8, n);
}

/* ---------------------------------------------------------------- Files */
HLE(GetTempPathA) { snprintf(GSTR(ARG(1)), ARG(0), GUEST_DIR "\\"); RET(2, strlen(GUEST_DIR) + 1); }
HLE(GetDriveTypeA) { int c = ARG(0) ? GSTR(ARG(0))[0] : 'C'; RET(1, c == 'D' || c == 'd' ? 5 : 3); } /* D: is the CD */
HLE(GetVolumeInformationA)
{
    if (ARG(1)) snprintf(GSTR(ARG(1)), ARG(2), "%s", CD_LABEL);
    if (ARG(3)) M32(ARG(3)) = 1;
    RET(8, 1);
}
/* Both games only look whether there is such a file */
HLE(FindFirstFileA)
{
    const char *s = GSTR(ARG(0)), *b = strrchr(s, '\\');
    char p[1600];
    int have = strchr(s, '*') || strchr(s, '?') ? 0 : guest_resolve(s, p, sizeof p, 0);
    if (g_trace || strchr(s, '*')) rt_log("FindFirstFile %s -> %d", s, have);
    if (!have) { g_last_error = 2; RET(2, -1); }
    u32 d = ARG(1);
    memset(GP(d), 0, 318);
    M32(d) = 0x20;
    snprintf(GSTR(d + 44), 260, "%s", b ? b + 1 : s);
    FILE *f = guest_open(s, 0, 0);
    if (f) { fseek(f, 0, SEEK_END); M32(d + 32) = (u32)ftell(f); fclose(f); }
    RET(2, 0x700);
}
HLE(FindClose) { RET(1, 1); }
HLE(SetEndOfFile) { RET(1, 1); }

/* ---------------------------------------------------------------- Registry: kept in REGISTRY.INI, one section per key */
static char reg[64][200];
static u32 reg_open(u32 root, const char *sub, int create)
{
    char p[200], b[8];
    if (root >= 0x80000000u) snprintf(p, sizeof p, "%s", sub);
    else if (root - 1 < 64 && reg[root - 1][0]) snprintf(p, sizeof p, "%s%s%s", reg[root - 1], sub[0] ? "\\" : "", sub);
    else return 0;
    for (char *c = p; *c; c++) if (*c == ']' || *c == '\n') *c = '_';
    ini_get("REGISTRY.INI", p, "@", "", b, sizeof b);
    if (!b[0]) {
        if (!create && SDL_strncasecmp(p, "Software\\Sierra", 15) ) return 0;
        ini_set("REGISTRY.INI", p, "@", "key");
    }
    for (u32 i = 0; i < 64; i++) if (!reg[i][0]) { snprintf(reg[i], sizeof reg[i], "%s", p); return i + 1; }
    return 0;
}
HLE(RegOpenKeyExA)
{
    u32 h = reg_open(ARG(0), ARG(1) ? GSTR(ARG(1)) : "", 0);
    if (g_trace) rt_log("RegOpenKey %s -> %u", ARG(1) ? GSTR(ARG(1)) : "", h);
    M32(ARG(4)) = h;
    RET(5, h ? 0 : 2);
}
HLE(RegCreateKeyExA)
{
    u32 h = reg_open(ARG(0), GSTR(ARG(1)), 1);
    M32(ARG(7)) = h;
    if (ARG(8)) M32(ARG(8)) = 2;
    RET(9, h ? 0 : 5);
}
HLE(RegCloseKey) { if (ARG(0) - 1 < 64) reg[ARG(0) - 1][0] = 0; RET(1, 0); }
HLE(RegDeleteKeyA) { RET(2, 0); }
HLE(RegEnumValueA) { RET(8, 259); } /* no more */
/* Values: type, colon, bytes in hexadecimal */
HLE(RegSetValueExA)
{
    static char v[2 * 1024 + 16];
    u32 n = ARG(5) < 1024 ? ARG(5) : 1024;
    if (ARG(0) - 1 >= 64 || !reg[ARG(0) - 1][0]) RET(6, 6);
    int k = snprintf(v, sizeof v, "%u:", ARG(3));
    for (u32 i = 0; i < n; i++) k += snprintf(v + k, sizeof v - k, "%02x", M8(ARG(4) + i));
    ini_set("REGISTRY.INI", reg[ARG(0) - 1], ARG(1) && GSTR(ARG(1))[0] ? GSTR(ARG(1)) : "(Default)", v);
    RET(6, 0);
}
HLE(RegQueryValueExA) /* (key, name, reserved, type, data, size) */
{
    static char v[2 * 1024 + 16];
    static u8 d[1024];
    u32 type = 1, n = 0;
    const char *name = ARG(1) && GSTR(ARG(1))[0] ? GSTR(ARG(1)) : "(Default)";
    if (ARG(0) - 1 >= 64 || !reg[ARG(0) - 1][0]) RET(6, 6);
    if (!SDL_strcasecmp(name, "InstallPath") || !SDL_strcasecmp(name, "CDPath")) {
        n = sizeof GUEST_DIR;
        memcpy(d, GUEST_DIR, n);
    } else {
        ini_get("REGISTRY.INI", reg[ARG(0) - 1], name, "", v, sizeof v);
        char *c = strchr(v, ':');
        if (g_trace) rt_log("RegQueryValue %s = %s", name, v);
        if (!c && (!strcmp(name, "Bit Depth") || !strcmp(name, "Audio Depth"))) c = strcpy(v, "1:313600") + 1; /* the installer asks: 16 */
        if (!c) RET(6, 2);
        type = (u32)atoi(v);
        for (unsigned b; n < sizeof d && sscanf(c + 1 + 2 * n, "%2x", &b) == 1; n++) d[n] = (u8)b;
    }
    u32 room = ARG(5) ? M32(ARG(5)) : 0;
    if (ARG(3)) M32(ARG(3)) = type;
    if (ARG(5)) M32(ARG(5)) = n;
    if (ARG(4)) {
        if (room < n) RET(6, 234);
        memcpy(GP(ARG(4)), d, n);
    }
    RET(6, 0);
}

/* Key set in the game */
int tb_key(const char *name, int def)
{
    static const char *const n[][2] = {{"LEFT_KEY", "Left Flipper Key"}, {"RIGHT_KEY", "Right Flipper Key"}, {"PLUNGER_KEY", "Plunger Key"},
        {"LEFT_NUDGE_KEY", "Left Nudge Key"}, {"NUDGE_KEY", "Center Nudge Key"}, {"RIGHT_NUDGE_KEY", "Right Nudge Key"}};
    char v[64];
    for (int i = 0; i < 6; i++) {
        if (strcmp(n[i][0], name)) continue;
        ini_get("REGISTRY.INI", REG_SETTINGS, n[i][1], "", v, sizeof v);
        unsigned type, b0, b1;
        if (sscanf(v, "%u:%2x%2x", &type, &b0, &b1) != 3) return def;
        if (type == 4) return (int)b0;
        /* a number as text */
        int r = 0;
        for (unsigned c, k = 2; sscanf(v + k, "%2x", &c) == 1 && c >= '0' && c <= '9'; k += 2) r = r * 10 + (int)c - '0';
        return r;
    }
    return def;
}

/* ---------------------------------------------------------------- Windows */
static struct { u32 h, v; char name[40]; } prop[128];
HLE(SetPropA)
{
    const char *n = ARG(1) > 0xffff ? GSTR(ARG(1)) : "#";
    int k = -1;
    for (int i = 127; i >= 0; i--) {
        int w, h;
        if (prop[i].h && !window_size(prop[i].h, &w, &h)) prop[i].h = 0;
        if (!prop[i].h || (prop[i].h == ARG(0) && !strcmp(prop[i].name, n))) k = i;
    }
    for (int i = 0; i < 128; i++) if (prop[i].h == ARG(0) && !strcmp(prop[i].name, n)) k = i;
    if (k < 0) RET(3, 0);
    prop[k].h = ARG(0), prop[k].v = ARG(2);
    snprintf(prop[k].name, sizeof prop[k].name, "%s", n);
    RET(3, 1);
}
HLE(GetPropA)
{
    const char *n = ARG(1) > 0xffff ? GSTR(ARG(1)) : "#";
    for (int i = 0; i < 128; i++) if (prop[i].h == ARG(0) && !strcmp(prop[i].name, n)) RET(2, prop[i].v);
    RET(2, 0);
}
HLE(IsWindow) { int w, h; RET(1, window_size(ARG(0), &w, &h)); }
HLE(AdjustWindowRect) { RET(3, 1); } /* frames have no size */
HLE(MessageBeep) { RET(1, 1); }
HLE(IsDialogMessageA) { RET(2, 0); }
HLE(CallWindowProcA)
{
    u32 a[4] = {ARG(1), ARG(2), ARG(3), ARG(4)}, r = 0;
    if (ARG(0)) r = call_guest(ARG(0), 4, a);
    RET(5, r);
}
HLE(MapWindowPoints)
{
    int ax, ay, bx, by;
    user_origin(ARG(0), &ax, &ay), user_origin(ARG(1), &bx, &by);
    for (u32 i = 0; i < ARG(3); i++) M32(ARG(2) + 8 * i) += ax - bx, M32(ARG(2) + 8 * i + 4) += ay - by;
    RET(4, 0);
}
HLE(SetDlgItemTextA) { u32 h = user_item(ARG(0), ARG(1)); if (h) send_msg(h, 0x0c, 0, ARG(2)); RET(3, h != 0); }
HLE(GetDlgItemTextA) { u32 h = user_item(ARG(0), ARG(1)), r = 0; if (h) r = send_msg(h, 0x0d, ARG(3), ARG(2)); RET(4, r); }
HLE(SetDlgItemInt)
{
    u32 h = user_item(ARG(0), ARG(1)), s = halloc(16, 1);
    snprintf(GSTR(s), 16, ARG(3) ? "%d" : "%u", ARG(2));
    if (h) send_msg(h, 0x0c, 0, s);
    hfree(s);
    RET(4, 1);
}
HLE(CheckDlgButton) { u32 h = user_item(ARG(0), ARG(1)); if (h) send_msg(h, 0xf1, ARG(2), 0); RET(3, 1); }
HLE(IsDlgButtonChecked) { u32 h = user_item(ARG(0), ARG(1)), r = h ? send_msg(h, 0xf0, 0, 0) : 0; RET(2, r); }
HLE(CheckRadioButton)
{
    for (u32 i = ARG(1); i <= ARG(2); i++) { u32 h = user_item(ARG(0), i); if (h) send_msg(h, 0xf1, i == ARG(3), 0); }
    RET(4, 1);
}
/* String table: blocks of 16 strings */
HLE(LoadStringA)
{
    u32 b = 0x400000, rs = b + M32(b + M32(b + 0x3c) + 0x88), id = ARG(1), n = ARG(3);
    for (int i = 0; i < M16(rs + 12) + M16(rs + 14); i++) {
        if (M32(rs + 16 + 8 * i) != 6) continue;
        u32 d = rs + (M32(rs + 20 + 8 * i) & 0x7fffffff);
        for (int j = 0; j < M16(d + 12) + M16(d + 14); j++) {
            if (M32(d + 16 + 8 * j) != id / 16 + 1) continue;
            u32 t = rs + (M32(d + 20 + 8 * j) & 0x7fffffff), p = b + M32(rs + M32(t + 20));
            for (u32 k = 0; k < id % 16; k++) p += 2 + 2 * M16(p);
            u32 l = M16(p), k = 0;
            for (; k < l && k + 1 < n; k++) M8(ARG(2) + k) = (u8)M16(p + 2 + 2 * k);
            if (n) M8(ARG(2) + k) = 0;
            RET(4, k);
        }
    }
    if (n) M8(ARG(2)) = 0;
    RET(4, 0);
}
HLE(OpenClipboard) { RET(1, 0); }
HLE(CloseClipboard) { RET(0, 1); }
HLE(EmptyClipboard) { RET(0, 1); }
HLE(GetClipboardData) { RET(1, 0); }
HLE(SetClipboardData) { RET(2, 0); }
HLE(RegisterClipboardFormatA) { RET(1, 0xC100); }
HLE(ChooseColorA) { RET(1, 0); }
HLE(GetSysColor) { static const u32 c[] = {0xc0c0c0, 0x808000, 0x800000, 0x808080, 0xc0c0c0, 0xffffff, 0, 0, 0}; RET(1, ARG(0) < 9 ? c[ARG(0)] : 0xc0c0c0); }

/* ---------------------------------------------------------------- DirectDraw: surfaces in the memory of the game */
typedef struct { int used, refs, w, h, bpp, pitch, primary, back, key_on; u32 bits, caps, key; } Surf;
#define NSURF 256
static Surf sf[NSURF];
static u32 dd_objs, dd_vt, sf_vt;
static int mode_w = SCR_W, mode_h = SCR_H, mode_bpp = 16; /* the desktop has 16 bits: both games then take their better graphics */
#define DD_OK 0u
#define DD_FAIL 0x80004005u
static Surf *surf(u32 o) { return o ? &sf[M32(o + 4) % NSURF] : NULL; }
static u32 surf_obj(int i) { return dd_objs + 16 + 16 * i; }

int dd_mode_bpp(void) { return mode_bpp; }
/* Shows the primary surface */
static void dd_show(int x0, int y0, int x1, int y1)
{
    Surf *s = NULL;
    for (int i = 0; i < NSURF; i++) if (sf[i].used && sf[i].primary) s = &sf[i];
    if (!s) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s->w) x1 = s->w;
    if (y1 > s->h) y1 = s->h;
    if (x1 > SCR_W) x1 = SCR_W;
    if (y1 > SCR_H) y1 = SCR_H;
    const u32 *pal = gdi_system_palette();
    for (int y = y0; y < y1; y++) {
        const u8 *p = GP(s->bits + y * s->pitch);
        u32 *o = g_fb + y * SCR_W;
        if (s->bpp == 8) for (int x = x0; x < x1; x++) o[x] = pal[p[x]];
        else for (int x = x0; x < x1; x++) o[x] = rgb565(((const u16 *)p)[x]);
    }
    g_dirty = 1;
}
void dd_palette_changed(void) { if (mode_bpp == 8) dd_show(0, 0, SCR_W, SCR_H); }

static u32 new_surf(int w, int h, u32 caps)
{
    for (int i = 0; i < NSURF; i++) {
        if (sf[i].used) continue;
        Surf *s = &sf[i];
        memset(s, 0, sizeof *s);
        s->used = s->refs = 1, s->w = w, s->h = h, s->bpp = mode_bpp, s->caps = caps;
        s->pitch = (w * mode_bpp / 8 + 7) & ~7;
        s->bits = galloc((u32)(s->pitch * h) + 64);
        if (!s->bits) { s->used = 0; return 0; }
        s->primary = (caps & 0x200) != 0;
        M32(surf_obj(i)) = sf_vt, M32(surf_obj(i) + 4) = (u32)i;
        return surf_obj(i);
    }
    return 0;
}
static void put_desc(u32 p, Surf *s)
{
    memset(GP(p + 4), 0, 0x6c - 4);
    M32(p) = 0x6c, M32(p + 4) = 0x100f, M32(p + 8) = (u32)s->h, M32(p + 12) = (u32)s->w, M32(p + 16) = (u32)s->pitch;
    M32(p + 0x24) = s->bits;
    M32(p + 0x48) = 0x20, M32(p + 0x4c) = s->bpp == 8 ? 0x60 : 0x40, M32(p + 0x54) = (u32)s->bpp;
    if (s->bpp == 16) M32(p + 0x58) = 0xf800, M32(p + 0x5c) = 0x07e0, M32(p + 0x60) = 0x1f;
    M32(p + 0x68) = s->caps;
}
static void put_rect4(int *r, u32 p, Surf *s) { r[0] = r[1] = 0, r[2] = s->w, r[3] = s->h; if (p) for (int i = 0; i < 4; i++) r[i] = (i32)M32(p + 4 * i); }

static u32 blt(Surf *d, const int *dr, Surf *s, const int *sr, int keyed, int filled, u32 color)
{
    int dw = dr[2] - dr[0], dh = dr[3] - dr[1], sw = s ? sr[2] - sr[0] : 0, sh = s ? sr[3] - sr[1] : 0, B = d->bpp / 8;
    if (dw <= 0 || dh <= 0 || (s && (sw <= 0 || sh <= 0 || s->bpp != d->bpp))) return 0x80070057u;
    for (int y = 0; y < dh; y++) {
        int Y = dr[1] + y, v = s ? sr[1] + (sh == dh ? y : y * sh / dh) : 0;
        if (Y < 0 || Y >= d->h || (s && (v < 0 || v >= s->h))) continue;
        u8 *o = GP(d->bits + Y * d->pitch);
        const u8 *p = s ? GP(s->bits + v * s->pitch) : NULL;
        if (s && !keyed && sw == dw && dr[0] >= 0 && dr[2] <= d->w && sr[0] >= 0 && sr[2] <= s->w) {
            memmove(o + dr[0] * B, p + sr[0] * B, (size_t)(dw * B));
            continue;
        }
        for (int x = 0; x < dw; x++) {
            int X = dr[0] + x, u = s ? sr[0] + (sw == dw ? x : x * sw / dw) : 0;
            if (X < 0 || X >= d->w || (s && (u < 0 || u >= s->w))) continue;
            u32 c = !s ? color : B == 1 ? p[u] : ((const u16 *)p)[u];
            if (keyed && c == s->key) continue;
            if (B == 1) o[X] = (u8)c; else ((u16 *)o)[X] = (u16)c;
        }
    }
    (void)filled;
    if (d->primary) dd_show(dr[0], dr[1], dr[2], dr[3]);
    return DD_OK;
}

static void s_no(const char *n) { rt_fatal("DirectDraw: %s is not supported", n); }
#define SNO(name) static void name(void) { s_no(#name); }
static void x_qi(void) { M32(ARG(2)) = 0; RET(3, 0x80004002u); }
static void x_addref(void) { RET(1, ++surf(ARG(0))->refs); }
static void x_release(void)
{
    Surf *s = surf(ARG(0));
    if (s->used && --s->refs <= 0) {
        if (s->back) { Surf *b = surf((u32)s->back); gfree(b->bits); b->used = 0; }
        gfree(s->bits);
        s->used = 0;
        RET(1, 0);
    }
    RET(1, s->refs);
}
static void x_blt(void) /* (this, rect, source, rect, flags, fx) */
{
    Surf *d = surf(ARG(0)), *s = surf(ARG(2));
    int dr[4], sr[4];
    u32 fl = ARG(4), fx = ARG(5);
    put_rect4(dr, ARG(1), d);
    if (s) put_rect4(sr, ARG(3), s);
    if (fl & 0x400) s = NULL; /* DDBLT_COLORFILL */
    RET(6, blt(d, dr, s, sr, s && (fl & 0x8000), !s, fx ? M32(fx + 0x50) : 0));
}
static void x_bltfast(void) /* (this, x, y, source, rect, flags) */
{
    Surf *d = surf(ARG(0)), *s = surf(ARG(3));
    int sr[4];
    put_rect4(sr, ARG(4), s);
    int dr[4] = {(i32)ARG(1), (i32)ARG(2), (i32)ARG(1) + sr[2] - sr[0], (i32)ARG(2) + sr[3] - sr[1]};
    RET(6, blt(d, dr, s, sr, ARG(5) & 1, 0, 0));
}
static void x_flip(void)
{
    Surf *s = surf(ARG(0)), *b = s->back ? surf((u32)s->back) : NULL;
    if (b) { u32 t = s->bits; s->bits = b->bits, b->bits = t; }
    dd_show(0, 0, SCR_W, SCR_H);
    RET(3, DD_OK);
}
static void x_attached(void) { Surf *s = surf(ARG(0)); M32(ARG(2)) = (u32)s->back; if (s->back) surf((u32)s->back)->refs++; RET(3, s->back ? DD_OK : 0x887600ffu); }
static void x_ok2(void) { RET(2, DD_OK); }
static void x_ok1(void) { RET(1, DD_OK); }
static void x_ok3(void) { RET(3, DD_OK); }
static void x_caps(void) { M32(ARG(1)) = surf(ARG(0))->caps; RET(2, DD_OK); }
static void x_getkey(void) { Surf *s = surf(ARG(0)); M32(ARG(2)) = M32(ARG(2) + 4) = s->key; RET(3, s->key_on ? DD_OK : 0x887600d7u); }
static void x_setkey(void) { Surf *s = surf(ARG(0)); s->key_on = ARG(2) != 0; if (ARG(2)) s->key = M32(ARG(2)); RET(3, DD_OK); }
static void x_format(void)
{
    u32 p = ARG(1);
    Surf *s = surf(ARG(0));
    memset(GP(p), 0, 0x20);
    M32(p) = 0x20, M32(p + 4) = s->bpp == 8 ? 0x60 : 0x40, M32(p + 12) = (u32)s->bpp;
    if (s->bpp == 16) M32(p + 16) = 0xf800, M32(p + 20) = 0x07e0, M32(p + 24) = 0x1f;
    RET(2, DD_OK);
}
static void x_desc(void) { put_desc(ARG(1), surf(ARG(0))); RET(2, DD_OK); }
static void x_lock(void) /* (this, rect, desc, flags, event) */
{
    Surf *s = surf(ARG(0));
    put_desc(ARG(2), s);
    if (ARG(1)) M32(ARG(2) + 0x24) = s->bits + M32(ARG(1) + 4) * (u32)s->pitch + M32(ARG(1)) * (u32)(s->bpp / 8);
    RET(5, DD_OK);
}
static void x_unlock(void) { Surf *s = surf(ARG(0)); if (s->primary) dd_show(0, 0, SCR_W, SCR_H); RET(2, DD_OK); }
static void x_getdc(void)
{
    Surf *s = surf(ARG(0));
    M32(ARG(1)) = gdi_surface_dc(s->bits, s->w, s->h, s->bpp, s->pitch);
    RET(2, M32(ARG(1)) ? DD_OK : DD_FAIL);
}
static void x_reldc(void) { gdi_surface_dc_free(ARG(1)); if (surf(ARG(0))->primary) dd_show(0, 0, SCR_W, SCR_H); RET(2, DD_OK); }
SNO(AddAttachedSurface) SNO(BltBatch) SNO(EnumAttachedSurfaces) SNO(EnumOverlayZOrders) SNO(GetOverlayPosition) SNO(SetOverlayPosition)
SNO(UpdateOverlay) SNO(UpdateOverlayDisplay) SNO(UpdateOverlayZOrder) SNO(GetClipper) SNO(GetPalette)

static void m_addref(void) { RET(1, 2); }
static void m_release(void) { RET(1, 0); }
static void m_surface(void) /* (this, desc, out, outer) */
{
    u32 d = ARG(1), fl = M32(d + 4), caps = M32(d + 0x68);
    int w = fl & 4 ? (int)M32(d + 12) : mode_w, h = fl & 2 ? (int)M32(d + 8) : mode_h;
    if (caps & 0x200) w = mode_w, h = mode_h;
    u32 o = new_surf(w, h, caps);
    if (g_trace) rt_log("CreateSurface %dx%dx%d caps=%x -> %x", w, h, mode_bpp, caps, o);
    if (!o) RET(4, 0x8007000Eu);
    if ((fl & 0x20) && M32(d + 20)) surf(o)->back = (int)new_surf(w, h, 0x1004 & ~0x200);
    M32(ARG(2)) = o;
    RET(4, DD_OK);
}
static void m_getmode(void)
{
    Surf s = {.w = mode_w, .h = mode_h, .bpp = mode_bpp, .pitch = mode_w * mode_bpp / 8};
    put_desc(ARG(1), &s);
    RET(2, DD_OK);
}
static void m_setmode(void)
{
    rt_log("SetDisplayMode %ux%ux%u", ARG(1), ARG(2), ARG(3));
    if (ARG(1) > SCR_W || ARG(2) > SCR_H || (ARG(3) != 8 && ARG(3) != 16)) RET(4, 0x88760078u);
    mode_w = (int)ARG(1), mode_h = (int)ARG(2), mode_bpp = (int)ARG(3);
    RET(4, DD_OK);
}
static void m_getcaps(void)
{
    for (int i = 1; i < 3; i++) { u32 p = ARG(i), n = p ? M32(p) : 0; if (n > 4 && n <= 0x200) memset(GP(p + 4), 0, n - 4); }
    RET(3, DD_OK);
}
SNO(CreateClipper) SNO(CreatePalette_) SNO(DuplicateSurface) SNO(EnumDisplayModes) SNO(EnumSurfaces) SNO(GetFourCCCodes)
SNO(GetGDISurface) SNO(GetMonitorFrequency) SNO(GetScanLine) SNO(GetVerticalBlankStatus)

static void dd_create(void)
{
    if (!dd_objs) {
        static void (*const dd[])(void) = {x_qi, m_addref, m_release, x_ok1, CreateClipper, CreatePalette_, m_surface, DuplicateSurface, EnumDisplayModes,
            EnumSurfaces, x_ok1, m_getcaps, m_getmode, GetFourCCCodes, GetGDISurface, GetMonitorFrequency, GetScanLine, GetVerticalBlankStatus,
            x_ok2, x_ok1, x_ok3, m_setmode, x_ok3};
        static void (*const s[])(void) = {x_qi, x_addref, x_release, AddAttachedSurface, x_ok2, x_blt, BltBatch, x_bltfast, x_ok3, EnumAttachedSurfaces,
            EnumOverlayZOrders, x_flip, x_attached, x_ok2, x_caps, GetClipper, x_getkey, x_getdc, x_ok2, GetOverlayPosition, GetPalette, x_format, x_desc,
            x_ok3, x_ok1, x_lock, x_reldc, x_ok1, x_ok2, x_setkey, SetOverlayPosition, x_ok2, x_unlock, UpdateOverlay, UpdateOverlayDisplay, UpdateOverlayZOrder};
        dd_objs = galloc(16 + 16 * NSURF);
        dd_vt = galloc(4096), sf_vt = dd_vt + 512;
        for (u32 i = 0; i < sizeof dd / sizeof *dd; i++) M32(dd_vt + 4 * i) = rt_register("DirectDraw", dd[i]);
        for (u32 i = 0; i < sizeof s / sizeof *s; i++) M32(sf_vt + 4 * i) = rt_register("DirectDrawSurface", s[i]);
        M32(dd_objs) = dd_vt;
    }
    M32(ARG(1)) = dd_objs;
    RET(3, DD_OK);
}
void hle_DirectSoundCreate(void);
HLE(DirectInputCreateA) { RET(4, DD_FAIL); }

u32 tb_library(const char *name)
{
    if (!SDL_strcasecmp(name, "DDRAW.DLL")) return SYSTEM_MODULE;
    if (!SDL_strcasecmp(name, "DSOUND.DLL")) return SYSTEM_MODULE + 0x1000;
    rt_log("Library %s is not available", name);
    return 0;
}
u32 tb_function(u32 module, const char *name)
{
    if (module == SYSTEM_MODULE && !strcmp(name, "DirectDrawCreate")) return rt_register("DirectDrawCreate", dd_create);
    if (module == SYSTEM_MODULE + 0x1000 && !strcmp(name, "DirectSoundCreate")) return rt_register("DirectSoundCreate", hle_DirectSoundCreate);
    return 0;
}

/* ---------------------------------------------------------------- No improvements yet */
int g_fps, g_vsync, g_wide, g_parts;
u32 g_frames;
void enh_init(void) {}
int enh_idle(void) { return 0; }
int enh_busy(void) { return 0; }
int enh_presents(void) { return 0; }
int enh_wide(void) { return 0; }
void enh_render(SDL_Renderer *ren, SDL_Rect r) { (void)ren, (void)r; }
int enh_stepping(void) { return 0; }
u32 sos_library(const char *name) { return tb_library(name); }
u32 sos_function(const char *name) { (void)name; return 0; }
void sos_mix(float *out, int n, int rate) { (void)out, (void)n, (void)rate; }
#endif
