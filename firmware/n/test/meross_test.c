// Host-Test für Meross: verschlüsselte Steckdose, Suche ohne Abfrage, Einrichten ohne uuid (n_muehle_dose.c, n_muehle_krypt.c).
// Rückgabe 0 = alles gut.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_muehle.h"
#include "n_muehle_krypt.h"

static int g_fehler, g_faelle;
static const char *g_fall = "";
#define PRUEFE(b)                                                                  \
    do {                                                                           \
        g_faelle++;                                                                \
        if (!(b)) {                                                                \
            g_fehler++;                                                            \
            printf("  FEHLER %s:%d [%s]: %s\n", __FILE__, __LINE__, g_fall, #b);   \
        }                                                                          \
    } while (0)

#define KEY "0123456789abcdef0123456789abcdef"
#define UUID "2306271234567890123448e1e9abcdef"
#define UUID2 "2306271234567890123448e1e9000002"
#define MAC "48e1e9abcdef"
#define ID "00112233445566778899aabbccddeeff"

static const char *feldtext(const cJSON *o, const char *n) { return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, n)); }

// ------------------------------------------------------------------ Verschlüsselung
static void hex(const char *t, uint8_t *aus)
{
    for (; *t; t += 2) {
        unsigned v = 0;
        sscanf(t, "%2x", &v);
        *aus++ = (uint8_t)v;
    }
}

static void krypt(void)
{
    g_fall = "AES-256-CBC (NIST SP 800-38A, F.2.5)";
    uint8_t k[32], iv[16], d[64], klar[64], soll[64];
    hex("603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4", k);
    hex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e5130c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710", klar);
    hex("f58c4c04d6e5f1ba779eabfb5f7bfbd69cfc4e967edb808d679f777bc6702c7d39f23369a9d9bacfa530e26304231461b2eb05e2c39be9fcda6c19078c6a9d1b", soll);
    memcpy(d, klar, 64);
    hex("000102030405060708090a0b0c0d0e0f", iv);
    nmu_aes256_cbc(k, iv, d, 64, true);
    PRUEFE(!memcmp(d, soll, 64));
    hex("000102030405060708090a0b0c0d0e0f", iv);
    nmu_aes256_cbc(k, iv, d, 64, false);
    PRUEFE(!memcmp(d, klar, 64));

    g_fall = "Base64 (RFC 4648)";
    static const char *const v[][2] = {{"", ""}, {"f", "Zg=="}, {"fo", "Zm8="}, {"foo", "Zm9v"}, {"foob", "Zm9vYg=="}, {"fooba", "Zm9vYmE="}, {"foobar", "Zm9vYmFy"}};
    char b[512], t[512];
    for (size_t i = 0; i < sizeof v / sizeof *v; i++) PRUEFE(nmu_b64(b, sizeof b, v[i][0], strlen(v[i][0])) == strlen(v[i][1]) && !strcmp(b, v[i][1]));
    PRUEFE(!nmu_b64(b, 4, "foo", 3));

    g_fall = "Nachricht wie OpenSSL";   // openssl enc -aes-256-cbc -nopad, Schlüssel mit Python aus uuid, Schlüssel und MAC
    char s[33];
    PRUEFE(nmu_krypt_schluessel(UUID, KEY, s) && !strcmp(s, "21ff338dcc202b95f9cfd84f35cfb64a"));
    const char *m = "{\"header\":{\"method\":\"GET\"},\"payload\":{}}";
    PRUEFE(nmu_verschliessen(s, m, strlen(m), b, sizeof b) == 64 &&
           !strcmp(b, "QwpChXqmILP4mpcC59Rj94dBRPo4GphlJkfrtc5uAkOHzSfM3CIe9JIOqEgGYaR9"));
    PRUEFE(nmu_oeffnen(s, b, strlen(b)) == strlen(m) && !memcmp(b, m, strlen(m)));
    PRUEFE(nmu_verschliessen(s, KEY, 16, b, sizeof b) == 44 && !strcmp(b, "PrhtnNq/3qEsS8QdNPgY0ZxZSJgH8V9p60u5UxY+fIk="));   // ganzer Block: noch einer
    PRUEFE(!nmu_verschliessen(s, KEY, 16, b, 44));
    for (size_t n = 0; n < 200; n++) {
        memset(t, 'x', n);
        const size_t l = nmu_verschliessen(s, t, n, b, sizeof b);
        PRUEFE(l && nmu_oeffnen(s, b, l) == n && !memcmp(b, t, n));
    }
    snprintf(b, sizeof b, "kein Base64!");
    PRUEFE(!nmu_oeffnen(s, b, strlen(b)));
    snprintf(b, sizeof b, "Zm9vYmFy");                     // kein ganzer Block
    PRUEFE(!nmu_oeffnen(s, b, strlen(b)));
    PRUEFE(!nmu_oeffnen(s, b, 0));
    PRUEFE(!nmu_krypt_schluessel("", KEY, s) && !nmu_krypt_schluessel("abc", KEY, s) && !nmu_krypt_schluessel(UUID, "kurz", s));
    PRUEFE(!nmu_krypt_schluessel("23062712345678901234zz_1e9abcdef", KEY, s));
    char mac[13];
    PRUEFE(nmu_uuid_mac("2306271234567890123448E1E9ABCDEF", mac) && !strcmp(mac, MAC));
}

