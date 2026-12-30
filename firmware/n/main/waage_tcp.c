#include "waage_tcp.h"

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#define VERBINDEN_MS 4000
#define SENDEN_MS 5000                // so lange darf die Gegenseite nichts abnehmen
#define WARTEN_MS 50
#define JE_RUNDE 2048                 // mehr liest eine Runde nicht: Eine Flut hält weder den Takt noch andere Aufgaben auf

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

// 1 = bereit, 0 = noch nicht, −1 = kaputt
static int warten(int fd, bool schreiben, bool *lesbar, int ms)
{
    fd_set r, s;
    FD_ZERO(&r);
    FD_ZERO(&s);
    if (lesbar) FD_SET(fd, &r);
    if (schreiben) FD_SET(fd, &s);
    struct timeval t = {.tv_usec = ms * 1000};
    const int n = select(fd + 1, &r, &s, NULL, &t);
    if (n < 0) return errno == EINTR ? 0 : -1;
    if (lesbar) *lesbar = n > 0 && FD_ISSET(fd, &r);
    return n > 0 && FD_ISSET(fd, &s);
}

static const char *lauf(int fd, nww_t *w, const uint8_t ip[4], uint16_t port, const wtcp_umfeld_t *u)
{
    if (fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK) < 0) return "nicht_erreichbar";
    const int eins = 1;
    (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &eins, sizeof eins);
#ifdef SO_NOSIGPIPE
    (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &eins, sizeof eins);
#endif
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port)};
    memcpy(&a.sin_addr, ip, 4);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) < 0) {
        if (errno != EINPROGRESS) return "nicht_erreichbar";
        const int64_t ab = u->uhr(u->ctx);
        for (;;) {
            if (!u->takt(u->ctx)) return NULL;
            const int b = warten(fd, true, NULL, WARTEN_MS);
            if (b < 0 || (!b && u->uhr(u->ctx) - ab >= VERBINDEN_MS)) return "nicht_erreichbar";
            if (b) break;
        }
        int f = 0;
        socklen_t n = sizeof f;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &f, &n) < 0 || f) return "nicht_erreichbar";
    }
    char host[24];
    snprintf(host, sizeof host, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    int64_t raus = u->uhr(u->ctx);    // zuletzt ging etwas hinaus oder es stand nichts an
    nww_verbunden(w, raus, host);
    for (;;) {
        if (!u->takt(u->ctx)) return NULL;
        if (!nww_takt(w, u->uhr(u->ctx))) return w->fehler;
        bool lesbar = false;
        const int b = warten(fd, w->aus_n > 0, &lesbar, WARTEN_MS);
        if (b < 0) return "getrennt";
        const int64_t ms = u->uhr(u->ctx);
        if (b) {
            const ssize_t n = send(fd, w->aus, w->aus_n, MSG_NOSIGNAL);
            if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) return "getrennt";
            if (n > 0) {
                nww_gesendet(w, (size_t)n);
                raus = ms;
            }
        }
        if (!w->aus_n) raus = ms;
        else if (ms - raus >= SENDEN_MS) return "antwortet_nicht";
        for (int da = 0; lesbar && da < JE_RUNDE;) {
            uint8_t p[256];
            const ssize_t n = recv(fd, p, sizeof p, 0);
            if (n == 0) return "getrennt";
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) break;
                return "getrennt";
            }
            if (!nww_rein(w, ms, p, (size_t)n)) return w->fehler;
            da += (int)n;
        }
    }
}

const char *wtcp_lauf(nww_t *w, const uint8_t ip[4], uint16_t port, const wtcp_umfeld_t *u)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return "nicht_erreichbar";
    const char *grund = lauf(fd, w, ip, port, u);
    close(fd);
    nww_getrennt(w);
    return grund;
}

void wtcp_abruf_ende(wtcp_abruf_t *a)
{
    if (a->laeuft) close(a->fd);
    a->laeuft = false;
}

