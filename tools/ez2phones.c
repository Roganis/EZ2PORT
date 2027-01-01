/* ez2phones - what the phone app asks the cabinet, over the network it is on.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The game runs it when settings.ini says `Phones = on`, and tells it on its standard
 * input what is being played; the end of that input is its own. ez2/phoneapi.h has the
 * answers and what they never hold. Here is the network, and nothing else:
 *
 * What a player sets on their phone goes the other way, a line on the standard output that
 * the game reads as it does a card reader's.
 *
 *   TCP 5739   HTTP/1.1, GET only, one request a connection
 *   UDP 5739   "EZ2PORT?" is answered with "EZ2PORT 1 5739", so the app finds the game
 *
 * APART FROM THE GAME: whatever a phone sends, a song goes on. It asks for a lower place
 * than the game's at the processor, holds CONNS phones at most and none of them for more
 * than GIVE_UP_MS, and reads files only when it is asked something.
 *
 * FOR THE ROOM, NOT THE INTERNET: an address that is not a local network's is not answered,
 * nor a request by name instead of by address - which is how a web page somewhere would
 * have a phone's browser ask it.
 *
 *   ez2phones --root DIR --exe FILE --config DIR [--songs DIR] [--text DIR] [--lang L]
 *             [--build TEXT] [--port N]
 */
#ifdef _WIN32
#define _CRT_RAND_S
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
typedef SOCKET sock;
#define BAD INVALID_SOCKET
#define sock_close closesocket
#define WAITS (WSAGetLastError() == WSAEWOULDBLOCK)
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock;
#define BAD (-1)
#define sock_close close
#define WAITS (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
#endif

#include "../ez2/cfgdir.h"
#include "../ez2/phoneapi.h"
#include "../ez2/savefile.h"
#include "../ez2/textspec.h"
#include "../ez2/thread.h"
#include "../ez2/usersongs.h"
#include "../ez2/vfs.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CONNS 24
#define GIVE_UP_MS 10000.0

typedef struct Conn {
    sock   s;
    double since;
    char   in[2048];
    size_t n;
    char  *out;                         /* 0 while the request is still coming */
    size_t out_n, sent;
} Conn;

static Conn          g_conn[CONNS];
static ez2_phoneapi *g_api;
static ez2_mutex     g_mu;
static char         *g_heard[64];       /* the game's lines, for the other thread */
static int           g_nheard;
static int           g_over;

/* ---- the game ------------------------------------------------------------- */

static int hear(void *arg)
{
    static char line[8192];

    (void)arg;
    while (fgets(line, sizeof line, stdin)) {
        char *c;

        if ((strncmp(line, "{\"ev\":\"live\"", 12) != 0 && strncmp(line, "{\"ev\":\"kept\"", 12) != 0) || !(c = (char *)malloc(strlen(line) + 1)))
            continue;
        strcpy(c, line);
        ez2_mutex_lock(&g_mu);
        if (g_nheard < (int)(sizeof g_heard / sizeof g_heard[0])) {
            g_heard[g_nheard++] = c;
            c = 0;
        }
        ez2_mutex_unlock(&g_mu);
        free(c);
    }
    ez2_mutex_lock(&g_mu);
    g_over = 1;
    ez2_mutex_unlock(&g_mu);
    return 0;
}

static int take_heard(void)
{
    char *of[64];
    int i, n, over;

    ez2_mutex_lock(&g_mu);
    n = g_nheard;
    memcpy(of, g_heard, (size_t)n * sizeof of[0]);
    g_nheard = 0;
    over = g_over;
    ez2_mutex_unlock(&g_mu);
    for (i = 0; i < n; i++) {
        ez2_phoneapi_hear(g_api, of[i], (long long)time(0));
        free(of[i]);
    }
    return !over;
}

/* ---- the sockets ------------------------------------------------------------ */

static int no_wait(sock s)
{
#ifdef _WIN32
    u_long on = 1;
    return ioctlsocket(s, FIONBIO, &on) == 0;
#else
    const int f = fcntl(s, F_GETFL, 0);
    return f >= 0 && fcntl(s, F_SETFL, f | O_NONBLOCK) == 0 && fcntl(s, F_SETFD, FD_CLOEXEC) == 0;
#endif
}

