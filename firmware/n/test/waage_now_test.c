// Host-Test: Funkwaage im Direktfunk (n_waage_now.c), zusammen mit den Regeln fürs Ein- und Ausschalten (n_waage_ws.c) und dem Rechenkern n_waage.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_waage_now.h"

static int fehler, pruefungen;
#define PRUEFE(x)                                                    \
    do {                                                             \
        pruefungen++;                                                \
        if (!(x)) fehler++, printf("FEHLER %s:%d: %s\n", __FILE__, __LINE__, #x); \
    } while (0)

static const uint8_t NANO[6] = {0x02, 1, 2, 3, 4, 5}, FREMD[6] = {0x02, 9, 9, 9, 9, 9};
static uint32_t zufall(void) { return 4711; }

static nwn_t n;
static nww_t w;
static void neu(bool gekoppelt)
{
    nww_init(&w, zufall);
    nwn_init(&n, 77);
    n.kanal = 6;
    if (gekoppelt) nwn_koppeln(&n, NANO);
    nww_neue_waage(&w, NWW_FORM_FUNK);
}
static void gewicht(int64_t ms, const uint8_t *mac, uint32_t start, uint32_t nr, int32_t cg, uint8_t grund)
{
    uint8_t p[NWP_L_GEWICHT];
    nwp_gewicht_bauen(p, &(nwp_gewicht_t){.start = start, .nr = nr, .ms = (uint32_t)ms, .cg = cg, .ok = !grund, .grund = grund});
    nwn_rein(&n, &w, ms, mac, p, sizeof p, -60);
}
static void suche(const uint8_t *mac, uint32_t nr, const char *name)
{
    uint8_t p[NWP_L_SUCHE];
    nwp_suche_t s = {.waage = 5, .nr = nr};
    snprintf(s.name, sizeof s.name, "%s", name);
    nwp_suche_bauen(p, &s);
    nwn_rein(&n, &w, 1000, mac, p, sizeof p, -55);
}
static int meldungen(nww_art_t art)
{
    nww_meldung_t m;
    int z = 0;
    while (nww_meldung(&w, &m)) z += m.art == art;
    return z;
}
static bool befehl(nwp_befehl_t *b)
{
    nwn_paket_t p;
    while (nwn_aus(&n, &p))
        if (nwp_befehl_lesen(p.daten, p.n, b)) return !memcmp(p.mac, NANO, 6);
    return false;
}
static void antwort(int64_t ms, const uint8_t *mac, const nwp_befehl_t *b, bool ja, uint8_t grund)
{
    uint8_t p[NWP_L_ANTWORT];
    nwp_antwort_bauen(p, &(nwp_antwort_t){.waage = b->waage, .maschine = b->maschine, .nr = b->nr, .cmd = b->cmd, .angenommen = ja, .grund = grund});
    nwn_rein(&n, &w, ms, mac, p, sizeof p, -60);
}

// Fremde sehen nur beim Suchen eine Antwort, und nie „gekoppelt“
static void kopplung(void)
{
    nwn_paket_t p;
    nwp_fund_t a;
    neu(false);
    suche(NANO, 1, "Nano");
    PRUEFE(!nwn_aus(&n, &p) && !n.funde);
    nwn_suchen(&n, true);
    suche(NANO, 2, "Nano");
    suche(NANO, 3, "Nano");
    PRUEFE(n.funde == 1 && !strcmp(n.fund[0].name, "Nano") && !memcmp(n.fund[0].mac, NANO, 6) && n.fund[0].rssi == -55);
    PRUEFE(nwn_aus(&n, &p) && !memcmp(p.mac, NANO, 6) && nwp_fund_lesen(p.daten, p.n, &a));
    PRUEFE(a.kanal == 6 && !a.gekoppelt && a.nr == 2 && a.waage == 5 && a.maschine == n.maschine);
    nwn_suchen(&n, false);
    PRUEFE(n.funde == 1);
    nwn_koppeln(&n, NANO);
    while (nwn_aus(&n, &p)) {}
    suche(NANO, 4, "Nano");
    PRUEFE(nwn_aus(&n, &p) && nwp_fund_lesen(p.daten, p.n, &a) && a.gekoppelt && a.nr == 4);
    suche(FREMD, 1, "Fremd");
    PRUEFE(!nwn_aus(&n, &p));
    // Ohne bekannten Kanal lieber schweigen als einen falschen nennen
    n.kanal = 0;
    suche(NANO, 5, "Nano");
    PRUEFE(!nwn_aus(&n, &p));
    // Name aus der Luft: Steuerzeichen und kaputtes UTF-8 kommen nicht in die Web-App, die Liste läuft nie über
    neu(false);
    nwn_suchen(&n, true);
    suche(NANO, 1, "A\x01\xff" "B");
    PRUEFE(n.funde == 1 && !strcmp(n.fund[0].name, "A??B"));
    for (int i = 0; i < 40; i++) suche((uint8_t[6]){0x02, 0, 0, 0, 1, (uint8_t)i}, 1, "x");
    PRUEFE(n.funde == NWN_FUNDE);
    nwn_suchen(&n, true);
    PRUEFE(!n.funde);
}

static void gewichte(void)
{
    neu(true);
    PRUEFE(!w.offen);
    gewicht(1000, FREMD, 5, 1, 100, 0);
    PRUEFE(!w.offen && !meldungen(NWW_GEWICHT) && n.verworfen == 1);
    gewicht(1000, NANO, 5, 10, 1234, 0);
    nww_meldung_t m;
    PRUEFE(w.offen && w.form == NWW_FORM_FUNK && nww_meldung(&w, &m) && m.art == NWW_GEWICHT && m.probe.ok && m.probe.cg == 1234 && m.probe.nr == 10);
    const uint32_t start = m.probe.start;
    // doppelt und überholt zählen nicht, eine Lücke wird gezählt
    gewicht(1100, NANO, 5, 10, 1234, 0);
    gewicht(1110, NANO, 5, 9, 1234, 0);
    PRUEFE(!meldungen(NWW_GEWICHT) && n.mess.doppelt == 2);
    gewicht(1500, NANO, 5, 14, 1300, 0);
    PRUEFE(meldungen(NWW_GEWICHT) == 1 && n.mess.luecken == 3 && n.mess.pause_ms == 500 && n.mess.pakete == 2 && n.mess.rssi_min == -60);
    // aus: sie ist da, hat aber kein Gewicht
    gewicht(1600, NANO, 5, 15, 0, NWP_G_AUS);
    PRUEFE(nww_meldung(&w, &m) && !m.probe.ok && m.probe.grund == NWG_G_AUS && m.probe.start == start);
    // Neustart der Waage: neue Kennung, Nummern von vorn. Keine Lücke, aber der Nullwert ist neu
    gewicht(1700, NANO, 6, 1, 0, 0);
    PRUEFE(nww_meldung(&w, &m) && m.probe.start != start && m.probe.nr == 1 && n.mess.luecken == 3);
    // Nummer läuft über
    gewicht(1800, NANO, 7, UINT32_MAX, 0, 0);
    gewicht(1900, NANO, 7, 0, 0, 0);
    PRUEFE(meldungen(NWW_GEWICHT) == 2 && n.mess.luecken == 3);
    nwn_messen(&n);
    PRUEFE(!n.mess.pakete && !n.mess.luecken && !n.mess.rssi_min);
}

// Schweigt sie, endet die Verbindung wie im WLAN. Mit dem nächsten Gewicht ist sie von selbst wieder da
static void stille(void)
{
    neu(true);
    gewicht(1000, NANO, 5, 1, 0, 0);
    PRUEFE(nww_takt(&w, 1100) && nww_takt(&w, 7000));
    PRUEFE(w.aus_n == 0);                       // kein WebSocket-Rahmen im Direktfunk
    PRUEFE(!nww_takt(&w, 60000) && w.fehler);
    nww_getrennt(&w);
    PRUEFE(!w.offen);
    gewicht(61000, NANO, 5, 500, 0, 0);
    PRUEFE(w.offen && !w.fehler && nww_takt(&w, 61100));
}

// Eine einzelne falsche Nummer (gestört oder gefälscht) sperrt die echten Gewichte danach nicht aus
static void falsche_nummer(void)
{
    nww_meldung_t m;
    neu(true);
    gewicht(1000, NANO, 5, 100, 0, 0);
    PRUEFE(nww_meldung(&w, &m));
    const uint32_t start = m.probe.start;
    const uint32_t vorher = n.verworfen;
    gewicht(1100, NANO, 5, 1000000, 0, 0);
    PRUEFE(!meldungen(NWW_GEWICHT) && n.verworfen == vorher + 1 && !n.mess.luecken);
    gewicht(1200, NANO, 5, 101, 0, 0);
    PRUEFE(nww_meldung(&w, &m) && m.probe.nr == 101 && m.probe.start == start);
    // Echte Funkstille: Die Nummern sind so weit gelaufen, wie die Zeit es hergibt. Der Nullwert gilt weiter
    gewicht(61200, NANO, 5, 101 + 560, 0, 0);
    PRUEFE(nww_meldung(&w, &m) && m.probe.nr == 661 && m.probe.start == start);
    // Kommt doch einmal eine zu hohe durch, ist nach dem Abbruch alles wieder offen. Dann aber mit neuem Nullwert
    gewicht(61300, NANO, 5, 670, 0, 0);
    gewicht(61400, NANO, 5, 662, 0, 0);
    PRUEFE(meldungen(NWW_GEWICHT) == 1);
    nww_getrennt(&w);
    gewicht(75000, NANO, 5, 664, 0, 0);
    PRUEFE(nww_meldung(&w, &m) && m.probe.nr == 664 && m.probe.start != start);
}

static void befehle(void)
{
    nwp_befehl_t b, c;
    neu(true);
    gewicht(1000, NANO, 5, 1, 5000, 0);
    meldungen(NWW_GEWICHT);
    PRUEFE(!befehl(&b));
    w.wunsch = NWW_W_TARA;
    nww_takt(&w, 1010);
    nwn_takt(&n, &w, 1010);
    PRUEFE(befehl(&b) && b.cmd == NWP_TARE && b.waage == 5 && b.maschine == n.maschine && w.wunsch == NWW_W_KEINER);
    // ohne Antwort dieselbe Nummer noch einmal, nicht zu früh
    nwn_takt(&n, &w, 1100);
    PRUEFE(!befehl(&c));
    nwn_takt(&n, &w, 1010 + NWN_WIEDERHOLEN_MS);
    PRUEFE(befehl(&c) && c.nr == b.nr);
    // Antwort eines Fremden oder auf einen alten Befehl zählt nicht
    antwort(1220, FREMD, &b, true, 0);
    c.nr = b.nr - 1;
    antwort(1220, NANO, &c, true, 0);
    PRUEFE(!meldungen(NWW_TARA) && n.cmd);
    antwort(1230, NANO, &b, true, 0);
    PRUEFE(!n.cmd);
    antwort(1240, NANO, &b, true, 0);           // Wiederholung der Waage
    PRUEFE(!meldungen(NWW_TARA));               // angenommen heißt nur: Taste gedrückt
    // Wirkung nach 4,1 s: Erst der Sprung auf null zählt
    for (int i = 0; i < 40; i++) gewicht(1300 + i * 100, NANO, 5, 2 + (uint32_t)i, 5000, 0);
    PRUEFE(!meldungen(NWW_TARA));
    gewicht(5330, NANO, 5, 50, 3, 0);
    PRUEFE(meldungen(NWW_TARA) == 1);
    gewicht(5430, NANO, 5, 51, 3, 0);
    PRUEFE(!meldungen(NWW_TARA));
    // Der nächste Befehl hat eine höhere Nummer
    w.wunsch = NWW_W_TARA;
    nww_takt(&w, 6000);
    nwn_takt(&n, &w, 6000);
    PRUEFE(befehl(&c) && c.nr == b.nr + 1);
    // Stand sie schon auf null, wirkt es sofort
    antwort(6100, NANO, &c, true, 0);
    PRUEFE(meldungen(NWW_TARA) == 0);
    gewicht(6200, NANO, 5, 52, 0, 0);
    PRUEFE(meldungen(NWW_TARA) == 1);
    // Nie eine Antwort: nach NWN_VERSUCHE ist Schluss
    w.wunsch = NWW_W_TARA;
    nww_takt(&w, 7000);
    int z = 0;
    for (int i = 0; i < 50; i++) {
        gewicht(7000 + i * 100, NANO, 5, 60 + (uint32_t)i, 0, 0);
        nwn_takt(&n, &w, 7000 + i * 100);
        z += befehl(&b);
    }
    PRUEFE(z == NWN_VERSUCHE && !n.cmd);
}

// Die Nano kennt „aus“ nicht: Ihre Absage darf weder die Verbindung noch das Gewicht stören
static void standby(void)
{
    nwp_befehl_t b;
    neu(true);
    nwk_maschine_t m = {.bekannt = true, .aus_nach_min = 2};
    nww_maschine(&w, 900, &m);
    gewicht(1000, NANO, 5, 1, 0, 0);
    m.standby = true;
    nww_maschine(&w, 1050, &m);
    PRUEFE(nww_takt(&w, 1060));
    nwn_takt(&n, &w, 1060);
    PRUEFE(befehl(&b) && b.cmd == NWP_AUS);
    antwort(1100, NANO, &b, false, NWP_G_UNBEKANNT);
    PRUEFE(!n.cmd && w.offen && !w.schlaeft);
    gewicht(1200, NANO, 5, 2, 10, 0);
    PRUEFE(meldungen(NWW_GEWICHT) == 2);
    // Startet sie mitten in einem Befehl neu, gilt er ihr nicht mehr
    w.wunsch = NWW_W_TARA;
    nww_takt(&w, 1300);
    nwn_takt(&n, &w, 1300);
    PRUEFE(n.cmd);
    gewicht(1400, NANO, 8, 1, 10, 0);
    PRUEFE(!n.cmd);
}

// Eine andere Waage: nichts von der alten bleibt
static void wechsel(void)
{
    neu(true);
    gewicht(1000, NANO, 5, 1, 0, 0);
    w.wunsch = NWW_W_TARA;
    nww_takt(&w, 1010);
    nwn_takt(&n, &w, 1010);
    nwn_koppeln(&n, FREMD);
    nwn_paket_t p;
    PRUEFE(!n.cmd && !n.da && !nwn_aus(&n, &p));
    meldungen(NWW_GEWICHT);
    gewicht(1100, NANO, 5, 2, 0, 0);
    PRUEFE(!meldungen(NWW_GEWICHT));
    nwn_koppeln(&n, NULL);
    gewicht(1200, FREMD, 5, 2, 0, 0);
    PRUEFE(!meldungen(NWW_GEWICHT));
}

static void adressen(void)
{
    char t[18];
    uint8_t m[6];
    nwn_mac_text(t, NANO);
    PRUEFE(!strcmp(t, "02:01:02:03:04:05") && nwn_mac_lesen(t, m) && !memcmp(m, NANO, 6));
    PRUEFE(nwn_mac_lesen("aa:Bb:CC:dd:ee:FF", m) && m[1] == 0xbb && m[5] == 0xff);
    static const char *const FALSCH[] = {"", "02:01:02:03:04", "02:01:02:03:04:05:", "02-01-02-03-04-05", "0g:01:02:03:04:05", "FF:FF:FF:FF:FF:FF", "01:00:00:00:00:01",
                                         "00:00:00:00:00:00", " 2:01:02:03:04:05", "02:01:02:03:04:0"};
    for (size_t i = 0; i < sizeof FALSCH / sizeof *FALSCH; i++) PRUEFE(!nwn_mac_lesen(FALSCH[i], m));
    PRUEFE(!nwn_mac_lesen(NULL, m));
}

// Jede Länge, jedes Byte: nichts lesen, was nicht da ist (ASan), nie mehr als eine Meldung je Paket
static void unsinn(void)
{
    neu(true);
    nwn_suchen(&n, true);
    srand(1);
    static const int L[] = {NWP_L_GEWICHT, NWP_L_BEFEHL, NWP_L_ANTWORT, NWP_L_SUCHE, 0, 3, 250};
    for (int i = 0; i < 300000; i++) {
        const int l = L[rand() % 7];
        uint8_t *d = malloc(l ? (size_t)l : 1);
        for (int k = 0; k < l; k++) d[k] = (uint8_t)rand();
        if (l > 3 && rand() % 4) d[0] = 'W', d[1] = 'G', d[2] = 1, d[3] = (uint8_t)(1 + rand() % 5);
        nwn_rein(&n, &w, i * 10, rand() % 2 ? NANO : FREMD, d, l, (int8_t)-rand());
        nwn_takt(&n, &w, i * 10);
        nww_takt(&w, i * 10);
        nwn_paket_t p;
        if (rand() % 3) while (nwn_aus(&n, &p)) if (p.n > sizeof p.daten) fehler++;
        nww_meldung_t m;
        while (nww_meldung(&w, &m)) if (m.art == NWW_GEWICHT && m.probe.ok && abs(m.probe.cg) >= 1000000) fehler++;
        free(d);
    }
    PRUEFE(n.funde <= NWN_FUNDE && n.aus_n <= NWN_AUS);
}

// Der ESP der Waage hängt immer am Strom: Ist sie aus, meldet er das jede Sekunde und hört auf „an“.
// Der Hebel schaltet sie ein, die Frist nach dem Bezug und der Standby wieder aus, ohne dass jemand die Taste drückt
static void schalten(void)
{
    nwk_maschine_t m = {.bekannt = true, .aus_nach_min = 2};
    nwp_befehl_t b;
    nwp_antwort_t letzte = {0};
    int an = 0, aus = 0, verloren = 1, rot = 0;
    int64_t an_ms = -1, aus_ms = -1, standby_ms = -1;
    bool laeuft = false;
    uint32_t nr = 0;
    neu(true);
    for (int64_t t = 1000; t < 400000; t += 100) {
        m.hebel = m.bezug = m.misst = (t >= 5000 && t < 35000) || (t >= 300000 && t < 330000);
        m.standby = t >= 340000;
        if (laeuft || t % 1000 == 0) gewicht(t, NANO, 5, ++nr, 0, laeuft ? 0 : NWP_G_AUS);
        nww_maschine(&w, t, &m);
        nww_takt(&w, t);
        nwn_takt(&n, &w, t);
        while (befehl(&b)) {
            if (verloren) {           // das erste Paket geht im Funk unter
                verloren--;
                continue;
            }
            if (letzte.nr != b.nr) {
                if (b.cmd == NWP_AN) {
                    if (an++ == 0) an_ms = t;
                    laeuft = true;
                } else if (b.cmd == NWP_AUS) {
                    if (aus++ == 0) aus_ms = t;
                    else standby_ms = t;
                    laeuft = false;
                } else rot++;
                letzte.nr = b.nr;
            }
            antwort(t + 5, NANO, &b, true, 0);
        }
        while (nww_meldung(&w, &(nww_meldung_t){0})) {}
    }
    PRUEFE(an == 2 && aus == 2 && !rot);
    PRUEFE(an_ms >= 5000 && an_ms <= 5000 + 3 * NWN_WIEDERHOLEN_MS);
    PRUEFE(aus_ms >= 155000 && aus_ms <= 156000);
    PRUEFE(standby_ms >= 340000 && standby_ms <= 340500 && !laeuft);
}

// Ein Bezug mit eingeschalteter Waage: Der Hebel tariert. Die Nano drückt nur die Taste, null wird sie erst später, vielleicht mit Kaffee in der Tasse.
// Gerechnet wird mit dem echten Kern
typedef struct {
    int32_t vorlast;                  // Anzeige beim Hebel
    int wirkt_ms;                     // Taste gedrückt bis Null, −1 = nie
    int luecke_ab, luecke_ms;         // nach dem Hebel kommt nichts an
    bool ohne, aus, ablehnen;         // Rezept ohne Waage, Waage beim Hebel aus, Waage sagt ab
    int stumm_ms;                     // vor dem Hebel so lange kein Wert
} tara_t;
typedef struct {
    char befehle[40];
    int64_t tare_ms;
    int32_t netto, tasse;
    bool da;
} tara_erg_t;

static tara_erg_t am_hebel(const tara_t *c)
{
    static nwg_t g;
    tara_erg_t r = {.tare_ms = -1};
    nwk_maschine_t m = {.bekannt = true, .aus_nach_min = 2, .ohne = c->ohne};
    nwp_befehl_t b;
    uint32_t nr = 0, zuletzt = 0;
    int64_t null_um = -1;
    int32_t null = -c->vorlast;
    bool laeuft = !c->aus;
    const int64_t hebel = 10000;
    neu(true);
    nwg_init(&g, NULL);
    for (int64_t t = 1000; t < hebel + 20000; t += 10) {
        const int64_t s = t - hebel;
        const int32_t kaffee = s > 5000 ? (int32_t)((s - 5000) * 18 / 100) : 0;   // 1,8 g/s ab 5 s
        if (null_um >= 0 && t >= null_um) null = kaffee, null_um = -1;
        const bool weg = (c->luecke_ms && s >= c->luecke_ab && s < c->luecke_ab + c->luecke_ms) || (s < 0 && s >= -c->stumm_ms);
        if (t % (laeuft ? 110 : 1000) == 0) {
            nr++;
            if (!weg) gewicht(t, NANO, 5, nr, laeuft ? kaffee - null : 0, laeuft ? 0 : NWP_G_AUS);
        }
        nww_meldung_t q;
        while (nww_meldung(&w, &q)) {
            if (q.art == NWW_GEWICHT) nwg_probe(&g, q.ms, &q.probe);
            else if (q.art == NWW_TARA) q.sprung ? nwg_tara_sprung(&g, q.ms) : nwg_tara(&g, q.ms);
        }
        m.hebel = m.bezug = m.misst = s >= 0;
        if (t % 50 == 0) {
            nww_maschine(&w, t, &m);
            nww_takt(&w, t);
            nwg_takt(&g, t, &(nwg_lage_t){.bezug = s >= 0, .hebel = s >= 0, .pumpe = s >= 0, .automatik = true, .shot_ms = s > 0 ? (uint32_t)s : 0,
                                         .wahl = {.art = NWG_ART_GEWICHT, .ziel_cg = 9000}});
        }
        nwn_takt(&n, &w, t);
        while (befehl(&b)) {
            if (b.nr != zuletzt) {
                strcat(r.befehle, b.cmd == NWP_AN ? "an " : b.cmd == NWP_TARE ? "tare " : "aus ");
                if (b.cmd == NWP_TARE) {
                    r.tare_ms = s;
                    if (c->wirkt_ms >= 0) null_um = t + c->wirkt_ms;
                }
                if (b.cmd == NWP_AN && !laeuft) laeuft = true, null = kaffee;
            }
            zuletzt = b.nr;
            antwort(t + 5, NANO, &b, !(c->ablehnen && b.cmd == NWP_TARE), c->ablehnen ? NWP_G_BESCHAEFTIGT : 0);
        }
        r.tasse = kaffee;
    }
    r.da = nwg_netto(&g, &r.netto);
    return r;
}

static void tara_am_hebel(void)
{
    // An und nicht auf null: gleich nach „an“. Das Gewicht in der Tasse stimmt, wann immer sie null wird
    static const int WIRKT[] = {0, 300, 1400, 3000, 4100, 5200, 6500, 8000, 9500};
    static const int32_t VOR[] = {25000, 900, 60, -300, -14000};
    for (size_t v = 0; v < sizeof VOR / sizeof *VOR; v++)
        for (size_t i = 0; i < sizeof WIRKT / sizeof *WIRKT; i++) {
            const tara_erg_t r = am_hebel(&(tara_t){.vorlast = VOR[v], .wirkt_ms = WIRKT[i]});
            PRUEFE(!strcmp(r.befehle, "an tare ") && r.tare_ms <= 300);
            PRUEFE(r.da && abs(r.netto - r.tasse) < 100);
            if (!r.da || abs(r.netto - r.tasse) >= 100) printf("   Vorlast %d, nach %d ms: %d statt %d\n", (int)VOR[v], WIRKT[i], (int)r.netto, (int)r.tasse);
        }
    // Genau dabei gehen Werte verloren
    for (int l = 200; l <= 1200; l += 200) {
        const tara_erg_t r = am_hebel(&(tara_t){.vorlast = 25000, .wirkt_ms = 8000, .luecke_ab = 7900, .luecke_ms = l});
        PRUEFE(r.da && abs(r.netto - r.tasse) < 100);
    }
    // Nie null geworden oder abgesagt: Es zählt der Wert beim Hebel wie bisher
    tara_erg_t r = am_hebel(&(tara_t){.vorlast = 25000, .wirkt_ms = -1});
    PRUEFE(!strcmp(r.befehle, "an tare ") && r.da && abs(r.netto - r.tasse) < 50);
    r = am_hebel(&(tara_t){.vorlast = 25000, .wirkt_ms = -1, .ablehnen = true});
    PRUEFE(!strcmp(r.befehle, "an tare ") && r.da && abs(r.netto - r.tasse) < 50);
    // Zeigt sie schon null, war sie aus oder endet das Rezept ohne Waage: kein Tara
    r = am_hebel(&(tara_t){.vorlast = 30, .wirkt_ms = 1400});
    PRUEFE(!strcmp(r.befehle, "an ") && r.da && abs(r.netto - r.tasse) < 50);
    r = am_hebel(&(tara_t){.vorlast = 25000, .wirkt_ms = 1400, .aus = true});
    PRUEFE(!strcmp(r.befehle, "an ") && r.da && abs(r.netto - r.tasse) < 50);
    r = am_hebel(&(tara_t){.vorlast = 25000, .wirkt_ms = 1400, .ohne = true});
    PRUEFE(!strcmp(r.befehle, ""));
    // Beim Hebel nichts zu hören: Was sie zeigt, ist unbekannt
    r = am_hebel(&(tara_t){.vorlast = 25000, .wirkt_ms = 1400, .stumm_ms = 2000});
    PRUEFE(!strcmp(r.befehle, "an ") && r.da && abs(r.netto - r.tasse) < 50);
}

// Bleibt „an“ ohne Antwort, kommt das Tara nicht mehr: Es würde zu spät drücken
static void tara_nicht_spaet(void)
{
    nwk_maschine_t m = {.bekannt = true, .aus_nach_min = 2};
    nwp_befehl_t b;
    int tare = 0;
    neu(true);
    for (int64_t t = 1000; t < 9000; t += 50) {
        m.hebel = m.bezug = m.misst = t >= 3000;
        gewicht(t, NANO, 5, (uint32_t)(t / 50), 5000, 0);
        nww_maschine(&w, t, &m);
        nww_takt(&w, t);
        nwn_takt(&n, &w, t);
        while (befehl(&b)) tare += b.cmd == NWP_TARE;
        meldungen(NWW_GEWICHT);
    }
    PRUEFE(!tare && !w.funk_cmd);
}

int main(void)
{
    kopplung();
    gewichte();
    stille();
    falsche_nummer();
    befehle();
    schalten();
    tara_am_hebel();
    tara_nicht_spaet();
    standby();
    wechsel();
    adressen();
    unsinn();
    printf("Direktfunk: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