// ------------------------------------------------------------------ nachgebaute Steckdose im Netz
static struct {
    bool neu;                // neue Firmware: ToggleX nur verschlüsselt
    bool stumm;              // /config schließt immer ohne Antwort, wenn es im Klartext kommt
    bool tot;
    bool fremd_signiert;     // antwortet mit einer Unterschrift, die nicht zum Schlüssel passt
    int an, posts, gets, klar, zu, status_get, uhr;
    char letzte[640];
    const char *key;
} D;
static nmu_anfrage_t Q;
static char P[8193];
static nmu_antwort_t A;

static int dose(void *ctx, const nmu_anfrage_t *q, char *antwort, size_t max, size_t *n)
{
    (void)ctx;
    *n = 0;
    if (D.tot) return -1;
    if (!q->post) {
        D.gets++;
        return D.status_get;
    }
    D.posts++;
    PRUEFE(strstr(q->url, "/config") != NULL);
    char t[2048], s[33];
    PRUEFE(q->laenge < sizeof t);
    memcpy(t, q->koerper, q->laenge);
    t[q->laenge] = 0;
    memcpy(D.letzte, q->koerper, q->laenge < sizeof D.letzte ? q->laenge : sizeof D.letzte - 1);
    const bool zu = t[0] != '{';
    zu ? D.zu++ : D.klar++;
    if (zu) {
        PRUEFE(nmu_krypt_schluessel(UUID, D.key, s));
        const size_t l = nmu_oeffnen(s, t, q->laenge);
        t[l] = 0;
        if (!l || t[0] != '{') return NMU_STUMM;
    } else if (D.stumm) {
        return NMU_STUMM;
    }
    cJSON *j = cJSON_Parse(t);
    const cJSON *kopf = cJSON_GetObjectItem(j, "header");
    const char *id = feldtext(kopf, "messageId"), *sign = feldtext(kopf, "sign"), *raum = feldtext(kopf, "namespace");
    PRUEFE(id && sign && raum);
    char u[200], soll[33], antwortsign[33];
    snprintf(u, sizeof u, "%s%s%d", id, D.key, cJSON_GetObjectItem(kopf, "timestamp")->valueint);
    nmu_md5_hex(u, strlen(u), soll);
    snprintf(u, sizeof u, "%s%s%d", id, D.fremd_signiert ? "anderer" : D.key, 1700000001);
    nmu_md5_hex(u, strlen(u), antwortsign);
    const bool toggle = strstr(raum, "ToggleX") != NULL;
    int l;
    char aus[700];
    if (strcmp(sign, soll)) {
        l = snprintf(aus, sizeof aus, "{\"header\":{\"method\":\"ERROR\",\"messageId\":\"%s\",\"uuid\":\"" UUID "\",\"sign\":\"%s\",\"timestamp\":1700000001},"
                     "\"payload\":{\"error\":{\"code\":5001,\"detail\":\"sign error\"}}}", id, antwortsign);
    } else if (strstr(raum, "System.Time")) {
        if (D.neu && !zu) {
            cJSON_Delete(j);
            return NMU_STUMM;
        }
        D.uhr = (int)cJSON_GetNumberValue(cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(j, "payload"), "time"), "timestamp"));
        l = snprintf(aus, sizeof aus, "{\"header\":{\"method\":\"SETACK\",\"messageId\":\"%s\",\"sign\":\"%s\",\"timestamp\":1700000001},\"payload\":{}}", id, antwortsign);
    } else if (toggle && D.neu && !zu) {
        cJSON_Delete(j);
        return NMU_STUMM;
    } else if (toggle) {
        D.an = strstr(t, "\"onoff\":1") != NULL;
        l = snprintf(aus, sizeof aus, "{\"header\":{\"method\":\"SETACK\",\"messageId\":\"%s\",\"uuid\":\"" UUID "\",\"sign\":\"%s\",\"timestamp\":1700000001},\"payload\":{}}", id, antwortsign);
    } else {
        l = snprintf(aus, sizeof aus, "{\"header\":{\"method\":\"GETACK\",\"messageId\":\"%s\",\"uuid\":\"" UUID "\",\"sign\":\"%s\",\"timestamp\":1700000001},"
                     "\"payload\":{\"all\":{\"digest\":{\"togglex\":[{\"channel\":0,\"onoff\":%d}]}}}}", id, antwortsign, D.an);
    }
    cJSON_Delete(j);
    if (zu) {
        char b[1200];
        const size_t bl = nmu_verschliessen(s, aus, (size_t)l, b, sizeof b);
        PRUEFE(bl && bl <= max);
        memcpy(antwort, b, bl);
        *n = bl;
    } else {
        PRUEFE((size_t)l <= max);
        memcpy(antwort, aus, (size_t)l);
        *n = (size_t)l;
    }
    return 200;
}