static sock listen_on(int kind, int port)
{
    struct sockaddr_in a;
    sock s = socket(AF_INET, kind, 0);
    int on = 1;

    if (s == BAD)
        return BAD;
    /* On Windows the same word would let another program take the port too. */
#ifdef _WIN32
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&on, sizeof on);
#else
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof on);
#endif
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((unsigned short)port);
    if (bind(s, (struct sockaddr *)&a, sizeof a) != 0 || (kind == SOCK_STREAM && listen(s, 16) != 0) || !no_wait(s)) {
        sock_close(s);
        return BAD;
    }
    return s;
}

/* This machine, a home's or a shop's network, one made by a phone. */
static int is_local(const struct sockaddr_in *a)
{
    const unsigned long ip = ntohl(a->sin_addr.s_addr);

    return ip >> 24 == 127 || ip >> 24 == 10 || ip >> 20 == 0xac1 || ip >> 16 == 0xc0a8 || ip >> 16 == 0xa9fe ||
           ip >> 22 == (100ul << 24 | 64ul << 16) >> 22;
}

static void done(Conn *c)
{
    sock_close(c->s);
    free(c->out);
    memset(c, 0, sizeof *c);
    c->s = BAD;
}

static void reply(Conn *c, int status, const char *type, const char *body, size_t n)
{
    const char *say = status == 200 ? "OK" : status == 400 ? "Bad Request" : status == 404 ? "Not Found"
                    : status == 405 ? "Method Not Allowed" : "Error";
    char head[512];
    int h = snprintf(head, sizeof head,
                     "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\nConnection: close\r\n"
                     "Cache-Control: %s\r\nX-Content-Type-Options: nosniff\r\n\r\n",
                     status, say, type, (unsigned long)n,
                     strncmp(type, "image/", 6) == 0 ? "private, max-age=86400" : "no-store");

    c->out = (char *)malloc((size_t)h + n);
    if (!c->out) {
        done(c);
        return;
    }
    memcpy(c->out, head, (size_t)h);
    if (n)
        memcpy(c->out + h, body, n);
    c->out_n = (size_t)h + n;
}

/* `Host:` is an address, or nothing was said. */
static int by_address(const char *in)
{
    const char *p;

    for (p = in; (p = strchr(p, '\n')) != 0;) {
        static const char kHost[] = "host:";
        int k;

        p++;
        for (k = 0; kHost[k] && tolower((unsigned char)p[k]) == kHost[k]; k++)
            ;
        if (kHost[k])
            continue;
        p += k;
        p += strspn(p, " \t");
        if (strncmp(p, "localhost", 9) == 0)
            p += 9;
        p += strspn(p, "0123456789.:");
        return *p == '\r' || *p == '\n' || *p == ' ';
    }
    return 1;
}

/* The request is whole: its first line is all that counts. */
static void answer(Conn *c)
{
    ez2_phonereply r;
    char line[1400], *target, *end;

    if (strncmp(c->in, "GET ", 4) != 0) {
        reply(c, 405, "text/plain", "", 0);
        return;
    }
    target = c->in + 4;
    end = strpbrk(target, " \r\n");
    if (!end || *end != ' ' || target[0] != '/' || !by_address(c->in)) {
        reply(c, 400, "text/plain", "", 0);
        return;
    }
    *end = 0;
    ez2_phoneapi_ask(g_api, target, (long long)time(0), &r);
    while (ez2_phoneapi_tell(g_api, line, sizeof line))
        fputs(line, stdout);
    fflush(stdout);
    reply(c, r.status, r.type, r.body, r.n);
    free(r.body);
}

