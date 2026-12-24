// Host-Test von MQTT (n_mqtt.c, n_mqtt_kern.c): Themen, Discovery nach der Home-Assistant-Dokumentation, Homebridge-Werte,
// Befehle als Absichten der Quelle „mqtt“, Sperren.     mqtt_test <protokoll.json>   → "mqtt_test: N Prüfungen, F Fehler"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_intern.h"
#include "n_mqtt.h"

static int g_n, g_f;
#define PRUEFE(b)                                                        \
    do {                                                                 \
        g_n++;                                                           \
        if (!(b)) {                                                      \
            g_f++;                                                       \
            printf("  FEHLER %s:%d: %s\n", __FILE__, __LINE__, #b);      \
        }                                                                \
    } while (0)

static const uint8_t EIGENE[4] = {192, 168, 1, 40}, MASKE[4] = {255, 255, 255, 0};

static void eingaben(void)
{
    PRUEFE(nmq_server_art("192.168.1.5") == NMQ_S_IP);
    PRUEFE(nmq_server_art("homeassistant.local") == NMQ_S_HEIMNAME);
    PRUEFE(nmq_server_art("homeassistant") == NMQ_S_HEIMNAME);
    PRUEFE(nmq_server_art("broker.fritz.box") == NMQ_S_HEIMNAME);
    PRUEFE(nmq_server_art("broker.hivemq.com") == NMQ_S_FREMDNAME);
    PRUEFE(nmq_server_art("evil.local.example.com") == NMQ_S_FREMDNAME);
    PRUEFE(nmq_server_art("mqtt://1.2.3.4") == NMQ_S_UNGUELTIG);
    PRUEFE(nmq_server_art("user@host") == NMQ_S_UNGUELTIG);
    PRUEFE(nmq_server_art("a b") == NMQ_S_UNGUELTIG);
    PRUEFE(nmq_server_art("") == NMQ_S_UNGUELTIG);
    PRUEFE(nmq_server_art("999.1.1.1") == NMQ_S_UNGUELTIG);
    PRUEFE(nmq_klartext_erlaubt("192.168.1.5", EIGENE, MASKE));
    PRUEFE(!nmq_klartext_erlaubt("192.168.2.5", EIGENE, MASKE));
    PRUEFE(!nmq_klartext_erlaubt("8.8.8.8", EIGENE, MASKE));
    PRUEFE(nmq_klartext_erlaubt("ha.local", EIGENE, MASKE));
    PRUEFE(!nmq_klartext_erlaubt("broker.example.com", EIGENE, MASKE));
    PRUEFE(nmq_thema_gueltig("rocket/a"));
    PRUEFE(!nmq_thema_gueltig("rocket/+/set"));
    PRUEFE(!nmq_thema_gueltig("rocket/#"));
    PRUEFE(!nmq_thema_gueltig("/rocket"));
    PRUEFE(!nmq_thema_gueltig("rocket/"));
    PRUEFE(!nmq_thema_gueltig("a//b"));
    PRUEFE(!nmq_thema_gueltig("$SYS/x"));
    PRUEFE(!nmq_thema_gueltig(""));
    nmq_konfig_t k;
    memset(&k, 0, sizeof k);
    nmq_vorgaben(&k, "a1b2c3");
    PRUEFE(!k.server[0] && !nmq_pruefen(&k));   // ab Werk aus
    PRUEFE(!strcmp(k.basis, "rocket_a1b2c3") && !strcmp(k.praefix, "homeassistant") && k.discovery);
    strcpy(k.server, "192.168.1.5");
    PRUEFE(!nmq_pruefen(&k));
    PRUEFE(nmq_port(&k) == 1883);
    k.tls = true;
    PRUEFE(nmq_port(&k) == 8883);
    k.port = 1884;
    PRUEFE(nmq_port(&k) == 1884);
    strcpy(k.basis, "x/#");
    PRUEFE(nmq_pruefen(&k) && !strcmp(nmq_pruefen(&k), "basis"));
    // Basis = Präfix: Das eigene „online“ käme als Geburtsmeldung zurück, endlos
    nmq_vorgaben(&k, "a1b2c3");
    strcpy(k.basis, "homeassistant");
    PRUEFE(nmq_pruefen(&k) && !strcmp(nmq_pruefen(&k), "basis"));
    nmq_vorgaben(&k, "a1b2c3");
    strcpy(k.server, "http://x");
    PRUEFE(nmq_pruefen(&k) && !strcmp(nmq_pruefen(&k), "server"));
}

static nmq_konfig_t konfig(void)
{
    nmq_konfig_t k;
    memset(&k, 0, sizeof k);
    nmq_vorgaben(&k, "a1b2c3");
    strcpy(k.server, "192.168.1.5");
    return k;
}

static nmq_stand_t stand(void)
{
    nmq_stand_t s;
    nmq_stand_leer(&s);
    s.maschine = 1;
    s.bereit = 0;
    s.dampfkessel = 1;
    s.fehler_aktiv = 0;
    s.muehle = 0;
    s.kaffee_soll = 93;
    s.dampf_soll = 124;
    s.kaffee_ist = 92.46;
    s.dampf_ist = NAN;
    s.shot_s = 27.4;
    s.kaffee_lo = 40;
    s.kaffee_hi = 98;
    s.dampf_lo = 40;
    s.dampf_hi = 126;
    strcpy(s.zustand, "aufheizen");
    strcpy(s.fehler, "Kein Fehler");
    return s;
}

static cJSON *disc(const nmq_konfig_t *k, nmq_e_t e, const nmq_stand_t *s)
{
    static char b[NMQ_TEXT_MAX];
    const size_t n = nmq_discovery(k, "a1b2c3", "1.0", e, s, b, sizeof b);
    return n ? cJSON_Parse(b) : NULL;
}
static const char *t(const cJSON *j, const char *f)
{
    const char *x = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j, f));
    return x ? x : "(fehlt)";
}

