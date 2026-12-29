/* ez2reader - the card reader's wire, for the port.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *     ez2reader [auto | /dev/ttyACM0 | COM3] [quiet | -] [PROGRAM.bin FOLDER]
 *     ez2reader flash PORT PROGRAM.bin FOLDER
 *
 * The port runs it (`CardReader = auto` in settings.ini) and talks to it over
 * its standard input and output; the reader is an ESP32-S3 on USB that shows as
 * a serial port. It carries lines and understands none of them:
 *
 *     the reader    @NFC {"ev":"signin",..}     -> stdout  {"ev":"signin",..}
 *     the port      {"cmd":"options",..}        -> serial  @CMD {"cmd":"options",..}
 *
 * Everything else either side says (the reader's log, the port's own events) is
 * dropped. A PROGRAM OF ITS OWN because a serial port can hang for seconds in a
 * driver, and that must not be the game's thread or process. ONE FOR EACH READER:
 * `auto` takes the first one no other of these has, so two of them serve two; the
 * one that finds none is `quiet` about it. It opens the port
 * again whenever it goes away: the reader may be unplugged, or restarted. It
 * ends when its input does.
 *
 * THE READER'S OWN PROGRAM comes with the game when PROGRAM.bin is there. A
 * reader whose `hello` tells an older version than that file's is given it, once,
 * when no card is in (espflash.c). That is done by a second one of these, the
 * `flash` above, which the end of the game does not stop. One reader at a time
 * (a lock in FOLDER), and the next one only when the last has come back and said
 * the new version. While it is written FOLDER has `reader-update`, with the port:
 * a reader that was cut off says nothing, and with that note there it is
 * looked at and done again at the next start. Nothing else is ever written to:
 * the loader first reads the name of the program that is there. */
#ifndef _WIN32
#define _DEFAULT_SOURCE
#endif
#include "../ez2/thread.h"
#include "espflash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <setupapi.h>
typedef HANDLE Port;
#define NO_PORT INVALID_HANDLE_VALUE
#define nap(ms) Sleep(ms)
#else
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
typedef int Port;
#define NO_PORT (-1)
#define nap(ms) usleep((ms) * 1000)
#endif

static const char *g_want = "auto";
static int         g_quiet;
static ez2_mutex   g_lock;              /* g_port, between the two threads */
static Port        g_port = NO_PORT;
static volatile int g_ending;
static volatile int g_player;           /* somebody's card is in */

/* ---- the serial port ------------------------------------------------------- */
#ifdef _WIN32

