// Host-Test für das Anlernen einer Meross-Steckdose ohne Konto: der tolerante HTTP-Leser (n_muehle_http.c, main/muehle_http.c gegen einen
// echten Socket) und der Ablauf (n_muehle_anlernen.c) gegen ein nachgebautes Einrichtungsnetz. Rückgabe 0 = alles gut.
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#include "../main/muehle_http.c"
#include "cJSON.h"
#include "n_muehle_anlernen.h"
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

// ------------------------------------------------------------------ HTTP-Leser
#define J "{\"header\":{\"method\":\"GETACK\"},\"payload\":{\"t\":\"}\\\"{\"}}"
static const struct { const char *fall, *roh; int status; const char *koerper; bool erst_zu; } H[] = {
    {"nach Vorschrift", "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 5\r\n\r\nHallo", 200, "Hallo", false},
    {"MSS310 2.1.16: nacktes LF, ohne Länge", "HTTP/1.1 200 OK\nContent-Type: application/json\r\n\r\n" J "\n", 200, J "\n", false},
    {"nur LF", "HTTP/1.1 200 OK\nContent-Length: 2\n\nab", 200, "ab", false},
    {"Base64 ohne Länge: erst das Schließen ist das Ende", "HTTP/1.1 200 OK\n\r\nQUJD", 200, "QUJD", true},
    {"leerer Körper ohne Länge", "HTTP/1.0 200 OK\r\n\r\n", 200, "", true},
    {"leerer Körper", "HTTP/1.1 200 OK\r\nCONTENT-LENGTH:0\r\n\r\n", 200, "", false},
    {"stückweise", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nHal\r\n2;x=y\r\nlo\r\n0\r\n\r\n", 200, "Hallo", false},
    {"Fehlerstatus", "HTTP/1.1 404 Not Found\r\nContent-Length: 1\r\n\r\nx", 404, "x", false},
    {"erst 100", "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nx", 200, "x", false}};
static const char *const KAPUTT[] = {"", "Hallo Welt, kein HTTP\r\n\r\n", "HTTP/1.1 2x0 OK\r\n\r\n", "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\nkurz", "HTTP/1.1 200 OK\r\nContent-Length: 99999999\r\n\r\n",
    "HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n9\r\nzu kurz", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nxyz\r\n",
    "HTTP/1.1 200 OK\r\nContent-Type: ab"};

static void leser(void)
{
    char b[512];
    int s;
    size_t l;
    for (size_t i = 0; i < sizeof H / sizeof *H; i++) {
        g_fall = H[i].fall;
        const size_t n = strlen(H[i].roh);
        // Byte für Byte: vor dem Ende nie fertig, außer beim ganzen JSON (danach kommt höchstens noch ein Zeilenende)
        for (size_t k = 0; k < n; k++) {
            memcpy(b, H[i].roh, k);
            const nmh_stand_t st = nmh_pruefen(b, k, false, &s, &l);
            PRUEFE(st == NMH_WEITER || (st == NMH_FERTIG && k + 2 >= n && !strncmp(b, H[i].koerper, l) && l + 1 >= strlen(H[i].koerper)));
        }
        memcpy(b, H[i].roh, n);
        PRUEFE(nmh_pruefen(b, n, false, &s, &l) == (H[i].erst_zu ? NMH_WEITER : NMH_FERTIG));
        memcpy(b, H[i].roh, n);
        PRUEFE(nmh_pruefen(b, n, true, &s, &l) == NMH_FERTIG && s == H[i].status && l == strlen(H[i].koerper) && !memcmp(b, H[i].koerper, l));
    }
    g_fall = "kaputte Antwort";
    for (size_t i = 0; i < sizeof KAPUTT / sizeof *KAPUTT; i++) {
        const size_t n = strlen(KAPUTT[i]);
        memcpy(b, KAPUTT[i], n);
        PRUEFE(nmh_pruefen(b, n, true, &s, &l) == NMH_KAPUTT);
    }
    PRUEFE(nmh_kopf(b, sizeof b, "10.10.10.1", "application/json", 12) == strlen(b) && strstr(b, "Content-Length: 12\r\n") && !nmh_kopf(b, 20, "10.10.10.1", "x", 1));
}

// Ein Server für eine Verbindung: liest die Anfrage und schickt die Teile mit Pausen
static struct { int fd, port; const char *teil[4]; int pause_ms; bool offen; char anfrage[2048]; size_t n; } SV;
static void *server(void *x)
{
    (void)x;
    const int c = accept(SV.fd, NULL, NULL);
    SV.n = 0;
    while (SV.n < sizeof SV.anfrage - 1) {
        const ssize_t r = recv(c, SV.anfrage + SV.n, sizeof SV.anfrage - 1 - SV.n, 0);
        if (r <= 0) break;
        SV.n += (size_t)r;
        SV.anfrage[SV.n] = 0;
        const char *k = strstr(SV.anfrage, "\r\n\r\n");
        if (k && strlen(k + 4) >= 2) break;
    }
    for (int i = 0; i < 4 && SV.teil[i]; i++) {
        send(c, SV.teil[i], strlen(SV.teil[i]), 0);
        usleep((useconds_t)SV.pause_ms * 1000);
    }
    if (SV.offen) usleep(400 * 1000);
    close(c);
    return NULL;
}

static int abruf(const char *a, const char *b, bool offen, int frist, char *antwort, size_t max, size_t *n, int64_t *dauer)
{
    pthread_t t;
    memset(SV.teil, 0, sizeof SV.teil);
    SV.teil[0] = a;
    SV.teil[1] = b;
    SV.offen = offen;
    SV.pause_ms = 40;
    pthread_create(&t, NULL, server, NULL);
    const int64_t ab = uhr();
    const int s = nmh_hole("127.0.0.1", SV.port, "application/json", "{}", 2, frist, antwort, max, n);
    *dauer = uhr() - ab;
    pthread_join(t, NULL);
    return s;
}

static void socket_pruefen(void)
{
    struct sockaddr_in a = {.sin_family = AF_INET};
    socklen_t l = sizeof a;
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    SV.fd = socket(AF_INET, SOCK_STREAM, 0);
    PRUEFE(!bind(SV.fd, (struct sockaddr *)&a, sizeof a) && !listen(SV.fd, 4) && !getsockname(SV.fd, (struct sockaddr *)&a, &l));
    SV.port = ntohs(a.sin_port);
    char b[256];
    size_t n;
    int64_t d;
    g_fall = "Körper kommt erst im zweiten Paket, ohne Länge";   // genau hier hört esp_http_client auf
    PRUEFE(abruf("HTTP/1.1 200 OK\nContent-Type: application/json\r\n\r\n", J "\n", false, 2000, b, sizeof b, &n, &d) == 200 && n >= strlen(J) && !memcmp(b, J, strlen(J)));
    PRUEFE(!strncmp(SV.anfrage, "POST /config HTTP/1.1\r\n", 23) && strstr(SV.anfrage, "\r\n\r\n{}"));
    g_fall = "vollständiges JSON, die Verbindung bleibt offen";
    PRUEFE(abruf("HTTP/1.1 200 OK\n\r\n", J, true, 2000, b, sizeof b, &n, &d) == 200 && n == strlen(J) && d < 350);
    g_fall = "geschlossen ohne Antwort";
    PRUEFE(abruf(NULL, NULL, false, 2000, b, sizeof b, &n, &d) == NMU_STUMM && !n);
    g_fall = "keine Antwort: Frist";
    PRUEFE(abruf(NULL, NULL, true, 150, b, sizeof b, &n, &d) == -1 && !n && d >= 140 && d < 350);
    g_fall = "Antwort länger als der Puffer";
    PRUEFE(abruf("HTTP/1.1 200 OK\nContent-Type: application/json\r\n\r\n", J, false, 1000, b, 60, &n, &d) == -1 && !n);
    g_fall = "abgeschnitten";
    PRUEFE(abruf("HTTP/1.1 200 OK\r\nContent-Length: 50\r\n\r\n", "kurz", false, 1000, b, sizeof b, &n, &d) == -1 && !n);
    close(SV.fd);
    g_fall = "niemand da";
    PRUEFE(nmh_hole("127.0.0.1", SV.port, "x", "{}", 2, 500, b, sizeof b, &n) == -1);
    PRUEFE(nmh_hole("keine", 80, "x", "{}", 2, 500, b, sizeof b, &n) == -1);
}

// ------------------------------------------------------------------ nachgebautes Einrichtungsnetz
#define UUID "2306271234567890123448e1e9abcdef"
#define MAC "48e1e9abcdef"
#define HW_MAC "48:e1:e9:ab:cd:ef"
#define SSID "Haus & Hof"
#define PW "gan\"z geheim\\1"
#define VORHER "ffeeddccbbaa99887766554433221100"
typedef enum { O_HEIM, O_UNTERWEGS, O_DOSE } ort_t;
static struct {
    // Eigenschaften
    bool ecdhe, wifix, wifi, nur_krypt, sign_pruefen, kein_key, ssid_klar, heim_offen, falsches_pw, kein_eintrag, spaet, kein_sys, kein_echt, fremde_uuid;
    bool liste_krypt, liste_klar, heim_krypt, wifi_alt, leere_uuid_dort;
    int leere_uuid;
    int stumm_ab, kaputt_ab;          // ab der wievielten Anfrage keine bzw. eine kaputte Antwort (0 = nie)
    int liste_leer;                   // so viele Listen ohne unser WLAN
    int hin_scheitert, daheim_nie, wifi_stumm, wifi_fehler, key_fehler, ecdh_kaputt, vormerken_scheitert, key_stumm, key_langsam;
    int64_t abbruch_ab;               // ab wann der Nutzer abgebrochen hat (0 = nie)
    const char *key;                  // gilt vor dem Anlernen, NULL = egal
    // Stand
    ort_t ort;
    int64_t ms;
    int anfragen, hin, zurueck, vorgemerkt, geschaltet, unverschluesselt, sweep;
    char ablauf[256], wifi_bssid[24], wifi_ssid[64], wifi_pw[128], mqtt[20], uhrzeit[16];
    int kanal, chiffre, art;
    bool hat_wlan, offen_wieder, im_heim, netz_da;
    char schluessel[64], teil[33];
    int64_t wlan_ms;
    nma_neu_t merker;
    uint64_t esp_priv, dose_priv;
    nma_schritt_t schritte[32];
    int schritte_n;
} W;

#define PRIM 2305843009213693951ull    // 2^61 - 1: Spielzeug-Diffie-Hellman, der echte P-256 steht in main und ist eigens geprüft
static uint64_t hoch(uint64_t b, uint64_t e)
{
    unsigned __int128 r = 1, x = b % PRIM;
    for (; e; e >>= 1, x = x * x % PRIM)
        if (e & 1) r = r * x % PRIM;
    return (uint64_t)r;
}
static void punkt(uint64_t priv, uint8_t aus[65])
{
    const uint64_t p = hoch(5, priv);
    memset(aus, 0, 65);
    aus[0] = 4;
    memcpy(aus + 1, &p, 8);
}
static void gemeinsam(uint64_t priv, const uint8_t fremd[65], uint8_t aus[32])
{
    uint64_t p;
    memcpy(&p, fremd + 1, 8);
    p = hoch(p, priv);
    memset(aus, 7, 32);
    memcpy(aus, &p, 8);
}

static const char *txt(const cJSON *o, const char *n) { return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, n)); }
static const cJSON *obj(const cJSON *o, const char *n) { return cJSON_GetObjectItemCaseSensitive(o, n); }

