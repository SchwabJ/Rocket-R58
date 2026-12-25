// Kopf und Ende einer HTTP-Antwort, auch wenn sie sich nicht an die Regeln hält. Belege in n_muehle_http.h.
#include "n_muehle_http.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

size_t nmh_kopf(char *aus, size_t max, const char *ip, const char *typ, size_t laenge)
{
    const int l = snprintf(aus, max, "POST /config HTTP/1.1\r\nHost: %s\r\nContent-Type: %s\r\nContent-Length: %u\r\nConnection: close\r\n\r\n", ip, typ,
                           (unsigned)laenge);
    return l > 0 && (size_t)l < max ? (size_t)l : 0;
}

static char klein(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

// Wert der Kopfzeile, wenn sie so heißt, sonst NULL
static const char *wert(const char *z, size_t n, const char *name, size_t *l)
{
    const size_t k = strlen(name);
    if (n <= k || z[k] != ':') return NULL;
    for (size_t i = 0; i < k; i++)
        if (klein(z[i]) != name[i]) return NULL;
    size_t i = k + 1;
    while (i < n && z[i] == ' ') i++;
    *l = n - i;
    return z + i;
}

static bool ganzes_json(const char *t, size_t n)
{
    int tiefe = 0;
    bool text = false;
    for (size_t i = 0; i < n; i++) {
        const char c = t[i];
        if (text) {
            if (c == '\\') i++;
            else if (c == '"') text = false;
        } else if (c == '"') text = true;
        else if (c == '{' || c == '[') tiefe++;
        else if ((c == '}' || c == ']') && --tiefe == 0) return true;
    }
    return false;
}

// Stückweise übertragen: an Ort und Stelle zusammenschieben, aber erst, wenn alles da ist
static nmh_stand_t stuecke(char *t, size_t n, size_t *laenge, bool schreiben)
{
    size_t von = 0, aus = 0;
    for (;;) {
        size_t g = 0, z = von;
        int stellen = 0;
        for (; z < n && t[z] != '\n'; z++) {
            const char c = klein(t[z]);
            const int w = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (w < 0) {
                while (z < n && t[z] != '\n') z++;      // Zusatz hinter der Größe
                break;
            }
            if (++stellen > 6) return NMH_KAPUTT;
            g = g * 16 + (size_t)w;
        }
        if (z >= n) return NMH_WEITER;
        if (!stellen) return NMH_KAPUTT;
        von = z + 1;
        if (!g) {
            *laenge = aus;
            return NMH_FERTIG;
        }
        if (n - von < g) return NMH_WEITER;
        if (schreiben) memmove(t + aus, t + von, g);
        aus += g;
        von += g;
        while (von < n && t[von] == '\r') von++;
        if (von >= n) return NMH_WEITER;
        if (t[von++] != '\n') return NMH_KAPUTT;
    }
}

nmh_stand_t nmh_pruefen(char *roh, size_t n, bool zu, int *status, size_t *laenge)
{
    const nmh_stand_t halb = zu ? NMH_KAPUTT : NMH_WEITER;
    *status = -1;
    *laenge = 0;
    size_t ab = 0;
    bool erste = true, geteilt = false, bekannt = false;
    size_t soll = 0;
    for (;;) {
        const char *ende = memchr(roh + ab, '\n', n - ab);
        if (!ende) return halb;
        const char *z = roh + ab;
        size_t l = (size_t)(ende - z), wl = 0;
        ab += l + 1;
        while (l && z[l - 1] == '\r') l--;
        if (erste) {
            if (l < 12 || strncmp(z, "HTTP/1.", 7) || z[8] != ' ') return NMH_KAPUTT;
            int s = 0;
            for (int i = 9; i < 12; i++) {
                if (z[i] < '0' || z[i] > '9') return NMH_KAPUTT;
                s = 10 * s + z[i] - '0';
            }
            *status = s;
            erste = false;
            continue;
        }
        if (!l) {
            if (*status != 100) break;
            erste = true;                               // „100 Continue“: die eigentliche Antwort folgt
            continue;
        }
        const char *w = wert(z, l, "content-length", &wl);
        if (w) {
            soll = 0;
            bekannt = wl > 0;
            for (size_t i = 0; i < wl && w[i] != ' '; i++) {
                if (w[i] < '0' || w[i] > '9' || i > 6) return NMH_KAPUTT;
                soll = 10 * soll + (size_t)(w[i] - '0');
            }
        } else if ((w = wert(z, l, "transfer-encoding", &wl)) != NULL) {
            geteilt = wl >= 7 && klein(w[0]) == 'c' && klein(w[1]) == 'h';
        }
    }
    char *k = roh + ab;
    size_t da = n - ab;
    if (geteilt) {
        const nmh_stand_t s = stuecke(k, da, laenge, false);
        if (s != NMH_FERTIG) return s == NMH_WEITER ? halb : s;
        stuecke(k, da, laenge, true);
        da = *laenge;
    } else if (bekannt) {
        if (da < soll) return halb;
        da = soll;
    } else if (!zu && !(da && k[0] == '{' && ganzes_json(k, da))) {
        return NMH_WEITER;
    }
    memmove(roh, k, da);
    *laenge = da;
    return NMH_FERTIG;
}
