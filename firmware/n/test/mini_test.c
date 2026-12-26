// Sender für das kleine Display an CN9 (n_mini.c): echter Kern und echte Leitung (n_regel.c) gegen eine nachgebaute Hauptplatine, die jedes
// Byte quittiert. Was ankommt, liest das Protokoll des Shot-Timers selbst (firmware/shot_timer/gemeinsam).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_intern.h"
#include "n_waage_kern.h"
#include "n_kern.h"
#include "n_api_flash.h"
#include "n_display_roh.h"
#include "n_mini.h"
#include "n_mqtt.h"
#include "n_regel.h"
#include "st_crc.h"
#include "st_logik.h"
#include "st_protokoll.h"
#include "st_sender.h"
#include "st_update.h"
#include "bereit_messung.h"

static int g_ok, g_schlecht;
static const char *g_fall = "";
#define PRUEFE(b, ...)                                                              \
    do {                                                                            \
        if (b) g_ok++;                                                              \
        else {                                                                      \
            g_schlecht++;                                                           \
            printf("FEHLER [%s] Zeile %d: ", g_fall, __LINE__), printf(__VA_ARGS__); \
            printf("\n");                                                           \
        }                                                                           \
    } while (0)

static char *g_vertrag;
static n_kern_t *K;
static n_regel_t R;
static nmi_t *M;
static rr_empfang_t g_emp;
static rr_status_t g_st;
static st_empfaenger_t g_st_emp;
static st_rahmen_t g_r;          // letzter Rahmen am kleinen Display
static int64_t T = 1000, g_wand, g_byte_ms, g_rahmen_ms;
static int g_rahmen, g_byte, g_zu_frueh, g_antwort_ms;
static uint16_t g_fw;
static uint8_t g_geraet;
static bool g_stumm;
static st_logik_t g_l;           // was die Software des kleinen Displays daraus macht
static struct { bool im_bezug; uint16_t letzte; } g_v5;   // Displays bis Version 5: So merken sie sich die letzte Zeit
static int g_v5_falsch;          // Rahmen, die sie verwerfen oder aus denen sie eine falsche Zeit lesen
static int g_bohne_symbol;       // Zehntelsekunden, in denen die Bohne mit Heizsymbol darunter stand
static bool g_ohne_kern;         // der Kern rechnet nicht weiter: Die Phase bleibt, wie der Test sie setzt
static uint16_t g_dampf_an = 1;
static uint16_t g_vorbr_an;      // Einstellung vorbruehen_an der Hauptplatine
static int g_vorbr_ds;           // so viele Zehntel bleibt bezug_ds noch 0 (Vorbrühen und Pause, Hauptplatine ab 1.12)
static int g_soll_k = 9600, g_soll_d = 12300;   // wie an der Maschine eingestellt
static int g_sprache = 2;        // Einstellung sprache der Hauptplatine, -1 = sie kennt sie nicht
static int g_sprachen;           // Rahmen mit der Sprache
static int64_t g_luecke_ms;      // längste Pause zwischen zwei Rahmen mit dem Stand
static int16_t g_start_td = 12300;
static struct { int64_t ms; uint8_t folge; } g_offen[64];
static int g_offen_n;

// Genaues Modell für das Update: Die Hauptplatine schaut alle 10 ms nach und nimmt genau ein Byte an. Liegen zwei da, geht eines verloren.
// Quittungen kommen kurz nach dem Takt, hinter einem STATUS erst nach g_spaet ms. Der Lader verwirft einen Rahmen ab 20 ms Lücke.
static bool g_genau;
static int g_haenger, g_alle;     // alle so viele ms kommt der ESP 60 ms nicht dran
static int64_t g_haengt_ms, g_wecken;
static int g_sperre, g_sperre_ms; // alle 200 ms hält der Kern die Sperre so lange: nur nmi_schnell() läuft weiter
static uint8_t g_stau[4096];      // was der Kern noch nicht bekommen hat
static size_t g_stau_n, g_neu;    // davon zuletzt gekommen
static int g_versatz;            // Lage des Ticks gegen den Takt der Hauptplatine
static bool g_wach;              // Zeichen gekommen: Der Lesetask wacht auf. Sonst nur am 10-ms-Tick und zu nmi_wecken()
static int g_spaet, g_da_n, g_verloren, g_unterwegs_ms = 1;
static struct { int64_t ms; uint8_t b, folge; } g_da[8];
static uint8_t g_roh[ST_SEKTOR_LAENGE], g_flash[ST_PROGRAMM_MAX];
static int g_roh_n, g_anfang, g_ende, g_frage, g_kaputt, g_anzeige;
static bool g_sektor_da[64];
static int64_t g_roh_ms;

static void lader_rahmen_ende(void)
{
    if (!g_roh_n) return;
    const uint8_t *f = g_roh;
    const bool gut = g_roh_n > 2 && st_crc(f, (uint16_t)(g_roh_n - 2)) == (f[g_roh_n - 2] << 8 | f[g_roh_n - 1]);
    if (!gut || f[0] != ST_KENNUNG) g_kaputt++;
    else if (g_roh_n == ST_SEKTOR_LAENGE && f[1] == ST_SEKTOR) {
        memcpy(&g_flash[f[2] * ST_SEKTOR_BYTES], &f[3], ST_SEKTOR_BYTES);
        g_sektor_da[f[2]] = true;
    } else if (g_roh_n == ST_BEFEHL_LAENGE && f[1] == ST_BEFEHL) {
        if (f[2] == ST_B_ANFANG) g_anfang++;
        if (f[2] == ST_B_ENDE) g_ende++;
        if (f[2] == ST_B_FRAGE) g_frage++;
    } else g_anzeige++;
    g_roh_n = 0;
}

static void platine_takt(void)                   // alle 10 ms
{
    int neu = 0;
    uint8_t folge = 0, b = 0;
    while (g_da_n && g_da[0].ms <= T) {
        if (!neu++) b = g_da[0].b;               // ein zweites im selben Takt passt nicht mehr in den Sender
        folge = g_da[0].folge;
        memmove(&g_da[0], &g_da[1], sizeof g_da[0] * (size_t)--g_da_n);
        g_offen[g_offen_n].ms = T + (T / 10 % 10 == 3 ? g_spaet : 2);
        g_offen[g_offen_n++].folge = folge;
    }
    if (!neu) return;
    g_verloren += neu - 1;
    if (T - g_roh_ms > 19) lader_rahmen_ende();
    g_roh_ms = T;
    if (g_roh_n < (int)sizeof g_roh) g_roh[g_roh_n++] = b;
}

// Version 5 kennt die Restzeit nicht. Sie muss jeden Rahmen annehmen und darf sie nie für eine Bezugszeit halten
static void fuer_v5(const st_rahmen_t *r)
{
    if (T - g_rahmen_ms >= ST_STILLE_DS * 100) g_v5.im_bezug = false;
    if (r->lage > ST_VORBRUEHEN) g_v5_falsch++;
    if (r->lage == ST_BEZUG) g_v5.im_bezug = true, g_v5.letzte = r->dauer_ds;
    else {
        if (g_v5.im_bezug && r->lage != ST_VORBRUEHEN && r->dauer_ds > g_v5.letzte) g_v5.letzte = r->dauer_ds;
        g_v5.im_bezug = false;
    }
    // Ohne Haltezeit steht nie eine letzte Zeit da
    if (g_v5.letzte >= ST_REST && r->halten_s) g_v5_falsch++, g_v5.letzte = 0;
}

static void vom_stm(uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t n)
{
    uint8_t b[RR_LEITUNG_MAX];
    g_wach = true;
    const size_t l = rr_rahmen_bauen(typ, folge, nutz, n, b);
    if (!nmi_update(M)) {
        n_regel_rein(&R, b, l, T);
        return;
    }
    if (g_stau_n + l > sizeof g_stau) exit(3);
    memcpy(&g_stau[g_stau_n], b, l);
    g_stau_n += l, g_neu += l;
}

static void stm(uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t n)
{
    uint8_t b[RR_NUTZ_MAX];
    const rr_antwort_t ok = {typ, folge, RR_OK};
    if (g_stumm) return;
    if (typ == RR_HALLO) {
        const rr_hallo_antwort_t h = {.fw_version = g_fw, .bild_crc = 1, .reset_ursache = 1, .einst_version = 1, .protokoll = RR_VERSION, .geraet = g_geraet};
        vom_stm(RR_ANTWORT, folge, b, rr_pack_antwort(&ok, b));
        vom_stm(RR_HALLO_ANTWORT, 0, b, rr_pack_hallo_antwort(&h, b));
    } else if (typ == RR_EINST_LESEN) {
        uint16_t k = 0;
        rr_unpack_einst_lesen(nutz, n, &k);
        const rr_einst_info_t *i = rr_einst_info(k);
        const int w = k == RR_E_VORBRUEHEN_AN ? g_vorbr_an : k == RR_E_DAMPF_AN ? g_dampf_an : k == RR_E_SOLL_KAFFEE ? g_soll_k : k == RR_E_SOLL_DAMPF ? g_soll_d : k == RR_E_SPRACHE ? g_sprache : i->werk;
        if (k == RR_E_SPRACHE && g_sprache < 0) return;
        const rr_einst_wert_t a = {k, w, i->min, i->max, RR_OK};
        vom_stm(RR_EINST, folge, b, rr_pack_einst_wert(&a, b));
    } else if (typ == RR_MINI) {
        PRUEFE(n == 1, "RR_MINI mit %zu Byte", n);
        if (g_genau) {
            if (g_da_n < 8) g_da[g_da_n].ms = T + g_unterwegs_ms, g_da[g_da_n].b = nutz[0], g_da[g_da_n++].folge = folge;
            return;
        }
        if (T - g_byte_ms < 10) g_zu_frueh++;     // Die Platine hat einen Platz: SCI2 sendet 1 ms je Byte, ein Byte je Takt von 10 ms
        if (T - g_byte_ms > 40) memset(&g_st_emp, 0, sizeof g_st_emp);
        g_byte_ms = T;
        g_byte++;
        const uint8_t was = st_empfange(&g_st_emp, nutz[0], &g_r);
        if (was == ST_KAM_SPRACHE) g_sprachen++, g_l.sprache = st_sprache(&g_st_emp);
        if (was == ST_KAM_RAHMEN) {
            fuer_v5(&g_r);
            if (g_rahmen && T - g_rahmen_ms > g_luecke_ms) g_luecke_ms = T - g_rahmen_ms;
            g_rahmen++, g_rahmen_ms = T, st_logik_rahmen(&g_l, &g_r);
        }
        if (g_antwort_ms >= 0 && g_offen_n < 64) {
            g_offen[g_offen_n].ms = T + g_antwort_ms;
            g_offen[g_offen_n++].folge = folge;
        }
    }
}