static nmu_ergebnis_t fuehre(const nmu_dose_t *d, int an)
{
    D.posts = D.gets = D.klar = D.zu = 0;
    return nmu_dose_ausfuehren(d, an, dose, NULL, &Q, P, sizeof P, ID, 1700000000, &A);
}
static void neu_dose(bool neu)
{
    memset(&D, 0, sizeof D);
    D.neu = neu;
    D.status_get = 404;
    D.key = KEY;
}

static void lokal(void)
{
    nmu_dose_t d = {.typ = NMU_T_MEROSS, .ip = "192.168.178.40", .schluessel = KEY, .kennung = UUID};
    g_fall = "Alte Firmware: alles im Klartext";
    neu_dose(false);
    PRUEFE(fuehre(&d, -1) == NMU_E_OK && !A.an && A.echt && !A.krypt && D.klar == 1 && !D.zu);
    PRUEFE(fuehre(&d, 1) == NMU_E_OK && D.an == 1 && D.klar == 1 && !D.zu);

    g_fall = "Neue Firmware: Schalten nur verschlüsselt";
    neu_dose(true);
    PRUEFE(fuehre(&d, -1) == NMU_E_OK && !A.krypt && D.klar == 1);
    PRUEFE(fuehre(&d, 1) == NMU_E_OK && A.art == NMU_A_SETACK && A.an && A.krypt && D.an == 1 && D.klar == 1 && D.zu == 1);
    PRUEFE(!strstr(D.letzte, "header"));                  // nichts Lesbares
    d.krypt = true;                                       // gemerkt: gleich richtig
    PRUEFE(fuehre(&d, 0) == NMU_E_OK && !D.an && D.zu == 1 && !D.klar);
    PRUEFE(fuehre(&d, -1) == NMU_E_OK && !A.an && A.krypt && !strcmp(A.uuid, UUID) && D.zu == 1);
    d.krypt = false;

    g_fall = "Uhr der Steckdose: lesen, vergleichen, stellen, ohne zu schalten";
    for (int i = 0; i < 2; i++) {
        neu_dose(i);
        D.an = 1;
        PRUEFE(fuehre(&d, -1) == NMU_E_OK && A.zeit_s == 1700000001);
        PRUEFE(!nmu_uhr_daneben(&A, 1700000000) && !nmu_uhr_daneben(&A, 1700000031) && nmu_uhr_daneben(&A, 1700000032) && nmu_uhr_daneben(&A, 1699999970));
        PRUEFE(fuehre(&d, NMU_UHR) == NMU_E_OK && D.uhr == 1700000000 && D.an == 1 && D.zu == i);
        D.fremd_signiert = true;
        PRUEFE(fuehre(&d, -1) == NMU_E_OK && !nmu_uhr_daneben(&A, 1800000000));   // nur aus einer Antwort mit unserem Schlüssel
    }
    neu_dose(true);

    g_fall = "Neue Firmware ohne uuid: kein Schlüssel für die Verschlüsselung";
    d.kennung[0] = 0;
    PRUEFE(fuehre(&d, 1) == NMU_E_NETZ && D.klar == 1 && !D.zu && !D.an);
    PRUEFE(fuehre(&d, -1) == NMU_E_OK && A.echt && !strcmp(A.uuid, UUID));   // die uuid kommt beim Lesen

    g_fall = "Dose schweigt im Klartext ganz";
    neu_dose(true);
    D.stumm = true;
    snprintf(d.kennung, sizeof d.kennung, UUID);
    PRUEFE(fuehre(&d, -1) == NMU_E_OK && A.krypt && D.klar == 1 && D.zu == 1);

    g_fall = "Nicht erreichbar: kein zweiter Versuch";
    D.tot = true;
    PRUEFE(fuehre(&d, 1) == NMU_E_NETZ && !D.posts);

    g_fall = "Falscher Schlüssel";
    neu_dose(true);
    snprintf(d.schluessel, sizeof d.schluessel, "ffffffffffffffffffffffffffffffff");
    PRUEFE(fuehre(&d, -1) == NMU_E_SCHLUESSEL && !A.echt && D.posts == 1);
    snprintf(d.schluessel, sizeof d.schluessel, KEY);

    g_fall = "Antwort nicht mit unserem Schlüssel unterschrieben: uuid nicht merken";
    neu_dose(false);
    D.fremd_signiert = true;
    d.kennung[0] = 0;
    PRUEFE(fuehre(&d, -1) == NMU_E_OK && !A.echt);
    PRUEFE(!nmu_antwort_echt("{\"header\":{\"messageId\":\"" ID "\"}}", 60, KEY, ID) && !nmu_antwort_echt("x", 1, KEY, ID));

    g_fall = "Schlüssel abgelehnt: nie von selbst wiederholen";
    nmu_t m;
    nmu_init(&m);
    nmu_auftrag_t a = nmu_schritt(&m, 1000);
    nmu_ergebnis(&m, 1000, &a, NMU_E_SCHLUESSEL, false);
    nmu_anhalten(&m);
    PRUEFE(a.tun == NMU_TUN_LESEN && nmu_schritt(&m, 86400000).tun == NMU_TUN_NICHTS && nmu_anzeige(&m, 86400000, true) == 3);
    nmu_lage_t l = {.betrieb = NMU_B_JA};                  // auch die Automatik löst nichts aus
    const nmu_regeln_t r = {.einschalten = NMU_EIN_MASCHINE, .aus_mit_standby = true};
    int fragen = 0;
    int64_t t = 86400000;
    for (int i = 0; i < 40; i++) {
        l.betrieb = i & 1 ? NMU_B_JA : NMU_B_NEIN;
        for (int s = 0; s < 60; s++, t += 1000) {
            nmu_maschine(&m, t, &l, &r);
            fragen += nmu_schritt(&m, t).tun != NMU_TUN_NICHTS;
        }
    }
    PRUEFE(!fragen);
    for (int i = 0; i < 3; i++, t += 200000) {             // ein Tipp = ein Versuch, auch wenn die Dose inzwischen schweigt
        nmu_hand(&m, t, true, NMU_Q_WEB);
        a = nmu_schritt(&m, t);
        PRUEFE(a.tun == NMU_TUN_LESEN);
        nmu_ergebnis(&m, t, &a, i ? NMU_E_NETZ : NMU_E_SCHLUESSEL, false);
        if (!i) nmu_anhalten(&m);
        PRUEFE(nmu_schritt(&m, t + 100000).tun == NMU_TUN_NICHTS && m.schluessel_falsch);
    }
    nmu_hand(&m, t, true, NMU_Q_WEB);
    a = nmu_schritt(&m, t);
    nmu_ergebnis(&m, t, &a, NMU_E_OK, false);
    PRUEFE(!m.schluessel_falsch && nmu_schritt(&m, t + 200).tun == NMU_TUN_SCHALTEN);
    nmu_init(&m);
    nmu_anhalten(&m);
    nmu_neu_verbinden(&m);                                  // neuer Schlüssel
    PRUEFE(nmu_schritt(&m, t).tun == NMU_TUN_LESEN);
}