static size_t antworten(char *aus, size_t max, const char *id, const char *methode, const char *name, const char *nutz, const char *key)
{
    char t[128], sign[33];
    const long zeit = 1700000000;
    snprintf(t, sizeof t, "%s%s%ld", id, key, zeit);
    nmu_md5_hex(t, strlen(t), sign);
    return (size_t)snprintf(aus, max, "{\"header\":{\"messageId\":\"%s\",\"method\":\"%s\",\"namespace\":\"%s\",\"sign\":\"%s\",\"timestamp\":%ld},\"payload\":%s}", id, methode, name,
                            sign, zeit, nutz);
}

static int dose(void *ctx, const char *ip, const char *koerper, size_t n, bool krypt, char *antwort, size_t max, size_t *an)
{
    (void)ctx;
    W.ms += 120;
    *an = 0;
    W.anfragen++;
    const bool heim = W.ort == O_HEIM;
    if (heim ? !(W.im_heim && !strcmp(ip, "192.168.1.77")) : !(W.ort == O_DOSE && W.netz_da && !strcmp(ip, NMA_ADRESSE))) {
        W.ms += NMA_FRIST_MS;
        return -1;
    }
    if (W.stumm_ab && W.anfragen >= W.stumm_ab) {
        W.ms += NMA_FRIST_MS;
        W.netz_da = false;
        return -1;
    }
    static char k[4096];
    PRUEFE(n && n < sizeof k && strlen(koerper) == n);
    memcpy(k, koerper, n + 1);
    char heim_schluessel[33];
    if (krypt && heim) {                  // im Heimnetz gilt der Schlüssel aus uuid, Geräteschlüssel und Hardwareadresse
        PRUEFE(nmu_krypt_schluessel(UUID, W.schluessel, heim_schluessel));
        snprintf(W.teil, sizeof W.teil, "%s", heim_schluessel);
    }
    if (!krypt && ((heim && W.heim_krypt) || (W.liste_krypt && strstr(k, "Config.WifiList")))) return NMU_STUMM;
    if (krypt && W.liste_klar && !heim) return NMU_STUMM;
    if (krypt) {
        if (!W.teil[0]) return NMU_STUMM;
        n = nmu_oeffnen(W.teil, k, n);
        k[n] = 0;
    }
    cJSON *j = cJSON_ParseWithLength(k, n);
    const cJSON *kopf = obj(j, "header"), *nutz = obj(j, "payload");
    const char *name = txt(kopf, "namespace"), *methode = txt(kopf, "method"), *id = txt(kopf, "messageId"), *sign = txt(kopf, "sign");
    PRUEFE(j && name && methode && id && strlen(id) == 32 && sign);
    if (!j || !name || !methode || !id || !sign) {
        cJSON_Delete(j);
        return -1;
    }
    const bool set = !strcmp(methode, "SET");
    if (strstr(name, "Control")) W.geschaltet++;
    if (set && !krypt && W.nur_krypt && strcmp(name, "Appliance.Encrypt.ECDHE")) {   // neue Firmware: schließt
        W.unverschluesselt++;
        cJSON_Delete(j);
        return NMU_STUMM;
    }
    snprintf(W.ablauf + strlen(W.ablauf), sizeof W.ablauf - strlen(W.ablauf), "%s%s%s", W.ablauf[0] ? " " : "", heim ? "heim:" : "", strrchr(name, '.') + 1);
    char t[200], soll[33];
    static char nz[4096];
    snprintf(t, sizeof t, "%s%s%lld", id, W.schluessel[0] ? W.schluessel : W.key ? W.key : "", (long long)cJSON_GetNumberValue(obj(kopf, "timestamp")));
    nmu_md5_hex(t, strlen(t), soll);
    const char *m = set ? "SETACK" : "GETACK";
    snprintf(nz, sizeof nz, "{}");
    if (W.wifi_alt && !strncmp(strrchr(name, '.') + 1, "Wifi", 4) && strcmp(strrchr(name, '.') + 1, "WifiList")) {   // der neue Schlüssel gilt erst nach dem Neustart
        snprintf(t, sizeof t, "%s%s%lld", id, W.key, (long long)cJSON_GetNumberValue(obj(kopf, "timestamp")));
        nmu_md5_hex(t, strlen(t), soll);
    }
    if ((W.sign_pruefen || heim) && strcmp(sign, soll)) {
        m = "ERROR";
        snprintf(nz, sizeof nz, "{\"error\":{\"code\":5001,\"detail\":\"sign error\"}}");
    } else if (!strcmp(name, "Appliance.System.All")) {
        snprintf(nz, sizeof nz, "{\"all\":{\"system\":{\"hardware\":{\"type\":\"mss210\",\"version\":\"4.0.0\",\"uuid\":\"%s\",\"macAddress\":\"" HW_MAC "\"},\"firmware\":{\"wifiMac\":\"48:E1:E9:AB:CD:F0\"}},"
                 "\"digest\":{\"togglex\":[{\"channel\":0,\"onoff\":0}]}}}", W.fremde_uuid && heim ? "2306271234567890123448e1e9999999" : (heim ? W.leere_uuid-- > 0 : W.leere_uuid_dort) ? "" : UUID);
        if (W.kein_sys) snprintf(nz, sizeof nz, "{\"all\":{}}");
    } else if (!strcmp(name, "Appliance.System.Ability")) {
        snprintf(nz, sizeof nz, "{\"ability\":{\"Appliance.System.All\":{}%s%s%s%s}}", W.kein_key ? "" : ",\"Appliance.Config.Key\":{}", W.wifi ? ",\"Appliance.Config.Wifi\":{}" : "",
                 W.wifix ? ",\"Appliance.Config.WifiX\":{}" : "", W.ecdhe ? ",\"Appliance.Encrypt.ECDHE\":{}" : "");
    } else if (!strcmp(name, "Appliance.Config.WifiList")) {
        char b[64];
        if (W.ssid_klar) snprintf(b, sizeof b, "%s", SSID);
        else nmu_b64(b, sizeof b, SSID, strlen(SSID));
        const bool da = !W.kein_eintrag && W.liste_leer-- <= 0;
        snprintf(nz, sizeof nz, "{\"wifiList\":[{\"ssid\":\"TmFjaGJhcg==\",\"bssid\":\"aa:aa:aa:aa:aa:aa\",\"signal\":100,\"channel\":1,\"encryption\":6,\"cipher\":3}%s%s%s%s%s]}",
                 da ? ",{\"ssid\":\"" : "", da ? b : "", da ? "\",\"bssid\":\"11:22:33:44:55:66\",\"signal\":40,\"channel\":11,\"encryption\":6,\"cipher\":3},{\"ssid\":\"" : "", da ? b : "",
                 da ? "\",\"bssid\":\"11-22-33-44-55-77\",\"signal\":88,\"channel\":6,\"encryption\":8,\"cipher\":4}" : "");
    } else if (!strcmp(name, "Appliance.Encrypt.ECDHE")) {
        char pub[128];
        const char *p = txt(obj(nutz, "ecdhe"), "pubkey");
        size_t l = 0;
        PRUEFE(p && cJSON_GetNumberValue(obj(obj(nutz, "ecdhe"), "step")) == 1);
        snprintf(pub, sizeof pub, "%s", p ? p : "");
        PRUEFE(nmu_b64_zurueck(pub, strlen(pub), &l) && l == 65);
        uint8_t eigen[65], g[32];
        punkt(W.dose_priv, eigen);
        gemeinsam(W.dose_priv, (const uint8_t *)pub, g);
        nmu_md5_hex(g, 32, W.teil);
        nmu_b64(pub, sizeof pub, eigen, 65);
        snprintf(nz, sizeof nz, "{\"ecdhe\":{\"step\":2,\"pubkey\":\"%s\"}}", W.ecdh_kaputt ? "AAAA" : pub);
    } else if (!strcmp(name, "Appliance.System.Time")) {
        snprintf(W.uhrzeit, sizeof W.uhrzeit, "%.0f", cJSON_GetNumberValue(obj(obj(nutz, "time"), "timestamp")));
    } else if (!strcmp(name, "Appliance.Config.Key")) {
        const cJSON *key = obj(nutz, "key"), *g = obj(key, "gateway");
        PRUEFE(W.vorgemerkt && !strcmp(W.merker.schluessel, txt(key, "key")) && !strcmp(W.merker.uuid, UUID));   // erst gespeichert, dann gesetzt
        PRUEFE(!strcmp(txt(key, "userId"), "0") && cJSON_GetNumberValue(obj(g, "port")) == NMA_MQTT_PORT && cJSON_GetNumberValue(obj(g, "secondPort")) == NMA_MQTT_PORT &&
               cJSON_GetNumberValue(obj(g, "redirect")) == 1 && !strcmp(txt(g, "secondHost"), txt(g, "host")));
        if (W.key_fehler) {
            m = "ERROR";
            snprintf(nz, sizeof nz, "{\"error\":{\"code\":5000}}");
        } else {
            snprintf(W.schluessel, sizeof W.schluessel, "%s", txt(key, "key"));
            snprintf(W.mqtt, sizeof W.mqtt, "%s", txt(g, "host"));
            if (W.key_langsam) W.ms = 1000000 + NMA_FUNK_MS + 1;
            if (W.key_stumm) {        // übernommen, aber die Antwort geht verloren
                W.key_stumm = 0;
                cJSON_Delete(j);
                return NMU_STUMM;
            }
        }
    } else if (!strcmp(name, "Appliance.Config.Wifi") || !strcmp(name, "Appliance.Config.WifiX")) {
        const cJSON *w = obj(nutz, "wifi");
        size_t l = 0;
        char b[256];
        snprintf(b, sizeof b, "%s", txt(w, "ssid"));
        PRUEFE(nmu_b64_zurueck(b, strlen(b), &l));
        snprintf(W.wifi_ssid, sizeof W.wifi_ssid, "%.*s", (int)l, b);
        W.wifi_pw[0] = 0;
        if (txt(w, "password")) {
            snprintf(b, sizeof b, "%s", txt(w, "password"));
            if (name[strlen(name) - 1] == 'X') {
                char s[33];
                nmu_md5_hex("mss210" UUID HW_MAC, strlen("mss210" UUID HW_MAC), s);
                l = nmu_oeffnen(s, b, strlen(b));
            } else PRUEFE(nmu_b64_zurueck(b, strlen(b), &l));
            snprintf(W.wifi_pw, sizeof W.wifi_pw, "%.*s", (int)l, b);
        }
        snprintf(W.wifi_bssid, sizeof W.wifi_bssid, "%s", txt(w, "bssid"));
        W.kanal = (int)cJSON_GetNumberValue(obj(w, "channel"));
        W.art = (int)cJSON_GetNumberValue(obj(w, "encryption"));
        W.chiffre = (int)cJSON_GetNumberValue(obj(w, "cipher"));
        if (W.wifi_fehler) {
            m = "ERROR";
            snprintf(nz, sizeof nz, "{\"error\":{\"code\":5000}}");
        } else {
            W.hat_wlan = true;
            W.wlan_ms = W.ms;
            W.netz_da = false;
            if (W.wifi_stumm) {
                cJSON_Delete(j);
                return NMU_STUMM;
            }
        }
    }
    const char *mit = heim && W.kein_echt ? "falsch" : W.schluessel;
    size_t l = antworten(antwort, max, id, m, name, nz, mit);
    if (W.kaputt_ab && W.anfragen >= W.kaputt_ab) l = 20;
    if (krypt) {
        static char z[8192];
        l = nmu_verschliessen(W.teil, antwort, l, z, sizeof z);
        memcpy(antwort, z, l);
    }
    cJSON_Delete(j);
    PRUEFE(l < max);
    *an = l;
    return 200;
}