static void themen_und_discovery(void)
{
    nmq_konfig_t k = konfig();
    nmq_stand_t s = stand();
    char a[NMQ_THEMA_MAX + 16];
    nmq_thema_stand(&k, NMQ_E_MASCHINE, a, sizeof a);
    PRUEFE(!strcmp(a, "rocket_a1b2c3/maschine"));
    nmq_thema_befehl(&k, NMQ_E_KAFFEE_SOLL, a, sizeof a);
    PRUEFE(!strcmp(a, "rocket_a1b2c3/kaffee_soll/set"));
    nmq_thema_status(&k, a, sizeof a);
    PRUEFE(!strcmp(a, "rocket_a1b2c3/status"));
    // Form wie im Beispiel der Dokumentation: homeassistant/switch/power_strip_outlet_1/config
    nmq_thema_discovery(&k, "a1b2c3", NMQ_E_MASCHINE, a, sizeof a);
    PRUEFE(!strcmp(a, "homeassistant/switch/r58_a1b2c3_maschine/config"));
    nmq_thema_discovery(&k, "a1b2c3", NMQ_E_KAFFEE_SOLL, a, sizeof a);
    PRUEFE(!strcmp(a, "homeassistant/number/r58_a1b2c3_kaffee_soll/config"));
    nmq_thema_discovery(&k, "a1b2c3", NMQ_E_BEREIT, a, sizeof a);
    PRUEFE(!strcmp(a, "homeassistant/binary_sensor/r58_a1b2c3_bereit/config"));

    for (int e = 0; e < NMQ_E_ANZAHL; e++) {
        cJSON *j = disc(&k, (nmq_e_t)e, &s);
        PRUEFE(j != NULL);
        if (!j) continue;
        const cJSON *d = cJSON_GetObjectItemCaseSensitive(j, "device");
        PRUEFE(!strncmp(t(j, "unique_id"), "r58_a1b2c3_", 11));
        PRUEFE(!strcmp(t(j, "availability_topic"), "rocket_a1b2c3/status"));
        PRUEFE(!strcmp(t(d, "identifiers"), "r58_a1b2c3") && !strcmp(t(d, "name"), k.name));
        nmq_thema_stand(&k, (nmq_e_t)e, a, sizeof a);
        PRUEFE(!strcmp(t(j, "state_topic"), a));
        nmq_thema_befehl(&k, (nmq_e_t)e, a, sizeof a);
        PRUEFE(nmq_hat_befehl((nmq_e_t)e) ? !strcmp(t(j, "command_topic"), a) : !cJSON_GetObjectItemCaseSensitive(j, "command_topic"));
        cJSON_Delete(j);
    }
    cJSON *j = disc(&k, NMQ_E_MASCHINE, &s);
    PRUEFE(!strcmp(t(j, "payload_on"), "true") && !strcmp(t(j, "payload_off"), "false"));
    cJSON_Delete(j);
    j = disc(&k, NMQ_E_DAMPF_SOLL, &s);
    PRUEFE(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j, "min")) == 40);
    PRUEFE(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j, "max")) == 126);
    PRUEFE(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j, "step")) == 1);
    PRUEFE(!strcmp(t(j, "unit_of_measurement"), "°C") && !strcmp(t(j, "device_class"), "temperature"));
    cJSON_Delete(j);
    j = disc(&k, NMQ_E_KAFFEE_IST, &s);
    PRUEFE(!strcmp(t(j, "state_class"), "measurement"));
    cJSON_Delete(j);
    j = disc(&k, NMQ_E_LEISTUNG, &s);
    PRUEFE(!strcmp(t(j, "device_class"), "power") && !strcmp(t(j, "unit_of_measurement"), "W") && !strcmp(t(j, "state_class"), "measurement"));
    cJSON_Delete(j);
    j = disc(&k, NMQ_E_ENERGIE, &s);
    PRUEFE(!strcmp(t(j, "device_class"), "energy") && !strcmp(t(j, "unit_of_measurement"), "kWh") && !strcmp(t(j, "state_class"), "total_increasing"));
    cJSON_Delete(j);
    j = disc(&k, NMQ_E_SHOT, &s);
    PRUEFE(!strcmp(t(j, "unit_of_measurement"), "s") && !strcmp(t(j, "device_class"), "duration"));
    cJSON_Delete(j);
    j = disc(&k, NMQ_E_FEHLER_AKTIV, &s);
    PRUEFE(!strcmp(t(j, "device_class"), "problem"));
    cJSON_Delete(j);
    strcpy(k.name, "Küche \"oben\" \\1");
    j = disc(&k, NMQ_E_MASCHINE, &s);
    PRUEFE(j && !strcmp(t(cJSON_GetObjectItemCaseSensitive(j, "device"), "name"), "Küche \"oben\" \\1"));
    cJSON_Delete(j);
    char klein[64];
    PRUEFE(nmq_discovery(&k, "a1b2c3", "1.0", NMQ_E_MASCHINE, &s, klein, sizeof klein) == 0);
    // Längste Eingaben passen in eine Nachricht
    memset(k.basis, 'b', sizeof k.basis - 1);
    memset(k.name, '"', sizeof k.name - 1);
    k.basis[sizeof k.basis - 1] = k.name[sizeof k.name - 1] = 0;
    for (int e = 0; e < NMQ_E_ANZAHL; e++) {
        static char b[NMQ_TEXT_MAX];
        PRUEFE(nmq_discovery(&k, "a1b2c3", "123456789012345678901234567890", (nmq_e_t)e, &s, b, sizeof b) > 0);
    }
}

