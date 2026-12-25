// Host-Test des Kennworts (n_zugang.c). Rückgabe 0 = alles gut.
#include <stdio.h>
#include <string.h>

#include "n_frist.h"
#include "n_zugang.h"

static int g_fehler, g_faelle;
#define PRUEFE(b)                                                     \
    do {                                                              \
        g_faelle++;                                                   \
        if (!(b)) {                                                   \
            g_fehler++;                                               \
            printf("  FEHLER %s:%d: %s\n", __FILE__, __LINE__, #b);   \
        }                                                             \
    } while (0)

static uint8_t g_zufall;
static int g_hashes;
static void zufall(uint8_t *z, size_t n) { while (n--) *z++ = (uint8_t)(g_zufall += 37); }
static bool hash(const char *k, size_t n, const uint8_t salz[16], uint8_t aus[32])   // nur für den Test, keine Kryptografie
{
    g_hashes++;
    uint32_t h = 2166136261u;
    for (int i = 0; i < 32; i++) {
        for (size_t j = 0; j < n; j++) h = (h ^ (uint8_t)k[j]) * 16777619u;
        aus[i] = (uint8_t)((h = (h ^ salz[i & 15]) * 16777619u) >> 24);
    }
    return true;
}
static const nz_krypto_t K = {zufall, hash};

static void wege(void)
{
    static const char *const BEDIENEN[] = {"/api/v1/absicht", "/api/v1/rezepte", "/api/v1/rezepte/3/loeschen", "/api/v1/logbuch/7", "/api/v1/marke", "/api/v1/platine/fehler/quittieren", "/api/v1/wlan/netze"};
    static const char *const EINRICHTEN[] = {"/api/v1/regeln", "/api/v1/plaene", "/api/v1/wlan", "/api/v1/matter", "/api/v1/admin/ota", "/api/v1/admin/neustart", "/api/v1/admin/sicherung",
                                             "/api/v1/platine/software/datei", "/api/v1/platine/software/aufspielen", "/api/v1/platine/anzeige/roh", "/api/v1/platine/mini", "/api/v1/platine/service/ausgang",
                                             "/api/v1/mqtt", "/api/v1/muehle", "/api/v1/waage", "/api/v1/regel/befehl", "/api/v1/rezepteX", "/api/v1/absichten", "/api/v1/neu", "/api/v1/absicht/../regeln"};
    for (size_t i = 0; i < sizeof BEDIENEN / sizeof *BEDIENEN; i++) PRUEFE(nz_frei("POST", BEDIENEN[i]));
    for (size_t i = 0; i < sizeof EINRICHTEN / sizeof *EINRICHTEN; i++) {
        PRUEFE(!nz_frei("POST", EINRICHTEN[i]) && !nz_frei("PUT", EINRICHTEN[i]) && !nz_frei("DELETE", EINRICHTEN[i]));
        PRUEFE(nz_frei("GET", EINRICHTEN[i]) == (strcmp(EINRICHTEN[i], "/api/v1/matter") != 0));
    }
    // n_kern_api() lässt Schrägstriche am Ende weg
    PRUEFE(!nz_frei("GET", "/api/v1/matter/") && !nz_frei("GET", "/api/v1/matter//") && nz_frei("GET", "/api/v1/muehle/"));
}

// Über POST absicht ist Bedienen frei, die Automatiken (Zeitplan, Abwesend, Sperre, sicherer Modus) sind geschützt
static void absichten(void)
{
    static const char *const FREI[] = {"ein", "standby", "soll_kaffee", "soll_dampf", "eco", "wartung_erledigt", "", "sperren"};
    static const char *const ZU[] = {"zeitplan_aktiv", "abwesend_bis", "sperre", "bootschutz_zuruecksetzen"};
    for (size_t i = 0; i < sizeof FREI / sizeof *FREI; i++) PRUEFE(nz_absicht_frei(FREI[i]));
    for (size_t i = 0; i < sizeof ZU / sizeof *ZU; i++) PRUEFE(!nz_absicht_frei(ZU[i]));
    PRUEFE(nz_absicht_frei(NULL));                                          // kein „art“: Der Kern antwortet mit 400
    // Der Kern streicht Schrägstriche am Ende: Die Prüfung muss dieselben Pfade treffen
    PRUEFE(nz_ist_absicht("/api/v1/absicht") && nz_ist_absicht("/api/v1/absicht/") && nz_ist_absicht("/api/v1/absicht//"));
    PRUEFE(!nz_ist_absicht("/api/v1/absichten") && !nz_ist_absicht("/api/v1/absicht/x") && !nz_ist_absicht("/api/v1"));
}

static void anmelden(void)
{
    nz_t z;
    char c[NZ_COOKIE_ZEICHEN], kopf[200], alt[200];
    nz_init(&z, &K);
    PRUEFE(!nz_aktiv(&z) && nz_angemeldet(&z, NULL));                       // ab Werk alles offen
    PRUEFE(nz_setzen(&z, NULL, "kurz1", 0) == NZ_LAENGE && !nz_aktiv(&z));
    char lang[70];
    memset(lang, 'x', 65);
    lang[65] = 0;
    PRUEFE(nz_setzen(&z, NULL, lang, 0) == NZ_LAENGE && !nz_aktiv(&z));
    PRUEFE(nz_setzen(&z, NULL, "Kaffee42", 0) == NZ_OK && nz_aktiv(&z));
    PRUEFE(!nz_angemeldet(&z, NULL) && !nz_angemeldet(&z, "") && !nz_angemeldet(&z, NZ_COOKIE "=") && !nz_angemeldet(&z, ";;; ;"));
    nz_cookie(&z, c);
    PRUEFE(strlen(c) == 64);
    snprintf(kopf, sizeof kopf, NZ_COOKIE "=%s", c);
    PRUEFE(nz_angemeldet(&z, kopf));
    snprintf(kopf, sizeof kopf, "a=b; " NZ_COOKIE "=%s; d=e", c);
    PRUEFE(nz_angemeldet(&z, kopf));
    snprintf(alt, sizeof alt, "%s", kopf);
    kopf[5 + sizeof NZ_COOKIE + 63] ^= 1;
    PRUEFE(!nz_angemeldet(&z, kopf));
    snprintf(kopf, sizeof kopf, "x" NZ_COOKIE "=%s", c);
    PRUEFE(!nz_angemeldet(&z, kopf));
    snprintf(kopf, sizeof kopf, NZ_COOKIE "=%s0", c);
    PRUEFE(!nz_angemeldet(&z, kopf));
    PRUEFE(nz_pruefen(&z, "Kaffee42", 0) == NZ_OK && nz_pruefen(&z, "kaffee42", 0) == NZ_FALSCH && nz_pruefen(&z, NULL, 0) == NZ_FALSCH);

    // Ein neues Kennwort braucht das alte und meldet alle anderen ab
    PRUEFE(nz_setzen(&z, "falsch", "Espresso7", 0) == NZ_FALSCH && nz_angemeldet(&z, alt));
    PRUEFE(nz_setzen(&z, "Kaffee42", "Espresso7", 0) == NZ_OK && !nz_angemeldet(&z, alt));
    PRUEFE(nz_entfernen(&z, "Kaffee42", 0) == NZ_FALSCH && nz_aktiv(&z));
    PRUEFE(nz_entfernen(&z, "Espresso7", 0) == NZ_OK && !nz_aktiv(&z) && nz_angemeldet(&z, NULL));
}

static void raten(void)
{
    nz_t z;
    nz_init(&z, &K);
    nz_setzen(&z, NULL, "Kaffee42", 0);
    for (int i = 0; i < 5; i++) PRUEFE(nz_pruefen(&z, "geraten", 100) == NZ_FALSCH);
    g_hashes = 0;
    PRUEFE(nz_pruefen(&z, "Kaffee42", 200) == NZ_WARTEN && nz_setzen(&z, "Kaffee42", "Espresso7", 200) == NZ_WARTEN && nz_entfernen(&z, "Kaffee42", 200) == NZ_WARTEN);
    PRUEFE(g_hashes == 0);                       // in der Wartezeit kostet eine Anfrage keine Rechenzeit
    PRUEFE(nz_pruefen(&z, "Kaffee42", 2100) == NZ_OK && z.falsch == 0);
    int64_t t = 10000;
    int versuche = 0;
    for (const int64_t ende = t + 3600000; t < ende; t += 100) versuche += nz_pruefen(&z, "geraten", t) == NZ_FALSCH;
    PRUEFE(versuche > 50 && versuche < 70);      // eine Stunde am Stück: gut ein Versuch je Minute
    PRUEFE(nz_pruefen(&z, "Kaffee42", t + 64000) == NZ_OK);
}

static void hebel(void)
{
    nz_t z;
    nz_init(&z, &K);
    nz_setzen(&z, NULL, "Kaffee42", 0);
    int64_t t = 0;
#define HEBEN(standby) (nz_hebel(&z, standby, false, t += 500), nz_hebel(&z, standby, true, t += 500))
    PRUEFE(!nz_hebel(&z, true, true, 0));         // steht beim Start schon oben: zählt nicht
    PRUEFE(!HEBEN(true) && !HEBEN(true));
    PRUEFE(!nz_hebel(&z, true, true, t += 500));  // oben bleiben zählt nicht mehrfach
    PRUEFE(HEBEN(true) && !nz_aktiv(&z) && nz_angemeldet(&z, NULL));
    PRUEFE(!HEBEN(true) && !HEBEN(true) && !HEBEN(true));   // ohne Kennwort nichts zu tun

    nz_setzen(&z, NULL, "Kaffee42", 0);
    PRUEFE(!HEBEN(true) && !HEBEN(true));
    t += 10000;
    PRUEFE(!HEBEN(true) && nz_aktiv(&z));         // zu langsam
    for (int i = 0; i < 6; i++) PRUEFE(!HEBEN(false));   // beim Kaffeemachen nie
    PRUEFE(!HEBEN(true) && !HEBEN(true) && HEBEN(true));
}

static void ablage(void)
{
    nz_t z, y;
    char a[NZ_COOKIE_ZEICHEN], b[NZ_COOKIE_ZEICHEN];
    nz_init(&z, &K);
    nz_init(&y, &K);
    nz_setzen(&z, NULL, "Kaffee42", 0);
    nz_laden(&y, &z.satz, sizeof z.satz);
    nz_cookie(&z, a);
    nz_cookie(&y, b);
    PRUEFE(nz_aktiv(&y) && !strcmp(a, b) && nz_pruefen(&y, "Kaffee42", 0) == NZ_OK);
    nz_laden(&y, &z.satz, sizeof z.satz - 1);
    PRUEFE(!nz_aktiv(&y));
    z.satz.version = 9;
    nz_laden(&y, &z.satz, sizeof z.satz);
    PRUEFE(!nz_aktiv(&y));
    nz_laden(&y, NULL, 0);
    PRUEFE(!nz_aktiv(&y));
}

// Wartebudget je Verbindung (n_frist.h): Tröpfeln endet, ein langsames Update und eine stundenlang offene Seite nicht
static void frist(void)
{
    const int64_t s = 1000000;
    n_frist_t f;
    int64_t t = 5 * s;
    nfr_neu(&f, t);
    int n = 0;
    while (nfr_gelesen(&f, t, t + 4 * s, 1) && n < 100) n++, t += 4 * s;     // alle 4 s ein Byte
    PRUEFE(n >= 5 && n <= 8);
    nfr_neu(&f, t);
    for (n = 0; n < 2700000 / 1460; n++, t += s / 5) PRUEFE(nfr_gelesen(&f, t, t + s / 5, 1460));   // Update mit 7 KB/s
    nfr_neu(&f, t);
    PRUEFE(nfr_gelesen(&f, t, t + 20 * s, -1));                             // ein Funkloch von 20 s mittendrin
    t += 20 * s;
    for (n = 0; n < 50000; n++, t += 2 * s) PRUEFE(nfr_gelesen(&f, t, t + s / 100, 300));   // offene Seite, alle 2 s eine Anfrage
    t += 1000 * s;                                                          // Ruhe füllt höchstens bis zum Budget auf
    PRUEFE(nfr_gelesen(&f, t, t, 0) && f.rest_us == NFR_BUDGET_US);
}

int main(void)
{
    frist();
    wege();
    absichten();
    anmelden();
    raten();
    hebel();
    ablage();
    printf("zugang_test: %d Prüfungen, %d Fehler\n", g_faelle, g_fehler);
    return g_fehler != 0;
}