static bool hin(void *ctx, const nma_netz_t *n)
{
    (void)ctx;
    PRUEFE(W.ort == O_HEIM && nma_netz_ok(n->ssid));
    W.hin++;
    W.ms += 4000;
    W.ort = O_UNTERWEGS;
    if (W.hin_scheitert) return false;
    W.ort = O_DOSE;
    return true;
}
static void zurueck(void *ctx) { (void)ctx; W.zurueck++; W.ort = O_HEIM; }
static bool daheim(void *ctx) { (void)ctx; return W.ort == O_HEIM && !W.daheim_nie; }
static bool offen(void *ctx, const char *ssid)
{
    (void)ctx;
    PRUEFE(W.ort == O_HEIM && !strcmp(ssid, "Meross_SW_CDEF"));
    W.ms += 2500;
    return W.hat_wlan && W.falsches_pw && W.ms > W.wlan_ms + 40000;
}
static bool finden(void *ctx, const char mac[2][13], char ip[16])
{
    (void)ctx;
    PRUEFE(W.ort == O_HEIM);
    W.sweep++;
    W.ms += 9000;
    if (!W.hat_wlan || W.falsches_pw || W.ms < W.wlan_ms + (W.spaet ? 70000 : 15000)) return false;
    PRUEFE(!strcmp(mac[0], MAC) && !strcmp(mac[1], "48e1e9abcdf0"));
    W.im_heim = true;
    strcpy(ip, "192.168.1.77");
    return true;
}
static bool vormerken(void *ctx, const nma_neu_t *n)
{
    (void)ctx;
    if (W.vormerken_scheitert) return false;
    W.vorgemerkt++;
    W.merker = *n;
    return true;
}
static bool ecdh_neu(void *ctx, uint8_t eigen[65]) { (void)ctx; punkt(W.esp_priv, eigen); return true; }
static bool ecdh_geheim(void *ctx, const uint8_t f[65], uint8_t g[32]) { (void)ctx; gemeinsam(W.esp_priv, f, g); return true; }
static int64_t ms(void *ctx) { (void)ctx; return W.ms; }
static int64_t s_zeit = 1766600000;
static int64_t zeit(void *ctx) { (void)ctx; return s_zeit; }
static void warten(void *ctx, int m) { (void)ctx; W.ms += m; }
static uint32_t s_z = 1;
static void zufall(void *ctx, uint8_t *aus, size_t n)
{
    (void)ctx;
    for (size_t i = 0; i < n; i++) aus[i] = (uint8_t)((s_z = s_z * 1103515245u + 12345u) >> 16);
}
static void schritt(void *ctx, nma_schritt_t s)
{
    (void)ctx;
    if (W.schritte_n < 32) W.schritte[W.schritte_n++] = s;
}