static const char *wert(nmq_e_t e, const nmq_stand_t *s)
{
    static char b[96];
    nmq_wert_text(e, s, b, sizeof b);
    return b;
}

static void werte(void)
{
    nmq_stand_t s = stand();
    PRUEFE(!strcmp(wert(NMQ_E_MASCHINE, &s), "true"));
    PRUEFE(!strcmp(wert(NMQ_E_BEREIT, &s), "false"));
    PRUEFE(!strcmp(wert(NMQ_E_KAFFEE_SOLL, &s), "93"));
    PRUEFE(!strcmp(wert(NMQ_E_KAFFEE_IST, &s), "92.5"));
    PRUEFE(!strcmp(wert(NMQ_E_DAMPF_IST, &s), "None"));
    PRUEFE(!strcmp(wert(NMQ_E_SHOT, &s), "27.4"));
    PRUEFE(!strcmp(wert(NMQ_E_LEISTUNG, &s), "None") && !strcmp(wert(NMQ_E_ENERGIE, &s), "None"));
    s.leistung_w = 507.4, s.energie_kwh = 12.3456;
    PRUEFE(!strcmp(wert(NMQ_E_LEISTUNG, &s), "507") && !strcmp(wert(NMQ_E_ENERGIE, &s), "12.346"));
    PRUEFE(!strcmp(wert(NMQ_E_ZUSTAND, &s), "aufheizen"));
    s.maschine = NMQ_UNBEKANNT;
    s.zustand[0] = 0;
    PRUEFE(!strcmp(wert(NMQ_E_MASCHINE, &s), "None") && !strcmp(wert(NMQ_E_ZUSTAND, &s), "None"));
    PRUEFE(nmq_gibt(NMQ_E_MUEHLE, &s));
    s.muehle = NMQ_FEHLT;
    PRUEFE(!nmq_gibt(NMQ_E_MUEHLE, &s));
    s.fahrenheit = true;
    PRUEFE(!nmq_gibt(NMQ_E_KAFFEE_SOLL, &s) && !nmq_gibt(NMQ_E_DAMPF_SOLL, &s) && nmq_gibt(NMQ_E_KAFFEE_IST, &s));
    nmq_konfig_t k = konfig();
    cJSON *j = disc(&k, NMQ_E_KAFFEE_IST, &s);
    PRUEFE(!strcmp(t(j, "unit_of_measurement"), "°F"));
    cJSON_Delete(j);
}

