/* ezupdate.c - a newer release of the port. See ezupdate.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * HTTPS IS THE SYSTEM'S: WinHTTP on Windows, the `curl` or `wget` program on
 * Linux. The port links no TLS of its own, which would go stale in a release
 * nobody updates - the one thing an updater must not depend on.
 *
 * PUTTING IT IN PLACE is renames, never writes over a file: a running
 * program's own file can be renamed on both systems and cannot be written on
 * Windows. Each file in the way goes to `ez2port/update/b<this build>/`
 * first; if any step fails, all of it goes back.
 */
#include "ezupdate.h"

#include "../platform.h"
#include "../../ez2/update.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#define RELEASES "https://api.github.com/repos/Roganis/EZ2PORT/releases/latest"
#define FILES    "https://github.com/Roganis/EZ2PORT/releases/download/"
#ifdef _WIN32
#define ENDING   "-windows-x64.zip"
#define PROGRAM  "ez2play.exe"
#else
#define ENDING   "-linux-x64.tar.gz"
#define PROGRAM  "ez2play"
#endif
#define MAX_ANSWER  (1 << 20)
#define MAX_ARCHIVE (256 << 20)

static struct {
    int           build;
    int           enabled;
    const char   *url;                  /* RELEASES, or a test's */
    int           test;
    char          dir[1024];            /* the program's folder */
    char          exe[1100];            /* the program, as it is named here */
    char          work[1100];           /* dir/ez2port/update */
    SDL_Mutex    *lock;                 /* over `info` and `found` */
    EzUpdateInfo  info;
    ez2_update    found;
    SDL_Thread   *thread;
    SDL_AtomicInt cancel, running;
    int           restart;
} g;

static void set(EzUpdateState s, const char *why)
{
    SDL_LockMutex(g.lock);
    g.info.state = s;
    snprintf(g.info.why, sizeof g.info.why, "%s", why ? why : "");
    SDL_UnlockMutex(g.lock);
    if (s == EZ_UPDATE_FAILED)
        SDL_Log("update: %s", why);
}

static void progress(double done)
{
    SDL_LockMutex(g.lock);
    g.info.done = done;
    SDL_UnlockMutex(g.lock);
}

void ezUpdateGet(EzUpdateInfo *out)
{
    if (!g.lock) {
        memset(out, 0, sizeof *out);
        return;
    }
    SDL_LockMutex(g.lock);
    *out = g.info;
    SDL_UnlockMutex(g.lock);
}

/* ---- one GET into a file -------------------------------------------------- */

#ifdef _WIN32

static int fetch(const char *url, const char *path, double max, char *err, size_t errn)
{
    WCHAR wurl[1024], host[256], agent[64], *rest;
    URL_COMPONENTS u;
    HINTERNET s = 0, c = 0, r = 0;
    DWORD tls = 0x2800, code = 0, n = sizeof code, got;      /* TLS 1.2, 1.3 */
    SDL_IOStream *f = 0;
    static char buf[65536];
    double done = 0.0;
    int ok = 0;

    snprintf(err, errn, "GitHub cannot be reached");
    MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 1024);
    memset(&u, 0, sizeof u);
    u.dwStructSize = sizeof u;
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.dwUrlPathLength = u.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(wurl, 0, 0, &u))
        return 0;
    rest = u.lpszUrlPath;                   /* path and query, as they stand */
    _snwprintf(agent, 64, L"EZ2PORT/%d", g.build);
    s = WinHttpOpen(agent, 4 /* AUTOMATIC_PROXY, 8.1 on */, 0, 0, 0);
    if (!s)
        s = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, 0, 0, 0);
    if (!s)
        return 0;
    if (!WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls)) {
        tls = 0x800;
        WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls);
    }
    WinHttpSetTimeouts(s, 5000, 5000, 10000, 10000);
    c = WinHttpConnect(s, host, u.nPort, 0);
    if (c)
        r = WinHttpOpenRequest(c, L"GET", rest, 0, 0, 0,
                               u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (!r || !WinHttpSendRequest(r, 0, 0, 0, 0, 0, 0) || !WinHttpReceiveResponse(r, 0))
        goto out;
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        0, &code, &n, 0);
    if (code != 200) {
        snprintf(err, errn, "GitHub answered %u", (unsigned)code);
        goto out;
    }
    f = SDL_IOFromFile(path, "wb");
    if (!f) {
        snprintf(err, errn, "cannot write to the game folder");
        goto out;
    }
    for (;;) {
        if (SDL_GetAtomicInt(&g.cancel) || !WinHttpReadData(r, buf, sizeof buf, &got)) {
            snprintf(err, errn, "the download stopped");
            break;
        }
        if (got == 0) {
            ok = 1;
            break;
        }
        done += got;
        if (done > max || SDL_WriteIO(f, buf, got) != got) {
            snprintf(err, errn, done > max ? "the download is too large"
                                           : "cannot write to the game folder");
            break;
        }
        progress(done);
    }
    if (!SDL_CloseIO(f))
        ok = 0;