static bool abbruch(void *ctx) { (void)ctx; return W.abbruch_ab && W.ms >= W.abbruch_ab; }

static const nma_welt_t WELT = {NULL, hin, zurueck, daheim, offen, finden, dose, vormerken, ecdh_neu, ecdh_geheim, ms, zeit, warten, zufall, schritt, abbruch};
static nma_arbeit_t A;
static nma_neu_t N;
static const nma_netz_t NETZ = {.ssid = "Meross_SW_CDEF", .kanal = 6, .offen = true, false};
static nma_heim_t HEIM = {SSID, PW, "192.168.1.50"};

static void neu(const char *fall)
{
    g_fall = fall;
    memset(&W, 0, sizeof W);
    memset(&N, 0x55, sizeof N);
    W.wifi = W.netz_da = true;
    W.esp_priv = 123456789;
    W.dose_priv = 987654321;
    W.ms = 1000000;
}
static bool sauber(void)              // Der Arbeitsplatz enthält danach nichts Geheimes mehr
{
    const uint8_t *p = (const uint8_t *)&A;
    for (size_t i = 0; i < sizeof A; i++)
        if (p[i]) return false;
    return true;
}
static nma_ergebnis_t einrichten(const nma_neu_t *vorher)
{
    const int64_t ab = W.ms;
    const nma_ergebnis_t e = nma_einrichten(&NETZ, &HEIM, vorher, &WELT, &A, &N);
    PRUEFE(W.hin == 1 && W.zurueck >= 1 && W.ort == O_HEIM);        // immer zurück
    PRUEFE(W.ms - ab <= NMA_FUNK_MS + NMA_FRIST_MS && W.ms - ab < 90000);
    PRUEFE(!W.geschaltet && sauber());
    if (e != NMA_OK) PRUEFE(!N.schluessel[0]);
    return e;
}
static nma_ergebnis_t alles(void)
{
    nma_ergebnis_t e = einrichten(NULL);
    if (e == NMA_OK) e = nma_finden(&N, NETZ.ssid, &WELT, &A);
    PRUEFE(!W.geschaltet && sauber());
    return e;
}