// ------------------------------------------------------------------ Suche
static nmu_typ_t TYP;
static char KENNUNG[40], NAME[NMU_NAME_MAX];
static bool g_fragen = true;
static bool erkenne(const char *mac)
{
    D.posts = D.gets = 0;
    KENNUNG[0] = 0;
    return nmu_dose_erkennen("192.168.178.40", mac, g_fragen, dose, NULL, &Q, P, sizeof P, ID, 1700000000, &TYP, KENNUNG, NAME);
}

static void suche(void)
{
    g_fall = "Hardwareadressen von Meross";
    PRUEFE(nmu_meross_mac("48e1e9000001") && nmu_meross_mac("c4e7ae000001") && nmu_meross_mac("34298f1aaaaa"));
    PRUEFE(!nmu_meross_mac("34298f2aaaaa") && !nmu_meross_mac("") && !nmu_meross_mac("48e1e8000001"));

    g_fall = "Suche: Hardwareadresse reicht, keine Abfrage ohne Unterschrift";
    neu_dose(true);
    PRUEFE(erkenne(MAC) && TYP == NMU_T_MEROSS && !KENNUNG[0] && !NAME[0] && D.posts == 0);
    D.stumm = true;
    PRUEFE(erkenne(MAC) && TYP == NMU_T_MEROSS && D.posts == 0);
    D.status_get = NMU_STUMM;                              // schließt sogar das
    PRUEFE(erkenne(MAC) && TYP == NMU_T_MEROSS && D.posts == 0 && D.gets == 1);

    g_fall = "Suche: fremde Hardwareadresse, eine Abfrage";
    neu_dose(true);
    PRUEFE(erkenne("aabbcc000001") && TYP == NMU_T_MEROSS && !strcmp(KENNUNG, UUID) && D.posts == 1);
    PRUEFE(!strncmp(D.letzte, "{\"header\"", 9) && strstr(D.letzte, "\"sign\":\"\""));
    PRUEFE(erkenne("") && D.posts == 1);
    D.stumm = true;
    PRUEFE(!erkenne("aabbcc000001") && D.posts == 1);      // irgendein Gerät, das schweigt, ist kein Treffer

    neu_dose(true);
    g_fragen = false;
    PRUEFE(!erkenne("aabbcc000001") && !D.posts && erkenne(MAC) && !D.posts);
    g_fragen = true;

    g_fall = "Suche wiederholt: nicht noch einmal fragen, bekannte Treffer zeigen";
    static nmu_gefragt_t g;
    PRUEFE(nmu_fragen(&g, 40, 5000) && !nmu_fragen(&g, 40, 6000) && nmu_fragen(&g, 41, 6000) && !nmu_fragen(&g, 40, 5000 + 1199999));
    PRUEFE(nmu_fragen(&g, 40, 5000 + 1200000) && !nmu_fragen(&g, 40, 5000 + 1200001) && nmu_fragen(&g, 0, 0) && !nmu_fragen(&g, 0, 1));
    static nmu_fund_t z[NMU_FUNDE_MAX];
    nmu_fund_t eins = {.typ = NMU_T_MEROSS, .ip = "192.168.178.40", .kennung = UUID, .mac = "aabbcc000001"};
    nmu_fund_t zwei = {.typ = NMU_T_SHELLY, .ip = "192.168.178.41", .kennung = "S"};
    int zn = nmu_fund_melden(z, 0, &eins, "");
    zn = nmu_fund_melden(z, zn, &zwei, "");
    nmu_funde_beginnen(z, zn);
    PRUEFE(zn == 2 && z[0].alt && z[1].alt && nmu_fund_gilt_noch(z, zn, "192.168.178.40", "aabbcc000001") && !z[0].alt);
    PRUEFE(!nmu_fund_gilt_noch(z, zn, "192.168.178.40", "aabbcc000002") && !nmu_fund_gilt_noch(z, zn, "192.168.178.49", ""));
    PRUEFE(!nmu_fund_gilt_noch(z, zn, "192.168.178.41", ""));   // Shelly wird immer frisch erkannt
    zn = nmu_funde_ende(z, zn);
    PRUEFE(zn == 1 && !strcmp(z[0].kennung, UUID));
    snprintf(eins.name, sizeof eins.name, "neu");
    nmu_funde_beginnen(z, zn);
    zn = nmu_fund_melden(z, zn, &eins, "");                 // gleiche Adresse: ersetzt, nicht doppelt
    PRUEFE(zn == 1 && !strcmp(z[0].name, "neu") && !z[0].alt);

    g_fall = "Suche: im Netz, nimmt aber keine Verbindung an";
    zn = nmu_fund_stumm(z, 0, "192.168.178.40", MAC, "");
    PRUEFE(zn == 1 && z[0].typ == NMU_T_MEROSS && !z[0].kennung[0] && !strcmp(z[0].mac, MAC) && !strcmp(z[0].ip, "192.168.178.40"));
    PRUEFE(nmu_fund_stumm(z, 1, "192.168.178.41", "aabbcc000001", "") == 1 && nmu_fund_stumm(z, 1, "192.168.178.41", "", "") == 1);
    snprintf(z[0].kennung, sizeof z[0].kennung, UUID);
    nmu_funde_beginnen(z, zn);
    zn = nmu_funde_ende(z, nmu_fund_stumm(z, zn, "192.168.178.40", MAC, ""));
    PRUEFE(zn == 1 && !strcmp(z[0].kennung, UUID));         // bekannte uuid bleibt
    nmu_funde_beginnen(z, zn);
    PRUEFE(!nmu_funde_ende(z, nmu_fund_stumm(z, zn, "192.168.178.40", "", "")));   // gar nicht mehr im Netz

    g_fall = "Suche: Meross-Hardware mit anderer Firmware";
    neu_dose(true);
    D.status_get = 200;                                    // antwortet auf /shelly und /cm mit etwas anderem
    PRUEFE(!erkenne(MAC) && D.posts == 0);

    g_fall = "Dieselbe Steckdose";
    nmu_fund_t f = {.typ = NMU_T_MEROSS, .ip = "192.168.178.41", .mac = MAC};
    PRUEFE(nmu_selbe_dose(NMU_T_MEROSS, UUID, &f) && !nmu_selbe_dose(NMU_T_MEROSS, UUID2, &f) && !nmu_selbe_dose(NMU_T_MEROSS, "", &f));
    PRUEFE(!nmu_selbe_dose(NMU_T_SHELLY, UUID, &f));
    snprintf(f.kennung, sizeof f.kennung, UUID2);          // die uuid geht vor
    PRUEFE(!nmu_selbe_dose(NMU_T_MEROSS, UUID, &f) && nmu_selbe_dose(NMU_T_MEROSS, UUID2, &f));
    f.kennung[0] = 0;
    const nmu_dose_t d = {.typ = NMU_T_MEROSS, .ip = "192.168.178.40", .schluessel = KEY, .kennung = UUID};
    PRUEFE(nmu_folgen(&d, &f) == NMU_F_JA);                // stumm unter neuer Adresse
    snprintf(f.mac, sizeof f.mac, "48e1e9000002");
    PRUEFE(nmu_folgen(&d, &f) == NMU_F_NEIN);
    static nmu_fund_t l[NMU_FUNDE_MAX];
    snprintf(f.mac, sizeof f.mac, MAC);
    PRUEFE(nmu_fund_melden(l, NMU_FUNDE_MAX, &f, UUID) == NMU_FUNDE_MAX && !strcmp(l[NMU_FUNDE_MAX - 1].mac, MAC));
}