static bool empfang(nmq_t *m, const nmq_konfig_t *k, int64_t ms, const char *thema, const char *daten, bool retain)
{
    // ohne Abschluss-0, wie von esp-mqtt
    const size_t tn = strlen(thema), n = strlen(daten);
    char *a = malloc(tn ? tn : 1), *b = malloc(n ? n : 1);
    memcpy(a, thema, tn);
    memcpy(b, daten, n);
    const bool r = nmq_empfang(m, k, ms, a, tn, b, n, retain, 0, n);
    free(a);
    free(b);
    return r;
}

// Alles Fällige senden; zählt je Thema
typedef struct { int n, disc, leer, online_pos, werte; char letzte[NMQ_E_ANZAHL][96]; } flut_t;
static flut_t fluten(nmq_t *m, const nmq_konfig_t *k, const nmq_stand_t *s, int64_t ms)
{
    flut_t f = {0};
    f.online_pos = -1;
    static nmq_nachricht_t n;
    while (f.n < 100 && nmq_naechste(m, k, "a1b2c3", "1.0", s, ms, &n)) {
        PRUEFE(n.retain);
        if (strstr(n.thema, "/config")) {
            f.disc++;
            if (!n.text[0]) f.leer++;
        } else if (strstr(n.thema, "/status")) {
            PRUEFE(!strcmp(n.text, "online"));
            f.online_pos = f.n;
        } else {
            f.werte++;
            for (int e = 0; e < NMQ_E_ANZAHL; e++) {
                char a[NMQ_THEMA_MAX + 16];
                nmq_thema_stand(k, (nmq_e_t)e, a, sizeof a);
                if (!strcmp(a, n.thema)) snprintf(f.letzte[e], 96, "%s", n.text);
            }
        }
        f.n++;
        nmq_gesendet(m, &n, ms);
    }
    return f;
}

static void automat(void)
{
    nmq_konfig_t k = konfig();
    nmq_stand_t s = stand();
    static nmq_t m;
    static nmq_nachricht_t n;
    nmq_init(&m);
    PRUEFE(!nmq_naechste(&m, &k, "a1b2c3", "1.0", &s, 1000, &n));   // nicht verbunden
    nmq_verbunden(&m);
    flut_t f = fluten(&m, &k, &s, 1000);
    PRUEFE(f.disc == NMQ_E_ANZAHL && f.leer == 0 && f.werte == NMQ_E_ANZAHL && f.online_pos == f.n - 1);
    PRUEFE(!strcmp(f.letzte[NMQ_E_MASCHINE], "true"));
    f = fluten(&m, &k, &s, 2000);
    PRUEFE(f.n == 0);
    // nicht gesendet = bleibt fällig
    s.maschine = 0;
    PRUEFE(nmq_naechste(&m, &k, "a1b2c3", "1.0", &s, 3000, &n) && !strcmp(n.text, "false"));
    PRUEFE(nmq_naechste(&m, &k, "a1b2c3", "1.0", &s, 3000, &n) && !strcmp(n.text, "false"));
    nmq_gesendet(&m, &n, 3000);
    PRUEFE(!nmq_naechste(&m, &k, "a1b2c3", "1.0", &s, 3000, &n));
    // Ist-Temperaturen gebremst
    s.kaffee_ist = 93.1;
    PRUEFE(fluten(&m, &k, &s, 3500).n == 0);
    PRUEFE(fluten(&m, &k, &s, 1000 + NMQ_IST_ABSTAND_MS).werte == 1);
    // neue Grenze der Platine → Discovery dieser Zahl neu
    s.dampf_hi = 130;
    f = fluten(&m, &k, &s, 10000);
    PRUEFE(f.disc == 1 && f.n == 1);
    // Mühle verschwindet → leere Discovery
    s.muehle = NMQ_FEHLT;
    f = fluten(&m, &k, &s, 11000);
    PRUEFE(f.disc == 1 && f.leer == 1);
    // Geburtsmeldung → Discovery und Stände noch einmal (auch behalten erlaubt)
    PRUEFE(!empfang(&m, &k, 12000, "homeassistant/status", "offline", false));
    PRUEFE(empfang(&m, &k, 12000, "homeassistant/status", "online", true));
    f = fluten(&m, &k, &s, 20000);
    PRUEFE(f.disc == NMQ_E_ANZAHL && f.werte == NMQ_E_ANZAHL - 1);
    // Discovery aus: nur leere Config-Nachrichten
    k.discovery = false;
    nmq_verbunden(&m);
    f = fluten(&m, &k, &s, 30000);
    PRUEFE(f.disc == NMQ_E_ANZAHL && f.leer == NMQ_E_ANZAHL);
    // erzwungen
    nmq_erneut(&m, NMQ_E_MASCHINE);
    f = fluten(&m, &k, &s, 31000);
    PRUEFE(f.n == 1 && !strcmp(f.letzte[NMQ_E_MASCHINE], "false"));
    // Abmelden
    int disc_n = 0, offline = 0, i = 0;
    for (; nmq_abmelden(&k, "a1b2c3", i, &n); i++) {
        PRUEFE(n.retain);
        if (strstr(n.thema, "/config")) disc_n += !n.text[0];
        if (!strcmp(n.thema, "rocket_a1b2c3/status")) offline = !strcmp(n.text, "offline");
    }
    PRUEFE(disc_n == NMQ_E_ANZAHL && offline && i == 2 * NMQ_E_ANZAHL + 1);
}