static bool anfangen(wtcp_abruf_t *a, const uint8_t ip[4], uint16_t port, int64_t ms, char *puffer, size_t max)
{
    wtcp_abruf_ende(a);
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    struct sockaddr_in z = {.sin_family = AF_INET, .sin_port = htons(port)};
    memcpy(&z.sin_addr, ip, 4);
#ifdef SO_NOSIGPIPE
    const int eins = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &eins, sizeof eins);
#endif
    if (fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK) < 0 || (connect(fd, (struct sockaddr *)&z, sizeof z) < 0 && errno != EINPROGRESS)) {
        close(fd);
        return false;
    }
    *a = (wtcp_abruf_t){.laeuft = true, .fd = fd, .ab = ms, .puffer = puffer, .max = max};
    puffer[0] = 0;
    return true;
}

bool wtcp_abruf_start(wtcp_abruf_t *a, const uint8_t ip[4], uint16_t port, int64_t ms, char *puffer, size_t max)
{
    if (!anfangen(a, ip, port, ms, puffer, max)) return false;
    a->frage_n = (size_t)snprintf(a->frage, sizeof a->frage, "GET /stand HTTP/1.1\r\nHost: %u.%u.%u.%u\r\nConnection: close\r\n\r\n", ip[0], ip[1], ip[2], ip[3]);
    return true;
}

bool wtcp_name_start(wtcp_abruf_t *a, const uint8_t ip[4], uint16_t port, int64_t ms, const char *name, char *puffer, size_t max)
{
    if (strlen(name) >= NWW_GERAETENAME + 1 || !anfangen(a, ip, port, ms, puffer, max)) return false;
    a->frage_n = (size_t)snprintf(a->frage, sizeof a->frage, "POST /name HTTP/1.1\r\nHost: %u.%u.%u.%u\r\nConnection: close\r\nContent-Length: %u\r\n\r\n%s",
                                  ip[0], ip[1], ip[2], ip[3], (unsigned)strlen(name), name);
    return true;
}

bool wtcp_antwort_ok(const char *puffer) { return !strncmp(puffer, "HTTP/1.1 200", 12); }

// Die Waage lässt die Verbindung offen, das Ende sagt Content-Length
static bool vollstaendig(const wtcp_abruf_t *a)
{
    const char *k = strstr(a->puffer, "\r\n\r\n"), *l = strstr(a->puffer, "Content-Length:");
    return k && l && l < k && a->n - (size_t)(k + 4 - a->puffer) >= strtoul(l + 15, NULL, 10);
}

static int schluss(wtcp_abruf_t *a, int ergebnis)
{
    wtcp_abruf_ende(a);
    return ergebnis;
}

int wtcp_abruf_schritt(wtcp_abruf_t *a, int64_t ms)
{
    if (!a->laeuft) return -1;
    if (ms - a->ab >= WTCP_ABRUF_MS) return schluss(a, -1);
    if (!a->steht) {
        const int b = warten(a->fd, true, NULL, 0);
        if (b <= 0) return b ? schluss(a, -1) : 0;
        int f = 0;
        socklen_t n = sizeof f;
        if (getsockopt(a->fd, SOL_SOCKET, SO_ERROR, &f, &n) < 0 || f) return schluss(a, -1);
        a->steht = true;
    }
    if (a->gesendet < a->frage_n) {
        const ssize_t n = send(a->fd, a->frage + a->gesendet, a->frage_n - a->gesendet, MSG_NOSIGNAL);
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) return schluss(a, -1);
        if (n > 0) a->gesendet += (size_t)n;
        return 0;
    }
    const ssize_t n = recv(a->fd, a->puffer + a->n, a->max - 1 - a->n, 0);
    if (n < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 0 : schluss(a, -1);
    a->n += (size_t)n;
    a->puffer[a->n] = 0;
    return !n || a->n == a->max - 1 || vollstaendig(a) ? schluss(a, a->n ? 1 : -1) : 0;
}