/* The `k`-th port whose device is Espressif's (USB vendor 303A). */
static int find_port(char *out, size_t n, int k)
{
    static const GUID ports = { 0x4d36e978, 0xe325, 0x11ce,
                                { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    HDEVINFO set = SetupDiGetClassDevsA(&ports, 0, 0, DIGCF_PRESENT);
    SP_DEVINFO_DATA d;
    DWORD i;
    int found = 0;

    if (set == INVALID_HANDLE_VALUE)
        return 0;
    d.cbSize = sizeof d;
    for (i = 0; !found && SetupDiEnumDeviceInfo(set, i, &d); i++) {
        char id[512] = "", name[64] = "";
        DWORD len = sizeof name - 1;
        HKEY key;

        if (!SetupDiGetDeviceInstanceIdA(set, &d, id, sizeof id, 0) ||
            !strstr(id, "VID_303A"))
            continue;
        key = SetupDiOpenDevRegKey(set, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if (key == INVALID_HANDLE_VALUE)
            continue;
        if (RegQueryValueExA(key, "PortName", 0, 0, (BYTE *)name, &len) == ERROR_SUCCESS &&
            strncmp(name, "COM", 3) == 0 && k-- == 0)
            found = snprintf(out, n, "%s", name) < (int)n;
        RegCloseKey(key);
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}

static Port open_port(const char *name)
{
    char path[300];
    DCB dcb;
    COMMTIMEOUTS t;
    HANDLE h;

    snprintf(path, sizeof path, "\\\\.\\%s", name);
    h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE)
        return NO_PORT;
    memset(&dcb, 0, sizeof dcb);
    dcb.DCBlength = sizeof dcb;
    GetCommState(h, &dcb);
    dcb.BaudRate = 115200;
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fOutxCtsFlow = dcb.fOutxDsrFlow = dcb.fOutX = dcb.fInX = FALSE;
    /* both up: RTS alone is this chip's reset line */
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    memset(&t, 0, sizeof t);
    t.ReadIntervalTimeout = MAXDWORD;       /* what there is, at once */
    t.WriteTotalTimeoutConstant = 1000;
    if (!SetCommState(h, &dcb) || !SetCommTimeouts(h, &t)) {
        CloseHandle(h);
        return NO_PORT;
    }
    return h;
}

/* Windows does one thing at a time on this handle. A read that WAITS for the
 * reader to speak holds every write back, and the next read was always there
 * first: nothing the game said after `hello` reached the reader, and the game
 * waited with it (the owner's cabinet, 2026-12-26). So the wait is out here, and
 * only bytes that have come are read. (An overlapped handle did for the writes,
 * and its timed reads never ended under Wine.)
 * Bytes, 0 for none yet, -1 when the port is gone. */
static int read_port(Port p, char *b, int n)
{
    COMSTAT s;
    DWORD errors, got = 0;

    if (!ClearCommError(p, &errors, &s))
        return -1;
    if (s.cbInQue == 0) {
        nap(10);
        return 0;
    }
    return ReadFile(p, b, (DWORD)n, &got, 0) ? (int)got : -1;
}

static int write_port(Port p, const char *b, int n)
{
    DWORD put = 0;

    return WriteFile(p, b, (DWORD)n, &put, 0) && (int)put == n;
}

static void close_port(Port p) { CloseHandle(p); }

static void port_lines(Port p, int dtr, int rts)
{
    EscapeCommFunction(p, dtr ? SETDTR : CLRDTR);
    EscapeCommFunction(p, rts ? SETRTS : CLRRTS);   /* last: it is what sends both */
}

static double now(void)      /* not GetTickCount64: XP has none */
{
    LARGE_INTEGER t, f;

    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return (double)t.QuadPart / (double)f.QuadPart;
}

/* The lock goes to the `flash` it is started for, and with the last that has it. */
typedef HANDLE Lock;
#define NO_LOCK INVALID_HANDLE_VALUE
static Lock take_lock(const char *path)
{
    SECURITY_ATTRIBUTES sa = { sizeof sa, 0, TRUE };

    return CreateFileA(path, GENERIC_WRITE, 0, &sa, OPEN_ALWAYS, 0, 0);
}
static void drop_lock(Lock l) { CloseHandle(l); }

/* `flash` by another one of these; what it says goes where this one's does. */
static int run_flash(const char *port, const char *program, const char *folder)
{
    static char cmd[4096];
    char self[1024];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD code = 1;

    if (!GetModuleFileNameA(0, self, sizeof self))
        return 1;
    snprintf(cmd, sizeof cmd, "\"%s\" flash \"%s\" \"%s\" \"%s\" claimed", self, port, program, folder);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    SetHandleInformation(si.hStdOutput, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    SetHandleInformation(si.hStdError, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    if (!CreateProcessA(self, cmd, 0, 0, TRUE, CREATE_NO_WINDOW, 0, 0, &si, &pi))
        return 1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

#else

static int find_port(char *out, size_t n, int k)
{
    DIR *d = opendir("/sys/class/tty");
    struct dirent *e;
    int found = 0;

    while (d && !found && (e = readdir(d)) != 0) {
        char path[600], vendor[8] = "";
        FILE *f;

        if (strncmp(e->d_name, "ttyACM", 6) != 0)
            continue;
        snprintf(path, sizeof path, "/sys/class/tty/%s/device/../idVendor", e->d_name);
        f = fopen(path, "r");
        if (!f)
            continue;
        if (fgets(vendor, sizeof vendor, f) && strncmp(vendor, "303a", 4) == 0 && k-- == 0)
            found = snprintf(out, n, "/dev/%s", e->d_name) < (int)n;
        fclose(f);
    }
    if (d)
        closedir(d);
    return found;
}

static Port open_port(const char *name)
{
    struct termios t;
    int fd = open(name, O_RDWR | O_NOCTTY | O_CLOEXEC | O_NONBLOCK);

    if (fd < 0)
        return NO_PORT;
    /* another of these may have it: Windows refuses the open, this must ask */
    if (flock(fd, LOCK_EX | LOCK_NB) != 0 || tcgetattr(fd, &t) != 0) {
        close(fd);
        return NO_PORT;
    }
    cfmakeraw(&t);
    cfsetspeed(&t, B115200);
    t.c_cflag |= CLOCAL | CREAD;
    t.c_cflag &= ~(tcflag_t)HUPCL;      /* its lines are the chip's reset */
    tcsetattr(fd, TCSANOW, &t);
    return fd;
}

static int read_port(Port p, char *b, int n)
{
    struct pollfd f = { p, POLLIN, 0 };
    ssize_t got;

    if (poll(&f, 1, 50) <= 0)
        return 0;
    got = read(p, b, (size_t)n);
    return got > 0 ? (int)got : -1;
}

static int write_port(Port p, const char *b, int n)
{
    int tries = 0;

    while (n > 0) {
        struct pollfd f = { p, POLLOUT, 0 };
        ssize_t put;

        if (poll(&f, 1, 100) <= 0) {
            if (++tries == 10)
                return 0;
            continue;
        }
        put = write(p, b, (size_t)n);
        if (put <= 0)
            return 0;
        b += put;
        n -= (int)put;
    }
    return 1;
}

static void close_port(Port p) { close(p); }

static void port_lines(Port p, int dtr, int rts)
{
    int d = TIOCM_DTR, r = TIOCM_RTS;

    (void)ioctl(p, dtr ? TIOCMBIS : TIOCMBIC, &d);
    (void)ioctl(p, rts ? TIOCMBIS : TIOCMBIC, &r);
}

static double now(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

typedef int Lock;
#define NO_LOCK (-1)
static Lock take_lock(const char *path)         /* not O_CLOEXEC: `flash` keeps it */
{
    int fd = open(path, O_RDWR | O_CREAT, 0644);

    if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) != 0) {
        close(fd);
        fd = NO_LOCK;
    }
    return fd;
}
static void drop_lock(Lock l) { close(l); }

static int run_flash(const char *port, const char *program, const char *folder)
{
    extern char **environ;
    char *argv[] = { "ez2reader", "flash", (char *)port, (char *)program, (char *)folder, "claimed", 0 };
    int status = 0;
    pid_t pid;

    if (posix_spawn(&pid, "/proc/self/exe", 0, 0, argv, environ) != 0)
        return 1;
    while (waitpid(pid, &status, 0) < 0)
        ;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

#endif

/* ---- the reader's own program ------------------------------------------------ */

#define PROJECT "reader60"
enum { FLASHED = 0, FLASH_FAILED, FLASH_NOT };      /* `flash`'s exit codes */

static const char *g_program, *g_folder;
static int         g_version;           /* of g_program; 0 = there is none to give */

static unsigned char *load(const char *path, size_t *n)
{
    static unsigned char b[4 << 20];    /* the room there is for it in the reader */
    FILE *f = fopen(path, "rb");

    if (!f)
        return 0;
    *n = fread(b, 1, sizeof b, f);
    fclose(f);
    return b;
}

static void in_folder(char *out, size_t n, const char *folder, const char *name)
{
    snprintf(out, n, "%s/%s", folder, name);
}

/* The port of the reader that was being written and has not come back. */
static int note_read(const char *folder, char *port, size_t n)
{
    char path[1200];
    FILE *f;

    in_folder(path, sizeof path, folder, "reader-update");
    f = fopen(path, "r");
    if (!f)
        return 0;
    if (!fgets(port, (int)n, f))
        port[0] = 0;
    fclose(f);
    port[strcspn(port, "\r\n")] = 0;
    return 1;
}

/* The turn of the reader on `port`: the lock, and the note with its name. NO_LOCK
 * when it is another's, or no note can be kept: then nothing may be written. */
static Lock claim(const char *port, const char *folder)
{
    char path[1200], other[256];
    Lock l;
    FILE *f;
    int ok;

    in_folder(path, sizeof path, folder, "reader-update.lock");
    l = take_lock(path);
    if (l == NO_LOCK)
        return l;
    /* another one that has not come back is one too many, if it is there */
    if (note_read(folder, other, sizeof other) && strcmp(other, port) != 0) {
        Port p = open_port(other);

        if (p != NO_PORT) {
            close_port(p);
            drop_lock(l);
            return NO_LOCK;
        }
    }
    in_folder(path, sizeof path, folder, "reader-update");
    f = fopen(path, "w");
    ok = f && fprintf(f, "%s\n", port) > 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok) {
        drop_lock(l);
        return NO_LOCK;
    }
    return l;
}

/* Being written this moment: not to be opened. */
static int in_turn(const char *port)
{
    char path[1200], other[256];
    Lock l;

    if (!g_version || !note_read(g_folder, other, sizeof other) || strcmp(other, port) != 0)
        return 0;
    in_folder(path, sizeof path, g_folder, "reader-update.lock");
    l = take_lock(path);
    if (l == NO_LOCK)
        return 1;
    drop_lock(l);
    return 0;
}

/* The version in a `hello`; -1 for any other line. A reader from before there
 * were any says none. */
static int hello_version(const char *line)
{
    const char *v = strstr(line, "\"fw\":");

    if (!strstr(line, "\"ev\":\"hello\""))
        return -1;
    return v ? atoi(v + 5) : 0;
}

static int  w_read(void *c, void *b, int n) { return read_port(*(Port *)c, b, n); }
static int  w_write(void *c, const void *b, int n) { return write_port(*(Port *)c, b, n); }
static void w_lines(void *c, int dtr, int rts) { port_lines(*(Port *)c, dtr, rts); }
static void w_nap(int ms) { nap(ms); }

static void tell(int percent)           /* -1 = it did not work */
{
    static int last = -2;

    if (percent >= 0 && percent < 100)
        percent -= percent % 5;
    if (percent == last)
        return;
    last = percent;
    printf("{\"ev\":\"update\",\"pct\":%d}\n", percent);
    fflush(stdout);
}

static Port open_for(const char *name, double seconds)
{
    double end = now() + seconds;
    Port p;

    while ((p = open_port(name)) == NO_PORT && now() < end)
        nap(200);
    return p;
}

/* The reader has started again and says the version it was given. */
static int came_back(const char *name, int version)
{
    static const char hello[] = "@CMD {\"cmd\":\"hello\"}\n";
    double end = now() + 25.0, asked = 0.0;
    Port p = NO_PORT;
    char line[512], b[256];
    size_t n = 0;
    int ok = 0;

    while (!ok && now() < end) {
        int got, i;

        if (p == NO_PORT && (p = open_port(name)) == NO_PORT) {
            nap(200);
            continue;
        }
        if (now() - asked > 1.0) {
            asked = now();
            (void)write_port(p, hello, (int)sizeof hello - 1);
        }
        got = read_port(p, b, sizeof b);
        if (got < 0) {
            close_port(p);
            p = NO_PORT;
            nap(200);
            continue;
        }
        for (i = 0; i < got; i++) {
            if (b[i] != '\n') {
                if (n < sizeof line - 1)
                    line[n++] = b[i];
                continue;
            }
            line[n] = 0;
            n = 0;
            if (strncmp(line, "@NFC {", 6) == 0 && hello_version(line) == version)
                ok = 1;
        }
    }
    if (p != NO_PORT)
        close_port(p);
    return ok;
}

static int flash(const char *port, const char *program, const char *folder, int claimed)
{
    static const char wait[] = "@CMD {\"cmd\":\"status\",\"text\":\"UPDATING\"}\n";
    char path[1200];
    const char *why = "it cannot be read";
    esp_wire w = { 0, w_read, w_write, w_lines, w_nap, now, tell };
    unsigned char *image;
    size_t n = 0;
    int version, tries, r = ESP_SILENT;
    Port p;

#ifndef _WIN32
    signal(SIGPIPE, SIG_IGN);           /* the game may end meanwhile: this goes on */
    signal(SIGTERM, SIG_IGN);
    signal(SIGHUP, SIG_IGN);
    signal(SIGINT, SIG_IGN);
#endif
    image = load(program, &n);
    version = image ? esp_image_version(image, n, PROJECT, &why) : 0;
    if (!version) {
        fprintf(stderr, "ez2reader: %s: %s\n", program, why);
        return FLASH_NOT;
    }
    if (!claimed && claim(port, folder) == NO_LOCK) {
        fprintf(stderr, "ez2reader: another reader is being updated, or %s cannot be written\n", folder);
        return FLASH_NOT;
    }
    in_folder(path, sizeof path, folder, "reader-update");
    p = open_for(port, 3.0);
    if (p == NO_PORT)
        return FLASH_FAILED;
    fprintf(stderr, "ez2reader: the reader on %s gets version %d\n", port, version);
    (void)write_port(p, wait, (int)sizeof wait - 1);
    nap(300);
    tell(0);
    for (tries = 0; tries < 3 && r != ESP_OK_ && r != ESP_STRANGER; tries++) {
        if (tries) {                    /* it may be another handle's by now */
            close_port(p);
            nap(1000);
            p = open_for(port, 10.0);
            if (p == NO_PORT)
                break;
        }
        w.ctx = &p;
        r = esp_write(&w, image, n, PROJECT);
        fprintf(stderr, "ez2reader: %s\n", r == ESP_OK_ ? "written and checked"
                : r == ESP_SILENT ? "the chip's loader does not answer"
                : r == ESP_STRANGER ? "not this reader's program on it: left alone" : "the writing stopped");
    }
    if (p != NO_PORT)
        close_port(p);
    if (r == ESP_STRANGER) {
        remove(path);
        tell(-1);
        return FLASH_NOT;
    }
    if (r == ESP_OK_ && came_back(port, version)) {
        remove(path);
        tell(100);
        fprintf(stderr, "ez2reader: the reader on %s has version %d\n", port, version);
        return FLASHED;
    }
    tell(-1);
    fprintf(stderr, "ez2reader: the reader on %s has not come back - again at the next start\n", port);
    return FLASH_FAILED;
}

/* Lets go of the port, and has it done. 0 when it is not this one's turn. */
static int update(const char *name)
{
    Lock l = claim(name, g_folder);

    if (l == NO_LOCK)
        return 0;
    ez2_mutex_lock(&g_lock);
    close_port(g_port);
    g_port = NO_PORT;
    ez2_mutex_unlock(&g_lock);
    (void)run_flash(name, g_program, g_folder);
    drop_lock(l);
    return 1;
}

/* ---- the two ways ----------------------------------------------------------- */

/* The one thread that opens, reads and closes the port. */
static int from_reader(void *arg)
{
    /* The reader keeps its player until told: one it held from before this
     * began is nobody the game knows, so it starts with none, like the game.
     * `hello` has it say which side of the cabinet it is on. */
    static const char hello[] = "@CMD {\"cmd\":\"signout\"}\n"
                                "@CMD {\"cmd\":\"hello\"}\n"
                                "@CMD {\"cmd\":\"status\",\"text\":\"HOST CONNECTED\"}\n";
    static char line[4096];
    static char name[256];
    size_t n = 0;
    int said = 0, greeted = 0, due = 0, tried = 0;
    double since = 0.0, next = 0.0;

    (void)arg;
    while (!g_ending) {
        char b[256], note[256];
        int got, i;

        if (g_port == NO_PORT) {
            Port p = NO_PORT;
            int k = 0;

            if (strcmp(g_want, "auto") != 0) {
                snprintf(name, sizeof name, "%s", g_want);
                p = in_turn(name) ? NO_PORT : open_port(name);
            } else {
                while (p == NO_PORT && find_port(name, sizeof name, k++))
                    p = in_turn(name) ? NO_PORT : open_port(name);
            }
            if (p == NO_PORT) {
                if (!said++ && !g_quiet)
                    fprintf(stderr, "ez2reader: no card reader yet (%s) - still looking\n", g_want);
                nap(1000);
                continue;
            }
            fprintf(stderr, "ez2reader: card reader on %s\n", name);
            said = 0;
            n = 0;
            greeted = due = 0;
            since = now();
            ez2_mutex_lock(&g_lock);
            g_port = p;
            (void)write_port(p, hello, (int)sizeof hello - 1);
            ez2_mutex_unlock(&g_lock);
        }
        got = read_port(g_port, b, sizeof b);
        if (got < 0) {
            ez2_mutex_lock(&g_lock);
            close_port(g_port);
            g_port = NO_PORT;
            ez2_mutex_unlock(&g_lock);
            fprintf(stderr, "ez2reader: the card reader went away\n");
            nap(500);
            continue;
        }
        /* it says nothing, and one was cut off: this may be it */
        if (!greeted && !due && g_version && now() - since > 6.0 && note_read(g_folder, note, sizeof note))
            due = 1;
        if (due && !tried && !g_player && now() > next) {
            next = now() + 1.0;
            if (update(name)) {
                tried = 1;
                continue;
            }
        }
        for (i = 0; i < got; i++) {
            if (b[i] != '\n') {
                if (n < sizeof line - 1)
                    line[n++] = b[i];
                continue;
            }
            line[n] = 0;
            if (n && line[n - 1] == '\r')
                line[n - 1] = 0;
            n = 0;
            if (strncmp(line, "@NFC {", 6) == 0) {
                const int version = hello_version(line);

                puts(line + 5);
                fflush(stdout);
                if (version >= 0) {
                    greeted = 1;
                    due = version < g_version;
                }
                if (strstr(line, "\"ev\":\"signin\""))
                    g_player = 1;
                else if (strstr(line, "\"ev\":\"signout\""))
                    g_player = 0;
            }
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    static char in[4096], out[4200];
    ez2_thread t;

    if (argc > 4 && strcmp(argv[1], "flash") == 0)
        return flash(argv[2], argv[3], argv[4], argc > 5);
    if (argc > 1 && argv[1][0])
        g_want = argv[1];
    g_quiet = argc > 2 && strcmp(argv[2], "quiet") == 0;
    if (argc > 4) {
        const char *why = "it cannot be read";
        size_t n = 0;
        unsigned char *image = load(argv[3], &n);

        g_program = argv[3];
        g_folder = argv[4];
        g_version = image ? esp_image_version(image, n, PROJECT, &why) : 0;
        if (!g_version)
            fprintf(stderr, "ez2reader: %s: %s\n", g_program, why);
    }
    if (ez2_mutex_init(&g_lock) != 0 || ez2_thread_start(&t, from_reader, 0) != 0)
        return 1;
    while (fgets(in, sizeof in, stdin)) {
        if (strncmp(in, "{\"cmd\":", 7) != 0)
            continue;
        if (strstr(in, "\"cmd\":\"signout\""))
            g_player = 0;
        snprintf(out, sizeof out, "@CMD %s", in);
        ez2_mutex_lock(&g_lock);
        if (g_port != NO_PORT)
            (void)write_port(g_port, out, (int)strlen(out));
        ez2_mutex_unlock(&g_lock);
    }
    g_ending = 1;
    ez2_thread_join(&t);
    return 0;
}