static void befehle(void)
{
    nmq_konfig_t k = konfig();
    static nmq_t m;
    nmq_init(&m);
    nmq_verbunden(&m);
    nmq_e_t e;
    double w;
    PRUEFE(!empfang(&m, &k, 1000, "rocket_a1b2c3/maschine/set", "true", true));   // behalten → verfällt
    PRUEFE(!nmq_befehl_holen(&m, 1000, &e, &w));
    PRUEFE(empfang(&m, &k, 1000, "rocket_a1b2c3/maschine/set", "true", false));
    PRUEFE(empfang(&m, &k, 1100, "rocket_a1b2c3/maschine/set", "false", false));  // der neueste gilt
    PRUEFE(nmq_befehl_holen(&m, 1200, &e, &w) && e == NMQ_E_MASCHINE && w == 0);
    PRUEFE(!nmq_befehl_holen(&m, 1200, &e, &w));
    PRUEFE(empfang(&m, &k, 2000, "rocket_a1b2c3/kaffee_soll/set", "93.0", false));
    PRUEFE(nmq_befehl_holen(&m, 2000, &e, &w) && e == NMQ_E_KAFFEE_SOLL && w == 93);
    const char *schlecht[] = {"", "nan", "inf", "0x5d", "93 ", " 93", "93a", "1e2", "true", "99999999999"};
    for (size_t i = 0; i < sizeof schlecht / sizeof *schlecht; i++)
        PRUEFE(!empfang(&m, &k, 3000, "rocket_a1b2c3/kaffee_soll/set", schlecht[i], false));
    PRUEFE(!empfang(&m, &k, 3000, "rocket_a1b2c3/maschine/set", "ON", false));
    PRUEFE(!empfang(&m, &k, 3000, "rocket_a1b2c3/maschine/set", "1", false));
    PRUEFE(!empfang(&m, &k, 3000, "rocket_a1b2c3/maschine/set", "truex", false));
    PRUEFE(!empfang(&m, &k, 3000, "rocket_a1b2c3/zustand/set", "true", false));
    PRUEFE(!empfang(&m, &k, 3000, "rocket_a1b2c3/maschine", "true", false));
    PRUEFE(!empfang(&m, &k, 3000, "andere/maschine/set", "true", false));
    PRUEFE(!nmq_empfang(&m, &k, 3000, "rocket_a1b2c3/maschine/set", 26, "tr", 2, false, 0, 4));   // Bruchstück
    PRUEFE(!nmq_empfang(&m, &k, 3000, "rocket_a1b2c3/maschine/set", 26, "ue", 2, false, 2, 4));
    PRUEFE(!nmq_befehl_holen(&m, 3000, &e, &w));
    PRUEFE(empfang(&m, &k, 4000, "rocket_a1b2c3/maschine/set", "true", false));
    PRUEFE(!nmq_befehl_holen(&m, 4000 + NMQ_BEFEHL_MS + 1, &e, &w));              // verfallen
    PRUEFE(empfang(&m, &k, 20000, "rocket_a1b2c3/maschine/set", "true", false));
    nmq_getrennt(&m);
    nmq_verbunden(&m);
    PRUEFE(!nmq_befehl_holen(&m, 20000, &e, &w));
}

