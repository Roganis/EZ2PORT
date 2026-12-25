/* ez2reader - the card reader's wire, for the port.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *     ez2reader [auto | /dev/ttyACM0 | COM3]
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
 * driver, and that must not be the game's thread or process. It opens the port
 * again whenever it goes away: the reader may be unplugged, or restarted. It
 * ends when its input does. */
#ifndef _WIN32
#define _DEFAULT_SOURCE
#endif
#include "../ez2/thread.h"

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
#include <termios.h>
#include <unistd.h>
typedef int Port;
#define NO_PORT (-1)
#define nap(ms) usleep((ms) * 1000)
#endif

static const char *g_want = "auto";
static ez2_mutex   g_lock;              /* g_port, between the two threads */
static Port        g_port = NO_PORT;
static volatile int g_ending;

/* ---- the serial port ------------------------------------------------------- */
#ifdef _WIN32

/* The first port whose device is Espressif's (USB vendor 303A). */
static int find_port(char *out, size_t n)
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
        HKEY k;

        if (!SetupDiGetDeviceInstanceIdA(set, &d, id, sizeof id, 0) ||
            !strstr(id, "VID_303A"))
            continue;
        k = SetupDiOpenDevRegKey(set, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if (k == INVALID_HANDLE_VALUE)
            continue;
        if (RegQueryValueExA(k, "PortName", 0, 0, (BYTE *)name, &len) == ERROR_SUCCESS &&
            strncmp(name, "COM", 3) == 0)
            found = snprintf(out, n, "%s", name) < (int)n;
        RegCloseKey(k);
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
    /* a read returns with what there is, or nothing after 50 ms: reads and
     * writes on one handle take turns, and a write must get one */
    t.ReadIntervalTimeout = MAXDWORD;
    t.ReadTotalTimeoutMultiplier = MAXDWORD;
    t.ReadTotalTimeoutConstant = 50;
    t.WriteTotalTimeoutConstant = 1000;
    if (!SetCommState(h, &dcb) || !SetCommTimeouts(h, &t)) {
        CloseHandle(h);
        return NO_PORT;
    }
    return h;
}

/* bytes, 0 for none yet, -1 when the port is gone */
static int read_port(Port p, char *b, int n)
{
    DWORD got = 0;

    return ReadFile(p, b, (DWORD)n, &got, 0) ? (int)got : -1;
}

static int write_port(Port p, const char *b, int n)
{
    DWORD put = 0;

    return WriteFile(p, b, (DWORD)n, &put, 0) && (int)put == n;
}

static void close_port(Port p) { CloseHandle(p); }

#else

static int find_port(char *out, size_t n)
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
        if (fgets(vendor, sizeof vendor, f) && strncmp(vendor, "303a", 4) == 0)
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
    if (tcgetattr(fd, &t) != 0) {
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

#endif

/* ---- the two ways ----------------------------------------------------------- */

/* The one thread that opens, reads and closes the port. */
static int from_reader(void *arg)
{
    /* The reader keeps its player until told: one it held from before this
     * began is nobody the game knows, so it starts with none, like the game. */
    static const char hello[] = "@CMD {\"cmd\":\"signout\"}\n"
                                "@CMD {\"cmd\":\"status\",\"text\":\"HOST CONNECTED\"}\n";
    static char line[4096];
    size_t n = 0;
    int said = 0;

    (void)arg;
    while (!g_ending) {
        char name[256], b[256];
        int got, i;

        if (g_port == NO_PORT) {
            Port p = NO_PORT;

            if (strcmp(g_want, "auto") != 0)
                snprintf(name, sizeof name, "%s", g_want);
            if (strcmp(g_want, "auto") != 0 || find_port(name, sizeof name))
                p = open_port(name);
            if (p == NO_PORT) {
                if (!said++)
                    fprintf(stderr, "ez2reader: no card reader yet (%s) - still looking\n", g_want);
                nap(1000);
                continue;
            }
            fprintf(stderr, "ez2reader: card reader on %s\n", name);
            said = 0;
            n = 0;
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
                puts(line + 5);
                fflush(stdout);
            }
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    static char in[4096], out[4200];
    ez2_thread t;

    if (argc > 1 && argv[1][0])
        g_want = argv[1];
    if (ez2_mutex_init(&g_lock) != 0 || ez2_thread_start(&t, from_reader, 0) != 0)
        return 1;
    while (fgets(in, sizeof in, stdin)) {
        if (strncmp(in, "{\"cmd\":", 7) != 0)
            continue;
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
