// Zeit wie im Simulator: Ortszeit von N = localtime (TZ, auf dem ESP CET/CEST).
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_intern.h"

static time_t sek(int64_t ms)
{
    int64_t s = ms / 1000;
    if (ms < 0 && ms % 1000) s--;
    return (time_t)s;
}

void nz_lokal(int64_t ms, struct tm *tm)
{
    time_t t = sek(ms);
    localtime_r(&t, tm);
}

void nz_iso_lokal(int64_t ms, char *aus, size_t max)
{
    struct tm tm;
    nz_lokal(ms, &tm);
    snprintf(aus, max, "%04d-%02d-%02dT%02d:%02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
             tm.tm_min, tm.tm_sec);
}

// Ohne tm_gmtoff (fehlt in newlib): Ortszeit naiv als UTC gerechnet minus echte Zeit
long nz_versatz_s(int64_t ms)
{
    struct tm tm;
    nz_lokal(ms, &tm);
    const int64_t naiv = nz_tage_civil(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday) * 86400 + tm.tm_hour * 3600 +
                         tm.tm_min * 60 + tm.tm_sec;
    return (long)(naiv - (int64_t)sek(ms));
}

void nz_iso_zone(int64_t ms, char *aus, size_t max)
{
    struct tm tm;
    nz_lokal(ms, &tm);
    long off = nz_versatz_s(ms);
    char vz = off < 0 ? '-' : '+';
    if (off < 0) off = -off;
    snprintf(aus, max, "%04d-%02d-%02dT%02d:%02d:%02d%c%02ld:%02ld", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec, vz, off / 3600, (off % 3600) / 60);
}

void nz_datum(int64_t ms, char *aus, size_t max)
{
    struct tm tm;
    nz_lokal(ms, &tm);
    snprintf(aus, max, "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

int64_t nz_ms_aus_lokal(int j, int mo, int t, int h, int mi, int s)
{
    struct tm tm;
    memset(&tm, 0, sizeof tm);
    tm.tm_year = j - 1900;
    tm.tm_mon = mo - 1;
    tm.tm_mday = t;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_sec = s;
    tm.tm_isdst = -1;
    return (int64_t)mktime(&tm) * 1000;
}

// Tage seit 1970-01-01 im proleptischen Gregorianischen Kalender (H. Hinnant)
int64_t nz_tage_civil(int j, int mo, int t)
{
    int64_t y = j - (mo <= 2);
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + t - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

bool nz_datum_gueltig(int j, int mo, int t)
{
    static const int tage[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (j < 1 || j > 9999 || mo < 1 || mo > 12 || t < 1) return false;
    int max = tage[mo - 1];
    if (mo == 2 && ((j % 4 == 0 && j % 100 != 0) || j % 400 == 0)) max = 29;
    return t <= max;
}

static bool ziffern(const char *s, int n, int *aus)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        if (!isdigit((unsigned char)s[i])) return false;
        v = v * 10 + (s[i] - '0');
    }
    *aus = v;
    return true;
}

bool nz_datum_lesen(const char *s, int *j, int *mo, int *t)
{
    if (!s || strlen(s) < 10 || s[4] != '-' || s[7] != '-') return false;
    if (!ziffern(s, 4, j) || !ziffern(s + 5, 2, mo) || !ziffern(s + 8, 2, t)) return false;
    return nz_datum_gueltig(*j, *mo, *t);
}

// Wie datetime.fromisoformat (Python 3.9): Datum, optional Trennzeichen + HH[:MM[:SS[.fff|.ffffff]]] und ±HH:MM
bool nz_iso_lesen(const char *s, int64_t *ms)
{
    int j, mo, t, h = 0, mi = 0, se = 0;
    if (!nz_datum_lesen(s, &j, &mo, &t)) return false;
    const char *p = s + 10;
    bool zone = false;
    long off = 0;
    if (*p) {
        p++;  // beliebiges Trennzeichen
        if (!ziffern(p, 2, &h)) return false;
        p += 2;
        if (*p == ':') {
            if (!ziffern(p + 1, 2, &mi)) return false;
            p += 3;
            if (*p == ':') {
                if (!ziffern(p + 1, 2, &se)) return false;
                p += 3;
                if (*p == '.') {
                    int n = 0;
                    p++;
                    while (isdigit((unsigned char)p[n])) n++;
                    if (n != 3 && n != 6) return false;
                    p += n;
                }
            }
        }
        if (*p == '+' || *p == '-') {
            int oh, om;
            if (!ziffern(p + 1, 2, &oh) || p[3] != ':' || !ziffern(p + 4, 2, &om)) return false;
            off = (oh * 3600L + om * 60L) * (*p == '-' ? -1 : 1);
            zone = true;
            p += 6;
            if (*p == ':') {
                int os;
                if (!ziffern(p + 1, 2, &os)) return false;
                off += os * (off < 0 ? -1 : 1);
                p += 3;
            }
        }
        if (*p) return false;
        if (h > 23 || mi > 59 || se > 59) return false;
    }
    if (zone) {
        int64_t tage = nz_tage_civil(j, mo, t);
        *ms = ((tage * 86400) + h * 3600 + mi * 60 + se - off) * 1000;
    } else {
        *ms = nz_ms_aus_lokal(j, mo, t, h, mi, se);
    }
    return true;
}

void nz_dauer_text(double s, char *aus, size_t max)
{
    long m = (long)rint(fabs(s) / 60.0);
    if (m < 60) {
        snprintf(aus, max, "%ld min", m);
        return;
    }
    long h = m / 60, r = m % 60;
    if (r) snprintf(aus, max, "%ld h %ld min", h, r);
    else snprintf(aus, max, "%ld h", h);
}

// ------------------------------------------------------------------ Texthilfen
size_t n_utf8_kuerzen(char *s, size_t zeichen)
{
    size_t i = 0, z = 0;
    while (s[i]) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0) != 0x80) {
            if (z == zeichen) {
                s[i] = 0;
                return i;
            }
            z++;
        }
        i++;
    }
    return i;
}

void n_kopieren(char *ziel, size_t max, const char *quelle)
{
    if (!max) return;
    if (!quelle) {
        ziel[0] = 0;
        return;
    }
    size_t n = strlen(quelle);
    if (n >= max) {
        n = max - 1;
        while (n > 0 && ((unsigned char)quelle[n] & 0xC0) == 0x80) n--;  // kein halbes UTF-8-Zeichen
    }
    memcpy(ziel, quelle, n);
    ziel[n] = 0;
}

void n_anhaengen(char *ziel, size_t max, const char *teil)
{
    size_t n = strlen(ziel);
    if (!teil || n + 1 >= max) return;
    n_kopieren(ziel + n, max - n, teil);
}
