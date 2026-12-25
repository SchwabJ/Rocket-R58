// Eine Anfrage an eine Meross-Steckdose über einen Socket (Warum: n_muehle_http.h). Reines POSIX: Der Host-Test übersetzt dieselbe Datei.
// Protokolliert nichts, die Anfragen enthalten Unterschriften und beim Anlernen das WLAN-Passwort.
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdint.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "n_muehle.h"
#include "n_muehle_http.h"

static int64_t uhr(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static bool bereit(int fd, bool lesen, int64_t bis)
{
    for (;;) {
        const int64_t rest = bis - uhr();
        if (rest <= 0) return false;
        fd_set s;
        FD_ZERO(&s);
        FD_SET(fd, &s);
        struct timeval t = {.tv_sec = rest / 1000, .tv_usec = (rest % 1000) * 1000};
        const int r = select(fd + 1, lesen ? &s : NULL, lesen ? NULL : &s, NULL, &t);
        if (r > 0) return true;
        if (r < 0 && errno != EINTR) return false;
    }
}

static bool senden(int fd, const char *d, size_t n, int64_t bis)
{
    while (n) {
        if (!bereit(fd, false, bis)) return false;
        const ssize_t r = send(fd, d, n, 0);
        if (r > 0) {
            d += r;
            n -= (size_t)r;
        } else if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) return false;
    }
    return true;
}

int nmh_hole(const char *ip, int port, const char *typ, const char *koerper, size_t laenge, int frist_ms, char *antwort, size_t max, size_t *n)
{
    *n = 0;
    char kopf[NMH_KOPF_MAX];
    const size_t kl = nmh_kopf(kopf, sizeof kopf, ip, typ, laenge);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
    if (!kl || !max || inet_pton(AF_INET, ip, &a.sin_addr) != 1) return -1;
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
#ifdef SO_NOSIGPIPE
    const int ja = 1;                              // nur auf dem Mac, lwIP kennt keine Signale
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &ja, sizeof ja);
#endif
    fcntl(fd, F_SETFL, O_NONBLOCK);
    const int64_t bis = uhr() + frist_ms;
    int status = -1, fehler = 0;
    socklen_t fl = sizeof fehler;
    if ((connect(fd, (struct sockaddr *)&a, sizeof a) != 0 && errno != EINPROGRESS) || !bereit(fd, false, bis) ||
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &fehler, &fl) != 0 || fehler) {
        close(fd);
        return -1;
    }
    // Schließt die Gegenseite schon beim Senden, kann trotzdem eine Antwort da sein
    const bool gesendet = senden(fd, kopf, kl, bis) && senden(fd, koerper, laenge, bis);
    size_t da = 0;
    for (;;) {
        if (!bereit(fd, true, bis)) break;
        const ssize_t r = recv(fd, antwort + da, max - da, 0);
        if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) continue;
        const bool zu = r <= 0;
        if (zu && !da) {
            status = NMU_STUMM;
            break;
        }
        if (!zu) da += (size_t)r;
        int s;
        size_t l;
        const nmh_stand_t st = nmh_pruefen(antwort, da, zu, &s, &l);
        if (st == NMH_FERTIG) {
            status = s;
            *n = l;
        }
        if (st != NMH_WEITER || zu || da >= max) break;
    }
    (void)gesendet;
    close(fd);
    return status;
}