static void senden(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    for (size_t i = 0; i < n; i++)
        if (rr_empfang_byte(&g_emp, d[i])) {
            uint8_t nutz[RR_NUTZ_MAX];
            const uint8_t typ = g_emp.typ, folge = g_emp.folge;
            const size_t nn = g_emp.nutz_n;
            memcpy(nutz, g_emp.nutz, nn);
            stm(typ, folge, nutz, nn);
        }
}

static int g_abbruch;            // 1 = bei 99 % mitten im Senden abbrechen, wie es eine andere Aufgabe täte. Zählt die Abbrüche weiter
static int api(const char *methode, const char *koerper, char *aus, size_t n);

static bool raus(void *ctx, const uint8_t *d, size_t n)
{
    senden(ctx, d, n);
    char t[600];
    if (g_abbruch && api("GET", NULL, t, sizeof t) == 200 && strstr(t, "\"prozent\":100")) {
        g_abbruch++;
        api("POST", "{\"aktion\":\"abbrechen\"}", t, sizeof t);
    }
    return true;
}

static void lesetask(void)
{
    if (nmi_update(M)) {
        const bool zeit = nmi_schnell(M, &g_stau[g_stau_n - g_neu], g_neu, T * 1000, 0, raus, NULL);
        g_neu = 0;
        if (!zeit || g_sperre) return;
    }
    if (g_stau_n) n_regel_rein(&R, g_stau, g_stau_n, T);
    g_stau_n = g_neu = 0;
    n_regel_schritt(&R, T);
    nmi_takt(M, T);
}

static void warte(int ms)
{
    for (const int64_t bis = T + ms; T < bis;) {
        T++, g_wand++;
        if (g_genau && T % 10 == 0) platine_takt();
        if (g_genau && T - g_roh_ms > 19) lader_rahmen_ende();
        for (int i = 0; i < g_offen_n;) {
            if (g_offen[i].ms > T) { i++; continue; }
            const rr_antwort_t a = {RR_MINI, g_offen[i].folge, RR_OK};
            memmove(&g_offen[i], &g_offen[i + 1], sizeof g_offen[0] * (size_t)(--g_offen_n - i));
            uint8_t b[RR_NUTZ_MAX];
            vom_stm(RR_ANTWORT, 0, b, rr_pack_antwort(&a, b));
        }
        if (T % 100 == 0 && !g_stumm) {
            uint8_t b[RR_NUTZ_MAX];
            g_st.laufzeit_ms = (uint32_t)T;
            g_st.flags = RR_FL_VERBINDUNG | RR_FL_KENNLINIE | RR_FL_SELBSTTEST_OK;
            if (g_st.zustand == RR_Z_BEZUG && g_vorbr_ds) g_vorbr_ds--;
            else if (g_st.zustand == RR_Z_BEZUG) g_st.bezug_ds++;
            vom_stm(RR_STATUS, 0, b, rr_pack_status(&g_st, b));
        }
        if (g_genau && g_alle && T >= g_haengt_ms) g_haenger = 60, g_haengt_ms = T + g_alle;
        if (g_sperre) g_sperre--;
        else if (g_genau && T % 200 == 0) g_sperre = g_sperre_ms;
        if (g_haenger) g_haenger--;
        else if (g_genau ? g_wach || T % 10 == g_versatz || (g_wecken && T >= g_wecken) : T % 2 == 0) {
            g_wach = false;
            lesetask();
            const int in = nmi_wecken(M, T * 1000);
            g_wecken = in ? T + in : 0;
        }
        if (T % 200 == 0 && !g_ohne_kern) n_kern_schritt(K, g_wand);
        if (T % 100 == 0) {
            st_logik_zehntel(&g_l);
            st_bild_t b;
            st_logik_bild(&g_l, &b);
            g_bohne_symbol += b.art == ST_ART_BEREIT && b.laeuft & (ST_L_KAFFEE | ST_L_DAMPF);
        }
    }
}

static void regeln(const char *json)
{
    n_json_t j;
    nj_init(&j, 1024);
    const int s = n_kern_api(K, "PUT", "/api/v1/regeln", NULL, json, strlen(json), "web", &j);
    PRUEFE(s == 200, "PUT /regeln %s: %d %s", json, s, j.p ? j.p : "");
    nj_frei(&j);
}

// Flash des ESP: Schreiben und Löschen halten alles an. Im Flashmodus darf nichts davon kommen
static int g_gespeichert, g_geschrieben;
static uint8_t g_daten[872 * 1024];
static void einst_speichern(void *ctx, const char *json) { (void)ctx, (void)json, g_gespeichert++; }
static bool daten_lesen(void *ctx, uint32_t v, void *d, uint32_t n) { (void)ctx; memcpy(d, &g_daten[v], n); return true; }
static bool daten_schreiben(void *ctx, uint32_t v, const void *d, uint32_t n) { (void)ctx; memcpy(&g_daten[v], d, n); g_geschrieben++; return true; }
static bool daten_loeschen(void *ctx, uint32_t v) { (void)ctx; memset(&g_daten[v], 0xff, 4096); g_geschrieben++; return true; }

static void start(const char *fall, uint16_t fw, uint8_t geraet)
{
    g_fall = fall;
    nmi_frei(M);
    if (K) n_kern_frei(K);
    memset(&g_st, 0, sizeof g_st);
    memset(&g_st_emp, 0, sizeof g_st_emp);
    memset(&g_r, 0, sizeof g_r);
    memset(&g_v5, 0, sizeof g_v5);
    g_st.zustand = RR_Z_BEREIT;
    g_st.soll_kaffee = g_st.t_kaffee = 9600;
    g_st.soll_dampf = 12300;
    g_st.t_dampf = g_start_td;
    g_st.waage_cg = INT32_MIN;           // keine Waage an der Platine
    st_logik_start(&g_l);
    g_bohne_symbol = 0;
    g_ohne_kern = false;
    g_soll_k = 9600, g_soll_d = 12300;
    g_rahmen = g_byte = g_zu_frueh = g_offen_n = g_sprachen = 0;
    g_luecke_ms = 0;
    g_antwort_ms = 10;
    g_stumm = false;
    g_fw = fw;
    g_geraet = geraet;
    T += 100000;
    g_wand = 1796810400000LL + 2 * 3600000LL;   // 13 Uhr
    n_regel_init(&R, senden, NULL, 0x0100, 10);
    rr_empfang_init(&g_emp);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    pf.sendeweg = n_kern_regel_sendeweg(&R);
    memset(g_daten, 0xff, sizeof g_daten);
    pf.einstellungen_speichern = einst_speichern;
    pf.speicher_groesse = sizeof g_daten;
    pf.speicher_lesen = daten_lesen;
    pf.speicher_schreiben = daten_schreiben;
    pf.speicher_loeschen = daten_loeschen;
    char f[200] = "";
    K = n_kern_neu(g_vertrag, strlen(g_vertrag), "3", &pf, g_wand, f, sizeof f);
    if (!K) {
        fprintf(stderr, "Kern startet nicht: %s\n", f);
        exit(2);
    }
    n_kern_regel_anbinden(K, &R);
    M = nmi_neu(K, &R);
    warte(4000);
}

static int api(const char *methode, const char *koerper, char *aus, size_t n)
{
    n_json_t j;
    nj_init(&j, 1024);
    const int s = n_kern_api(K, methode, "/api/v1/platine/mini", NULL, koerper, koerper ? strlen(koerper) : 0, "web", &j);
    snprintf(aus, n, "%s", j.p ? j.p : "");
    nj_frei(&j);
    return s;
}

static int anfrage(const char *methode, const char *pfad, const char *koerper, char *aus, size_t n)
{
    n_json_t j;
    nj_init(&j, 1024);
    const int s = n_kern_api(K, methode, pfad, NULL, koerper, koerper ? strlen(koerper) : 0, "web", &j);
    snprintf(aus, n, "%s", j.p ? j.p : "");
    nj_frei(&j);
    return s;
}
static bool immer(void *ctx) { (void)ctx; return true; }

static void lage(uint8_t zustand, uint8_t ausgaenge)
{
    g_st.zustand = zustand;
    g_st.ausgaenge = ausgaenge;
    g_st.stell_kaffee = ausgaenge & 1u << RR_A_SSR_KAFFEE ? 30 : 0;
    g_st.stell_dampf = ausgaenge & 1u << RR_A_SSR_DAMPF ? 30 : 0;
    warte(1500);
}

// ------------------------------------------------------------------ Wann steht die Bohne da?
static st_bild_t bild(void)
{
    st_bild_t b;
    st_logik_bild(&g_l, &b);
    return b;
}
static bool bohne(void) { return bild().art == ST_ART_BEREIT; }
static bool symbol(uint8_t l) { return bild().laeuft & l; }

// sek lang warten, Rückgabe: Stand die Bohne irgendwann da?
static bool bohne_in(double sek)
{
    bool da = false;
    for (int i = 0; i < (int)(sek * 10); i++) warte(100), da |= bohne();
    return da;
}

static void kessel(uint8_t zustand, int tk, int td, int uk, int ud)
{
    g_st.zustand = zustand;
    g_st.t_kaffee = (int16_t)tk, g_st.t_dampf = (int16_t)td;
    g_st.stell_kaffee = (uint8_t)uk, g_st.stell_dampf = (uint8_t)ud;
}

static void kalt_ein(void)
{
    kessel(RR_Z_STANDBY, 2200, 2400, 0, 0);
    g_st.ausgaenge = 0;
    warte(3000);
    kessel(RR_Z_AUFHEIZEN, 2200, 2400, 50, 50);
}

static const char *bild_text(const st_bild_t *b, char *t, size_t n)
{
    static const char *const ART[] = {"aus", "Logo", "Wort", "BOHNE", "Bezug", "Bezugszeit", "Fehler", "Keine Daten", "Vorwärmen"};
    static const char *const WORT[] = {"Heizt", "Füllt", "Pumpe", "Spült", "Entkalkt", "Service", "Fehler", "Update", "Keine", "Daten", "Vorbrühen"};
    snprintf(t, n, "%s%s%s%s%s%s", ART[b->art], b->art == ST_ART_ZUSTAND ? " " : "", b->art == ST_ART_ZUSTAND && b->wort < 6 ? WORT[b->wort] : "",
             b->laeuft & ST_L_KAFFEE ? " +Kaffee" : "", b->laeuft & ST_L_DAMPF ? " +Dampf" : "", b->laeuft & (ST_L_PUMPE | ST_L_FUELLT) ? " +Wasser" : "");
    return t;
}