static void netze(void)
{
    g_fall = "Einrichtungsnetze";
    PRUEFE(nma_netz_ok("Meross_SW_C643") && nma_netz_ok("Meross_MG_F72D") && !nma_netz_ok("meross_SW_1") && !nma_netz_ok("Meross_") && !nma_netz_ok("Meross") && !nma_netz_ok("FRITZ!Box") && !nma_netz_ok("") &&
           !nma_netz_ok("Meross_\n") && !nma_netz_ok("Meross_\"x"));
    nma_netz_t n[8] = {{"FRITZ!Box", {0}, 1, -20, true, false}, {"Meross_SW_AAAA", {1}, 1, -70, true, false}, {"Meross_SW_BBBB", {2}, 6, -40, true, false}, {"Meross_SW_CCCC", {3}, 6, -30, false, false},
                       {"Meross_SW_AAAA", {4}, 3, -50, true, false}, {"", {0x48, 0xe1, 0xe9, 1, 0xab, 0xcd}, 3, -60, true, false}, {"", {9}, 3, -10, true, false}, {"Meross_", {9}, 3, -10, true, false}};
    PRUEFE(nma_netze(n, 8) == 2 && !strcmp(n[0].ssid, "Meross_SW_BBBB") && !strcmp(n[1].ssid, "Meross_SW_AAAA") && n[1].bssid[0] == 4 && n[1].kanal == 3);
    PRUEFE(nma_netze(n, 0) == 0);
    const nma_netz_t meross = {.ssid = "Meross_SW_CDEF", .bssid = {0x48, 0xe1, 0xe9, 1, 2, 3}}, fremd = {.ssid = "Meross_SW_CDEF", .bssid = {2, 0, 0, 1, 2, 3}};
    nma_netz_t zwilling[2] = {fremd, meross};     // gleicher Name, das fremde sendet stärker: Das echte gilt
    zwilling[0].rssi = -20;
    zwilling[1].rssi = -70;
    zwilling[0].offen = zwilling[1].offen = true;
    PRUEFE(nma_netze(zwilling, 2) == 1 && !memcmp(zwilling[0].bssid, meross.bssid, 6));
    PRUEFE(!nma_nachfragen(&meross, 1) && nma_nachfragen(&fremd, 1) && nma_nachfragen(&meross, 2));
    char s[33];
    PRUEFE(nma_vermuten((const uint8_t[]){0x48, 0xe1, 0xe9, 1, 0xab, 0xcd}, s) && !strcmp(s, "Meross_SW_ABCD") && !nma_vermuten((const uint8_t[]){9, 9, 9, 1, 0xab, 0xcd}, s));
}