out:
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}

#else

static int fetch(const char *url, const char *path, double max, char *err, size_t errn)
{
    char agent[64], most[32];
    const char *only = strncmp(url, "https:", 6) == 0 ? "=https" : "=http,https";
    const char *curl[] = { "curl", "-sfL", "--proto", only, "--connect-timeout", "8",
                           "--speed-limit", "100", "--speed-time", "15",
                           "--max-filesize", most, "-A", agent, "-o", path, "--", url, 0 };
    const char *wget[] = { "wget", "-q", "--timeout=10", "--tries=1", "-U", agent,
                           "-O", path, "--", url, 0 };
    SDL_Process *p;
    SDL_PathInfo info;
    int code = -1, tool, stopped = 0;

    snprintf(agent, sizeof agent, "EZ2PORT/%d", g.build);
    snprintf(most, sizeof most, "%.0f", max);
    snprintf(err, errn, "neither curl nor wget is installed");
    for (tool = 0; tool < 2; tool++) {
        SDL_PropertiesID props = SDL_CreateProperties();

        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER,
                               (void *)(tool ? wget : curl));
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,
                              SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER,
                              SDL_PROCESS_STDIO_NULL);
        p = SDL_CreateProcessWithProperties(props);
        SDL_DestroyProperties(props);
        if (!p)
            continue;                                   /* not installed */
        while (!SDL_WaitProcess(p, false, &code)) {
            if (SDL_GetPathInfo(path, &info))
                progress((double)info.size);
            if (!stopped && (SDL_GetAtomicInt(&g.cancel) ||
                             (SDL_GetPathInfo(path, &info) && (double)info.size > max))) {
                stopped = 1;
                SDL_KillProcess(p, true);
            }
            SDL_Delay(30);
        }
        SDL_DestroyProcess(p);
        if (stopped)
            snprintf(err, errn, "the download stopped");
        else if (code != 0)
            snprintf(err, errn, "GitHub cannot be reached");
        return !stopped && code == 0;
    }
    return 0;
}

#endif

/* ---- the folder ------------------------------------------------------------ */

static void join(char *out, size_t n, const char *a, const char *b)
{
    snprintf(out, n, "%s/%s", a, b);
}

/* The folder `path` is in, made. */
static int parent_made(const char *path)
{
    char dir[2200];
    char *s;

    snprintf(dir, sizeof dir, "%s", path);
    s = strrchr(dir, '/');
    if (!s)
        return 0;
    *s = 0;
    return SDL_CreateDirectory(dir);
}

typedef struct names { char (*v)[256]; int n, bad; } names;

static int names_add(names *l, const char *name)
{
    void *m = realloc(l->v, (size_t)(l->n + 1) * sizeof *l->v);

    if (!m)
        return 0;
    l->v = (char (*)[256])m;
    snprintf(l->v[l->n++], sizeof *l->v, "%s", name);
    return 1;
}

static int unpack_one(const char *name, const unsigned char *data, size_t n, void *ctx)
{
    names *l = (names *)ctx;
    char path[2200];

    join(path, sizeof path, g.work, "new/");
    snprintf(path + strlen(path), sizeof path - strlen(path), "%s", name);
    if (!ez2_update_name_ok(name) || l->n >= 1000 || !parent_made(path) ||
        !SDL_SaveFile(path, data, n) || !names_add(l, name)) {
        l->bad = 1;
        return 0;
    }
#ifndef _WIN32
    /* the programs - the archive's modes, without trusting it with them */
    if (!strchr(name, '/') && !strchr(name, '.'))
        chmod(path, 0755);
#endif
    return 1;
}