// Die Aufzeichnung durch n_regel → n_logik → n_mini → Protokoll → st_logik. Zwischen den Proben linear, sonst sähe jede Stufe wie
// eine Dampfentnahme aus
static void aufzeichnung(void)
{
    start("Aufzeichnung 24.12.", 0x0107, RR_G_ORIGINALPLATINE);
    const bereitmess_t *d = MESS_BEREIT;
    const int n = (int)(sizeof MESS_BEREIT / sizeof MESS_BEREIT[0]);
    kessel(RR_Z_STANDBY, d->tk, d->td, 0, 0);
    warte(3000);
    g_bohne_symbol = 0;
    char alt[80] = "", t[80];
    int bohne_ds = -1, ueber_z_ds = -1, neben = 0, vor_ds = -1, vor_n = 0, heizt_danach = 0;
    printf("  Zeitleiste des kleinen Displays (Sekunden ab Beginn der Aufzeichnung):\n");
    for (int i = 0, ds = 0; i + 1 < n; ds++) {
        while (i + 2 < n && (uint32_t)ds >= d[i + 1].ds) i++;
        const bereitmess_t *a = &d[i], *b = a + 1;
        if ((uint32_t)ds >= d[n - 1].ds) break;
        const double f = (double)((uint32_t)ds - a->ds) / (double)(b->ds - a->ds);
        g_st.zustand = a->z;
        g_st.t_kaffee = (int16_t)(a->tk + (b->tk - a->tk) * f);
        g_st.t_dampf = (int16_t)(a->td + (b->td - a->td) * f);
        g_st.soll_kaffee = a->sk, g_st.soll_dampf = a->sd;
        g_st.stell_kaffee = a->uk, g_st.stell_dampf = a->ud;
        g_st.ausgaenge = (uint8_t)((a->pumpe ? 1u << RR_A_PUMPE : 0u) | (a->fuellt ? 1u << RR_A_FUELLVENTIL : 0u));
        warte(100);
        const st_bild_t bi = bild();
        if (ueber_z_ds < 0 && g_st.t_kaffee >= a->sk - 100 && g_st.t_dampf >= a->sd - 100) ueber_z_ds = ds;
        if (bi.art == ST_ART_VORWAERMEN) {
            if (vor_ds < 0) vor_ds = ds;
            vor_n++;
        } else if (vor_ds >= 0 && bohne_ds < 0 && bi.art == ST_ART_ZUSTAND && bi.wort == ST_W_HEIZT) heizt_danach++;
        if (bi.art == ST_ART_BEREIT) {
            if (bohne_ds < 0) bohne_ds = ds;
        } else if (bohne_ds >= 0) neben++;
        bild_text(&bi, t, sizeof t);
        if (strcmp(t, alt)) {
            printf("    %6.1f s  %-24s Kaffee %6.2f °C, Dampf %6.2f °C, ESP-Phase %s\n", ds / 10.0, t, g_st.t_kaffee / 100.0,
                   g_st.t_dampf / 100.0, K->l.phase ? K->l.phase : "–");
            snprintf(alt, sizeof alt, "%s", t);
        }
    }
    printf("    Ende bei %.1f s; beide Kessel am Soll − 1 K ab %.1f s, Bohne ab %.1f s\n", d[n - 1].ds / 10.0, ueber_z_ds / 10.0, bohne_ds / 10.0);
    PRUEFE(bohne_ds >= 0 && bohne_ds >= ueber_z_ds + 5990 && bohne_ds <= ueber_z_ds + 6100, "Bohne ab %d ds, Kessel da ab %d ds", bohne_ds, ueber_z_ds);
    PRUEFE(vor_ds >= ueber_z_ds - 5 && vor_ds <= ueber_z_ds + 20 && vor_n >= 5900 && !heizt_danach, "Vorwärmen ab %d ds (Kessel da ab %d ds), %d Zehntel, danach %d mal Heizt",
           vor_ds, ueber_z_ds, vor_n, heizt_danach);
    PRUEFE(!neben, "Bohne flackert: %d", neben);
    PRUEFE(!g_bohne_symbol, "%d Zehntel Bohne mit Heizsymbol", g_bohne_symbol);
}

static void wann_die_bohne(void)
{
    aufzeichnung();

    // Ohne „bereit“ aus der Bereitschaft keine Bohne, auch wenn die Hauptplatine „Bereit“ meldet (Dampf 120 statt 123 Grad)
    g_start_td = 12000;
    start("Neustart heiß, Dampf kalt", 0x0107, RR_G_ORIGINALPLATINE);
    PRUEFE(!bohne() && !g_bohne_symbol, "Bohne bei 120 °C");
    static const char *const PHASEN[] = {NULL, "", "aus", "aufheizen", "gruppe"};
    for (size_t i = 0; i < sizeof PHASEN / sizeof PHASEN[0]; i++) {
        start("Phase", 0x0107, RR_G_ORIGINALPLATINE);
        g_ohne_kern = true;
        K->l.phase = PHASEN[i];
        warte(8000);
        PRUEFE(!bohne(), "Phase %s ergibt die Bohne", PHASEN[i] ? PHASEN[i] : "NULL");
    }
    start("Neustart heiß, Dampf kommt", 0x0107, RR_G_ORIGINALPLATINE);
    kessel(RR_Z_BEREIT, 9600, 12060, 20, 60);
    PRUEFE(!bohne_in(10) && symbol(ST_L_DAMPF), "Heiz-Bild fehlt bei 120,6 °C");
    kessel(RR_Z_BEREIT, 9600, 12210, 20, 25);
    bohne_in(10);
    PRUEFE(bohne() && !symbol(ST_L_DAMPF) && !g_bohne_symbol, "Eintritt: Bohne %d, mit Symbol %d Zehntel", bohne(), g_bohne_symbol);
    g_start_td = 12300;

    start("Durchwärmzeit 0", 0x0107, RR_G_ORIGINALPLATINE);
    regeln("{\"bereitschaft.n_min\":0}");
    kalt_ein();
    PRUEFE(!bohne_in(10), "Bohne beim Kaltstart");
    kessel(RR_Z_AUFHEIZEN, 9610, 11900, 20, 80);
    warte(8000);
    kessel(RR_Z_BEREIT, 9610, 12060, 20, 60);
    PRUEFE(!bohne_in(10), "Bohne unter dem Soll");
    kessel(RR_Z_BEREIT, 9610, 12215, 20, 25);
    bohne_in(10);
    PRUEFE(bohne() && !g_bohne_symbol, "Bohne %d, mit Symbol %d Zehntel", bohne(), g_bohne_symbol);

    g_dampf_an = 0;
    g_start_td = 2000;
    start("Dampfkessel aus", 0x0107, RR_G_ORIGINALPLATINE);
    PRUEFE(bohne(), "Ohne Dampfkessel zählt nur Kaffee: %d", bild().art);
    regeln("{\"bereitschaft.n_min\":1}");
    kessel(RR_Z_STANDBY, 2200, 2000, 0, 0);
    warte(3000);
    kessel(RR_Z_AUFHEIZEN, 2200, 2000, 50, 0);
    warte(5000);
    kessel(RR_Z_BEREIT, 9600, 2000, 20, 0);
    PRUEFE(!bohne_in(55), "Bohne vor Ende des Durchwärmens");
    PRUEFE(bohne_in(10) && bohne() && !g_bohne_symbol, "keine Bohne nach dem Durchwärmen ohne Dampfkessel");
    g_dampf_an = 1;
    g_start_td = 12300;

    start("Warmstart", 0x0107, RR_G_ORIGINALPLATINE);
    kessel(RR_Z_STANDBY, 9000, 11500, 0, 0);
    warte(3000);
    kessel(RR_Z_AUFHEIZEN, 9000, 11500, 60, 60);
    PRUEFE(!bohne_in(10), "Bohne beim Warmstart unter dem Soll");
    kessel(RR_Z_BEREIT, 9605, 12210, 20, 20);
    bohne_in(10);
    PRUEFE(bohne() && !g_bohne_symbol, "Warmstart: Bohne %d, mit Symbol %d Zehntel", bohne(), g_bohne_symbol);

    start("Halten, Dampfentnahme, Rückfall", 0x0107, RR_G_ORIGINALPLATINE);
    for (int i = 0; i < 40; i++) kessel(RR_Z_BEREIT, i & 1 ? 9590 : 9610, i & 1 ? 12298 : 12302, 24, 8), warte(1000);
    PRUEFE(bohne() && !g_bohne_symbol, "Halten: Bohne %d, mit Symbol %d Zehntel", bohne(), g_bohne_symbol);
    for (int i = 0; i < 10; i++) g_st.t_dampf -= 15, g_st.stell_dampf = 80, warte(1000);
    PRUEFE(bohne() && symbol(ST_L_DAMPF), "Dampfentnahme: Bohne %d, Symbol %d", bohne(), symbol(ST_L_DAMPF));
    kessel(RR_Z_BEREIT, 9600, 12300, 20, 8);
    warte(15000);
    PRUEFE(bohne() && !bild().laeuft, "Hahn zu: %d/%d", bohne(), bild().laeuft);
    kessel(RR_Z_BEREIT, 9100, 12300, 100, 8);
    warte(8000);
    PRUEFE(!bohne() && symbol(ST_L_KAFFEE), "Kaffee 5 K unter Soll: Bild %d", bild().art);
    g_bohne_symbol = 0;
    kessel(RR_Z_BEREIT, 9510, 12300, 20, 8);
    bohne_in(10);
    PRUEFE(bohne() && !g_bohne_symbol, "nach dem Rückfall: Bohne %d, mit Symbol %d Zehntel", bohne(), g_bohne_symbol);

    for (int timer = 0; timer < 2; timer++) {
        start(timer ? "Bezug beim Durchwärmen" : "Bezug beim Durchwärmen ohne Timer", 0x0107, RR_G_ORIGINALPLATINE);
        regeln(timer ? "{\"bereitschaft.n_min\":5,\"mini.halten_s\":5}" : "{\"bereitschaft.n_min\":5,\"mini.timer\":\"aus\",\"mini.pumpe\":\"aus\"}");
        kalt_ein();
        warte(3000);
        kessel(RR_Z_BEREIT, 9600, 12300, 20, 8);
        PRUEFE(!bohne_in(10), "Bohne beim Durchwärmen");
        g_st.ausgaenge = 1u << RR_A_PUMPE;
        g_st.zustand = RR_Z_BEZUG;
        PRUEFE(!bohne_in(20), "Bohne beim Bezug im Durchwärmen");
        g_st.ausgaenge = 0;
        g_st.zustand = RR_Z_BEREIT;
        PRUEFE(!bohne_in(30), "Bohne nach dem Bezug im Durchwärmen");
    }

    // Bekannte Grenze (n_logik.c, bereitschaft.warm_ab_c): Startet der ESP bei warmer Maschine neu, gilt sie als vorgewärmt
    start("Neustart mitten im Durchwärmen", 0x0107, RR_G_ORIGINALPLATINE);
    PRUEFE(bohne(), "heiße Maschine nach Neustart: %d", bild().art);

    // Ohne ein Byte vom ESP sendet die Hauptplatine nichts ans kleine Display (or_protokoll.c reicht RR_MINI nur durch)
    g_fall = "nur die Hauptplatine";
    st_logik_start(&g_l);
    bool da = false;
    for (int i = 0; i < 7000; i++) {
        st_logik_zehntel(&g_l);
        da |= bohne();
        if (i == 150) PRUEFE(bild().art == ST_ART_KEINE_DATEN, "nach 15 s Bild %d", bild().art);
    }
    PRUEFE(!da && bild().art == ST_ART_AUS, "ohne ESP: Bohne %d, am Ende Bild %d", da, bild().art);
}