static void dose(void)
{
    nmq_dose_t d = {"cmnd/m/POWER", "ON", "cmnd/m/POWER", "OFF", "stat/m/POWER", "ON", "OFF"};
    PRUEFE(nmq_dose_gueltig(&d));
    const char *th, *tx;
    nmq_dose_befehl(&d, true, &th, &tx);
    PRUEFE(!strcmp(th, "cmnd/m/POWER") && !strcmp(tx, "ON"));
    nmq_dose_befehl(&d, false, &th, &tx);
    PRUEFE(!strcmp(tx, "OFF"));
    PRUEFE(nmq_dose_stand(&d, "stat/m/POWER", 12, "ON", 2) == 1);
    PRUEFE(nmq_dose_stand(&d, "stat/m/POWER", 12, "OFF", 3) == 0);
    PRUEFE(nmq_dose_stand(&d, "stat/m/POWER", 12, "O", 1) == -1);
    PRUEFE(nmq_dose_stand(&d, "stat/m/POWE", 11, "ON", 2) == -1);
    // Eine Dose auf den eigenen Befehlsthemen schaltete sich im Kreis
    nmq_konfig_t k = konfig();
    PRUEFE(!nmq_dose_im_kreis(&d, &k));
    strcpy(d.thema_ein, "rocket_a1b2c3/muehle/set");
    PRUEFE(nmq_dose_im_kreis(&d, &k));
    strcpy(d.thema_ein, "cmnd/m/POWER");
    strcpy(d.thema_aus, "rocket_a1b2c3/maschine/set");
    PRUEFE(nmq_dose_im_kreis(&d, &k));
    strcpy(d.thema_aus, "cmnd/m/POWER");
    strcpy(d.thema_stand, "");
    PRUEFE(nmq_dose_gueltig(&d) && nmq_dose_stand(&d, "", 0, "ON", 2) == -1);
    strcpy(d.thema_ein, "a/#");
    PRUEFE(!nmq_dose_gueltig(&d));
}

// ------------------------------------------------------------------ gegen den Kern
static char *vertrag_lesen(const char *pfad)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) exit(2);
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    rewind(f);
    char *p = calloc((size_t)n + 1, 1);
    if (fread(p, 1, (size_t)n, f) != (size_t)n) exit(2);
    fclose(f);
    return p;
}

// Die Quelle „mqtt“ bei den fünf Absichten ergänzen (die Zeilen für protokoll.yaml stehen in der Meldung)
static char *mit_mqtt(const char *vertrag)
{
    cJSON *j = cJSON_Parse(vertrag);
    cJSON *a;
    cJSON_ArrayForEach(a, cJSON_GetObjectItemCaseSensitive(j, "absichten")) {
        const char *art = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(a, "art"));
        cJSON *q = cJSON_GetObjectItemCaseSensitive(a, "quellen");
        bool schon = false;
        const cJSON *x;
        cJSON_ArrayForEach(x, q) schon = schon || !strcmp(x->valuestring, "mqtt");
        if (art && !schon && (!strcmp(art, "ein") || !strcmp(art, "standby") || !strcmp(art, "dampfkessel") || !strncmp(art, "soll_", 5)))
            cJSON_AddItemToArray(q, cJSON_CreateString("mqtt"));
    }
    char *t_ = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    return t_;
}