/* A kept build's folder lists what is in it, so that only that is ever
 * removed: "files.txt", a name a line. */
static int kept_read(const char *dir, names *l)
{
    char path[2200], *text, *p, *e;

    join(path, sizeof path, dir, "files.txt");
    text = (char *)SDL_LoadFile(path, 0);
    if (!text)
        return 0;
    for (p = text; *p; p = e) {
        e = strchr(p, '\n');
        if (!e)
            break;
        *e++ = 0;
        if (ez2_update_name_ok(p) && !names_add(l, p))
            break;
    }
    SDL_free(text);
    return l->n > 0;
}

static int kept_write(const char *dir, const names *l)
{
    char path[2200];
    size_t len = 0;
    char *text = (char *)malloc((size_t)l->n * 257 + 1);
    int i, ok;

    if (!text)
        return 0;
    for (i = 0; i < l->n; i++)
        len += (size_t)snprintf(text + len, 258, "%s\n", l->v[i]);
    join(path, sizeof path, dir, "files.txt");
    ok = SDL_SaveFile(path, text, len);
    free(text);
    return ok;
}

/* The listed files gone, then the folders that leaves empty. */
static void drop(const char *dir, const names *l)
{
    char path[2200], *s;
    int i;

    for (i = 0; i < l->n; i++) {
        join(path, sizeof path, dir, l->v[i]);
        SDL_RemovePath(path);
        while ((s = strrchr(path, '/')) != 0 && (size_t)(s - path) > strlen(dir)) {
            *s = 0;
            if (!SDL_RemovePath(path))
                break;
        }
    }
    join(path, sizeof path, dir, "files.txt");
    SDL_RemovePath(path);
    SDL_RemovePath(dir);
}

static SDL_EnumerationResult SDLCALL find_kept(void *ctx, const char *dir, const char *name)
{
    int b = name[0] == 'b' ? atoi(name + 1) : 0;

    (void)dir;
    if (b > 0 && b != g.build && b > *(int *)ctx)
        *(int *)ctx = b;
    return SDL_ENUM_CONTINUE;
}

int ezUpdateKept(void)
{
    int b = 0;

    if (g.enabled)
        SDL_EnumerateDirectory(g.work, find_kept, &b);
    return b;
}

/* Where a name of the archive belongs: beside the program - which is the
 * running file even if somebody renamed it. */
static void place(char *out, size_t n, const char *name)
{
    if (strcmp(name, PROGRAM) == 0)
        snprintf(out, n, "%s", g.exe);
    else
        join(out, n, g.dir, name);
}

/* Every listed file of `from` into the program's folder, and what was there
 * into `ez2port/update/b<this build>`. All of it, or none. */
static int swap(const char *from, const names *l, char *err, size_t errn)
{
    char keep[1200], a[2200], b[2200], c[2200];
    char *was = (char *)calloc((size_t)l->n + 1, 1);
    names kept = { 0, 0, 0 };
    int i, ok = was != 0;

    snprintf(keep, sizeof keep, "%s/b%d", g.work, g.build);
    if (kept_read(keep, &kept))             /* a run that ended half way */
        drop(keep, &kept);
    free(kept.v);
    memset(&kept, 0, sizeof kept);
    for (i = 0; ok && i < l->n; i++)
        if (!names_add(&kept, l->v[i]))
            ok = 0;
    /* the list first: whatever happens next, it says what may be in there */
    ok = ok && SDL_CreateDirectory(keep) && kept_write(keep, &kept);
    for (i = 0; ok && i < l->n; i++) {
        SDL_PathInfo info;

        join(a, sizeof a, from, l->v[i]);
        place(b, sizeof b, l->v[i]);
        join(c, sizeof c, keep, l->v[i]);
        if (SDL_GetPathInfo(b, &info)) {
            if (!parent_made(c) || !SDL_RenamePath(b, c)) {
                ok = 0;
                break;
            }
            was[i] = 1;
        }
        if (!parent_made(b) || !SDL_RenamePath(a, b)) {
            if (was[i])
                SDL_RenamePath(c, b);
            ok = 0;
            break;
        }
    }
    if (!ok) {
        snprintf(err, errn, "a file would not be replaced (%.90s)", SDL_GetError());
        while (was && --i >= 0) {
            join(a, sizeof a, from, l->v[i]);
            place(b, sizeof b, l->v[i]);
            join(c, sizeof c, keep, l->v[i]);
            SDL_RenamePath(b, a);
            if (was[i])
                SDL_RenamePath(c, b);
        }
        drop(keep, &kept);
    }
    free(kept.v);
    free(was);
    return ok;
}