// ------------------------------------------------------------------ Kühlt ab (Soll gesenkt: 96 → 55 Grad)
static void soll(int tk, int td)
{
    ((nrg_einst_t *)n_regel_einst(&R, RR_E_SOLL_KAFFEE))->wert = g_st.soll_kaffee = (int16_t)(g_soll_k = tk);
    ((nrg_einst_t *)n_regel_einst(&R, RR_E_SOLL_DAMPF))->wert = g_st.soll_dampf = (int16_t)(g_soll_d = td);
}

static const char *mqtt_zustand(int *bereit)
{
    static nmq_stand_t s;
    nmq_kern_stand(K, &s);
    if (bereit) *bereit = s.bereit;
    return s.zustand;
}

static bool phase(const char *p) { return K->l.phase && !strcmp(K->l.phase, p); }
static bool heizt_wort(void) { return bild().art == ST_ART_ZUSTAND && bild().wort == ST_W_HEIZT; }
// Matter-Kontakt „Bereit“ (Endpunkt 3): geschlossen (wahr) erst nach dem Durchwärmen, wie am großen Display
static bool matter_bereit(void)
{
    int32_t z;
    bool b = false;
    return n_kern_matter_wert(K, 3, &z, &b) && b;
}

static void kuehlt_jetzt(const char *wo)
{
    int b = 1;
    const char *z = mqtt_zustand(&b);
    PRUEFE(phase("kuehlt"), "%s: Phase %s", wo, K->l.phase ? K->l.phase : "NULL");
    PRUEFE(!strcmp(K->l.zustand, "aufheizen") && !strcmp(z, "kuehlt") && !b, "%s: Zustand %s, MQTT %s, bereit %d", wo, K->l.zustand, z, b);
    PRUEFE(!bohne() && !heizt_wort(), "%s: kleines Display Bild %d Wort %d", wo, bild().art, bild().wort);
}

static void kuehlen(void)
{
    start("Kühlen nach bereit", 0x0107, RR_G_ORIGINALPLATINE);
    const int auf = K->l.a_n;
    soll(5500, 12300);
    kessel(RR_Z_AUFHEIZEN, 9600, 12300, 0, 8);
    warte(8000);
    kuehlt_jetzt("96 bei Soll 55");
    PRUEFE(bild().art == ST_ART_AUS, "Bild %d", bild().art);
    kessel(RR_Z_AUFHEIZEN, 5800, 12300, 0, 8);
    warte(8000);
    kuehlt_jetzt("noch 3 K darüber");
    kessel(RR_Z_BEREIT, 5590, 12300, 10, 8);
    warte(10000);
    PRUEFE(phase("bereit") && bohne() && !strcmp(mqtt_zustand(NULL), "bereit") && K->l.a_n == auf, "am neuen Soll: %s, Bild %d, Aufheizungen %d", K->l.phase,
           bild().art, K->l.a_n - auf);

    start("Kühlen, Hauptplatine bleibt auf Bereit", 0x0107, RR_G_ORIGINALPLATINE);
    soll(9200, 12300);
    warte(8000);
    kuehlt_jetzt("4 K darüber");

    start("Überschwingen ist kein Kühlen", 0x0107, RR_G_ORIGINALPLATINE);
    kessel(RR_Z_BEREIT, 9800, 12450, 0, 0);
    warte(8000);
    PRUEFE(phase("bereit") && bohne(), "2 K darüber: %s", K->l.phase);

    start("Nur Dampf-Soll gesenkt", 0x0107, RR_G_ORIGINALPLATINE);
    soll(9600, 11000);
    warte(8000);
    kuehlt_jetzt("Dampf 13 K darüber");

    g_dampf_an = 0;
    start("Dampfkessel aus zählt nicht", 0x0107, RR_G_ORIGINALPLATINE);
    soll(9600, 11000);
    warte(8000);
    PRUEFE(phase("bereit"), "Phase %s", K->l.phase);
    g_dampf_an = 1;

    start("Ein Kessel darunter: es wird geheizt", 0x0107, RR_G_ORIGINALPLATINE);
    soll(5500, 12300);
    kessel(RR_Z_AUFHEIZEN, 9600, 11500, 0, 80);
    warte(8000);
    PRUEFE(phase("aufheizen") && heizt_wort(), "Phase %s", K->l.phase);

    start("Kühlen beim Durchwärmen", 0x0107, RR_G_ORIGINALPLATINE);
    regeln("{\"bereitschaft.n_min\":2}");
    const int auf2 = K->l.a_n;
    kalt_ein();
    warte(3000);
    kessel(RR_Z_BEREIT, 9600, 12300, 20, 8);
    warte(30000);
    PRUEFE(phase("gruppe"), "Phase %s", K->l.phase);
    PRUEFE(!matter_bereit(), "Matter „Bereit“ schon im Durchwärmen");
    soll(9000, 12300);
    warte(300000);
    kuehlt_jetzt("Durchwärmen unterbrochen");
    PRUEFE(!matter_bereit(), "Matter „Bereit“ beim Abkühlen");
    PRUEFE(K->l.a_n == auf2, "Kühlen als Aufheizung gezählt: %d", K->l.a_n - auf2);
    kessel(RR_Z_BEREIT, 9050, 12300, 20, 8);
    warte(60000);
    PRUEFE(phase("gruppe"), "Durchwärmen läuft weiter: %s", K->l.phase);
    warte(40000);
    PRUEFE(phase("bereit") && K->l.a_n == auf2 + 1, "Phase %s, Aufheizungen %d", K->l.phase, K->l.a_n - auf2);
    PRUEFE(matter_bereit(), "Matter „Bereit“ fehlt nach dem Durchwärmen");
    const nl_aufheizung_t *a = &K->l.aufheizungen[(K->l.a_kopf + K->l.a_n - 1) % NL_AUFHEIZUNGEN];
    PRUEFE(!a->abgebrochen && a->bis_bereit_s >= 110 && a->bis_bereit_s <= 150, "Aufheizung dauerte %d s (ohne die 5 min Kühlen)", (int)a->bis_bereit_s);

    start("Ein mit gesenktem Soll", 0x0107, RR_G_ORIGINALPLATINE);
    kessel(RR_Z_STANDBY, 9600, 12300, 0, 0);
    warte(3000);
    soll(8000, 12300);
    const int auf3 = K->l.a_n;
    kessel(RR_Z_AUFHEIZEN, 9500, 12300, 0, 8);
    warte(8000);
    kuehlt_jetzt("aus dem Standby");
    kessel(RR_Z_BEREIT, 8050, 12300, 10, 8);
    warte(10000);
    PRUEFE(phase("bereit") && bohne() && K->l.a_n == auf3, "Phase %s, Aufheizungen %d", K->l.phase, K->l.a_n - auf3);
    soll(9600, 12300);

    // Dampf ziehen beim Kühlen darf kein „bereit“ ergeben, solange der Kaffeekessel weit zu heiß ist
    for (int vorher = 0; vorher < 2; vorher++) {   // Dampf fällt erst beim Kühlen, oder war schon beim Senken darunter
        start("Dampf ziehen beim Kühlen", 0x0107, RR_G_ORIGINALPLATINE);
        if (vorher) kessel(RR_Z_BEREIT, 9600, 12000, 20, 60), warte(3000);
        soll(5500, 12300);
        kessel(RR_Z_AUFHEIZEN, 9600, 12000, 0, 60);
        static const int DAMPF[] = {12000, 11700, 11000, 12300};
        for (size_t i = 0; i < sizeof DAMPF / sizeof DAMPF[0]; i++) {
            g_st.t_dampf = (int16_t)DAMPF[i];
            bool nie = true;
            for (int n = 0; n < 40; n++) warte(200), nie &= !phase("bereit") && strcmp(mqtt_zustand(NULL), "bereit") && !bohne();
            PRUEFE(nie, "Dampf %d, Kaffee 96 bei Soll 55: bereit (vorher %d)", DAMPF[i], vorher);
        }
        kuehlt_jetzt("Dampf wieder da");
        kessel(RR_Z_BEREIT, 5590, 12300, 10, 8);
        warte(10000);
        PRUEFE(phase("bereit") && bohne(), "danach %s", K->l.phase);
    }

    // Kühlen während einer Aufheizung: weder Abbruch nach 2 h noch Proben oder Energie davon in der Statistik
    start("Zwei Stunden kühlen", 0x0107, RR_G_ORIGINALPLATINE);
    regeln("{\"bereitschaft.n_min\":2}");
    const int auf4 = K->l.a_n;
    kalt_ein();
    warte(3000);
    kessel(RR_Z_BEREIT, 9600, 12300, 20, 8);
    warte(30000);
    soll(9000, 12300);
    warte(1000);
    PRUEFE(K->l.aufheizung != NULL, "keine laufende Aufheizung");
    const double wh = K->l.aufheizung ? K->l.aufheizung->energie_wh : -1;
    warte(7500000);
    PRUEFE(K->l.aufheizung != NULL && K->l.a_n == auf4, "nach 2 h: Aufheizungen %d", K->l.a_n - auf4);
    kessel(RR_Z_BEREIT, 9050, 12300, 20, 8);
    warte(100000);
    PRUEFE(phase("bereit") && K->l.a_n == auf4 + 1, "Phase %s, Aufheizungen %d", K->l.phase, K->l.a_n - auf4);
    const nl_aufheizung_t *b = &K->l.aufheizungen[(K->l.a_kopf + K->l.a_n - 1) % NL_AUFHEIZUNGEN];
    PRUEFE(!b->abgebrochen && b->bis_bereit_s < 150 && abs(b->n - 1 - b->bis_bereit_s / 5) <= 2, "%d s, %d Proben, abgebrochen %d",
           (int)b->bis_bereit_s, (int)b->n, b->abgebrochen);
    PRUEFE(b->energie_wh < wh + 80, "Energie %.1f Wh, davor %.1f Wh", b->energie_wh, wh);   // 90 s Halten, nicht 2 h
    soll(9600, 12300);
}

// ------------------------------------------------------------------ Vorwärmen: Die Kessel haben ihr Soll, die Durchwärmzeit läuft (an der Maschine)
static bool vorwaermen(void) { return bild().art == ST_ART_VORWAERMEN && bild().wort == ST_W_VORWAERMEN && !bild().laeuft; }

