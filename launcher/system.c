#include "system.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE child, job, out_;

static wchar_t *wide(const char *s, wchar_t *w, int n)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n)) w[0] = 0;
    return w;
}
/* Quotes an argument the way the C runtime of the child takes it apart */
static void quote(char *o, size_t n, const char *a)
{
    size_t l = strlen(o), bs = 0;
#define PUT(c) do { if (l + 1 < n) o[l++] = (c); } while (0)
    if (l) PUT(' ');
    PUT('"');
    for (; *a; a++) {
        if (*a == '\\') bs++;
        else {
            if (*a == '"') for (bs++; bs; bs--) PUT('\\');
            bs = 0;
        }
        PUT(*a);
    }
    for (; bs; bs--) PUT('\\');
    PUT('"');
#undef PUT
    o[l] = 0;
}
int proc_start(const char *const *argv, const char *cwd, int pipe)
{
    static char line[8192];
    static wchar_t wline[8192], wcwd[2048];
    line[0] = 0;
    for (int i = 0; argv[i]; i++) quote(line, sizeof line, argv[i]);
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    HANDLE w = NULL, nul = NULL;
    if (out_) CloseHandle(out_);
    out_ = NULL;
    if (pipe) {
        SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
        if (!CreatePipe(&out_, &w, &sa, 0)) return 0;
        SetHandleInformation(out_, HANDLE_FLAG_INHERIT, 0);
        nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = nul, si.hStdOutput = si.hStdError = w;
    }
    int ok = CreateProcessW(NULL, wide(line, wline, 8192), NULL, NULL, pipe != 0, CREATE_SUSPENDED | (pipe ? CREATE_NO_WINDOW : 0), NULL,
                            cwd ? wide(cwd, wcwd, 2048) : NULL, &si, &pi);
    if (w) CloseHandle(w);
    if (nul) CloseHandle(nul);
    if (!ok) {
        if (out_) CloseHandle(out_);
        out_ = NULL;
        return 0;
    }
    if (pipe) { /* the build must not survive the launcher */
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {0};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        job = CreateJobObjectW(NULL, NULL);
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li);
        AssignProcessToJobObject(job, pi.hProcess);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    child = pi.hProcess;
    return 1;
}
int proc_read(char *buf, int n)
{
    DWORD have = 0, got = 0;
    if (!out_ || !PeekNamedPipe(out_, NULL, 0, NULL, &have, NULL) || !have) return 0;
    return ReadFile(out_, buf, have < (DWORD)n ? have : (DWORD)n, &got, NULL) ? (int)got : 0;
}
int proc_done(int *code)
{
    DWORD c = 1;
    if (!child) return 1;
    if (WaitForSingleObject(child, 0) != WAIT_OBJECT_0) return 0;
    GetExitCodeProcess(child, &c);
    *code = (int)c;
    CloseHandle(child);
    if (job) CloseHandle(job);
    child = job = NULL;
    return 1;
}
void proc_kill(void)
{
    if (job) TerminateJobObject(job, 1);
}

static DWORD attr(const char *p) { static wchar_t w[2048]; return GetFileAttributesW(wide(p, w, 2048)); }
int is_file(const char *p) { DWORD a = attr(p); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
int is_dir(const char *p) { DWORD a = attr(p); return a != INVALID_FILE_ATTRIBUTES && a & FILE_ATTRIBUTE_DIRECTORY; }
void list_dir(const char *path, void (*entry)(const char *, int))
{
    char p[2048], name[1024];
    static wchar_t w[2048];
    WIN32_FIND_DATAW d;
    snprintf(p, sizeof p, "%s/*", path);
    HANDLE h = FindFirstFileW(wide(p, w, 2048), &d);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (d.cFileName[0] == '.' || d.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        if (WideCharToMultiByte(CP_UTF8, 0, d.cFileName, -1, name, sizeof name, NULL, NULL)) entry(name, (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    } while (FindNextFileW(h, &d));
    FindClose(h);
}
void list_roots(void (*entry)(const char *, int))
{
    DWORD m = GetLogicalDrives();
    char n[4] = "A:/";
    for (int i = 0; i < 26; i++) if (m >> i & 1) { n[0] = (char)('A' + i); entry(n, 1); }
}

#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static pid_t child;
static int out_ = -1, group;

int proc_start(const char *const *argv, const char *cwd, int want)
{
    int p[2] = {-1, -1}, e[2];
    char c = 0;
    if (out_ >= 0) close(out_);
    out_ = -1;
    if (want && pipe(p)) return 0;
    if (pipe(e)) return 0; /* tells whether the program could be started */
    fcntl(e[1], F_SETFD, FD_CLOEXEC);
    fflush(NULL);
    child = fork();
    if (!child) {
        if (want) {
            int nul = open("/dev/null", O_RDONLY);
            setpgid(0, 0);
            dup2(nul, 0), dup2(p[1], 1), dup2(p[1], 2);
            close(p[0]), close(p[1]);
            /* Steam sets these for games; they get in the way of the compiler and Python */
            unsetenv("LD_LIBRARY_PATH"), unsetenv("LD_PRELOAD");
        }
        if (!cwd || !chdir(cwd)) execvp(argv[0], (char *const *)argv);
        if (write(e[1], "x", 1) < 0) _exit(126);
        _exit(127);
    }
    close(e[1]);
    if (want) close(p[1]);
    ssize_t r;
    while ((r = read(e[0], &c, 1)) < 0 && errno == EINTR) {}
    close(e[0]);
    if (child < 0 || r > 0) {
        if (child > 0) waitpid(child, NULL, 0);
        if (want) close(p[0]);
        child = 0;
        return 0;
    }
    group = want;
    if (want) out_ = p[0], fcntl(out_, F_SETFL, O_NONBLOCK), fcntl(out_, F_SETFD, FD_CLOEXEC);
    return 1;
}
int proc_read(char *buf, int n)
{
    ssize_t r = out_ < 0 ? 0 : read(out_, buf, (size_t)n);
    return r > 0 ? (int)r : 0;
}
int proc_done(int *code)
{
    int s;
    if (child <= 0) return 1;
    if (waitpid(child, &s, WNOHANG) != child) return 0;
    *code = WIFEXITED(s) ? WEXITSTATUS(s) : 128 + WTERMSIG(s);
    child = 0;
    return 1;
}
void proc_kill(void)
{
    if (child > 0 && group) kill(-child, SIGTERM);
}

int is_file(const char *p) { struct stat s; return !stat(p, &s) && S_ISREG(s.st_mode); }
int is_dir(const char *p) { struct stat s; return !stat(p, &s) && S_ISDIR(s.st_mode); }
void list_dir(const char *path, void (*entry)(const char *, int))
{
    DIR *d = opendir(path);
    char p[2048];
    if (!d) return;
    for (struct dirent *e; (e = readdir(d));) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", path, e->d_name);
        entry(e->d_name, is_dir(p));
    }
    closedir(d);
}
void list_roots(void (*entry)(const char *, int))
{
    const char *h = getenv("HOME");
    if (h) entry(h, 1);
    entry("/run/media", 1), entry("/media", 1), entry("/mnt", 1), entry("/Volumes", 1), entry("/", 1);
}
#endif