static void ablauf(void)
{
    neu("alte Firmware: Klartext, Config.Wifi");
    PRUEFE(alles() == NMA_OK);
    PRUEFE(!strcmp(W.ablauf, "All Ability WifiList Time Key Wifi heim:All"));
    PRUEFE(!strcmp(W.wifi_ssid, SSID) && !strcmp(W.wifi_pw, PW) && !strcmp(W.wifi_bssid, "11-22-33-44-55-77") && W.kanal == 6 && W.art == 8 && W.chiffre == 4);   // die stärkste, unverändert
    PRUEFE(!strcmp(W.mqtt, "192.168.1.50") && !strcmp(W.uhrzeit, "1766600000"));
    PRUEFE(strlen(N.schluessel) == 32 && !strcmp(N.schluessel, W.schluessel) && !strcmp(N.uuid, UUID) && !strcmp(N.ip, "192.168.1.77") && !strcmp(N.art, "mss210"));
    PRUEFE(W.schritte_n == 3 && W.schritte[0] == NMA_S_DORT && W.schritte[1] == NMA_S_ZURUECK && W.schritte[2] == NMA_S_FINDET);
    nmu_dose_t d;
    memset(&d, 0x33, sizeof d);
    nma_uebernehmen(&N, &d);
    PRUEFE(nmu_dose_eingerichtet(&d) && d.typ == NMU_T_MEROSS && !strcmp(d.ip, N.ip) && !strcmp(d.kennung, UUID) && !strcmp(d.schluessel, N.schluessel) && !d.passwort[0] && !d.name[0]);
    char erster[33];
    strcpy(erster, N.schluessel);

    neu("jedes Mal ein anderer Schlüssel");
    PRUEFE(alles() == NMA_OK && strcmp(erster, N.schluessel));

    neu("neue Firmware: Schlüsseltausch, dann alles verschlüsselt, WifiX");
    W.ecdhe = W.wifix = W.nur_krypt = true;
    PRUEFE(alles() == NMA_OK && !strcmp(W.ablauf, "All Ability ECDHE WifiList Time Key WifiX heim:All") && !W.unverschluesselt && !strcmp(W.wifi_pw, PW));
    neu("neue Firmware: WLAN-Liste nur verschlüsselt");
    W.ecdhe = W.wifix = W.nur_krypt = W.liste_krypt = true;
    PRUEFE(alles() == NMA_OK && !strcmp(W.wifi_pw, PW));
    neu("Schlüssel passt nicht zu ihrer Ableitung, Klartext geht");
    W.ecdhe = W.wifix = W.liste_klar = true;
    PRUEFE(alles() == NMA_OK && !strcmp(W.wifi_pw, PW));
    neu("antwortet im Heimnetz nur verschlüsselt");
    W.ecdhe = W.wifix = W.nur_krypt = W.heim_krypt = true;
    PRUEFE(alles() == NMA_OK && !strcmp(N.ip, "192.168.1.77"));
    neu("schickt im Heimnetz erst eine leere uuid (MSS310 2.1.16)");
    W.leere_uuid = 1;
    PRUEFE(alles() == NMA_OK);
    neu("prüft bei Config.Wifi noch die alte Unterschrift");
    W.sign_pruefen = W.wifi_alt = true;
    W.key = "meross";
    PRUEFE(alles() == NMA_OK && !strcmp(W.wifi_pw, PW));

    neu("Schlüsseltausch misslingt, Klartext geht");
    W.ecdhe = W.wifix = W.ecdh_kaputt = true;
    PRUEFE(alles() == NMA_OK && !strcmp(W.wifi_pw, PW));

    neu("WLAN-Namen als Text statt Base64");
    W.ssid_klar = true;
    PRUEFE(alles() == NMA_OK && !strcmp(W.wifi_ssid, SSID));

    neu("offenes Heimnetz: kein Passwort im Auftrag");
    W.wifix = true;
    const nma_heim_t mit = HEIM;
    HEIM.passwort[0] = 0;
    PRUEFE(alles() == NMA_OK && !W.wifi_pw[0]);
    HEIM = mit;

    neu("längster Name und längstes Passwort, verschlüsselt");
    W.ecdhe = W.wifix = W.nur_krypt = W.kein_eintrag = true;
    memset(HEIM.passwort, 'p', 64);
    PRUEFE(einrichten(NULL) == NMA_WLAN_FEHLT);
    neu("längstes Passwort, verschlüsselt");
    W.ecdhe = W.wifix = W.nur_krypt = true;
    PRUEFE(alles() == NMA_OK && strlen(W.wifi_pw) == 64);
    HEIM = mit;

    neu("prüft die Unterschrift: Schlüssel „meross“");
    W.sign_pruefen = true;
    W.key = "meross";
    PRUEFE(alles() == NMA_OK);
    neu("prüft die Unterschrift: leerer Schlüssel");
    W.sign_pruefen = true;
    W.key = "";
    PRUEFE(alles() == NMA_OK);
    neu("prüft die Unterschrift: Schlüssel vom abgebrochenen Versuch davor");
    W.sign_pruefen = true;
    W.key = VORHER;
    nma_neu_t v = {.schluessel = VORHER, .uuid = UUID};
    PRUEFE(einrichten(&v) == NMA_OK && nma_finden(&N, NETZ.ssid, &WELT, &A) == NMA_OK);
    neu("prüft die Unterschrift: fremder Schlüssel");
    W.sign_pruefen = true;
    W.key = "ganz anders";
    PRUEFE(einrichten(NULL) == NMA_ABGELEHNT && !W.vorgemerkt);

    neu("ohne gestellte Uhr: keine falsche Zeit setzen");
    s_zeit = 0;
    PRUEFE(alles() == NMA_OK && !strcmp(W.ablauf, "All Ability WifiList Key Wifi heim:All"));
    s_zeit = 1766600000;

    neu("startet neu, bevor sie das WLAN bestätigt");
    W.wifi_stumm = true;
    PRUEFE(alles() == NMA_OK);

    neu("das WLAN steht erst in der zweiten Liste");
    W.liste_leer = 1;
    PRUEFE(alles() == NMA_OK && !strcmp(W.ablauf, "All Ability WifiList WifiList Time Key Wifi heim:All"));

    neu("kommt spät ins Heimnetz");
    W.spaet = true;
    PRUEFE(alles() == NMA_OK && W.sweep > 3);
}