static void vorwaermzeit(void)
{
    start("Vorwärmen", 0x0107, RR_G_ORIGINALPLATINE);
    regeln("{\"bereitschaft.n_min\":3,\"mini.halten_s\":5}");
    kalt_ein();
    warte(8000);
    PRUEFE(heizt_wort() && symbol(ST_L_KAFFEE) && symbol(ST_L_DAMPF) && !(g_r.dauer_ds & ST_REST), "echtes Aufheizen: Bild %d, Dauer %d", bild().art, g_r.dauer_ds);
    kessel(RR_Z_BEREIT, 9600, 12300, 20, 8);
    warte(1500);
    PRUEFE(phase("gruppe") && vorwaermen() && g_r.lage == ST_HEIZT, "Phase %s, Bild %d", K->l.phase, bild().art);
    // Die Zahl läuft mit dem Kern, in ganzen Sekunden und ohne Sprung
    int alt = bild().sekunden, schritte = 0;
    PRUEFE(alt > 170 && alt <= 180, "Restzeit %d s", alt);
    for (int i = 0; i < 400; i++) {
        // Beide Kessel heizen immer wieder kurz nach, der Dampf bis 1,5 K unter dem Soll
        kessel(i / 50 % 2 ? RR_Z_AUFHEIZEN : RR_Z_BEREIT, i % 70 < 20 ? 9480 : 9600, i % 90 < 30 ? 12150 : 12300, i % 70 < 20 ? 90 : 0, i % 90 < 30 ? 90 : 0);
        warte(100);
        const int s = bild().sekunden;
        PRUEFE(vorwaermen(), "nach %d Zehnteln Bild %d Wort %d", i, bild().art, bild().wort);
        PRUEFE(s <= alt && s >= alt - 2 && abs(s - (int)K->l.rest_s) <= 2, "Restzeit %d nach %d, Kern %d", s, alt, (int)K->l.rest_s);
        schritte += s != alt;
        alt = s;
    }
    PRUEFE(schritte >= 32 && schritte <= 41, "%d Schritte in 40 s", schritte);
    // Echter Rückfall laut Kern: wieder „Heizt“, danach geht das Vorwärmen mit der alten Restzeit weiter
    kessel(RR_Z_BEREIT, 9100, 12300, 100, 8);
    warte(3000);
    PRUEFE(phase("aufheizen") && heizt_wort() && symbol(ST_L_KAFFEE), "Rückfall: %s, Bild %d", K->l.phase, bild().art);
    kessel(RR_Z_BEREIT, 9600, 12300, 20, 8);
    warte(1500);
    PRUEFE(vorwaermen() && abs(bild().sekunden - alt) <= 5, "nach dem Rückfall: Bild %d, %d s statt %d", bild().art, bild().sekunden, alt);
    // Füllen, Spülen, Fehler und Bezug gehen vor. Nach dem Bezug steht erst die Zeit, dann wieder das Vorwärmen, nie „Heizt“
    lage(RR_Z_BEREIT, 1u << RR_A_PUMPE | 1u << RR_A_FUELLVENTIL);
    PRUEFE(bild().art == ST_ART_ZUSTAND && bild().wort == ST_W_FUELLT, "Füllen: %d %d", bild().art, bild().wort);
    lage(RR_Z_SPUELEN, 1u << RR_A_PUMPE);
    PRUEFE(bild().art == ST_ART_ZUSTAND && bild().wort == ST_W_SPUELT, "Spülen: %d %d", bild().art, bild().wort);
    lage(RR_Z_FEHLER, 0);
    PRUEFE(bild().art == ST_ART_FEHLER, "Fehler: %d", bild().art);
    lage(RR_Z_BEREIT, 0);
    g_st.bezug_ds = 0;
    lage(RR_Z_BEZUG, 1u << RR_A_PUMPE);
    warte(6000);
    PRUEFE(bild().art == ST_ART_BEZUG, "Bezug: %d", bild().art);
    g_st.zustand = RR_Z_BEREIT, g_st.ausgaenge = 0;
    int ende = 0;
    for (int i = 0; i < 90; i++) {
        warte(100);
        ende += bild().art == ST_ART_ENDE && bild().sekunden == 7;
        PRUEFE(vorwaermen() || (i < 60 && (bild().art == ST_ART_ENDE || bild().art == ST_ART_BEZUG)), "%d Zehntel nach dem Bezug: %d %d", i, bild().art, bild().wort);
    }
    PRUEFE(ende >= 45 && ende <= 56 && vorwaermen(), "letzte Zeit %d Zehntel", ende);
    // Ende: ohne „Heizt“ dazwischen zur Bohne, auch wenn eben noch ein Kessel nachgeheizt hat
    bool heizt = false;
    int bis = 0;
    for (; bis < 3000 && !bohne(); bis++) kessel(RR_Z_BEREIT, 9600, phase("gruppe") && bis % 60 < 30 ? 12150 : 12300, 0, 90), warte(100), heizt |= heizt_wort();
    PRUEFE(bohne() && !heizt && !g_bohne_symbol, "Ende: Bohne %d nach %d Zehnteln, Heizt dazwischen %d", bohne(), bis, heizt);

    // Kurze oder keine Haltezeit: gleich danach wieder Vorwärmen, nie „Heizt“ dazwischen
    for (int halten = 0; halten <= 3; halten++) {
        start("Vorwärmen, kurze Haltezeit", 0x0107, RR_G_ORIGINALPLATINE);
        char regel[80];
        snprintf(regel, sizeof regel, "{\"bereitschaft.n_min\":3,\"mini.halten_s\":%d}", halten);
        regeln(regel);
        kalt_ein();
        warte(3000);
        kessel(RR_Z_BEREIT, 9600, 12300, 0, 0);
        warte(1500);
        lage(RR_Z_BEZUG, 1u << RR_A_PUMPE);
        g_st.zustand = RR_Z_BEREIT, g_st.ausgaenge = 0;
        for (int i = 0; i < 40; i++) {
            warte(100);
            PRUEFE(!heizt_wort() && (i < 6 + 10 * halten || vorwaermen()), "%d s, %d: %d %d", halten, i, bild().art, bild().wort);
        }
    }

    // Restzeit unbekannt: das Wort ohne Zahl
    start("Vorwärmen ohne Restzeit", 0x0107, RR_G_ORIGINALPLATINE);
    g_ohne_kern = true;
    K->l.phase = "gruppe";
    K->l.rest_s = INT32_MIN;
    warte(3000);
    PRUEFE(vorwaermen() && bild().sekunden > ST_REST_MAX, "Bild %d, %d s", bild().art, bild().sekunden);
    K->l.rest_s = 3600;
    warte(1500);
    PRUEFE(vorwaermen() && bild().sekunden == 3600, "%d s", bild().sekunden);
    K->l.rest_s = -3;
    warte(1500);
    PRUEFE(vorwaermen() && bild().sekunden == 0, "%d s", bild().sekunden);

    // „Heizen“ nicht zeigen gilt auch hier
    start("Vorwärmen abgeschaltet", 0x0107, RR_G_ORIGINALPLATINE);
    regeln("{\"bereitschaft.n_min\":3,\"mini.heizen\":\"aus\"}");
    kalt_ein();
    warte(3000);
    kessel(RR_Z_BEREIT, 9600, 12300, 20, 8);
    warte(3000);
    PRUEFE(phase("gruppe") && bild().art == ST_ART_AUS, "Phase %s, Bild %d", K->l.phase, bild().art);

    // Eine Dauer der Hauptplatine wird nie zur Restzeit
    start("Dauer ab 55 min", 0x0107, RR_G_ORIGINALPLATINE);
    g_st.bezug_ds = 40000;
    kalt_ein();
    warte(8000);
    PRUEFE(heizt_wort(), "Bild %d", bild().art);
}

// Das kleine Display zeigt seine Wörter in der Sprache der Hauptplatine
static void sprache(void)
{
    start("Sprache", 0x0105, RR_G_ORIGINALPLATINE);
    PRUEFE(g_sprachen > 0 && g_l.sprache == 2, "beim Start: %d Rahmen, Sprache %d", g_sprachen, g_l.sprache);
    for (int i = 0; i < 6; i++) {
        g_sprache = i % 5;
        n_regel_nachlesen(&R, RR_E_SPRACHE);
        warte(1000);
        PRUEFE(g_l.sprache == g_sprache && bild().sprache == g_sprache, "Sprache %d statt %d", g_l.sprache, g_sprache);
    }
    // Das Display merkt sie sich nicht: Nach einem Neustart kommt sie von selbst wieder, aber nicht in jedem Rahmen
    st_logik_start(&g_l);
    PRUEFE(g_l.sprache == ST_DEUTSCH, "Start des Displays mit %d", g_l.sprache);
    g_sprachen = g_rahmen = 0;
    warte(30000);
    PRUEFE(g_l.sprache == g_sprache, "nach dem Neustart des Displays %d statt %d", g_l.sprache, g_sprache);
    PRUEFE(g_sprachen >= 5 && g_sprachen <= 7, "%d mal in 30 s", g_sprachen);
    PRUEFE(g_luecke_ms < 1500, "Pause von %d ms, nach 2 s hieße es „Keine Daten“", (int)g_luecke_ms);
    PRUEFE(!g_zu_frueh, "%d Byte zu früh", g_zu_frueh);
    // Beim Bezug läuft die Zeit, da stört kein Rahmen dazwischen. Umgestellt wird danach
    lage(RR_Z_BEZUG, 1u << RR_A_PUMPE);
    g_sprachen = 0;
    g_sprache = 3;
    n_regel_nachlesen(&R, RR_E_SPRACHE);
    warte(15000);
    PRUEFE(!g_sprachen, "%d Rahmen mit der Sprache im Bezug", g_sprachen);
    lage(RR_Z_BEREIT, 0);
    PRUEFE(g_l.sprache == 3, "nach dem Bezug %d", g_l.sprache);
    // Eine Hauptplatine, die nichts dazu sagt: nichts senden, das Display bleibt bei Deutsch
    g_sprache = -1;
    start("Sprache unbekannt", 0x0105, RR_G_ORIGINALPLATINE);
    warte(10000);
    PRUEFE(!g_sprachen && g_rahmen > 5 && g_l.sprache == ST_DEUTSCH, "%d Rahmen, Sprache %d", g_sprachen, g_l.sprache);
    g_sprache = 2;
}

