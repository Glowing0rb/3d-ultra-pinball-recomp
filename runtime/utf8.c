/* Windows: the C library expects paths in the old code page, but all paths here are UTF-8 (as in
 * SDL). Without this, a folder or user name with an umlaut would be enough to break the games. */
#ifdef _WIN32
#include "utf8.h"
#undef fopen
#include <io.h>
#include <windows.h>

static wchar_t *wide(const char *s, wchar_t w[2048])
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, w, 2048)) w[0] = 0;
    return w;
}
static void narrow(const wchar_t *w, char *s, int n)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL)) s[0] = 0;
}
FILE *utf8_fopen(const char *p, const char *mode)
{
    wchar_t a[2048], b[2048];
    return _wfopen(wide(p, a), wide(mode, b));
}
int utf8_exists(const char *p) { wchar_t a[2048]; return _waccess(wide(p, a), 0) == 0; }
int utf8_remove(const char *p) { wchar_t a[2048]; return _wremove(wide(p, a)); }
int utf8_rename(const char *p, const char *q) { wchar_t a[2048], b[2048]; return _wrename(wide(p, a), wide(q, b)); }
void utf8_list(const char *pattern, void (*file)(const char *name))
{
    wchar_t a[2048];
    char n[1024];
    struct _wfinddata_t fd;
    intptr_t h = _wfindfirst(wide(pattern, a), &fd);
    if (h == -1) return;
    do { narrow(fd.name, n, sizeof n); file(n); } while (!_wfindnext(h, &fd));
    _findclose(h);
}
void utf8_argument(const char *s, char *out, int n)
{
    wchar_t a[2048];
    if (!MultiByteToWideChar(CP_ACP, 0, s, -1, a, 2048)) a[0] = 0;
    narrow(a, out, n);
}
#endif
