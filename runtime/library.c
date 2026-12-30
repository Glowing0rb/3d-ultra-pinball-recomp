/* DLLs of the game. 3-D Ultra Pinball: The Lost Continent keeps the rules of each table in one.
 * They all ask for the same address, so the recompiler gave each of them a place of its own. */
#include "rt.h"
#ifdef _WIN32
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

static int uses[64];

static int find(u32 module)
{
    for (int i = 0; rt_libraries[i].name && i < 64; i++) if (rt_libraries[i].base == module) return i;
    return -1;
}
static void notify(int i, u32 reason)
{
    u32 a[3] = {rt_libraries[i].base, reason, 0};
    call_guest(rt_libraries[i].entry, 3, a);
}
u32 library_load(const char *path)
{
    const char *b = strrchr(path, '\\');
    b = b ? b + 1 : path;
    for (int i = 0; rt_libraries[i].name && i < 64; i++) {
        const rt_library *l = &rt_libraries[i];
        if (strcasecmp(l->name, b)) continue;
        if (!uses[i]++) {
            rt_log("Library %s", l->name);
            rt_load_image(l->name, l->sha256, l->base); /* with fresh data */
            notify(i, 1);
        }
        return l->base;
    }
    return 0;
}
void library_free(u32 module)
{
    int i = find(module);
    if (i >= 0 && uses[i] && !--uses[i]) notify(i, 0);
}
const char *library_name(u32 module)
{
    int i = find(module);
    return i < 0 ? GAME_EXE : rt_libraries[i].name;
}
u32 library_function(u32 b, const char *name)
{
    if (b != 0x400000 && find(b) < 0) return 0;
    u32 x = M32(b + M32(b + 0x3c) + 0x78);
    if (!x) return 0;
    x += b;
    for (u32 i = 0; i < M32(x + 24); i++)
        if (!strcmp(GSTR(b + M32(b + M32(x + 32) + 4 * i)), name))
            return b + M32(b + M32(x + 28) + 4 * M16(b + M32(x + 36) + 2 * i));
    return 0;
}

#ifdef LOST_CONTINENT
HLE(FreeEnvironmentStringsA) { RET(1, 1); }
HLE(GetCurrentProcessId) { RET(0, 1); }
HLE(SetErrorMode) { RET(1, 0); }
HLE(GetSystemInfo)
{
    u32 p = ARG(0);
    memset(GP(p), 0, 36);
    M32(p + 4) = 4096, M32(p + 8) = 0x10000, M32(p + 12) = 0x7ffeffff, M32(p + 16) = M32(p + 20) = 1;
    M32(p + 24) = 586, M32(p + 28) = 0x10000;
    RET(1, 0);
}
/* The libraries of the tables contain a user interface framework that is never used */
#define UNUSED(name) HLE(name) { rt_fatal("Windows function " #name " is not supported"); }
UNUSED(AppendMenuA) UNUSED(CallWindowProcA) UNUSED(CheckMenuRadioItem) UNUSED(CreateBrushIndirect)
UNUSED(CreateHatchBrush) UNUSED(CreateMenu) UNUSED(CreatePatternBrush) UNUSED(CreatePopupMenu) UNUSED(DeleteMenu)
UNUSED(DestroyCursor) UNUSED(DrawIcon) UNUSED(DrawTextA) UNUSED(ExtTextOutA) UNUSED(FindResourceA)
UNUSED(FreeResource) UNUSED(GetClassInfoA) UNUSED(GetClassNameA) UNUSED(GetCurrentObject) UNUSED(GetDesktopWindow)
UNUSED(GetDeviceCaps) UNUSED(GetDlgItemInt) UNUSED(GetMenuDefaultItem) UNUSED(GetMenuItemCount) UNUSED(GetMenuItemID)
UNUSED(GetMenuItemInfoA) UNUSED(GetMenuState) UNUSED(GetMenuStringA) UNUSED(GetScrollInfo) UNUSED(GetSubMenu)
UNUSED(GetSysColor) UNUSED(GetSystemMenu) UNUSED(GetUpdateRgn) UNUSED(GetWindowTextLengthA)
UNUSED(GetWindowThreadProcessId) UNUSED(GrayStringA) UNUSED(InsertMenuA) UNUSED(InsertMenuItemA)
UNUSED(IsDialogMessageA) UNUSED(IsMenu) UNUSED(IsWindow) UNUSED(IsWindowEnabled) UNUSED(IsZoomed) UNUSED(LoadImageA)
UNUSED(LoadMenuIndirectA) UNUSED(LoadResource) UNUSED(LockResource) UNUSED(MessageBoxExA) UNUSED(ModifyMenuA)
UNUSED(OffsetViewportOrgEx) UNUSED(OffsetWindowOrgEx) UNUSED(PatBlt) UNUSED(PostThreadMessageA)
UNUSED(RegisterWindowMessageA) UNUSED(RemoveMenu) UNUSED(ResetDCA) UNUSED(RestoreDC) UNUSED(SaveDC)
UNUSED(ScaleViewportExtEx) UNUSED(ScaleWindowExtEx) UNUSED(SetMapMode) UNUSED(SetMenu) UNUSED(SetMenuDefaultItem)
UNUSED(SetMenuItemInfoA) UNUSED(SetParent) UNUSED(SetScrollInfo) UNUSED(SetViewportExtEx) UNUSED(SetViewportOrgEx)
UNUSED(SetWindowExtEx) UNUSED(SetWindowOrgEx) UNUSED(SetWindowPos) UNUSED(ShowScrollBar) UNUSED(TabbedTextOutA)
UNUSED(TextOutA) UNUSED(TrackPopupMenu) UNUSED(UnregisterClassA) UNUSED(WaitMessage) UNUSED(WideCharToMultiByte)
UNUSED(lstrcmpiA)
#endif