// Mit Waage steht im Bezug das Gewicht statt der kleinen Symbole, danach wie bisher die letzte Zeit
static uint32_t g_w_nr;
static void waage(int sek, double ab_g, double gs)
{
    for (int i = 0; i < sek * 5; i++) {
        n_waage_probe(K, T, &(nwg_probe_t){.start = 7, .nr = ++g_w_nr, .ms = (uint32_t)T, .cg = (int32_t)(100 * (ab_g + gs * i / 5.0)), .ok = true});
        warte(200);
    }
}
static void gewicht(void)
{
    const uint8_t PU = 1u << RR_A_PUMPE;
    start("Gewicht", 0x0105, RR_G_ORIGINALPLATINE);
    lage(RR_Z_BEZUG, PU);
    warte(5000);
    PRUEFE(g_r.lage == ST_BEZUG && g_r.halten_s == 20 && bild().gewicht < ST_GEWICHT, "ohne Waage: %d", g_r.halten_s);
    lage(RR_Z_BEREIT, 0);
    warte(30000);
    n_waage_netz(K, &(nwk_netz_t){.eingerichtet = true, .verbunden = true});
    waage(5, 150, 0);
    PRUEFE(g_r.lage != ST_BEZUG && g_r.halten_s == 20, "nur im Bezug: %d", g_r.halten_s);
    g_st.zustand = RR_Z_BEZUG, g_st.ausgaenge = PU, g_st.eingaenge = 1u << RR_I_HEBEL;
    waage(4, 150, 0);
    PRUEFE(g_r.halten_s == ST_GEWICHT, "leere Tasse: %d", g_r.halten_s);
    waage(12, 150, 2);
    PRUEFE(g_r.lage == ST_BEZUG && g_r.halten_s >= ST_GEWICHT + 22 && g_r.halten_s <= ST_GEWICHT + 24, "nach 24 g: %d", g_r.halten_s - (int)ST_GEWICHT);
    PRUEFE(bild().art == ST_ART_BEZUG && bild().gewicht == g_r.halten_s, "am Glas: %d", bild().gewicht);
    for (int i = 0; i < 16; i++) {               // Funkpause bis 1,6 s: das letzte Gewicht bleibt stehen
        warte(100);
        PRUEFE(g_r.halten_s >= ST_GEWICHT + 22, "Funkpause, %d ms: %d", 100 * (i + 1), g_r.halten_s);
    }
    warte(1400);                                 // die Waage schweigt
    PRUEFE(g_r.lage == ST_BEZUG && g_r.halten_s == 20, "Waage weg: %d", g_r.halten_s);
    waage(2, 174, 0);
    PRUEFE(g_r.halten_s == ST_GEWICHT + 24, "Waage wieder da: %d", g_r.halten_s);
    g_st.zustand = RR_Z_BEREIT, g_st.ausgaenge = 0, g_st.eingaenge = 0;
    waage(4, 174, 0);
    PRUEFE(g_r.lage != ST_BEZUG && g_r.halten_s == 20 && bild().art == ST_ART_ENDE, "danach die letzte Zeit: %d, Bild %d", g_r.halten_s, bild().art);
    // Die Waage geht erst mit dem Hebel an: bis zum ersten Wert die Symbole, dann das Gewicht
    start("Gewicht kommt spät", 0x0105, RR_G_ORIGINALPLATINE);
    n_waage_netz(K, &(nwk_netz_t){.eingerichtet = true, .verbunden = true});
    warte(3000);
    g_st.zustand = RR_Z_BEZUG, g_st.ausgaenge = PU, g_st.eingaenge = 1u << RR_I_HEBEL;
    warte(3000);
    PRUEFE(g_r.lage == ST_BEZUG && g_r.halten_s == 20, "noch kein Wert: %d", g_r.halten_s);
    waage(3, 0, 0);
    PRUEFE(g_r.halten_s == ST_GEWICHT, "erster Wert: %d", g_r.halten_s);
    g_st.zustand = RR_Z_BEREIT, g_st.ausgaenge = 0, g_st.eingaenge = 0;
    warte(2000);
}