static void serve(Conn *c, int can_read, int can_write, double now)
{
    if (now - c->since > GIVE_UP_MS) {
        done(c);
        return;
    }
    if (!c->out && can_read) {
        const int got = (int)recv(c->s, c->in + c->n, (int)(sizeof c->in - 1 - c->n), 0);

        if (got <= 0) {
            if (got == 0 || !WAITS)
                done(c);
            return;
        }
        c->n += (size_t)got;
        c->in[c->n] = 0;
        if (strlen(c->in) != c->n || (c->n == sizeof c->in - 1 && !strstr(c->in, "\r\n\r\n")))
            reply(c, 400, "text/plain", "", 0);
        else if (strstr(c->in, "\r\n\r\n"))
            answer(c);
        can_write = c->out != 0;
    }
    if (c->out && can_write) {
        const size_t left = c->out_n - c->sent;
#ifdef MSG_NOSIGNAL
        const int flags = MSG_NOSIGNAL;
#else
        const int flags = 0;
#endif
        const int put = (int)send(c->s, c->out + c->sent, (int)(left > 65536 ? 65536 : left), flags);

        if (put < 0 && !WAITS) {
            done(c);
            return;
        }
        c->sent += put > 0 ? (size_t)put : 0;
        if (c->sent == c->out_n) {
            /* whoever sends on after the request would have the answer's end cut off */
#ifdef _WIN32
            shutdown(c->s, SD_SEND);
#else
            shutdown(c->s, SHUT_WR);
#endif
            done(c);
        }
    }
}

static void accept_one(sock l, double now)
{
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    sock s = accept(l, (struct sockaddr *)&a, &n);
    int i;

    if (s == BAD)
        return;
    for (i = 0; i < CONNS && g_conn[i].s != BAD; i++)
        ;
    if (i == CONNS || !is_local(&a) || !no_wait(s)) {
        sock_close(s);
        return;
    }
    g_conn[i].s = s;
    g_conn[i].since = now;
}

static void found(sock u, int port)
{
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    char b[64];
    const int got = (int)recvfrom(u, b, sizeof b, 0, (struct sockaddr *)&a, &n);

    if (got == 8 && memcmp(b, "EZ2PORT?", 8) == 0 && is_local(&a)) {
        const int k = snprintf(b, sizeof b, "EZ2PORT %d %d", EZ2_PHONE_PROTO, port);

        (void)sendto(u, b, k, 0, (struct sockaddr *)&a, n);
    }
}

/* Where the phones find it, for the log - and to be typed when they do not. */
static void say_where(int port)
{
    int any = 0;
#ifdef _WIN32
    ULONG n = 64 * 1024;
    IP_ADAPTER_ADDRESSES *all = (IP_ADAPTER_ADDRESSES *)malloc(n), *i;

    if (all && GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                    0, all, &n) == NO_ERROR)
        for (i = all; i; i = i->Next) {
            const struct sockaddr_in *a = i->FirstUnicastAddress && i->OperStatus == IfOperStatusUp
                ? (const struct sockaddr_in *)i->FirstUnicastAddress->Address.lpSockaddr : 0;
#else
    struct ifaddrs *all = 0, *i;

    if (getifaddrs(&all) == 0)
        for (i = all; i; i = i->ifa_next) {
            const struct sockaddr_in *a = i->ifa_addr && i->ifa_addr->sa_family == AF_INET
                ? (const struct sockaddr_in *)i->ifa_addr : 0;
#endif
            char ip[32] = "";

            if (!a || ntohl(a->sin_addr.s_addr) >> 24 == 127 || !is_local(a) ||
                !inet_ntop(AF_INET, (void *)&a->sin_addr, ip, sizeof ip))
                continue;
            printf("phones: %s port %d\n", ip, port);
            any = 1;
        }
#ifdef _WIN32
    free(all);
#else
    if (all)
        freeifaddrs(all);
#endif
    if (!any)
        printf("phones: port %d, and this machine is on no network yet\n", port);
    fflush(stdout);
}

/* ---- the machine's secret --------------------------------------------------- */

static void secret(char out[33])
{
    char path[2048];
    unsigned char b[16];
    FILE *f;
    int i;

    out[0] = 0;
    if (ez2_cfgfile("phones.key", path, sizeof path) && (f = fopen(path, "rb")) != 0) {
        const size_t n = fread(out, 1, 32, f);

        fclose(f);
        out[n] = 0;
        if (n == 32 && strspn(out, "0123456789abcdef") == 32)
            return;
    }
#ifdef _WIN32
    for (i = 0; i < 16; i += 4) {
        unsigned v;

        if (rand_s(&v) != 0)
            exit(1);
        memcpy(b + i, &v, 4);
    }
#else
    f = fopen("/dev/urandom", "rb");
    if (!f || fread(b, 1, 16, f) != 16)
        exit(1);
    fclose(f);
#endif
    for (i = 0; i < 16; i++)
        snprintf(out + 2 * i, 3, "%02x", b[i]);
    if (ez2_cfgfile("phones.key", path, sizeof path)) {
        ez2_vfs_makedirs(path);
        ez2_savefile_write(path, out, 32);
    }
}