static void fehler(void)
{
    neu("Einrichtungsnetz nicht erreicht");
    W.hin_scheitert = true;
    PRUEFE(einrichten(NULL) == NMA_VERBINDEN && !W.anfragen && !W.vorgemerkt);
    neu("unser WLAN fehlt in der Liste: Steckdose bleibt unberührt");
    W.kein_eintrag = true;
    PRUEFE(einrichten(NULL) == NMA_WLAN_FEHLT && !strstr(W.ablauf, "Key") && !W.vorgemerkt);
    neu("ohne Config.Key");
    W.kein_key = true;
    PRUEFE(einrichten(NULL) == NMA_KANN_NICHT && !W.vorgemerkt);
    neu("ohne Config.Wifi und Config.WifiX");
    W.wifi = false;
    PRUEFE(einrichten(NULL) == NMA_KANN_NICHT);
    neu("System.All mit leerer uuid: nichts, was sich später finden ließe");
    W.leere_uuid_dort = true;
    PRUEFE(einrichten(NULL) == NMA_DOSE && !W.vorgemerkt);
    neu("System.All ohne uuid");
    W.kein_sys = true;
    PRUEFE(einrichten(NULL) == NMA_DOSE);
    neu("Vormerken scheitert: Schlüssel nicht setzen");
    W.vormerken_scheitert = true;
    PRUEFE(einrichten(NULL) == NMA_SPEICHER && !strstr(W.ablauf, "Key"));
    neu("Schlüssel abgelehnt");
    W.key_fehler = true;
    PRUEFE(einrichten(NULL) == NMA_ABGELEHNT && !strstr(W.ablauf, "Wifi "));
    neu("Schlüssel übernommen, Antwort verloren: Danach gilt bei ihr schon der neue");
    W.sign_pruefen = W.key_stumm = true;
    W.key = "meross";
    PRUEFE(alles() == NMA_OK && !strcmp(W.ablauf, "All Ability WifiList Time Key Key Key Key Wifi heim:All"));
    neu("Frist nach dem Schlüssel um: Das WLAN hat sie nie bekommen, Suchen hätte keinen Sinn");
    W.key_langsam = true;
    PRUEFE(einrichten(NULL) == NMA_FRIST && !strstr(W.ablauf, "Wifi ") && W.vorgemerkt == 1);
    neu("WLAN abgelehnt");
    W.wifi_fehler = true;
    PRUEFE(einrichten(NULL) == NMA_ABGELEHNT);

    for (int i = 1; i <= 6; i++) {
        neu("Steckdose weg mitten im Ablauf");
        W.stumm_ab = i;
        const nma_ergebnis_t e = einrichten(NULL);
        // Beim letzten Auftrag ist offen, ob sie ihn noch bekam: dann im Heimnetz suchen
        PRUEFE(i < 6 ? e == NMA_DOSE || e == NMA_FRIST : e == NMA_OK);
        PRUEFE((i > 3) == (W.vorgemerkt > 0));   // die Uhr ist der letzte Auftrag davor und nicht entscheidend
        neu("kaputte Antwort mitten im Ablauf");
        W.kaputt_ab = i;
        const nma_ergebnis_t k = einrichten(NULL);
        PRUEFE(i < 6 ? k == NMA_DOSE || k == NMA_FRIST : k == NMA_OK);
        neu("neue Firmware, weg mitten im Ablauf");
        W.ecdhe = W.wifix = W.nur_krypt = true;
        W.stumm_ab = i;
        PRUEFE(einrichten(NULL) != NMA_OK || i > 6);
    }

    neu("falsches WLAN: Sie wartet wieder auf die Einrichtung");
    W.falsches_pw = true;
    PRUEFE(alles() == NMA_WIEDER_OFFEN);
    neu("nicht zu finden");
    PRUEFE(einrichten(NULL) == NMA_OK);
    W.hat_wlan = false;
    int64_t ab = W.ms;
    PRUEFE(nma_finden(&N, NETZ.ssid, &WELT, &A) == NMA_NICHT_GEFUNDEN && W.ms - ab < NMA_FINDEN_MS + 30000 && N.schluessel[0]);   // der Schlüssel bleibt für später
    neu("nicht zu finden, Einrichtungsnetz unbekannt (nach einem Neustart)");
    N = (nma_neu_t){.schluessel = VORHER, .uuid = UUID, .mac = {MAC, "48e1e9abcdf0"}};
    PRUEFE(nma_finden(&N, "", &WELT, &A) == NMA_NICHT_GEFUNDEN);
    neu("nach einem Neustart: vorgemerkte Steckdose finden");
    N = (nma_neu_t){.schluessel = VORHER, .uuid = UUID, .mac = {MAC, "48e1e9abcdf0"}};
    W.hat_wlan = true;
    strcpy(W.schluessel, VORHER);
    PRUEFE(nma_finden(&N, "", &WELT, &A) == NMA_OK && !W.hin && !strcmp(N.ip, "192.168.1.77"));
    neu("beim Suchen abgebrochen");
    PRUEFE(einrichten(NULL) == NMA_OK);
    W.hat_wlan = false;
    ab = W.ms;
    W.abbruch_ab = ab + 10000;
    PRUEFE(nma_finden(&N, NETZ.ssid, &WELT, &A) == NMA_FRIST && W.ms - ab < 25000);
    W.daheim_nie = true;
    ab = W.ms;
    PRUEFE(nma_finden(&N, NETZ.ssid, &WELT, &A) == NMA_FRIST && W.ms == ab);
    neu("der ESP kommt nicht ins Heimnetz zurück");
    PRUEFE(einrichten(NULL) == NMA_OK);
    W.daheim_nie = true;
    ab = W.ms;
    PRUEFE(nma_finden(&N, NETZ.ssid, &WELT, &A) == NMA_HEIM && W.ms - ab < NMA_HEIM_MS + 5000);
    neu("unterschreibt nicht mit unserem Schlüssel");
    W.kein_echt = true;
    PRUEFE(alles() == NMA_SCHLUESSEL);
    neu("anderes Gerät mit derselben Hardwareadresse");
    W.fremde_uuid = true;
    PRUEFE(alles() == NMA_SCHLUESSEL);
}