// Geführtes Rückspülen: Die Zahl steht am großen Display und zählt herunter. Das kleine zählt nicht dagegen, es zeigt „Spült“ mit der Pumpe
static void rueckspuelen(void)
{
    const uint8_t PU = 1u << RR_A_PUMPE;
    start("Rückspülen", 0x0110, RR_G_ORIGINALPLATINE);
    n_waage_netz(K, &(nwk_netz_t){.eingerichtet = true, .verbunden = true});
    lage(RR_Z_BEREIT, 0);
    K->l.reinigung_an = true;
    for (int zug = 0; zug < 2; zug++) {
        g_st.zustand = RR_Z_BEZUG, g_st.ausgaenge = PU, g_st.eingaenge = 1u << RR_I_HEBEL, g_st.bezug_ds = 0;
        waage(10, 0, 0);
        PRUEFE(g_r.lage == ST_SPUELT && g_r.laeuft & ST_L_PUMPE && g_r.halten_s < ST_GEWICHT, "Zug %d: Lage %d, %d", zug, g_r.lage, g_r.halten_s);
        PRUEFE(bild().art == ST_ART_ZUSTAND && bild().wort == ST_W_SPUELT, "am Glas: Art %d, Wort %d", bild().art, bild().wort);
        g_st.zustand = RR_Z_BEREIT, g_st.ausgaenge = 0, g_st.eingaenge = 0;
        warte(1000);
        PRUEFE(g_r.lage != ST_SPUELT && bild().art != ST_ART_ENDE, "danach keine alte Zeit: Lage %d, Art %d", g_r.lage, bild().art);
        warte(9000);
    }
    K->l.reinigung_an = false;
    g_st.zustand = RR_Z_BEZUG, g_st.ausgaenge = PU, g_st.eingaenge = 1u << RR_I_HEBEL, g_st.bezug_ds = 0;
    warte(3000);
    PRUEFE(g_r.lage == ST_BEZUG && g_r.dauer_ds >= 20, "der nächste Shot zählt wieder: %d, %d", g_r.lage, g_r.dauer_ds);
    g_st.zustand = RR_Z_BEREIT, g_st.ausgaenge = 0, g_st.eingaenge = 0;
    warte(2000);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    g_vertrag = calloc(1, 1 << 20);
    if (!g_vertrag || !fread(g_vertrag, 1, (1 << 20) - 1, f)) return 2;
    fclose(f);
    const uint8_t PU = 1u << RR_A_PUMPE, FV = 1u << RR_A_FUELLVENTIL, HK = 1u << RR_A_SSR_KAFFEE, HD = 1u << RR_A_SSR_DAMPF;

    start("Zustände", 0x0105, RR_G_ORIGINALPLATINE);
    PRUEFE(g_rahmen > 0 && g_r.lage == ST_BEREIT && g_r.drehung == 1 && g_r.halten_s == 20 && g_r.helligkeit == 100 && !g_r.sh1106, "Bereit: %d Rahmen, Lage %d",
           g_rahmen, g_r.lage);
    static const struct { uint8_t z, lage; } Z[] = {{RR_Z_START, ST_DUNKEL}, {RR_Z_SELBSTTEST, ST_DUNKEL}, {RR_Z_EINRICHTUNG, ST_SERVICE}, {RR_Z_STANDBY, ST_DUNKEL},
        {RR_Z_FUELLEN, ST_HEIZT}, {RR_Z_AUFHEIZEN, ST_HEIZT}, {RR_Z_BEREIT, ST_BEREIT}, {RR_Z_BEZUG, ST_BEZUG}, {RR_Z_SPUELEN, ST_SPUELT},
        {RR_Z_ENTKALKEN, ST_ENTKALKT}, {RR_Z_ECO, ST_DUNKEL}, {RR_Z_SERVICE, ST_SERVICE}, {RR_Z_FEHLER, ST_FEHLER}};
    for (size_t i = 0; i < sizeof Z / sizeof Z[0]; i++) {
        lage(Z[i].z, 0);
        PRUEFE(g_r.lage == Z[i].lage, "Zustand %d ergibt Lage %d statt %d", Z[i].z, g_r.lage, Z[i].lage);
    }
    lage(RR_Z_FUELLEN, 0);
    PRUEFE(g_r.laeuft == ST_L_FUELLT, "Füllen ohne offenes Ventil: %d", g_r.laeuft);

    sprache();
    vorwaermzeit();
    gewicht();
    rueckspuelen();
    // Die Bohne kommt wie am großen Display erst nach dem Durchwärmen, eine Bezugszeit steht trotzdem
    start("Durchwärmen", 0x0105, RR_G_ORIGINALPLATINE);
    regeln("{\"bereitschaft.n_min\":2}");
    g_st.t_kaffee = g_st.t_dampf = 2000;
    lage(RR_Z_STANDBY, 0);
    lage(RR_Z_AUFHEIZEN, HK | HD);
    g_st.t_kaffee = 9600, g_st.t_dampf = 12300;
    lage(RR_Z_BEREIT, 0);
    PRUEFE(g_r.lage == ST_HEIZT, "beim Durchwärmen Lage %d", g_r.lage);
    // Rückfall unter die Grenze der Bereitschaft (3 K): Die Hauptplatine bleibt auf „Bereit“ (sie fällt erst ab 10 K zurück)
    g_st.t_kaffee = 8800;
    lage(RR_Z_BEREIT, 0);
    PRUEFE(g_r.lage == ST_HEIZT, "beim Rückfall im Durchwärmen Lage %d", g_r.lage);
    g_st.t_kaffee = 9600;
    lage(RR_Z_BEZUG, PU);
    PRUEFE(g_r.lage == ST_BEZUG, "Bezug beim Durchwärmen: %d", g_r.lage);
    lage(RR_Z_BEREIT, 0);
    warte(120000);
    PRUEFE(g_r.lage == ST_BEREIT, "nach dem Durchwärmen Lage %d", g_r.lage);
    start("Logos", 0x0105, RR_G_ORIGINALPLATINE);
    // Welche Logos: Regel des Shot-Timers (st_symbole.h), hier nur, dass sie die richtigen Werte bekommt
    lage(RR_Z_BEREIT, HK | HD);
    PRUEFE(!g_r.laeuft, "Warmhalten zeigt Logos: %d", g_r.laeuft);
    g_st.t_kaffee = 9400;
    lage(RR_Z_AUFHEIZEN, HK | HD);
    PRUEFE(g_r.laeuft == ST_L_KAFFEE, "Kaffee heizt auf: %d", g_r.laeuft);
    g_st.t_kaffee = 9600;
    g_st.t_dampf = 12000;
    lage(RR_Z_AUFHEIZEN, HK | HD);
    PRUEFE(g_r.laeuft == ST_L_DAMPF, "Dampf heizt auf: %d", g_r.laeuft);
    g_st.t_kaffee = 9400;
    lage(RR_Z_AUFHEIZEN, PU | FV | HK | HD);
    PRUEFE(g_r.laeuft == ST_L_ALLE, "Alles an: %d", g_r.laeuft);
    g_st.t_kaffee = 9600, g_st.t_dampf = 12300;
    lage(RR_Z_BEREIT, HD);
    warte(35000);                                // nach dem Füllen gilt ein Abfall als kaltes Wasser
    PRUEFE(!g_r.laeuft, "Ruhe: %d", g_r.laeuft);
    for (int i = 0; i < 8; i++) g_st.t_dampf -= 15, warte(1000);
    PRUEFE(g_r.laeuft == ST_L_DAMPF, "Dampf wird gezogen: %d", g_r.laeuft);
    g_st.t_dampf = 12300;
    warte(8000);
    PRUEFE(!g_r.laeuft, "Hahn wieder zu: %d", g_r.laeuft);
    lage(RR_Z_BEZUG, PU);
    PRUEFE(g_r.laeuft == (ST_L_PUMPE | ST_L_KAFFEE), "Bezug: %d", g_r.laeuft);

    g_fall = "Takt";
    int vor = g_rahmen;
    lage(RR_Z_BEREIT, 0);
    vor = g_rahmen;
    warte(10000);
    PRUEFE(g_rahmen - vor >= 9 && g_rahmen - vor <= 11, "In Ruhe %d Rahmen in 10 s statt einem je Sekunde", g_rahmen - vor);
    g_st.zustand = RR_Z_BEZUG;
    g_st.bezug_ds = 0;
    vor = g_rahmen;
    warte(10000);
    PRUEFE(g_rahmen - vor >= 40 && g_rahmen - vor <= 50, "Im Bezug %d Rahmen in 10 s", g_rahmen - vor);
    PRUEFE(g_r.dauer_ds >= 95 && g_r.dauer_ds <= 100, "Dauer %d nach 10 s", g_r.dauer_ds);
    lage(RR_Z_BEREIT, 0);
    PRUEFE(g_r.dauer_ds == g_st.bezug_ds, "Endstand %d statt %d", g_r.dauer_ds, g_st.bezug_ds);
    PRUEFE(!g_zu_frueh, "%d Byte vor Ablauf des Takts der Hauptplatine", g_zu_frueh);

    g_fall = "Quittung fehlt";
    g_antwort_ms = -1;
    vor = g_rahmen;
    warte(5000);
    PRUEFE(g_rahmen - vor >= 4, "Ohne Quittung nur %d Rahmen in 5 s", g_rahmen - vor);
    g_antwort_ms = 10;

    g_fall = "Hauptplatine schweigt";
    g_stumm = true;
    warte(5000);
    vor = g_byte;
    warte(10000);
    PRUEFE(g_byte == vor, "Sendet ohne frische Daten");
    g_stumm = false;
    warte(5000);
    PRUEFE(g_byte > vor, "Kommt nach dem Schweigen nicht wieder");

    g_fall = "Einstellungen";
    regeln("{\"mini.an\":\"aus\"}");
    lage(RR_Z_BEREIT, HK);
    PRUEFE(g_r.lage == ST_DUNKEL, "abgeschaltet: Lage %d", g_r.lage);
    regeln("{\"mini.an\":\"an\",\"mini.heizen\":\"aus\"}");
    g_st.t_kaffee = 9400, g_st.t_dampf = 12000;
    lage(RR_Z_BEREIT, HK | HD | PU);
    PRUEFE(g_r.lage == ST_BEREIT && g_r.laeuft == ST_L_PUMPE, "ohne Heizen: %d/%d", g_r.lage, g_r.laeuft);
    lage(RR_Z_AUFHEIZEN, HK);
    PRUEFE(g_r.lage == ST_DUNKEL, "Aufheizen ohne Heizen: %d", g_r.lage);
    lage(RR_Z_AUFHEIZEN, HK | FV);
    PRUEFE(g_r.lage == ST_HEIZT && g_r.laeuft == ST_L_FUELLT, "Aufheizen mit Füllen: %d/%d", g_r.lage, g_r.laeuft);
    regeln("{\"mini.heizen\":\"an\",\"mini.pumpe\":\"aus\"}");
    lage(RR_Z_BEREIT, HD | PU | FV);
    PRUEFE(g_r.lage == ST_BEREIT && g_r.laeuft == ST_L_DAMPF, "ohne Pumpe: %d/%d", g_r.lage, g_r.laeuft);
    lage(RR_Z_FUELLEN, FV);
    PRUEFE(g_r.lage == ST_HEIZT && !(g_r.laeuft & (ST_L_PUMPE | ST_L_FUELLT)), "Füllen ohne Pumpe: %d/%d", g_r.lage, g_r.laeuft);
    regeln("{\"mini.pumpe\":\"an\",\"mini.bereit\":\"aus\",\"mini.halten_s\":5}");
    g_st.t_kaffee = 9600, g_st.t_dampf = 12300;
    lage(RR_Z_BEREIT, HD);
    PRUEFE(g_r.lage == ST_DUNKEL, "ohne Bereit: %d", g_r.lage);
    g_st.bezug_ds = 0;
    lage(RR_Z_BEZUG, PU);
    PRUEFE(g_r.lage == ST_BEZUG, "Bezug ohne Bereit: %d", g_r.lage);
    lage(RR_Z_BEREIT, 0);
    PRUEFE(g_r.lage == ST_BEREIT && g_r.halten_s == 5, "Letzte Zeit bleibt nicht stehen: %d/%d", g_r.lage, g_r.halten_s);
    warte(4500);
    PRUEFE(g_r.lage == ST_DUNKEL, "nach der Haltezeit nicht dunkel: %d", g_r.lage);
    regeln("{\"mini.bereit\":\"an\",\"mini.timer\":\"aus\"}");
    g_st.t_kaffee = 9400;
    lage(RR_Z_BEZUG, PU | HK);
    g_st.t_kaffee = 9600;
    PRUEFE(g_r.lage == ST_BEREIT && g_r.laeuft == (ST_L_PUMPE | ST_L_KAFFEE), "ohne Timer: %d/%d", g_r.lage, g_r.laeuft);
    regeln("{\"mini.timer\":\"an\"}");
    g_wand += 10 * 3600000LL;                    // 23 Uhr
    regeln("{\"mini.helligkeit_nacht\":12,\"mini.helligkeit_tag\":80}");
    lage(RR_Z_BEREIT, 0);
    PRUEFE(g_r.helligkeit == 12, "nachts %d %%", g_r.helligkeit);
    g_wand += 11 * 3600000LL;
    warte(1500);
    PRUEFE(g_r.helligkeit == 80, "am Tag %d %%", g_r.helligkeit);

    // Vorbrühen: Das kleine Display zeigt es statt der Zeit, danach zählt es ab 0. Eine alte Zeit taucht dabei nicht auf
    g_vorbr_an = 1;
    start("Vorbrühen", 0x010B, RR_G_ORIGINALPLATINE);
    lage(RR_Z_BEZUG, PU);
    lage(RR_Z_BEREIT, 0);
    PRUEFE(bild().art == ST_ART_ENDE, "Bezug davor: Art %d", bild().art);
    g_vorbr_ds = 60, g_st.bezug_ds = 0;
    lage(RR_Z_BEZUG, PU);
    PRUEFE(g_r.lage == ST_VORBRUEHEN && !g_r.dauer_ds, "Vorbrühen: Lage %d, %d", g_r.lage, g_r.dauer_ds);
    PRUEFE(bild().art == ST_ART_ZUSTAND && bild().wort == ST_W_VORBRUEHEN && bild().laeuft == ST_L_PUMPE, "Bild %d %d", bild().art, bild().wort);
    lage(RR_Z_BEZUG, 0);
    PRUEFE(g_r.lage == ST_VORBRUEHEN && bild().laeuft == ST_L_FUELLT, "Pause: Lage %d, Symbol %d", g_r.lage, bild().laeuft);
    warte(3000);
    lage(RR_Z_BEZUG, PU);
    PRUEFE(g_r.lage == ST_BEZUG && g_r.dauer_ds >= 3 && g_r.dauer_ds <= 17, "danach: Lage %d, %d", g_r.lage, g_r.dauer_ds);
    PRUEFE(bild().art == ST_ART_BEZUG && bild().sekunden <= 1, "Art %d, %d s", bild().art, bild().sekunden);
    lage(RR_Z_BEREIT, 0);
    g_vorbr_ds = 60, g_st.bezug_ds = 0;       // gleich noch ein Bezug, der Hebel fällt im Vorbrühen
    lage(RR_Z_BEZUG, PU);
    lage(RR_Z_BEREIT, 0);
    PRUEFE(g_r.lage == ST_BEREIT && bild().art != ST_ART_ENDE && bild().art != ST_ART_BEZUG, "Abbruch: Lage %d, Art %d", g_r.lage, bild().art);
    regeln("{\"mini.timer\":\"aus\"}");
    g_vorbr_ds = 60, g_st.bezug_ds = 0;
    lage(RR_Z_BEZUG, PU);
    PRUEFE(g_r.lage == ST_BEREIT, "ohne Timer: Lage %d", g_r.lage);
    regeln("{\"mini.timer\":\"an\"}");
    g_vorbr_an = 0, g_vorbr_ds = 0;

    start("Hauptplatine 1.4 kennt es nicht", 0x0104, RR_G_ORIGINALPLATINE);
    PRUEFE(!g_byte, "%d Byte an eine alte Hauptplatine", g_byte);
    start("Ersatzplatine", 0x0105, RR_G_ERSATZPLATINE);
    PRUEFE(!g_byte, "%d Byte an die Ersatzplatine", g_byte);

    // ---------------------------------------------------------------- Update
    static uint8_t datei[5000];
    char t[600];
    for (size_t i = 16; i < sizeof datei; i++) datei[i] = (uint8_t)(i * 31 + i / 256);
    datei[0] = 'S', datei[1] = 'T', datei[2] = sizeof datei >> 8, datei[3] = sizeof datei & 255, datei[6] = 0, datei[7] = 2;
    memset(&datei[8], 0xFF, 8);
    const uint16_t c = st_crc(&datei[16], sizeof datei - 16);
    datei[4] = (uint8_t)(c >> 8), datei[5] = (uint8_t)c;

    start("Update: wann", 0x0105, RR_G_ORIGINALPLATINE);
    PRUEFE(api("POST", "{\"aktion\":\"starten\"}", t, sizeof t) == 409, "ohne Datei: %s", t);
    nmi_datei(M, datei, sizeof datei - 1);
    PRUEFE(api("GET", NULL, t, sizeof t) == 200 && strstr(t, "\"version\":null"), "kaputte Datei angenommen: %s", t);
    nmi_datei(M, datei, sizeof datei);
    PRUEFE(api("GET", NULL, t, sizeof t) == 200 && strstr(t, "\"version\":2") && strstr(t, "\"laeuft\":false"), "Stand: %s", t);
    PRUEFE(api("POST", "{\"aktion\":\"starten\"}", t, sizeof t) == 409, "im Betrieb gestartet: %s", t);
    lage(RR_Z_STANDBY, 0);
    PRUEFE(api("POST", "{\"aktion\":\"los\"}", t, sizeof t) == 400, "falsche Aktion: %s", t);
    PRUEFE(api("POST", "{\"aktion\":\"starten\"}", t, sizeof t) == 200 && nmi_update(M), "startet nicht: %s", t);
    PRUEFE(api("POST", "{\"aktion\":\"starten\"}", t, sizeof t) == 409, "zweimal gestartet: %s", t);
    // Eine offene App bekam zweimal je Sekunde den Zustand, daran brach das Update an der Maschine dreimal ab
    PRUEFE(!n_kern_push_faellig(K, K->ms + 60000), "schickt der App während des Updates den Zustand");
    PRUEFE(n_kern_flashmodus(K), "kein Flashmodus");
    // Einstellungen und Daten warten, auch wenn jemand etwas verstellt und die Stunde voll ist
    warte(400);
    g_gespeichert = g_geschrieben = 0;
    regeln("{\"mini.halten_s\":33}");
    g_wand += 2 * 3600000LL;
    warte(6000);
    PRUEFE(nmi_update(M) && !g_gespeichert && !g_geschrieben, "schreibt im Flashmodus: %d Mal Einstellungen, %d Mal Daten", g_gespeichert, g_geschrieben);
    // Solange das kleine Display bespielt wird: kein Neustart, kein Matter-Zurücksetzen, kein Update der Hauptplatine
    {
        static nla_t la;
        static const nla_rueckrufe_t ru;
        static n_flash_t fl;
        nla_init(&la, &ru);
        fl.lader = &la;
        K->fl = &fl;
        PRUEFE(anfrage("POST", "/api/v1/admin/neustart", "{}", t, sizeof t) == 409 && strstr(t, "kleine"), "Neustart: %s", t);
        PRUEFE(anfrage("POST", "/api/v1/matter", "{\"aktion\":\"zuruecksetzen\"}", t, sizeof t) == 409 && strstr(t, "kleine"), "Matter: %s", t);
        static char lang[8000];
        PRUEFE(anfrage("GET", "/api/v1/platine/software", NULL, lang, sizeof lang) == 200 && strstr(lang, "Update des kleinen Displays"), "Hauptplatine: %s", lang);
        K->fl = NULL;
    }
    PRUEFE(api("POST", "{\"aktion\":\"abbrechen\"}", t, sizeof t) == 200 && strstr(t, "\"laeuft\":false") && strstr(t, "\"abgebrochen\""), "Abbruch: %s", t);
    warte(20);
    PRUEFE(!nmi_update(M), "nach dem Abbruch gehen weiter Bytes hinaus");
    PRUEFE(!n_kern_flashmodus(K) && !n_kern_flashmodus(NULL), "Flashmodus bleibt nach dem Abbruch an");
    PRUEFE(n_kern_push_faellig(K, K->ms + 60000), "nach dem Update kommt kein Zustand mehr");
    warte(4000);
    PRUEFE(g_gespeichert && g_geschrieben, "holt das Speichern nicht nach: %d, %d", g_gespeichert, g_geschrieben);
    // Hängt es, endet der Flashmodus von selbst: Ohne ihn wäre die App nicht mehr da
    PRUEFE(api("POST", "{\"aktion\":\"starten\"}", t, sizeof t) == 200, "startet nicht: %s", t);
    for (int i = 0; i < 21 * 60 && n_kern_flashmodus(K); i++) {
        g_haenger = 50;            // immer wieder zu lange Pausen
        warte(1000);
        if (i == 60) PRUEFE(n_kern_flashmodus(K), "gibt nach einer Minute auf");
    }
    PRUEFE(!n_kern_flashmodus(K) && api("GET", NULL, t, sizeof t) == 200 && strstr(t, "\"abgebrochen\""), "Flashmodus ohne Ende: %s", t);
    warte(1000);
    PRUEFE(api("POST", "{\"aktion\":\"starten\"}", t, sizeof t) == 200, "startet nicht: %s", t);
    warte(1000);
    T += 21 * 60000, g_wand += 21 * 60000;
    warte(300);
    PRUEFE(!n_kern_flashmodus(K), "Flashmodus nach 21 Minuten noch an");
    // Viele Lücken hintereinander kosten nur Zeit, erst eine Dauerstörung beendet das Update
    for (int luecken = 60; luecken <= 300; luecken += 240) {
        st_blind_t b;
        uint32_t ms = 0;
        PRUEFE(st_blind_start(&b, datei, sizeof datei, 1, ms), "Sender startet nicht");
        for (int i = 0; i < luecken && b.laeuft; i++) {
            while (b.laeuft && st_blind_byte(&b, ms) < 0) ms++;
            ms += 40;
            st_blind_byte(&b, ms);
        }
        PRUEFE(b.laeuft == (luecken == 60), "nach %d Lücken: läuft %d", luecken, b.laeuft);
    }

    for (int fall = 0; fall < 5; fall++) {
        static const char *const N[] = {"Update", "Update, Quittungen spät", "Update, ESP hängt manchmal", "Update, Versatz zum Takt",
                                         "Update, Kern hält die Sperre"};
        start(N[fall], 0x0105, RR_G_ORIGINALPLATINE);
        nmi_datei(M, datei, sizeof datei);
        lage(RR_Z_STANDBY, 0);
        g_versatz = fall == 3 ? 7 : 4;
        g_genau = true;
        g_spaet = fall == 1 ? 14 : 5;
        g_alle = fall == 2 ? 14300 : 0;
        g_sperre_ms = fall == 4 ? 40 : 0;
        g_haengt_ms = T + 3000;
        memset(g_flash, 0, sizeof g_flash);
        memset(g_sektor_da, 0, sizeof g_sektor_da);
        g_da_n = g_offen_n = g_roh_n = g_verloren = g_anfang = g_ende = g_frage = g_kaputt = g_anzeige = 0;
        PRUEFE(api("POST", "{\"aktion\":\"starten\"}", t, sizeof t) == 200, "startet nicht: %s", t);
        for (int i = 0; i < 8000 && nmi_update(M); i++) warte(50);
        warte(50);                               // der letzte Befehl braucht seine Pause, bevor wieder der Stand kommt
        PRUEFE(!nmi_update(M) && api("GET", NULL, t, sizeof t) == 200 && strstr(t, "\"ergebnis\":\"gesendet\"") && strstr(t, "\"prozent\":100") && (fall != 2) == !!strstr(t, "\"wiederholt\":0"), "Ende: %s", t);
        PRUEFE(!n_kern_flashmodus(K), "Flashmodus bleibt nach dem Update an");
        const char *pause = strstr(t, "\"pause_ms\":");
        const int pause_ms = pause ? atoi(pause + 11) : -1;
        PRUEFE(fall == 2 ? pause_ms > (int)ST_BLIND_LUECKE_MS && pause_ms < 100 : pause_ms >= 9 && pause_ms <= (int)ST_BLIND_LUECKE_MS, "längste Pause: %s", t);
        int fehlt = 0;
        for (size_t i = 0; i < (sizeof datei + 511) / 512; i++) fehlt += !g_sektor_da[i];
        PRUEFE(!fehlt && !memcmp(g_flash, datei, sizeof datei), "%d Sektoren fehlen", fehlt);
        PRUEFE(g_anfang >= 2 && g_ende >= 2 && g_frage >= 1, "Befehle %d/%d/%d", g_anfang, g_ende, g_frage);
        PRUEFE(!g_verloren && !g_anzeige, "%d Byte im Sender überschrieben, %d Anzeigerahmen dazwischen", g_verloren, g_anzeige);
        PRUEFE(fall == 2 ? g_kaputt > 0 : !g_kaputt, "%d Rahmen kaputt", g_kaputt);
        g_genau = false;
        g_alle = 0;
        vor = g_rahmen;
        warte(3000);
        PRUEFE(g_rahmen > vor, "Nach dem Update kommt keine Anzeige mehr");
    }

    start("Update: Abbruch beim letzten Byte", 0x0105, RR_G_ORIGINALPLATINE);
    nmi_datei(M, datei, sizeof datei);
    lage(RR_Z_STANDBY, 0);
    api("POST", "{\"aktion\":\"starten\"}", t, sizeof t);
    g_abbruch = 1;
    for (int i = 0; i < 8000 && g_abbruch == 1; i++) warte(50);
    PRUEFE(g_abbruch == 2, "Der Abbruch traf nicht das letzte Byte: %d", g_abbruch);
    g_abbruch = 0;
    warte(1000);
    PRUEFE(!nmi_update(M), "Das Update gilt nach dem Abbruch für immer als laufend");
    PRUEFE(api("POST", "{\"aktion\":\"starten\"}", t, sizeof t) == 200, "startet danach nicht mehr: %s", t);
    api("POST", "{\"aktion\":\"abbrechen\"}", t, sizeof t);

    // Umgekehrt: kein Update des kleinen Displays, solange ein anderes läuft oder das große Display bespielt wird
    start("Update: anderes läuft", 0x0108, RR_G_ORIGINALPLATINE);
    nmi_datei(M, datei, sizeof datei);
    lage(RR_Z_STANDBY, 0);
    {
        static n_flash_t fl;
        fl.cnp.laeuft = immer;
        K->fl = &fl;
        PRUEFE(api("POST", "{\"aktion\":\"starten\"}", t, sizeof t) == 409 && strstr(t, "Hauptplatine") && !nmi_update(M), "trotz CNP: %s", t);
        K->fl = NULL;
        ndp_t *d = ndp_neu(K, &R);
        static uint8_t rein[16];
        PRUEFE(d && ndp_portion(d, rein, sizeof rein, 1) == NDP_OK && ndp_senden(d, rein, sizeof rein) && ndp_laeuft(d), "Roh-Modus an");
        ndp_portion_ende(d);
        PRUEFE(api("POST", "{\"aktion\":\"starten\"}", t, sizeof t) == 409 && strstr(t, "große") && !nmi_update(M), "trotz Roh-Modus: %s", t);
        ndp_frei(d);
        K->display_roh = NULL;
    }

    start("Update: Leitung weg", 0x0105, RR_G_ORIGINALPLATINE);
    nmi_datei(M, datei, sizeof datei);
    lage(RR_Z_STANDBY, 0);
    api("POST", "{\"aktion\":\"starten\"}", t, sizeof t);
    g_stumm = true;
    warte(15000);
    api("GET", NULL, t, sizeof t);
    PRUEFE(!nmi_update(M) && strstr(t, "\"abgebrochen\""), "läuft ohne Hauptplatine weiter: %s", t);
    g_stumm = false;

    wann_die_bohne();
    kuehlen();
    g_fall = "Displays bis Version 5";
    PRUEFE(!g_v5_falsch, "%d Rahmen, die sie nicht oder falsch verstehen", g_v5_falsch);

    nmi_frei(M);
    n_kern_frei(K);
    free(g_vertrag);
    printf("mini: %d Prüfungen, %d Fehler\n", g_ok, g_schlecht);
    return g_schlecht != 0;
}
