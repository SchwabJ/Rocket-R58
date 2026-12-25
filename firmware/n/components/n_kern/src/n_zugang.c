#include "n_zugang.h"

#include <string.h>

#define HEBEL_MAL 3
#define HEBEL_FRIST_MS 10000

void nz_init(nz_t *z, const nz_krypto_t *krypto)
{
    memset(z, 0, sizeof *z);
    z->krypto = krypto;
    z->hebel_oben = -1;
}

void nz_laden(nz_t *z, const void *ablage, size_t n)
{
    memset(&z->satz, 0, sizeof z->satz);
    if (ablage && n == sizeof z->satz && *(const uint8_t *)ablage == 1) memcpy(&z->satz, ablage, n);
}

static bool beginnt(const char *s, const char *mit) { return strncmp(s, mit, strlen(mit)) == 0; }

bool nz_frei(const char *methode, const char *pfad)
{
    if (!strcmp(methode, "GET")) return !beginnt(pfad, "/api/v1/matter");   // dort stehen die Codes zum Koppeln. Am Anfang: n_kern_api() kürzt „/“ am Ende
    static const char *const FREI[] = {"/api/v1/absicht", "/api/v1/marke", "/api/v1/rezepte", "/api/v1/logbuch", "/api/v1/platine/fehler/quittieren", "/api/v1/wlan/netze"};
    for (size_t i = 0; i < sizeof FREI / sizeof *FREI; i++)
        if (!strcmp(pfad, FREI[i])) return true;
    return beginnt(pfad, "/api/v1/rezepte/") || beginnt(pfad, "/api/v1/logbuch/");
}

bool nz_ist_absicht(const char *pfad)
{
    static const char A[] = "/api/v1/absicht";
    return !strncmp(pfad, A, sizeof A - 1) && !pfad[sizeof A - 1 + strspn(pfad + sizeof A - 1, "/")];
}

bool nz_absicht_frei(const char *art)
{
    static const char *const ZU[] = {"zeitplan_aktiv", "abwesend_bis", "sperre", "bootschutz_zuruecksetzen"};
    for (size_t i = 0; art && i < sizeof ZU / sizeof *ZU; i++)
        if (!strcmp(art, ZU[i])) return false;
    return true;
}

static bool gleich(const void *a, const void *b, size_t n)   // immer gleich lange
{
    const volatile uint8_t *x = a, *y = b;
    uint8_t d = 0;
    for (size_t i = 0; i < n; i++) d |= x[i] ^ y[i];
    return d == 0;
}

void nz_cookie(const nz_t *z, char aus[NZ_COOKIE_ZEICHEN])
{
    static const char HEX[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof z->satz.schluessel; i++) {
        aus[2 * i] = HEX[z->satz.schluessel[i] >> 4];
        aus[2 * i + 1] = HEX[z->satz.schluessel[i] & 15];
    }
    aus[NZ_COOKIE_ZEICHEN - 1] = 0;
}

bool nz_angemeldet(const nz_t *z, const char *c)
{
    if (!nz_aktiv(z)) return true;
    char soll[NZ_COOKIE_ZEICHEN];
    nz_cookie(z, soll);
    while (c && *c) {
        while (*c == ' ' || *c == ';') c++;
        const size_t n = strcspn(c, ";");
        if (n == sizeof NZ_COOKIE + NZ_COOKIE_ZEICHEN - 1 && beginnt(c, NZ_COOKIE "=") && gleich(c + sizeof NZ_COOKIE, soll, NZ_COOKIE_ZEICHEN - 1))
            return true;
        c += n;
    }
    return false;
}

nz_ergebnis_t nz_pruefen(nz_t *z, const char *kennwort, int64_t ms)
{
    if (!nz_aktiv(z)) return NZ_OK;
    if (ms < z->gesperrt_bis) return NZ_WARTEN;
    const size_t n = kennwort ? strlen(kennwort) : 0;
    uint8_t h[32];
    if (n && n <= NZ_KENNWORT_MAX) {
        if (!z->krypto->hash(kennwort, n, z->satz.salz, h)) return NZ_FEHLER;
        if (gleich(h, z->satz.hash, sizeof h)) {
            z->falsch = 0;
            return NZ_OK;
        }
    }
    // Die ersten Vertipper kosten nichts, danach 2, 4, 8 … 64 s
    if (z->falsch < 10) z->falsch++;
    if (z->falsch >= 5) z->gesperrt_bis = ms + (1000LL << (z->falsch - 4));
    return NZ_FALSCH;
}

nz_ergebnis_t nz_setzen(nz_t *z, const char *bisher, const char *neu, int64_t ms)
{
    const size_t n = neu ? strlen(neu) : 0;
    if (n < NZ_KENNWORT_MIN || n > NZ_KENNWORT_MAX) return NZ_LAENGE;
    const nz_ergebnis_t e = nz_pruefen(z, bisher, ms);
    if (e != NZ_OK) return e;
    nz_satz_t s = {.version = 1};
    z->krypto->zufall(s.salz, sizeof s.salz);
    z->krypto->zufall(s.schluessel, sizeof s.schluessel);
    if (!z->krypto->hash(neu, n, s.salz, s.hash)) return NZ_FEHLER;
    z->satz = s;
    return NZ_OK;
}

nz_ergebnis_t nz_entfernen(nz_t *z, const char *bisher, int64_t ms)
{
    const nz_ergebnis_t e = nz_pruefen(z, bisher, ms);
    if (e == NZ_OK) memset(&z->satz, 0, sizeof z->satz);
    return e;
}

bool nz_hebel(nz_t *z, bool standby, bool oben, int64_t ms)
{
    const bool gehoben = oben && z->hebel_oben == 0;
    z->hebel_oben = oben;
    if (!standby || !nz_aktiv(z)) {
        z->hebel_n = 0;
        return false;
    }
    if (z->hebel_n && ms - z->hebel_ab > HEBEL_FRIST_MS) z->hebel_n = 0;
    if (!gehoben) return false;
    if (!z->hebel_n) z->hebel_ab = ms;
    if (++z->hebel_n < HEBEL_MAL) return false;
    z->hebel_n = z->falsch = 0;
    z->gesperrt_bis = 0;
    memset(&z->satz, 0, sizeof z->satz);
    return true;
}