/* ---- the jobs --------------------------------------------------------------- */

static int check(void *unused)
{
    char path[1200], err[160] = "";
    size_t n = 0;
    void *text;
    ez2_update u;

    (void)unused;
    join(path, sizeof path, g.work, "latest.json");
    if (!SDL_CreateDirectory(g.work)) {
        set(EZ_UPDATE_FAILED, "cannot write to the game folder");
    } else if (!fetch(g.url, path, MAX_ANSWER, err, sizeof err)) {
        set(EZ_UPDATE_FAILED, err);
    } else {
        text = SDL_LoadFile(path, &n);
        if (!ez2_update_parse(text ? (const char *)text : "", n, ENDING,
                              g.test ? "http" : FILES, &u, err, sizeof err)) {
            set(EZ_UPDATE_FAILED, err);
        } else if (u.build <= g.build) {
            set(EZ_UPDATE_CURRENT, 0);
        } else {
            SDL_LockMutex(g.lock);
            g.found = u;
            g.info.build = u.build;
            g.info.size = u.size;
            SDL_UnlockMutex(g.lock);
            set(EZ_UPDATE_AVAILABLE, 0);
            SDL_Log("update: b%d is out", u.build);
        }
        SDL_free(text);
    }
    SDL_RemovePath(path);
    SDL_SetAtomicInt(&g.running, 0);
    return 0;
}

static int install(void *unused)
{
    char path[1200], from[1200], old[1200], err[160] = "", sum[65] = "";
    names l = { 0, 0, 0 };
    int ok, before = ezUpdateKept();
    size_t n = 0;
    void *data;

    (void)unused;
    join(path, sizeof path, g.work, "download");
    join(from, sizeof from, g.work, "new");
    ok = SDL_CreateDirectory(g.work) &&
         fetch(g.found.url, path, MAX_ARCHIVE, err, sizeof err);
    if (ok) {
        data = SDL_LoadFile(path, &n);
        if (data)
            ez2_sha256_hex(data, n, sum);
        SDL_free(data);
        if (strcmp(sum, g.found.sha256) != 0) {
            snprintf(err, sizeof err, "the download is damaged: try again");
            ok = 0;
        }
    }
    if (ok) {
        set(EZ_UPDATE_INSTALLING, 0);
        if (ez2_update_each(path, unpack_one, &l, err, sizeof err) <= 0 || l.bad) {
            if (!err[0])
                snprintf(err, sizeof err, "the release cannot be unpacked here");
            ok = 0;
        }
    }
    ok = ok && swap(from, &l, err, sizeof err);
    drop(from, &l);
    SDL_RemovePath(path);
    free(l.v);
    if (ok) {
        /* one build back is kept, not every one */
        memset(&l, 0, sizeof l);
        snprintf(old, sizeof old, "%s/b%d", g.work, before);
        if (before && kept_read(old, &l))
            drop(old, &l);
        free(l.v);
        SDL_Log("update: b%d is in place, b%d is kept", g.found.build, g.build);
    }
    set(ok ? EZ_UPDATE_INSTALLED : EZ_UPDATE_FAILED,
        SDL_GetAtomicInt(&g.cancel) ? "stopped" : err);
    SDL_SetAtomicInt(&g.running, 0);
    return 0;
}

static int back(void *unused)
{
    char from[1200], err[160] = "nothing is kept";
    names l = { 0, 0, 0 };
    int b = ezUpdateKept(), ok;

    (void)unused;
    snprintf(from, sizeof from, "%s/b%d", g.work, b);
    ok = b && kept_read(from, &l) && swap(from, &l, err, sizeof err);
    if (ok) {
        drop(from, &l);
        SDL_Log("update: b%d is back, b%d is kept", b, g.build);
    }
    free(l.v);
    set(ok ? EZ_UPDATE_INSTALLED : EZ_UPDATE_FAILED, err);
    SDL_SetAtomicInt(&g.running, 0);
    return 0;
}