static void speichern(void *c, const char *json) { (void)c; (void)json; }
static void info(void *c, n_system_info_t *i)
{
    (void)c;
    memset(i, 0, sizeof *i);
    i->fw = "mqtt_test";
    i->ntp_letzte_ms = N_KEINE;
}
static n_kern_t *starten(const char *vertrag)
{
    static n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.system_info = info;
    pf.einstellungen_speichern = speichern;
    char f[200] = "";
    n_kern_t *k = n_kern_neu(vertrag, strlen(vertrag), "1a", &pf, 1796805720000LL, f, sizeof f);
    if (!k) {
        printf("Kern startet nicht: %s\n", f);
        exit(2);
    }
    return k;
}
static void maschine(n_kern_t *k, const char *zustand, bool standby)
{
    k->wert[RP_W_MASCHINE_ZUSTAND] = nw_text(zustand);
    k->wert[RP_W_MASCHINE_STANDBY] = nw_bool(standby);
}
static const na_eintrag_t *letzte(const n_kern_t *k) { return k->a_n ? &k->archiv[(k->a_kopf + k->a_n - 1) % NA_ARCHIV] : NULL; }

static bool utf8(const char *t)
{
    for (const unsigned char *p = (const unsigned char *)t; *p;) {
        const int n = *p < 0x80 ? 1 : (*p & 0xE0) == 0xC0 ? 2 : (*p & 0xF0) == 0xE0 ? 3 : (*p & 0xF8) == 0xF0 ? 4 : 0;
        if (!n) return false;
        for (int i = 1; i < n; i++)
            if ((p[i] & 0xC0) != 0x80) return false;
        p += n;
    }
    return true;
}