static void stand(void)
{
    g_fall = "Stand für die App";
    nma_stand_t s = {.schritt = NMA_S_WAHL, .netze_n = 2, .rest_s = 12, .art = "mss210"};
    strcpy(s.netze[0].ssid, "Meross_SW_A");
    strcpy(s.netze[1].ssid, "Meross_SW_B");
    n_json_t j;
    nj_init(&j, 256);
    nma_json(&j, &s, true);
    PRUEFE(!strcmp(j.p, "{\"zustand\":\"wahl\",\"fehler\":null,\"rest_s\":12,\"vorgemerkt\":false,\"art\":\"mss210\",\"netze\":[\"Meross_SW_A\",\"Meross_SW_B\"]}"));
    nj_frei(&j);
    nj_init(&j, 256);
    s.schritt = NMA_S_FEHLER;
    s.ergebnis = NMA_WLAN_FEHLT;
    nma_json(&j, &s, false);
    PRUEFE(!strcmp(j.p, "{\"zustand\":\"fehler\",\"fehler\":\"wlan_fehlt\",\"rest_s\":12,\"vorgemerkt\":false,\"art\":\"\",\"netze\":[]}"));
    nj_frei(&j);
    for (int i = 0; i <= NMA_SPEICHER; i++) PRUEFE(nma_text((nma_ergebnis_t)i)[0]);
    for (int i = 0; i <= NMA_S_FEHLER; i++) PRUEFE(nma_schritt_text((nma_schritt_t)i)[0] && nma_laeuft((nma_schritt_t)i) == (i >= NMA_S_SUCHT && i <= NMA_S_FINDET && i != NMA_S_WAHL));
}

int main(void)
{
    leser();
    socket_pruefen();
    netze();
    ablauf();
    fehler();
    stand();
    printf("%d Prüfungen, %d Fehler\n", g_faelle, g_fehler);
    return g_fehler ? 1 : 0;
}