int main(int argc, char **argv)
{
    const char *root = "", *exe = "", *songs = "", *text = "", *lang = "", *build = "";
    char key[33], index[2048];
    int port = EZ2_PHONE_PORT, i, tries;
    ez2_thread ear;
    sock l = BAD, u = BAD;

    for (i = 1; i + 1 < argc; i += 2) {
        const char *k = argv[i], *v = argv[i + 1];

        if (strcmp(k, "--root") == 0) root = v;
        else if (strcmp(k, "--exe") == 0) exe = v;
        else if (strcmp(k, "--config") == 0) ez2_cfgdir_set(v);
        else if (strcmp(k, "--songs") == 0) songs = v;
        else if (strcmp(k, "--text") == 0) text = v;
        else if (strcmp(k, "--lang") == 0) lang = v;
        else if (strcmp(k, "--build") == 0) build = v;
        else if (strcmp(k, "--port") == 0) port = atoi(v);
        else break;
    }
    if (i < argc || argc < 2 || port < 1 || port > 65535) {
        fprintf(stderr, "ez2phones is run by the game: Phones = on in settings.ini\n");
        return 2;
    }
#ifdef _WIN32
    {
        WSADATA w;

        if (WSAStartup(MAKEWORD(2, 2), &w) != 0)
            return 1;
        SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    }
#else
    signal(SIGPIPE, SIG_IGN);
    if (nice(10) == -1)
        errno = 0;
#endif
    if (text[0])
        ez2_textspec_load(text, lang);
    if (songs[0]) {
        ez2_usersongs_set_root(songs);
        if (ez2_cfgfile("songs.cache", index, sizeof index))
            ez2_usersongs_read_index(index);
    }
    secret(key);
    for (i = 0; i < CONNS; i++)
        g_conn[i].s = BAD;
    g_api = ez2_phoneapi_open(root, exe, build, key);
    if (!g_api || ez2_mutex_init(&g_mu) != 0 || ez2_thread_start(&ear, hear, 0) != 0)
        return 1;
    /* the game before this one may still be on its way out */
    for (tries = 0; tries < 20 && take_heard(); tries++) {
        struct timeval nap = { 0, 250000 };

        if (l == BAD)
            l = listen_on(SOCK_STREAM, port);
        if (u == BAD)
            u = listen_on(SOCK_DGRAM, port);
        if (l != BAD && u != BAD)
            break;
#ifdef _WIN32
        (void)nap;
        Sleep(250);
#else
        select(0, 0, 0, 0, &nap);
#endif
    }
    if (l == BAD) {
        printf("phones: port %d is taken - no phone is answered\n", port);
        return 1;
    }
    say_where(port);
    while (take_heard()) {
        struct timeval wait = { 0, 250000 };    /* the game's lines are looked at so often */
        fd_set rd, wr;
        sock top = l;
        double now;

        FD_ZERO(&rd);
        FD_ZERO(&wr);
        FD_SET(l, &rd);
        if (u != BAD) {
            FD_SET(u, &rd);
            top = u > top ? u : top;
        }
        for (i = 0; i < CONNS; i++) {
            if (g_conn[i].s == BAD)
                continue;
            if (g_conn[i].out)
                FD_SET(g_conn[i].s, &wr);
            else
                FD_SET(g_conn[i].s, &rd);
            top = g_conn[i].s > top ? g_conn[i].s : top;
        }
        if (select((int)top + 1, &rd, &wr, 0, &wait) < 0) {
            FD_ZERO(&rd);
            FD_ZERO(&wr);
        }
        now = ez2_now_ms();
        for (i = 0; i < CONNS; i++)
            if (g_conn[i].s != BAD)
                serve(&g_conn[i], FD_ISSET(g_conn[i].s, &rd), FD_ISSET(g_conn[i].s, &wr), now);
        if (FD_ISSET(l, &rd))
            accept_one(l, now);
        if (u != BAD && FD_ISSET(u, &rd))
            found(u, port);
    }
    /* the game is gone, and what is still open with it */
    return 0;
}