static void kern(const char *vertrag)
{
    char g[240];
    uint16_t id = 7;
    // Unveränderter Vertrag: „mqtt“ darf nichts
    n_kern_t *k = starten(vertrag);
    maschine(k, "standby", true);
    const int ohne = nmq_kern_befehl(k, NMQ_E_MASCHINE, 1, g, sizeof g, &id);
    if (!strstr(vertrag, "\"mqtt\"")) PRUEFE(ohne == 409 && id == 0 && !strcmp(g, "nicht für diese Quelle") && k->a_n == 0);
    n_kern_frei(k);

    char *v = mit_mqtt(vertrag);
    k = starten(v);
    maschine(k, "standby", true);
    PRUEFE(nmq_kern_befehl(k, NMQ_E_MASCHINE, 1, g, sizeof g, &id) == 202 && id != 0);
    PRUEFE(letzte(k) && letzte(k)->art == RP_A_EIN && !strcmp(letzte(k)->quelle, "mqtt"));
    PRUEFE(!nmq_kern_beendet(k, id));
    PRUEFE(n_kern_absicht_scheitern(k, id, "Probe"));
    PRUEFE(nmq_kern_beendet(k, id) && nmq_kern_beendet(k, 65000));
    maschine(k, "bereit", false);
    PRUEFE(nmq_kern_befehl(k, NMQ_E_MASCHINE, 0, g, sizeof g, &id) == 202 && letzte(k)->art == RP_A_STANDBY);
    PRUEFE(nmq_kern_befehl(k, NMQ_E_MASCHINE, 1, g, sizeof g, &id) == 409 && !strcmp(g, "läuft schon"));
    PRUEFE(nmq_kern_befehl(k, NMQ_E_KAFFEE_SOLL, 93, g, sizeof g, &id) == 202 && letzte(k)->art == RP_A_SOLL_KAFFEE &&
           letzte(k)->wert.z == 93);
    PRUEFE(nmq_kern_befehl(k, NMQ_E_DAMPF_SOLL, 120, g, sizeof g, &id) == 202 && letzte(k)->art == RP_A_SOLL_DAMPF);
    PRUEFE(nmq_kern_befehl(k, NMQ_E_DAMPFKESSEL, 0, g, sizeof g, &id) == 202 && letzte(k)->art == RP_A_DAMPFKESSEL);
    const int vorher = k->a_n;
    PRUEFE(nmq_kern_befehl(k, NMQ_E_KAFFEE_SOLL, 93.5, g, sizeof g, &id) == 400);
    PRUEFE(nmq_kern_befehl(k, NMQ_E_KAFFEE_SOLL, 120, g, sizeof g, &id) == 400);   // außerhalb der Grenze
    PRUEFE(nmq_kern_befehl(k, NMQ_E_MUEHLE, 1, g, sizeof g, &id) == 404);
    PRUEFE(nmq_kern_befehl(k, NMQ_E_ZUSTAND, 1, g, sizeof g, &id) == 404);
    PRUEFE(k->a_n == vorher);
    // Sperre, sicherer Modus, Maschine aus
    k->sperre = true;
    PRUEFE(nmq_kern_befehl(k, NMQ_E_KAFFEE_SOLL, 92, g, sizeof g, &id) == 409 && !strcmp(g, "gesperrt"));
    k->sperre = false;
    k->bs_aktiv = true;
    maschine(k, "standby", true);
    PRUEFE(nmq_kern_befehl(k, NMQ_E_MASCHINE, 1, g, sizeof g, &id) == 409 && !strcmp(g, NA_SICHER_GRUND));
    k->bs_aktiv = false;
    maschine(k, "aus", true);
    PRUEFE(nmq_kern_befehl(k, NMQ_E_KAFFEE_SOLL, 92, g, sizeof g, &id) == 409);
    // Ablehnung steht im Journal
    bool im_journal = false;
    for (int i = 0; i < k->j_n; i++)
        if (!strcmp(k->journal[(k->j_kopf + i) % NJ_JOURNAL].art, "mqtt")) im_journal = true;
    PRUEFE(im_journal);

    // Stand
    nmq_stand_t s;
    maschine(k, "bereit", false);
    k->wert[RP_W_KESSEL_KAFFEE_SOLL] = nw_zahl(93);
    k->wert[RP_W_KESSEL_KAFFEE_IST] = nw_zahl(92.4);
    k->wert[RP_W_KESSEL_DAMPF_AN] = nw_bool(false);
    k->wert[RP_W_FEHLER_NUMMER] = nw_zahl(0);
    k->l.phase = "bereit";
    nmq_kern_stand(k, &s);
    PRUEFE(s.maschine == 1 && s.bereit == 1 && s.dampfkessel == 0 && s.fehler_aktiv == 0 && s.muehle == NMQ_FEHLT);
    PRUEFE(s.kaffee_soll == 93 && s.kaffee_ist == 92.4 && isnan(s.dampf_ist) && isnan(s.shot_s));
    PRUEFE(!strcmp(s.zustand, "bereit") && !strcmp(s.fehler, "Kein Fehler"));
    PRUEFE(s.kaffee_lo == 90 && s.kaffee_hi == 98 && s.dampf_hi == 126);   // Rockets Software: Grenzen der Tasten
    maschine(k, "standby", true);
    k->wert[RP_W_FEHLER_NUMMER] = nw_zahl(1);
    k->wert[RP_W_FEHLER_TEXT] = nw_text("Kessel füllt nicht");
    nmq_kern_stand(k, &s);
    PRUEFE(s.maschine == 0 && s.bereit == 0 && s.fehler_aktiv == 1 && !strcmp(s.fehler, "1: Kessel füllt nicht"));
    maschine(k, "unbekannt", false);
    k->wert[RP_W_MASCHINE_STANDBY] = nw_null();
    k->l.phase = NULL;
    nmq_kern_stand(k, &s);
    PRUEFE(s.maschine == NMQ_UNBEKANNT && s.bereit == NMQ_UNBEKANNT && !s.zustand[0]);
    // Ein langer Fehlertext voller Umlaute wird nirgends mitten im Zeichen abgeschnitten
    char lang[N_TEXT_MAX + 40] = "";
    while (strlen(lang) + 2 < sizeof lang) strcat(lang, "ü");
    k->wert[RP_W_FEHLER_NUMMER] = nw_zahl(17);
    k->wert[RP_W_FEHLER_TEXT] = nw_text(lang);
    nmq_kern_stand(k, &s);
    PRUEFE(!strncmp(s.fehler, "17: ü", 6) && strlen(s.fehler) > 100 && utf8(s.fehler));
    // Letzter Shot: nur echte Bezüge, keine Spülung
    k->l.bezuege = calloc(NL_BEZUEGE, sizeof *k->l.bezuege);
    k->l.bezuege[0] = (nl_bezug_t){.nr = 1, .dauer_s = 27.4, .klasse = NLK_BEZUG};
    k->l.bezuege[1] = (nl_bezug_t){.nr = 2, .dauer_s = 5, .klasse = NLK_SPUELEN};
    k->l.b_kopf = 0;
    k->l.b_n = 2;
    nmq_kern_stand(k, &s);
    PRUEFE(s.shot_s == 27.4);
    n_kern_frei(k);
    free(v);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    eingaben();
    themen_und_discovery();
    werte();
    automat();
    befehle();
    dose();
    char *vertrag = vertrag_lesen(argv[1]);
    kern(vertrag);
    free(vertrag);
    printf("mqtt_test: %d Prüfungen, %d Fehler\n", g_n, g_f);
    return g_f ? 1 : 0;
}
