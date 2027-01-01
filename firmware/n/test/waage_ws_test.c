// Host-Test: Verbindung zur Funkwaage (n_waage_ws.c, main/waage_tcp.c). Erst ohne Netz: JSON, Rahmen, Befehle, Zufall. Dann über echte
// Sockets gegen die nachgemachte Waage (werkzeuge/simulator/waage.py) mit allen Störungen, samt Rechenkern n_waage.c und einem Bezug.
// Aufruf: waage_ws_test <waage.py>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "n_waage_zwei.h"
#include "../main/waage_tcp.h"

static int fehler, pruefungen;
#define PRUEFE(x, ...)                                          \
    do {                                                        \
        pruefungen++;                                           \
        if (!(x)) {                                             \
            fehler++;                                           \
            printf("FEHLER %s:%d: %s ", __FILE__, __LINE__, #x); \
            printf("" __VA_ARGS__);                             \
            printf("\n");                                       \
        }                                                       \
    } while (0)

static uint32_t zufall(void)
{
    static uint32_t z = 2463534242u;
    z ^= z << 13;
    z ^= z >> 17;
    z ^= z << 5;
    return z;
}

// ------------------------------------------------------------------ JSON
static void json(void)
{
    nww_satz_t s;
#define L(t) nww_lesen(t, strlen(t), &s)
    PRUEFE(L("{\"grams\":38.2,\"ms\":123456,\"nr\":812,\"ok\":true}") && s.gewicht && s.cg == 3820 && s.ms == 123456 && s.nr == 812 && s.ok_da && s.ok);
    PRUEFE(L(" { \"grams\" : -0.3 , \"ms\" : 5 } \r\n") && s.gewicht && s.cg == -30 && !s.nr_da);
    PRUEFE(L("{\"grams\":null,\"ms\":9,\"nr\":3,\"ok\":false,\"grund\":\"aus\"}") && s.grams_da && !s.gewicht && s.ok_da && !s.ok && !strcmp(s.grund, "aus"));
    PRUEFE(L("{\"type\":\"ok\",\"cmd\":\"an\",\"neustart\":true,\"rest_s\":165}") && s.neustart == 1 && s.rest_s == 165);
    PRUEFE(L("{\"type\":\"ok\",\"cmd\":\"an\"}") && s.neustart == -1 && s.rest_s == -1);
    PRUEFE(L("{\"type\":\"info\",\"modell\":\"a\\\"b\\u00e4\",\"rssi\":-61,\"start\":4294967295,\"netze\":[{\"a\":[1,2]},\"}\"],\"fassung\":\"1.5\"}") &&
           s.rssi == -61 && s.start == 4294967295u && !strcmp(s.fassung, "1.5") && !strchr(s.modell, '"'));
    PRUEFE(L("{}") && !s.grams_da);
    PRUEFE(L("{\"grams\":99999999,\"ms\":1}") && s.grams_da && !s.gewicht);
    static const char *const FALSCH[] = {"", "{", "[]", "{\"grams\":}", "{\"grams\":NaN}", "{\"grams\":1e999}", "{\"grams\":1,}", "{\"grams\":1}x", "{\"grams\" 1}",
                                         "{\"nr\":-1}", "{\"nr\":4294967296}", "{\"a\":[[[[[[[[[1]]]]]]]]]}", "{\"a\":\"\n\"}", "{\"a\":\"", "{\"a\":\"\\", "{\"a\":tru}",
                                         "{\"grams\":--1}", "{\"grams\":11111111111111111111111111111111111111}", "null", "{\"a\":]}"};
    for (size_t i = 0; i < sizeof FALSCH / sizeof *FALSCH; i++) PRUEFE(!L(FALSCH[i]), "%s", FALSCH[i]);
    // Jede Kürzung und jedes verdrehte Byte: nie über das Ende lesen (ASan), nie ein unmögliches Gewicht
    const char *gut = "{\"grams\":38.2,\"ms\":123456,\"nr\":812,\"ok\":true,\"grund\":\"aus\",\"x\":{\"y\":[1,\"z\"]}}";
    const size_t n = strlen(gut);
    for (int i = 0; i < 200000; i++) {
        const size_t k = zufall() % (n + 1);
        char *t = malloc(k ? k : 1);
        memcpy(t, gut, k);
        for (uint32_t j = zufall() % 4; j && k; j--) t[zufall() % k] = (char)zufall();
        if (nww_lesen(t, k, &s) && s.gewicht) PRUEFE(abs(s.cg) <= 100000000);
        free(t);
    }
}

static void name(void)
{
    char z[12];
#define N(roh, soll) (nww_name(z, sizeof z, roh), !strcmp(z, soll))
    PRUEFE(N("K\u00fcche", "K\u00fcche") && N("", "") && N(NULL, "") && N("a\nb\x7f", "a?b?"));
    PRUEFE(N("a\xff" "b\xc3", "a?b?") && N("\xc0\x80", "??") && N("\xed\xa0\x80", "???") && N("\xf5\x80\x80\x80", "????"));
    PRUEFE(N("0123456789abc", "0123456789a") && N("0123456789\u00fc", "0123456789"));   // nie mitten im Zeichen
}

// Der in der App vergebene Name geht an die Waage: höchstens 24 Byte. Daraus macht sie ihre Adresse (nameLaden in waage_wlan.ino)
static void geraetename(void)
{
    static const struct {
        const char *name, *geraet, *netz;
    } F[] = {{"Waage groß", "Waage groß", "waage-gross"}, {"Waage klein", "Waage klein", "waage-klein"}, {"Küche", "Küche", "kueche"},
             {"  Öl & Übung  ", "Öl & Übung", "oel-uebung"}, {"ÄÖÜäöüß", "ÄÖÜäöüß", "aeoeueaeoeuess"}, {"-- 2 --", "-- 2 --", "2"},
             {"☕", "☕", "waage"}, {"é1", "é1", "1"}, {"", "", "waage"}, {"0123456789012345", "0123456789012345", "0123456789012345"},
             {"ääääääääääääääää", "ääääääääääää", "aeaeaeaeaeaeaeaeaeaeaeae"}, {"12345678901234567890123 x", "12345678901234567890123", "12345678901234567890123"}};
    for (size_t i = 0; i < sizeof F / sizeof *F; i++) {
        char g[NWW_GERAETENAME], n[NWW_NETZNAME];
        nww_geraetename(g, F[i].name);
        nww_netzname(n, g);
        PRUEFE(!strcmp(g, F[i].geraet) && !strcmp(n, F[i].netz), "„%s“: „%s“, %s", F[i].name, g, n);
    }
}

// ------------------------------------------------------------------ Rahmen und Befehle im Speicher
static size_t srv(uint8_t *p, uint8_t kopf, const char *t)
{
    const size_t n = strlen(t);
    size_t k = 2;
    p[0] = kopf;
    p[1] = (uint8_t)n;
    if (n > 125) p[1] = 126, p[2] = (uint8_t)(n >> 8), p[3] = (uint8_t)n, k = 4;
    memcpy(p + k, t, n);
    return k + n;
}

static bool text(nww_t *w, int64_t ms, const char *t)
{
    uint8_t p[2048];
    return nww_rein(w, ms, p, srv(p, 0x81, t));
}

static const char OFFEN[] = "HTTP/1.1 101 Switching Protocols\r\nUPGRADE: WebSocket\r\nConnection: Upgrade\r\n\r\n";
static void verbinden(nww_t *w, int64_t ms)
{
    nww_verbunden(w, ms, "10.0.0.2");
    PRUEFE(!memcmp(w->aus, "GET /snapshot HTTP/1.1\r\nHost: 10.0.0.2\r\n", 40));
    nww_gesendet(w, w->aus_n);
    PRUEFE(nww_rein(w, ms, (const uint8_t *)OFFEN, sizeof OFFEN - 1) && w->offen);
}

// Was im Ausgang steht, ohne Maske, mit Leerzeichen getrennt
static const char *gesendet(nww_t *w)
{
    static char t[512];
    size_t n = 0;
    for (size_t i = 0; i < w->aus_n;) {
        const uint8_t *p = w->aus + i;
        const size_t l = p[1] & 0x7f;
        PRUEFE(p[1] & 0x80);
        if ((p[0] & 15) == 9) t[n++] = 'P';
        if ((p[0] & 15) == 10) t[n++] = 'Q';
        for (size_t j = 0; j < l; j++) t[n++] = (char)(p[6 + j] ^ p[2 + j % 4]);
        t[n++] = ' ';
        i += 6 + l;
    }
    t[n ? n - 1 : 0] = 0;
    nww_gesendet(w, w->aus_n);
    return t;
}

#define SOLL(w, soll)                             \
    do {                                          \
        PRUEFE(nww_takt(w, ms));                  \
        const char *ist = gesendet(w);            \
        PRUEFE(!strcmp(ist, soll), "„%s“", ist);  \
    } while (0)

static void befehle(void)
{
    static nww_t w;
    int64_t ms = 1000;
    nwk_maschine_t m = {.bekannt = true, .standby = true};
    nww_init(&w, zufall);
    nww_maschine(&w, ms, &m);
    verbinden(&w, ms);
    SOLL(&w, "");                                 // Sprache noch unbekannt
    text(&w, ms, "{\"grams\":1.0,\"ms\":5,\"nr\":1,\"ok\":true}");
    SOLL(&w, "info");                             // im Standby verbunden: nicht einschalten, auch nicht aus
    m.standby = false;
    nww_maschine(&w, ms, &m);
    SOLL(&w, "");                                 // die Maschine läuft: Eingeschaltet wird erst mit dem Hebel
    m.hebel = m.bezug = true;
    nww_maschine(&w, ms, &m);
    SOLL(&w, "an");
    nww_maschine(&w, ms, &m);
    SOLL(&w, "");
    // Verbindung weg und wieder da mitten im Bezug: kein an, aus oder tare
    nww_getrennt(&w);
    verbinden(&w, ms);
    nww_maschine(&w, ms, &m);
    SOLL(&w, "info");
    // Hebel ohne Verbindung: wird nicht nachgeholt
    m.hebel = m.bezug = false;
    nww_maschine(&w, ms, &m);
    nww_getrennt(&w);
    m.hebel = m.bezug = true;
    nww_maschine(&w, ms, &m);
    verbinden(&w, ms);
    nww_maschine(&w, ms, &m);
    SOLL(&w, "info");
    // Standby ohne Verbindung: „aus“ kommt nach, sobald sie wieder da ist, aber nicht mehr, wenn die Maschine wieder läuft
    m = (nwk_maschine_t){.bekannt = true};
    nww_maschine(&w, ms, &m);
    nww_getrennt(&w);
    m.standby = true;
    nww_maschine(&w, ms, &m);
    verbinden(&w, ms);
    SOLL(&w, "info aus");
    nww_maschine(&w, ms, &m);
    SOLL(&w, "");
    m.standby = false;
    nww_maschine(&w, ms, &m);
    m.standby = true;
    nww_getrennt(&w);
    nww_maschine(&w, ms, &m);
    m.standby = false;
    nww_maschine(&w, ms, &m);
    verbinden(&w, ms);
    SOLL(&w, "info");                             // auch beim ersten Verbinden im Betrieb nicht
    w.wunsch = NWW_W_TARA;
    SOLL(&w, "tare");
    // Fristen: ping nach 4 s Stille, nach 10 s ist sie weg
    ms += 4100;
    SOLL(&w, "P");
    ms += 100;
    SOLL(&w, "");
    uint8_t p[8];
    PRUEFE(nww_rein(&w, ms, p, srv(p, 0x89, "ab")));
    SOLL(&w, "Qab");
    // Leeres Pong ohne Frage davor (Waage ab 1.11): gilt als Lebenszeichen, keine Antwort, keine Frage
    ms += 3000;
    PRUEFE(nww_rein(&w, ms, p, srv(p, 0x8A, "")));
    SOLL(&w, "");
    ms += 3000;
    PRUEFE(nww_takt(&w, ms));
    SOLL(&w, "");
    ms += 10000;
    PRUEFE(!nww_takt(&w, ms) && !strcmp(w.fehler, "antwortet_nicht"));

    // HDS: eigene Wörter, zählt nicht mit
    nww_init(&w, zufall);
    m = (nwk_maschine_t){.bekannt = true};
    nww_maschine(&w, ms, &m);
    verbinden(&w, ms);
    text(&w, ms, "{\"grams\":25.66,\"ms\":12345}");
    SOLL(&w, "rate 10k");
    m.hebel = m.bezug = true;
    nww_maschine(&w, ms, &m);
    SOLL(&w, "soft_sleep off");
    m = (nwk_maschine_t){.bekannt = true};
    m.standby = true;
    nww_maschine(&w, ms, &m);
    SOLL(&w, "soft_sleep on");
    // Nach einem Neustart des ESP schläft sie und schickt kein Gewicht: Der Hebel weckt sie trotzdem
    nww_init(&w, zufall);
    nww_neue_waage(&w, NWW_FORM_HDS);
    m.standby = false;
    nww_maschine(&w, ms, &m);
    verbinden(&w, ms);
    SOLL(&w, "rate 10k");
    PRUEFE(w.schlaeft);
    m.hebel = m.bezug = true;
    nww_maschine(&w, ms, &m);
    SOLL(&w, "soft_sleep off");
    PRUEFE(!w.schlaeft);
    // Im Bezug ist eine tote Verbindung nach 4 s erkannt
    ms += 2100;
    SOLL(&w, "P");
    ms += 2000;
    PRUEFE(!nww_takt(&w, ms) && !strcmp(w.fehler, "antwortet_nicht"));
}

// Nach dem Bezug geht die Waage nach waage.aus_nach_min aus. Eine nachgestellte Maschine, 100 ms je Schritt; die Waage schickt ihr Gewicht
typedef struct {
    nww_t w;
    nwk_maschine_t m;
    int64_t ms;
    uint32_t nr;
    bool hds, still;
    char alles[600];
} aus_t;

static void weiter(aus_t *a, double s)
{
    for (const int64_t bis = a->ms + (int64_t)(s * 1000); a->ms < bis;) {
        a->ms += 100;
        nww_maschine(&a->w, a->ms, &a->m);
        if (!a->w.offen) continue;
        char t[80];
        snprintf(t, sizeof t, a->hds ? "{\"grams\":1.0,\"ms\":%u}" : "{\"grams\":1.0,\"ms\":%u,\"nr\":%u,\"ok\":true}", (unsigned)a->ms, (unsigned)++a->nr);
        if (!a->still) text(&a->w, a->ms, t);
        else a->w.gehoert = a->ms;                // nur pong
        nww_meldung_t q;
        while (nww_meldung(&a->w, &q)) {}
        PRUEFE(nww_takt(&a->w, a->ms));
        const char *g = gesendet(&a->w);
        if (*g) snprintf(a->alles + strlen(a->alles), sizeof a->alles - strlen(a->alles), "%s%s", *a->alles ? " " : "", g);
    }
}

// Was seit dem letzten Mal hinausging
#define KAM(a, soll)                                                 \
    do {                                                             \
        PRUEFE(!strcmp((a)->alles, soll), "„%s“", (a)->alles);       \
        (a)->alles[0] = 0;                                           \
    } while (0)

static void bezug(aus_t *a, double s)
{
    a->m.hebel = a->m.bezug = a->m.misst = true;
    weiter(a, s);
    a->m.hebel = a->m.bezug = false;
    weiter(a, 4);                                 // tropft nach
    a->m.misst = false;
}

static void neu(aus_t *a, bool hds, uint8_t min)
{
    memset(a, 0, sizeof *a);
    a->hds = hds;
    a->ms = 1000;
    a->m = (nwk_maschine_t){.bekannt = true, .aus_nach_min = min};
    nww_init(&a->w, zufall);
    if (hds) nww_neue_waage(&a->w, NWW_FORM_HDS);
    verbinden(&a->w, a->ms);
    weiter(a, 1);
    KAM(a, hds ? "rate 10k" : "info");
}

// Das Rezept endet nicht nach Gewicht: Der Hebel schaltet sie nicht ein. Ein anderes Rezept zu wählen schaltet nichts, erst der nächste Hebel
static void ohne(void)
{
    static aus_t a;
    neu(&a, false, 2);
    a.m.ohne = true;
    weiter(&a, 5);
    KAM(&a, "");
    bezug(&a, 30);
    weiter(&a, 300);
    KAM(&a, "");
    a.m.ohne = false;
    weiter(&a, 5);
    KAM(&a, "");
    bezug(&a, 30);
    a.m.ohne = true;                              // gleich danach das Rezept gewechselt: Wer sie einschaltet, schaltet sie auch aus
    weiter(&a, 125);
    KAM(&a, "an aus");
    a.m.ohne = false;
    a.m.hebel = a.m.bezug = a.m.misst = true;     // und mitten im Bezug
    weiter(&a, 5);
    a.m.ohne = true;
    weiter(&a, 20);
    a.m.hebel = a.m.bezug = a.m.misst = false;
    weiter(&a, 125);
    KAM(&a, "an aus");
    weiter(&a, 300);
    KAM(&a, "");
}

static void frist(void)
{
    static aus_t a;
    // Mit dem Hebel an, 2 min nach dem Ende des Bezugs einmal aus. Das Nachtropfen gehört zu den 2 min
    neu(&a, false, 2);
    bezug(&a, 30);
    KAM(&a, "an");
    weiter(&a, 115);
    KAM(&a, "");
    weiter(&a, 2);
    KAM(&a, "aus");
    weiter(&a, 600);
    KAM(&a, "");
    // Am Display oder in der App eingeschaltet: Dieselbe Frist läuft ab da
    a.w.wunsch = NWW_W_AN;
    weiter(&a, 119);
    KAM(&a, "an");
    weiter(&a, 2);
    KAM(&a, "aus");
    // … auch über einen Bezug hinweg, den das Rezept ohne Waage beendet: Danach zählt sie neu
    a.m.ohne = true;
    a.w.wunsch = NWW_W_AN;
    weiter(&a, 60);
    bezug(&a, 90);
    KAM(&a, "an");
    weiter(&a, 117);
    KAM(&a, "aus");
    // … und wenn sie erst im Bezug dazukommt
    a.m.hebel = a.m.bezug = a.m.misst = true;
    weiter(&a, 5);
    a.w.wunsch = NWW_W_AN;
    weiter(&a, 200);
    a.m.hebel = a.m.bezug = a.m.misst = false;
    weiter(&a, 119);
    KAM(&a, "an");
    weiter(&a, 2);
    KAM(&a, "aus");
    a.m.ohne = false;
    // Zweiter Bezug in der Frist: Sie beginnt nach dessen Ende neu
    bezug(&a, 30);
    weiter(&a, 100);
    bezug(&a, 30);
    KAM(&a, "an an");
    weiter(&a, 115);
    KAM(&a, "");
    weiter(&a, 2);
    KAM(&a, "aus");
    // Langer Bezug über das alte Fristende hinweg
    bezug(&a, 30);
    weiter(&a, 100);
    KAM(&a, "an");
    bezug(&a, 60);
    KAM(&a, "an");
    weiter(&a, 117);
    KAM(&a, "aus");
    // Noch nicht ausgetropft oder Hebel nach dem Stopp noch oben: „aus“ wartet
    bezug(&a, 30);
    a.m.misst = true;
    weiter(&a, 200);
    KAM(&a, "an");
    a.m.misst = false;
    weiter(&a, 0.2);
    KAM(&a, "aus");
    // Die Maschine beendet den Bezug, der Hebel geht erst später runter: Es zählt das Ende des Bezugs
    a.m.hebel = a.m.bezug = a.m.misst = true;
    weiter(&a, 30);
    a.m.bezug = false;
    weiter(&a, 20);
    a.m.hebel = a.m.misst = false;
    weiter(&a, 99);
    KAM(&a, "an");
    weiter(&a, 2);
    KAM(&a, "aus");
    // Standby in der Frist: ein „aus“, danach keins mehr
    bezug(&a, 30);
    weiter(&a, 30);
    KAM(&a, "an");
    a.m.standby = true;
    weiter(&a, 1);
    KAM(&a, "aus");
    a.w.wunsch = NWW_W_AN;                        // im Standby eingeschaltet, etwa für die Bohnen
    weiter(&a, 300);
    KAM(&a, "an aus");
    a.m.standby = false;
    weiter(&a, 300);
    KAM(&a, "");
    // Verbindung weg am Fristende: „aus“ kommt nach, sobald sie wieder da ist
    bezug(&a, 30);
    KAM(&a, "an");
    weiter(&a, 60);
    nww_getrennt(&a.w);
    weiter(&a, 300);
    verbinden(&a.w, a.ms);
    weiter(&a, 1);
    KAM(&a, "info aus");
    // … aber nicht mitten in den nächsten Bezug
    bezug(&a, 30);
    KAM(&a, "an");
    nww_getrennt(&a.w);
    weiter(&a, 300);
    a.m.hebel = a.m.bezug = a.m.misst = true;
    weiter(&a, 5);
    verbinden(&a.w, a.ms);
    weiter(&a, 20);
    KAM(&a, "info");
    a.m.hebel = a.m.bezug = a.m.misst = false;
    weiter(&a, 119);
    KAM(&a, "");
    weiter(&a, 2);
    KAM(&a, "aus");
    // Über die App tariert oder eingeschaltet: Die Frist beginnt neu. Ausgeschaltet: Es gibt nichts mehr zu tun, bis sie wieder an ist
    for (int i = 0; i < 2; i++) {
        bezug(&a, 30);
        weiter(&a, 100);
        a.w.wunsch = i ? NWW_W_AN : NWW_W_TARA;
        weiter(&a, 119);
        KAM(&a, i ? "an an" : "an tare");
        weiter(&a, 2);
        KAM(&a, "aus");
    }
    bezug(&a, 30);
    a.w.wunsch = NWW_W_AUS;
    weiter(&a, 1);
    a.w.wunsch = NWW_W_AN;
    weiter(&a, 300);
    KAM(&a, "an aus an aus");
    // Hauptplatine nicht zu hören: Ob ein Bezug läuft, ist unbekannt. Also warten
    bezug(&a, 30);
    KAM(&a, "an");
    a.m.bekannt = false;
    weiter(&a, 300);
    KAM(&a, "");
    a.m.bekannt = true;
    weiter(&a, 0.2);
    KAM(&a, "aus");
    // Hebel kurz oben ohne Bezug (Maschine noch kalt): Auch dann bleibt sie nicht an
    a.m.hebel = true;
    weiter(&a, 3);
    a.m.hebel = false;
    weiter(&a, 119);
    KAM(&a, "an");
    weiter(&a, 2);
    KAM(&a, "aus");
    // Hebel schon oben, wenn der Standby endet: Das ist der Hebel dieses Bezugs
    a.m.standby = a.m.hebel = true;
    weiter(&a, 5);
    a.alles[0] = 0;
    a.m.standby = false;
    weiter(&a, 1);
    KAM(&a, "an");
    a.m.hebel = false;
    weiter(&a, 130);
    KAM(&a, "aus");
    // Andere Waage eingerichtet: Die alte Frist gilt ihr nicht
    bezug(&a, 30);
    KAM(&a, "an");
    nww_neue_waage(&a.w, NWW_FORM_UNBEKANNT);
    weiter(&a, 300);
    KAM(&a, "");
    // 0 = nur mit dem Standby
    neu(&a, false, 0);
    bezug(&a, 30);
    weiter(&a, 3000);
    KAM(&a, "an");
    a.m.standby = true;
    weiter(&a, 1);
    KAM(&a, "aus");
    // In der Frist verstellt: Es gilt gleich der neue Wert
    neu(&a, false, 60);
    bezug(&a, 30);
    weiter(&a, 600);
    KAM(&a, "an");
    a.m.aus_nach_min = 5;
    weiter(&a, 0.2);
    KAM(&a, "aus");
    // Uhr weit über 32 Bit
    a.ms = INT64_C(5000000000000);
    a.w.gehoert = a.w.gefragt = a.w.gewicht_ms = a.ms;
    a.m.aus_nach_min = 2;
    bezug(&a, 30);
    weiter(&a, 117);
    KAM(&a, "an aus");
    // HDS
    neu(&a, true, 2);
    bezug(&a, 30);
    KAM(&a, "soft_sleep off");
    PRUEFE(!a.w.schlaeft);
    weiter(&a, 117);
    KAM(&a, "soft_sleep on");
    PRUEFE(a.w.schlaeft);
    a.still = true;                               // schläft und schickt nichts
    a.w.gefragt = a.ms + 1000000;                 // ohne ping im Ausgang
    weiter(&a, 100);
    KAM(&a, "");
    bezug(&a, 5);
    KAM(&a, "soft_sleep off");
    PRUEFE(!a.w.schlaeft);
}

static void werte(void)
{
    static nww_t w;
    nww_meldung_t m;
    nww_init(&w, zufall);
    verbinden(&w, 0);
    text(&w, 10, "{\"grams\":1.0,\"ms\":100,\"nr\":5,\"ok\":true}");
    PRUEFE(nww_meldung(&w, &m) && m.art == NWW_GEWICHT && m.probe.ok && m.probe.cg == 100 && m.probe.nr == 5);
    const uint32_t start = m.probe.start;
    text(&w, 20, "{\"grams\":1.0,\"ms\":100,\"nr\":5,\"ok\":true}");
    PRUEFE(!nww_meldung(&w, &m));                 // doppelt
    text(&w, 30, "{\"grams\":2.0,\"ms\":350,\"nr\":6,\"ok\":true}");
    PRUEFE(nww_meldung(&w, &m) && m.probe.start == start);
    text(&w, 40, "{\"grams\":null,\"ms\":600,\"nr\":7,\"ok\":false,\"grund\":\"aus\"}");
    PRUEFE(nww_meldung(&w, &m) && !m.probe.ok && m.probe.grund == NWG_G_AUS && m.probe.start == start);
    text(&w, 50, "{\"grams\":0.0,\"ms\":20,\"nr\":1,\"ok\":true}");
    PRUEFE(nww_meldung(&w, &m) && m.probe.start == start + 1);   // zählt von vorn: neu gestartet
    // Neu gestartet und schon weiter als vorher: das verrät nur die Kennung in info
    text(&w, 60, "{\"type\":\"info\",\"start\":77}");
    text(&w, 70, "{\"type\":\"info\",\"start\":77}");
    text(&w, 80, "{\"grams\":0.0,\"ms\":270,\"nr\":2,\"ok\":true}");
    PRUEFE(nww_meldung(&w, &m) && m.probe.start == start + 1);
    text(&w, 90, "{\"type\":\"info\",\"start\":78}");
    text(&w, 99, "{\"grams\":0.0,\"ms\":520,\"nr\":3,\"ok\":true}");
    PRUEFE(nww_meldung(&w, &m) && m.probe.start == start + 2);
    text(&w, 100, "{\"type\":\"ok\",\"cmd\":\"tare\"}");
    PRUEFE(nww_meldung(&w, &m) && m.art == NWW_TARA);
    text(&w, 100, "{\"type\":\"ok\",\"cmd\":\"an\",\"neustart\":false,\"rest_s\":40}");
    PRUEFE(nww_meldung(&w, &m) && m.art == NWW_AN && m.neustart == 0 && m.rest_s == 40);
    // Niemand holt ab: die neuesten bleiben
    for (uint32_t i = 0; i < 100; i++) {
        char t[80];
        snprintf(t, sizeof t, "{\"grams\":%u,\"ms\":%u,\"nr\":%u,\"ok\":true}", i, 1000 + i, 10 + i);
        text(&w, 200 + i, t);
    }
    int n = 0;
    while (nww_meldung(&w, &m)) n++;
    PRUEFE(n == NWW_MELDUNGEN && m.probe.cg == 9900);
    // Bei einer Flut fallen Gewichte weg, nie die Antworten: Ohne „tare“ gälte der alte Nullpunkt weiter
    text(&w, 300, "{\"type\":\"ok\",\"cmd\":\"tare\"}");
    text(&w, 300, "{\"type\":\"ok\",\"cmd\":\"an\",\"neustart\":false,\"rest_s\":40}");
    for (uint32_t i = 0; i < 100; i++) {
        char t[80];
        snprintf(t, sizeof t, "{\"grams\":%u,\"ms\":%u,\"nr\":%u,\"ok\":true}", i, 2000 + i, 200 + i);
        text(&w, 300 + i, t);
    }
    int arten[3] = {0};
    n = 0;
    while (nww_meldung(&w, &m)) arten[m.art]++, n++;
    PRUEFE(n == NWW_MELDUNGEN && arten[NWW_TARA] == 1 && arten[NWW_AN] == 1 && m.probe.cg == 9900, "%d Meldungen, %d tare, %d an", n, arten[NWW_TARA], arten[NWW_AN]);
    // Rahmen über 512 Byte wird überlesen, der nächste zählt
    char lang[1200];
    memset(lang, 'a', sizeof lang);
    memcpy(lang, "{\"x\":\"", 6);
    strcpy(lang + 1000, "\"}");
    PRUEFE(text(&w, 400, lang) && text(&w, 401, "{\"grams\":7,\"ms\":2000,\"nr\":500,\"ok\":true}") && nww_meldung(&w, &m) && m.probe.cg == 700);

    // Zufall nach dem Handschlag: nie ein Absturz, nie hängen
    int zu = 0;
    for (int i = 0; i < 3000; i++) {
        verbinden(&w, 0);
        uint8_t p[400];
        for (int j = 0; j < 20; j++) {
            size_t k = srv(p, (uint8_t)(j % 3 ? 0x81 : zufall()), "{\"grams\":7,\"ms\":2000,\"nr\":500}");
            if (zufall() % 4 == 0) p[zufall() % k] = (uint8_t)zufall();
            if (!nww_rein(&w, j, p, k)) {
                zu++;
                break;
            }
            (void)nww_takt(&w, j);
        }
        while (nww_meldung(&w, &m)) {}
    }
    PRUEFE(zu > 1000, "%d", zu);
}

// Ausschnitt aus der Mitschrift einer echten Waage (Fassung 1), Zeit beim Empfänger und Text
static void echt(void)
{
    static const struct {
        int ms;
        const char *roh;
    } E[] = {
        {0, "{\"type\":\"error\",\"cmd\":\"?\",\"grund\":\"unbekannt\"}"},
        {0, "{\"grams\":0.8,\"ms\":51839,\"nr\":194,\"ok\":true}"},
        {271, "{\"grams\":0.8,\"ms\":52100,\"nr\":195,\"ok\":true}"},
        {576, "{\"grams\":0.8,\"ms\":52362,\"nr\":196,\"ok\":true}"},
        {782, "{\"grams\":0.8,\"ms\":52591,\"nr\":197,\"ok\":true}"},
        {1015, "{\"grams\":0.8,\"ms\":52852,\"nr\":198,\"ok\":true}"},
        {1295, "{\"grams\":0.8,\"ms\":53114,\"nr\":199,\"ok\":true}"},
        {1808, "{\"grams\":0.8,\"ms\":53605,\"nr\":200,\"ok\":true}"},
        {2023, "{\"grams\":0.8,\"ms\":53866,\"nr\":201,\"ok\":true}"},
        {2254, "{\"grams\":0.8,\"ms\":54095,\"nr\":202,\"ok\":true}"},
        {2522, "{\"grams\":0.8,\"ms\":54357,\"nr\":203,\"ok\":true}"},
        {2834, "{\"grams\":0.8,\"ms\":54619,\"nr\":204,\"ok\":true}"},
        {3034, "{\"grams\":0.8,\"ms\":54847,\"nr\":205,\"ok\":true}"},
    };
    static nww_t w;
    static nwg_t g;
    nww_meldung_t m;
    nww_init(&w, zufall);
    nwg_init(&g, NULL);
    verbinden(&w, 1000);
    int n = 0;
    uint32_t start = 0;
    int32_t cg = 0;
    for (size_t i = 0; i < sizeof E / sizeof *E; i++) {
        PRUEFE(text(&w, 1000 + E[i].ms, E[i].roh) && nww_takt(&w, 1000 + E[i].ms));
        while (nww_meldung(&w, &m)) {
            PRUEFE(m.art == NWW_GEWICHT && m.probe.ok && m.probe.cg == 80 && (!n || m.probe.start == start));
            start = m.probe.start;
            n++;
            nwg_probe(&g, m.ms, &m.probe);
        }
        PRUEFE(!n || (nwg_letzter(&g, 1000 + E[i].ms, &cg) && cg == 80));
    }
    PRUEFE(n == (int)(sizeof E / sizeof *E) - 1 && !w.verworfen && w.form == NWW_FORM_1);   // die Fehlermeldung zählt nicht
    // info ab Fassung 1.8 mit Feldern, die der ESP nicht braucht
    PRUEFE(text(&w, 9000, "{\"type\":\"info\",\"cmd\":\"info\",\"v\":1,\"fassung\":\"1.8\",\"modell\":\"TES005\",\"start\":7,\"rssi\":-60,\"ms\":44577,\"an\":true,"
                          "\"verworfen\":0,\"ble\":1,\"speicher\":180000,\"tiefster\":150000,\"neu\":{\"a\":[1]}}"));
    PRUEFE(!strcmp(w.modell, "TES005") && !strcmp(w.fassung, "1.8") && w.rssi == -60 && !w.verworfen);
}

static void pausen(void)
{
    const nwk_maschine_t betrieb = {.bekannt = true}, bezug = {.bekannt = true, .bezug = true}, standby = {.bekannt = true, .standby = true};
    PRUEFE(nww_pause(&betrieb, 0) == 1000 && nww_pause(&betrieb, 2) == 4000 && nww_pause(&betrieb, 1000000) == 10000);
    PRUEFE(nww_pause(&bezug, 0) == 1000 && nww_pause(&bezug, 50) == 2000 && nww_pause(&standby, 50) == 30000);
}

// ------------------------------------------------------------------ Über echte Sockets, mit einem Bezug
typedef struct {
    nww_t w;
    nwg_t g;
    int64_t null, takt_ms, luecke, bezug_ab;
    int stopps, hebel_ms, ende_ms;
    float stopp_g;
    bool bezug, fertig;
    nwg_aus_t grund;
    int an_antworten;
} lage_t;

static int64_t uhr(void *ctx)
{
    const lage_t *l = ctx;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000 - l->null;
}

static bool takt(void *ctx)
{
    lage_t *l = ctx;
    const int64_t ms = uhr(l);
    if (l->takt_ms && ms - l->takt_ms > l->luecke) l->luecke = ms - l->takt_ms;
    l->takt_ms = ms;
    if (!l->bezug && !l->stopps && l->w.offen && ms >= l->hebel_ms) l->bezug = true, l->bezug_ab = ms;
    const nwk_maschine_t m = {.bekannt = true, .hebel = l->bezug_ab != 0, .bezug = l->bezug};
    nww_maschine(&l->w, ms, &m);
    nww_meldung_t q;
    while (nww_meldung(&l->w, &q)) {
        if (q.art == NWW_GEWICHT) nwg_probe(&l->g, q.ms, &q.probe);
        if (q.art == NWW_TARA) nwg_tara(&l->g, q.ms);
        if (q.art == NWW_AN) l->an_antworten++;
    }
    const nwg_lage_t n = {.bezug = l->bezug, .hebel = l->bezug_ab != 0, .pumpe = l->bezug, .automatik = true,
                          .shot_ms = l->bezug ? (uint32_t)(ms - l->bezug_ab) : 0, .wahl = {.art = NWG_ART_GEWICHT, .ziel_cg = 3000}};
    if (nwg_takt(&l->g, ms, &n) & NWG_E_STOPP) {
        l->stopps++;
        l->stopp_g = (float)l->g.erg.stopp_cg / 100.0f;
        l->bezug = false;
    }
    if (l->g.grund > l->grund) l->grund = l->g.grund;
    return ms < l->ende_ms && !(l->stopps && ms - l->bezug_ab > 1000);
}

static int ein_fall(const char *py, const char *art, const char *stoerung, const char *soll)
{
    int zu[2], von[2];
    if (pipe(zu) || pipe(von)) return 1;
    const pid_t kind = fork();
    if (!kind) {
        dup2(zu[0], 0);
        dup2(von[1], 1);
        close(zu[1]);
        close(von[0]);
        execlp("python3", "python3", "-B", py, "--art", art, "--stoerung", stoerung, "--fluss", "3", "--verzug", "1", (char *)NULL);
        _exit(127);
    }
    close(zu[0]);
    close(von[1]);
    FILE *f = fdopen(von[0], "r");
    int port = 0;
    PRUEFE(f && fscanf(f, "port %d", &port) == 1 && port > 0, "%s: startet nicht", stoerung);
    static lage_t l;
    memset(&l, 0, sizeof l);
    l.null = uhr(&l) - 1000;
    l.hebel_ms = 2500;
    l.ende_ms = 22000;
    nww_init(&l.w, zufall);
    nwg_init(&l.g, NULL);
    const wtcp_umfeld_t u = {uhr, takt, &l};
    const char *grund = "";
    int verbindungen = 0;
    while (uhr(&l) < l.ende_ms && !l.stopps) {
        grund = wtcp_lauf(&l.w, (const uint8_t[4]){127, 0, 0, 1}, (uint16_t)port, &u);
        verbindungen++;
        if (!grund || strcmp(soll, "gewicht")) break;
        usleep(200000);
    }
    const int64_t dauer = uhr(&l);
    close(zu[1]);                                 // damit endet die Waage
    int an = 0, tare = 0, rate = 0;
    char z[80];
    while (f && fgets(z, sizeof z, f)) an += !strcmp(z, "befehl an\n") || !strcmp(z, "befehl soft_sleep off\n"), tare += !strcmp(z, "befehl tare\n"), rate += !strcmp(z, "befehl rate 10k\n");
    if (f) fclose(f);
    kill(kind, SIGTERM);
    waitpid(kind, NULL, 0);
    printf("  %-4s %-14s %-16s %d Verbindung(en), %5.1f s, %4u Werte, %3u verworfen, Stopp %s bei %.1f g\n", art, stoerung, grund ? grund : "", verbindungen, dauer / 1000.0,
           (unsigned)l.w.werte, (unsigned)l.w.verworfen, l.stopps ? "ja" : "nein", (double)l.stopp_g);
    PRUEFE(l.luecke < 700, "%s: Takt stand %d ms", stoerung, (int)l.luecke);
    PRUEFE(!tare, "tariert");
    if (!strcmp(soll, "gewicht")) {
        PRUEFE(l.stopps == 1 && l.stopp_g > 18 && l.stopp_g < 23, "%s: %d Stopps bei %.1f g", stoerung, l.stopps, (double)l.stopp_g);
        PRUEFE(an == 1, "%s: %d-mal an", stoerung, an);   // nur am Hebel, nie beim Wiederverbinden
        if (!strcmp(art, "hds")) PRUEFE(rate == 1);
        else PRUEFE(l.an_antworten == 1 && !strcmp(l.w.modell, "Nachgemacht"));
    } else if (!strcmp(soll, "nie")) {
        PRUEFE(!l.stopps && !grund && l.grund == NWG_AUS_NEUSTART, "%s: %d Stopps", stoerung, l.stopps);
    } else {
        PRUEFE(!l.stopps && grund && strstr(soll, grund), "%s: %s statt %s", stoerung, grund ? grund : "-", soll);
        PRUEFE(dauer < 15000, "%s: erst nach %d ms", stoerung, (int)dauer);
    }
    if (!strcmp(stoerung, "abbruch")) PRUEFE(verbindungen > 3);
    return fehler != 0;
}

// GET /stand neben der Verbindung: ein Schritt je Takt, keiner wartet. Jede Antwort endet, auch eine, die hängt
static void abruf(const char *py)
{
    static const struct {
        const char *stand;
        int ende, gelesen, balken;    // ende: 1 Antwort da, −1 gescheitert
    } F[] = {{"normal", 1, 1, 1}, {"ohne", 1, 0, -1}, {"404", 1, -1, -1}, {"riesig", 1, 1, 1}, {"offen", 1, 1, 1}, {"haengt", -1, -1, -1}};
    for (size_t i = 0; i < sizeof F / sizeof *F; i++) {
        int zu[2], von[2], port = 0;
        if (pipe(zu) || pipe(von)) return;
        const pid_t kind = fork();
        if (!kind) {
            dup2(zu[0], 0);
            dup2(von[1], 1);
            close(zu[1]);
            close(von[0]);
            execlp("python3", "python3", "-B", py, "--stand", F[i].stand, "--balken", "1", (char *)NULL);
            _exit(127);
        }
        close(zu[0]);
        close(von[1]);
        FILE *f = fdopen(von[0], "r");
        PRUEFE(f && fscanf(f, "port %d", &port) == 1, "%s", F[i].stand);
        static lage_t l;
        static char puffer[4096];
        wtcp_abruf_t a = {0};
        PRUEFE(wtcp_abruf_start(&a, (const uint8_t[4]){127, 0, 0, 1}, (uint16_t)port, uhr(&l), puffer, sizeof puffer), "%s", F[i].stand);
        const int64_t ab = uhr(&l);
        int64_t laengste = 0;
        int ende = 0;
        while (!ende && uhr(&l) - ab < 5000) {
            const int64_t vor = uhr(&l);
            ende = wtcp_abruf_schritt(&a, vor);
            if (uhr(&l) - vor > laengste) laengste = uhr(&l) - vor;
            usleep(5000);
        }
        PRUEFE(ende == F[i].ende, "%s: %d", F[i].stand, ende);
        PRUEFE(laengste < 30, "%s: ein Schritt hält %d ms auf", F[i].stand, (int)laengste);
        PRUEFE(uhr(&l) - ab < 2600, "%s: %d ms", F[i].stand, (int)(uhr(&l) - ab));
        PRUEFE(!a.laeuft, "%s: noch offen", F[i].stand);
        if (ende == 1) {
            int8_t balken = 9;
            bool laedt = true;
            PRUEFE(nwz_akku_lesen(puffer, &balken, &laedt) == F[i].gelesen && balken == F[i].balken && !laedt, "%s: %d Balken", F[i].stand, balken);
        }
        close(zu[1]);
        if (f) fclose(f);
        kill(kind, SIGTERM);
        waitpid(kind, NULL, 0);
    }
    // Niemand da: gescheitert, nicht gewartet
    wtcp_abruf_t a = {0};
    static lage_t l;
    static char puffer[64];
    if (wtcp_abruf_start(&a, (const uint8_t[4]){127, 0, 0, 1}, 1, uhr(&l), puffer, sizeof puffer)) {
        int ende = 0;
        for (int i = 0; !ende && i < 600; i++) ende = wtcp_abruf_schritt(&a, uhr(&l)), usleep(5000);
        PRUEFE(ende == -1);
    }
    PRUEFE(!a.laeuft);
    wtcp_abruf_ende(&a);              // zweimal schadet nicht
}

// Name an die Waage: POST /name mit dem Namen als Rumpf, 200 heißt angenommen
static void umbenennen(const char *py)
{
    static const struct {
        const char *name;
        bool ok;
    } F[] = {{"Waage groß", true}, {"1234567890123456789012345", false}};
    for (size_t i = 0; i < sizeof F / sizeof *F; i++) {
        int zu[2], von[2], port = 0;
        if (pipe(zu) || pipe(von)) return;
        const pid_t kind = fork();
        if (!kind) {
            dup2(zu[0], 0);
            dup2(von[1], 1);
            close(zu[1]);
            close(von[0]);
            execlp("python3", "python3", "-B", py, (char *)NULL);
            _exit(127);
        }
        close(zu[0]);
        close(von[1]);
        FILE *f = fdopen(von[0], "r");
        PRUEFE(f && fscanf(f, "port %d", &port) == 1, "%s", F[i].name);
        static lage_t l;
        static char puffer[4096];
        wtcp_abruf_t a = {0};
        PRUEFE(wtcp_name_start(&a, (const uint8_t[4]){127, 0, 0, 1}, (uint16_t)port, uhr(&l), F[i].name, puffer, sizeof puffer), "%s", F[i].name);
        int ende = 0;
        for (int k = 0; !ende && k < 600; k++) ende = wtcp_abruf_schritt(&a, uhr(&l)), usleep(5000);
        PRUEFE(ende == 1 && wtcp_antwort_ok(puffer) == F[i].ok, "%s: %d %.40s", F[i].name, ende, puffer);
        if (F[i].ok) {                // danach nennt sie den neuen Namen
            PRUEFE(wtcp_abruf_start(&a, (const uint8_t[4]){127, 0, 0, 1}, (uint16_t)port, uhr(&l), puffer, sizeof puffer));
            for (int k = ende = 0; !ende && k < 600; k++) ende = wtcp_abruf_schritt(&a, uhr(&l)), usleep(5000);
            PRUEFE(ende == 1 && strstr(puffer, F[i].name), "%.200s", puffer);
        }
        close(zu[1]);
        if (f) fclose(f);
        kill(kind, SIGTERM);
        waitpid(kind, NULL, 0);
    }
    PRUEFE(!wtcp_antwort_ok("") && !wtcp_antwort_ok("HTTP/1.1 404 Not Found\r\n\r\n") && wtcp_antwort_ok("HTTP/1.1 200 OK\r\n\r\n"));
}

// Akku der Waage unter der Tasse: gefragt wird nur, wenn sie wiegt und kein Bezug läuft
static void akku_frei(void)
{
    static nww_t w;
    int64_t ms = 1000;
    nwk_maschine_t m = {.bekannt = true};
    nww_init(&w, zufall);
    PRUEFE(!nww_akku_frei(&w, ms, &m), "ohne Verbindung");
    verbinden(&w, ms);
    PRUEFE(!nww_akku_frei(&w, ms, &m), "noch kein Gewicht");
    text(&w, ms, "{\"grams\":1.0,\"ms\":5,\"nr\":1,\"ok\":true}");
    // Beim Einschalten ändert sich ihr Akkuzeichen, 5 s lang meldet sie deshalb „lädt“ (große Waage 1.20)
    PRUEFE(!nww_akku_frei(&w, ms, &m) && !nww_akku_ruhe(&w, ms + NWW_AKKU_RUHE_MS - 1), "gerade eingeschaltet");
    ms += NWW_AKKU_RUHE_MS;
    text(&w, ms, "{\"grams\":1.0,\"ms\":8005,\"nr\":2,\"ok\":true}");
    PRUEFE(nww_akku_frei(&w, ms, &m) && nww_akku_ruhe(&w, ms));
    m.hebel = true;
    PRUEFE(!nww_akku_frei(&w, ms, &m), "Hebel oben");
    m = (nwk_maschine_t){.bekannt = true, .bezug = true};
    PRUEFE(!nww_akku_frei(&w, ms, &m), "Bezug");
    m = (nwk_maschine_t){.bekannt = true, .misst = true};
    PRUEFE(!nww_akku_frei(&w, ms, &m), "tropft nach");
    m = (nwk_maschine_t){0};
    PRUEFE(!nww_akku_frei(&w, ms, &m), "Maschine unbekannt: es könnte ein Bezug laufen");
    m.bekannt = true;
    PRUEFE(!nww_akku_frei(&w, ms + 5000, &m), "schickt nichts mehr");
    ms += 5000;
    text(&w, ms, "{\"grams\":null,\"ms\":13005,\"nr\":3,\"ok\":false,\"grund\":\"aus\"}");
    PRUEFE(!nww_akku_frei(&w, ms, &m), "ausgeschaltet: ihr letztes Zeichen ist alt");
    text(&w, ms, "{\"grams\":1.0,\"ms\":13100,\"nr\":4,\"ok\":true}");
    PRUEFE(!nww_akku_frei(&w, ms, &m), "wieder eingeschaltet: von vorn");
    ms += NWW_AKKU_RUHE_MS;
    text(&w, ms, "{\"grams\":1.0,\"ms\":21100,\"nr\":5,\"ok\":true}");
    PRUEFE(nww_akku_frei(&w, ms, &m));
    nww_getrennt(&w);
    PRUEFE(!nww_akku_frei(&w, ms, &m), "getrennt");
    nww_neue_waage(&w, NWW_FORM_HDS);
    verbinden(&w, ms);
    text(&w, ms, "{\"grams\":1.0,\"ms\":5}");
    PRUEFE(!nww_akku_frei(&w, ms, &m), "die HDS hat kein /stand");
}

static void netz(const char *py)
{
    static const struct {
        const char *art, *stoerung, *soll;
    } F[] = {{"1", "keine", "gewicht"}, {"hds", "keine", "gewicht"}, {"1", "langsam", "gewicht"}, {"1", "geteilt", "gewicht"}, {"1", "riesig", "gewicht"},
             {"1", "unsinn", "gewicht"}, {"1", "flut", "gewicht"}, {"1", "abbruch", "gewicht"}, {"1", "schluss", "gewicht"}, {"1", "aus", "gewicht"},
             {"1", "luecke", "gewicht"}, {"1", "neustart", "nie"}, {"hds", "neustart", "nie"}, {"1", "zufall", "unverstaendlich getrennt"},
             {"1", "rahmen", "unverstaendlich"}, {"1", "maskiert", "unverstaendlich"}, {"1", "stumm", "antwortet_nicht"},
             {"1", "stumm_spaeter", "antwortet_nicht"}, {"1", "webseite", "keine_waage"}, {"1", "kopf", "keine_waage"}};
    const int n = (int)(sizeof F / sizeof *F);
    int laufen = 0;
    fflush(stdout);
    for (int i = 0; i < n || laufen;) {
        if (i < n && laufen < 7) {
            const pid_t p = fork();
            if (!p) {
                pruefungen = fehler = 0;
                const int e = ein_fall(py, F[i].art, F[i].stoerung, F[i].soll);
                fflush(stdout);
                _exit(e);
            }
            laufen++;
            i++;
            continue;
        }
        int st;
        if (wait(&st) < 0) break;
        laufen--;
        pruefungen++;
        if (!WIFEXITED(st) || WEXITSTATUS(st)) fehler++;
    }
    // Niemand da
    static lage_t l;
    l.ende_ms = 1 << 30;
    nww_init(&l.w, zufall);
    nwg_init(&l.g, NULL);
    const wtcp_umfeld_t u = {uhr, takt, &l};
    const char *g = wtcp_lauf(&l.w, (const uint8_t[4]){127, 0, 0, 1}, 1, &u);
    PRUEFE(g && !strcmp(g, "nicht_erreichbar"));
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_DFL);                     // der Code selbst darf daran nicht sterben
    json();
    name();
    geraetename();
    befehle();
    ohne();
    frist();
    werte();
    echt();
    pausen();
    akku_frei();
    if (argc > 1) netz(argv[1]), abruf(argv[1]), umbenennen(argv[1]);
    printf("waage_ws_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