static void start(int (*job)(void *), EzUpdateState s)
{
    if (!g.enabled || SDL_GetAtomicInt(&g.running))
        return;
    if (g.thread)
        SDL_WaitThread(g.thread, 0);
    SDL_SetAtomicInt(&g.cancel, 0);
    SDL_SetAtomicInt(&g.running, 1);
    set(s, 0);
    progress(0.0);
    g.thread = SDL_CreateThread(job, "update", 0);
    if (!g.thread) {
        SDL_SetAtomicInt(&g.running, 0);
        set(EZ_UPDATE_FAILED, "no thread to work on");
    }
}

void ezUpdateCheck(void)
{
    EzUpdateInfo i;

    ezUpdateGet(&i);
    if (i.state != EZ_UPDATE_AVAILABLE && i.state != EZ_UPDATE_INSTALLED)
        start(check, EZ_UPDATE_CHECKING);
}

void ezUpdateInstall(void)
{
    EzUpdateInfo i;

    ezUpdateGet(&i);
    if (i.state == EZ_UPDATE_AVAILABLE)
        start(install, EZ_UPDATE_DOWNLOADING);
}

void ezUpdateBack(void)
{
    EzUpdateInfo i;

    ezUpdateGet(&i);
    if (i.state != EZ_UPDATE_INSTALLED)
        start(back, EZ_UPDATE_INSTALLING);
}

void ezUpdateCancel(void) { SDL_SetAtomicInt(&g.cancel, 1); }

/* ---- the program itself ----------------------------------------------------- */

int ezUpdateEnabled(void) { return g.enabled; }

int ezUpdateInit(int build)
{
    /* a test's own server; it also turns a build that is no release into one */
    const char *url = getenv("EZ2_UPDATE_URL");
    char *q;

#ifndef EZ2_UPDATES
    if (!url || !url[0])
        return 0;
#endif
    if (g.lock || build <= 0 || !ezExeDir(g.dir, sizeof g.dir))
        return g.enabled;
    g.build = build;
    g.test = url && url[0];
    g.url = g.test ? url : RELEASES;
#ifdef _WIN32
    {
        WCHAR w[1024];
        DWORD n = GetModuleFileNameW(0, w, 1024);

        if (n == 0 || n >= 1024 ||
            !WideCharToMultiByte(CP_UTF8, 0, w, -1, g.exe, sizeof g.exe, 0, 0))
            return 0;
    }
#else
    {
        ssize_t n = readlink("/proc/self/exe", g.exe, sizeof g.exe - 1);

        if (n <= 0)
            return 0;
        g.exe[n] = 0;
    }
#endif
    for (q = g.exe; *q; q++)
        if (*q == '\\')
            *q = '/';
    join(g.work, sizeof g.work, g.dir, "ez2port/update");
    g.lock = SDL_CreateMutex();
    g.enabled = g.lock != 0;
    return g.enabled;
}

void ezUpdateRestart(void)
{
    SDL_Event e;

    g.restart = 1;
    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&e);
}

void ezUpdateClose(void)
{
    EzUpdateInfo i;
    int waited = 0;

    if (!g.thread)
        return;
    ezUpdateCancel();
    /* A request WinHTTP is waiting on ends with the process; files that are
     * moving are waited for. */
    while (SDL_GetAtomicInt(&g.running)) {
        ezUpdateGet(&i);
        if (waited >= 500 && i.state != EZ_UPDATE_INSTALLING) {
            SDL_DetachThread(g.thread);
            g.thread = 0;
            return;
        }
        SDL_Delay(10);
        waited += 10;
    }
    SDL_WaitThread(g.thread, 0);
    g.thread = 0;
}

void ezUpdateRestarted(char **argv)
{
    if (!g.restart)
        return;
    fflush(0);
#ifdef _WIN32
    {
        WCHAR exe[1100];
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;

        (void)argv;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        MultiByteToWideChar(CP_UTF8, 0, g.exe, -1, exe, 1100);
        /* the same command line, whatever it quotes */
        if (CreateProcessW(exe, GetCommandLineW(), 0, 0, FALSE, 0, 0, 0, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
#else
    execv(g.exe, argv);
    perror(g.exe);
#endif
}