// ------------------------------------------------------------------ Einrichten
static const uint8_t NETZ_IP[4] = {192, 168, 178, 20}, NETZ_MASKE[4] = {255, 255, 255, 0};
static const char *entwirf(const char *json, nmu_dose_t *k, const nmu_fund_t *f, int n)
{
    cJSON *b = cJSON_Parse(json);
    const char *r = nmu_entwerfen(b, k, NETZ_IP, NETZ_MASKE, f, n);
    cJSON_Delete(b);
    return r;
}
static void einrichten(void)
{
    const nmu_fund_t f[3] = {{.typ = NMU_T_MEROSS, .ip = "192.168.178.40", .mac = MAC},
                             {.typ = NMU_T_MEROSS, .ip = "192.168.178.41", .mac = "48e1e9000002"},
                             {.typ = NMU_T_SHELLY, .ip = "192.168.178.42", .kennung = "S", .name = "Lampe"}};
    g_fall = "Einrichten ohne uuid";
    nmu_dose_t k = {0};
    PRUEFE(!entwirf("{\"typ\":\"meross\",\"adresse\":\"192.168.178.40\",\"schluessel\":\"" KEY "\"}", &k, f, 3));
    PRUEFE(nmu_dose_eingerichtet(&k) && !k.kennung[0] && !strcmp(k.schluessel, KEY));

    g_fall = "Stumme Dose, uuid schon gemerkt: nichts verlieren";
    snprintf(k.kennung, sizeof k.kennung, UUID);
    snprintf(k.name, sizeof k.name, "Kaffee");              // so liegt auch eine früher über das Meross-Konto eingerichtete im NVS
    PRUEFE(!entwirf("{\"typ\":\"meross\",\"adresse\":\"192.168.178.40\"}", &k, f, 3) && !strcmp(k.schluessel, KEY) && !strcmp(k.kennung, UUID) &&
           !strcmp(k.name, "Kaffee"));
    const nmu_fund_t fremd[1] = {{.typ = NMU_T_MEROSS, .ip = "192.168.178.40", .mac = "48e1e9000002"}};
    PRUEFE(!entwirf("{\"typ\":\"meross\",\"adresse\":\"192.168.178.40\"}", &k, fremd, 1) && !k.schluessel[0] && !k.kennung[0]);   // andere Dose

    g_fall = "Name aus der Suche";
    memset(&k, 0, sizeof k);
    PRUEFE(!entwirf("{\"typ\":\"shelly\",\"adresse\":\"192.168.178.42\"}", &k, f, 3) && !strcmp(k.name, "Lampe"));
    PRUEFE(!entwirf("{\"adresse\":\"192.168.178.77\"}", &k, f, 3) && !k.name[0]);
}

int main(void)
{
    krypt();
    lokal();
    suche();
    einrichten();
    printf("%d Prüfungen, %d Fehler\n", g_faelle, g_fehler);
    return g_fehler ? 1 : 0;
}
