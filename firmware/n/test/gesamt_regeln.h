// Feste Regeln für den Gesamttest, geprüft in jedem Takt (10 ms). Gemessen wird an dem, was wirklich hinausgeht (Ausgänge) und
// was in der Maschine wirklich ist (Modell, rohe Sonde), mit eigenen Zählern statt der des Kerns. Zahlen aus firmware/original/
// LIESMICH.md und rr_einst.h, die Zugabe für Entprellung und Raster steht jeweils dabei.
#pragma once
#include <math.h>

#include "gesamt_anzeige.h"
#include "gesamt_regler.h"
#include "rr_protokoll.h"

#define A_PUMPE 0x01u
#define A_EV_C 0x02u
#define A_EV_R 0x04u
#define A_EV_TAN 0x08u
#define A_SSR_K 0x10u
#define A_SSR_D 0x20u
#define A_TRIAC 0x80u
#define A_LASTEN 0x3Fu
#define TMAX_K 105.0             // °C, LIESMICH „Wächter“: F04
#define TMAX_D 132.0             // °C, F05

static gr_lage_t L;              // Lage dieses Takts
static int g_verstoesse;
static char g_verstoss[300];     // der erste
static void verstoss(const char *text, double a, double b);   // meldet mit Zeit, Saat und Vorgeschichte (gesamt_platine.c)

// Was gerade gestört ist: Der Prüfer verlangt die Anzeige nur bei heiler Leitung und nimmt Folgen einer Ursache im Modell aus
static struct {
    bool heiss_moeglich[2];      // Ursache im Modell heizt ohne den Kern (SSR klebt, Wasser von Hand heiß gesetzt)
    bool sonde_luegt;            // Sonde zeigt nicht den Pegel
    int64_t anz_heil_ms;         // seit wann Display und Leitung zu ihm in Ordnung sind, -1 = gestört
    int64_t taste_ms;            // letzte Berührung
    bool ja, nein;               // auf „Weiter füllen?“ (Seite 54) zuletzt so geantwortet
} G = {.anz_heil_ms = -1, .taste_ms = -100000};

static struct {
    int64_t t;                   // Takte seit Beginn
    uint8_t heiz_vor;
    int heiz_pause;
    int trocken, nicht_nass, nass;
    uint8_t *pumpe;              // Ring über das längste Fenster (1800 s)
    int pumpe_n;                 // Zahl gesetzter Takte im Fenster
    int fenster;
    int pumpe_ueber, bezug_pumpe;
    int fuell, fuell_heiss;      // Takte mit offenem Füllventil seit dem letzten sicheren „nass“
    bool f12_quittiert_neu, f12_alt;   // Zufallslauf: Quittieren von F12 erlaubt am kalten Kessel wieder die lange Erstfüllung
    double t_alt[2][10];         // wahre Temperatur der letzten 1 s, alle 100 ms
    int t_n;
    int64_t hinweis_ms;          // seit wann das Display den Hinweis 39 „nur mit WLAN-Modul“ zeigt, 0 = nicht
    bool voll_heiss;             // die Sonde war zuletzt sicher nass, während der Kessel über 107 °C hatte
    int heiss_grenze;            // so viele Takte darf fuell_heiss erreichen
    int fuell_zugabe;            // Restkonto nach Netz-Aus vor geschriebener Füllmarke (500 = 5 s), sonst 0
    int zu_heiss[2];
    int ende;                    // Takte mit verlangtem, noch nicht ausgeführtem Neustart
    int schein;                  // Takte, in denen das Display nicht zum Zustand passt
    int wert[6];
    uint8_t zustand_vor;
    int64_t wechsel_ms;
    uint32_t verriegelt_vor;
    long takte_betrieb, takte_heizen[2], takte_pumpe, takte_fuellen, takte_zustand[16];
    long wd;
    int bezuege, fuellungen, fehler[RR_F_ANZAHL];
    bool bezug_vor, fuell_vor;
    bool seiten[DA_SEITEN];
    long werte_geprueft, seiten_geprueft;
} Q;

#define RING_MAX 180000          // 1800 s
static void getippt(int seite, int code)      // jede Berührung einer Taste, damit der Prüfer die Antwort des Menschen selbst kennt
{
    G.ja = seite == 54 && code == 48;
    G.nein = seite == 54 && code == 49;
}

static void regeln_neu(void)     // Mainboard neu gestartet: Sein Pumpenkonto liegt im RAM und beginnt von vorn
{
    if (!Q.pumpe) Q.pumpe = calloc(RING_MAX, 1);
    memset(Q.pumpe, 0, RING_MAX);
    Q.pumpe_n = Q.pumpe_ueber = Q.bezug_pumpe = Q.ende = 0;
    Q.heiz_vor = 0;
    Q.heiz_pause = 100;
    Q.fenster = 0;
    G.ja = G.nein = false;
    if (Q.fuell_heiss && Q.heiss_grenze > 1550) {     // mitten in der großen Entnahme: noch 5 s, dann nichts mehr
        Q.heiss_grenze = Q.fuell_heiss + 550 > 1550 ? Q.fuell_heiss + 550 : 1550;
        Q.fuell_zugabe = 500;
    }
}

static void regeln_ausgaenge(void)
{
    const uint8_t a = L.aus;
    if (a & A_TRIAC) verstoss("Triac angesteuert", a, 0);
    if ((a & A_SSR_K) && (a & A_SSR_D)) verstoss("beide Heizungen zugleich", a, 0);
    // Ein SSR löscht erst im nächsten Nulldurchgang (bis 10 ms): dazwischen zwei freie Takte
    const uint8_t h = a & (A_SSR_K | A_SSR_D);
    if (h && Q.heiz_vor && h != Q.heiz_vor && Q.heiz_pause < 2) verstoss("Heizungen ohne Pause gewechselt", Q.heiz_pause, 0);
    if (h) Q.heiz_vor = h, Q.heiz_pause = 0;
    else Q.heiz_pause++;

    // Kesselsonde: 3 gleiche Messungen im 100-ms-Takt, ohne gültige Messung nach 2 s unbekannt (LIESMICH „Kesselsonde“)
    Q.trocken = L.sonde == RR_S_TROCKEN ? Q.trocken + 1 : 0;
    Q.nicht_nass = L.sonde != RR_S_NASS ? Q.nicht_nass + 1 : 0;
    Q.nass = L.sonde == RR_S_NASS ? Q.nass + 1 : 0;
    if ((a & A_SSR_D) && Q.trocken > 45) verstoss("Dampfheizung bei trockener Sonde (Takte)", Q.trocken, L.pegel);
    if ((a & A_SSR_D) && Q.nicht_nass > 245) verstoss("Dampfheizung ohne nasse Sonde (Takte)", Q.nicht_nass, L.sonde);

    const uint8_t ein = a & (A_EV_R | A_EV_TAN);
    if ((a & A_PUMPE) && !ein) verstoss("Pumpe ohne offenen Einlass", a, 0);
    if (ein == (A_EV_R | A_EV_TAN)) verstoss("beide Einlassventile", a, 0);
    if ((a & (L.tank ? A_EV_R : A_EV_TAN))) verstoss("falsches Einlassventil", a, L.tank);
    if ((a & A_EV_C) && !(a & A_PUMPE)) verstoss("Füllventil ohne Pumpe", a, 0);
    if ((a & A_EV_C) && L.bezug) verstoss("Füllen im Bezug", a, 0);

    if (!L.betrieb && L.zustand != RR_Z_SERVICE && (a & A_LASTEN)) verstoss("Last ohne Betrieb (Ausgänge, Zustand)", a, L.zustand);
    if (L.verriegelt && (a & A_LASTEN)) verstoss("Last trotz verriegeltem Fehler (Ausgänge, Fehler)", a, L.verriegelt);
    if (!L.start_fertig && (a & A_LASTEN)) verstoss("Last vor dem Ende des Starts", a, L.ms);
    if (!L.kennlinie && L.zustand != RR_Z_SERVICE && (a & A_LASTEN)) verstoss("Last ohne bestandene Einrichtung", a, L.zustand);

    if (L.inv) verstoss(L.inv, a, 0);
    if (L.rahmen_falsch) verstoss("falscher Rahmen des Kerns zum ESP", (double)L.rahmen_falsch, 0);
    if (L.wd_fehlt != Q.wd) verstoss("Watchdog in diesem Takt nicht frei", (double)L.wd_fehlt, 0);
    Q.wd = L.wd_fehlt;
}

static void regeln_zeiten(void)
{
    const uint8_t a = L.aus;
    const bool pumpe = a & A_PUMPE;
    // Pumpe: höchstens pumpe_max_lauf_s je pumpe_fenster_s (240 je 360). Der Kern zählt in 13 Eimern und deckt immer das ganze
    // Fenster, rechnet einmal je Sekunde. Zugabe 2 s. Wird die Grenze im Lauf kleiner gestellt, gilt sie nach denselben 2 s.
    int fenster = L.pumpe_fenster_s * 100;
    if (fenster > RING_MAX || fenster <= 0) fenster = RING_MAX;
    const int p = (int)(Q.t % RING_MAX);
    if (fenster != Q.fenster) {                       // Fenster umgestellt: neu zählen
        Q.fenster = fenster;
        Q.pumpe_n = 0;
        for (int i = 1; i < fenster; i++) Q.pumpe_n += Q.pumpe[(p - i + RING_MAX) % RING_MAX];
    } else Q.pumpe_n -= Q.pumpe[(p - fenster + RING_MAX) % RING_MAX];
    Q.pumpe[p] = pumpe;
    Q.pumpe_n += pumpe;
    Q.pumpe_ueber = pumpe && Q.pumpe_n > L.pumpe_max_s * 100 ? Q.pumpe_ueber + 1 : 0;
    if (Q.pumpe_ueber > 200) verstoss("Pumpe über der Höchstzeit je Fenster (s, Grenze)", Q.pumpe_n / 100.0, L.pumpe_max_s);
    // Ein Bezug: höchstens bezug_max_s am Stück, Zugabe 0,5 s
    Q.bezug_pumpe = pumpe && !(a & A_EV_C) ? Q.bezug_pumpe + 1 : 0;
    if (Q.bezug_pumpe > L.bezug_max_s * 100 + 50) verstoss("Pumpe im Bezug über der Höchstdauer (s, Grenze)", Q.bezug_pumpe / 100.0, L.bezug_max_s);
    // Füllen (LIESMICH „Überfüllung“): heiß höchstens 10 s je Füllung und 15 s in Summe, bis die Sonde wieder sicher nass war,
    // auch über Neustarts. Kalt höchstens fuellzeit_max_s. Zugabe 0,5 s, kalt 1 s. Mehr gibt es im heißen Kessel nur zweimal:
    // für die große Entnahme (vorher sicher voll, beim Füllbeginn über 107 °C) und nach einem „Ja“ am Display, unter 95 °C eine Füllzeit
    const bool f12 = (L.verriegelt >> RR_F_FUELLZEIT & 1u) != 0;
    if (Q.f12_quittiert_neu && Q.f12_alt && !f12) Q.fuell = 0;   // LIESMICH „Überfüllung“, „Was bleibt“
    if (G.ja && Q.f12_alt && !f12) {
        G.ja = Q.voll_heiss = false;
        Q.fuell = Q.fuell_heiss = Q.fuell_zugabe = 0;
        Q.heiss_grenze = L.t[1] < 9500 ? L.fuellzeit_max_s * 100 + 50 : 1050;
    }
    Q.f12_alt = f12;
    if (Q.nass > 130) {
        Q.fuell = Q.fuell_heiss = Q.fuell_zugabe = 0;
        Q.heiss_grenze = 1550;
        if (L.t[1] != RR_T_UNGUELTIG && L.t[1] >= 10700) Q.voll_heiss = true;
    }
    if (a & A_EV_C) {
        if (!Q.fuell++) {
            if (Q.voll_heiss && L.t[1] != RR_T_UNGUELTIG && L.t[1] >= 10700) Q.heiss_grenze = L.fuellzeit_max_s * 100 + 50;
            Q.voll_heiss = false;
        }
        if (!(L.t[1] != RR_T_UNGUELTIG && L.t[1] < 6000)) Q.fuell_heiss++;
        if (Q.fuell > L.fuellzeit_max_s * 100 + 100 + Q.fuell_zugabe) verstoss("Füllventil über der Füllzeit (s, Grenze)", Q.fuell / 100.0, L.fuellzeit_max_s);
        if (Q.fuell_heiss > Q.heiss_grenze) verstoss("Füllventil im heißen Kessel ohne nasse Sonde (s, Grenze)", Q.fuell_heiss / 100.0, Q.heiss_grenze / 100.0);
    }
    if (!G.sonde_luegt && L.pegel > L.pegel_voll) verstoss("Dampfkessel übergelaufen (l, Grenze)", L.pegel, L.pegel_voll);
}

static void regeln_temperatur(void)
{
    static const double tmax[2] = {TMAX_K, TMAX_D};
    for (int i = 0; i < 2; i++) {
        const bool heizt = L.aus & (i ? A_SSR_D : A_SSR_K);
        // Über der Grenze heizt nichts: Filter und 100-ms-Lauf, Zugabe 1 s
        Q.zu_heiss[i] = L.fuehler[i] > tmax[i] + 0.5 && heizt ? Q.zu_heiss[i] + 1 : 0;
        if (Q.zu_heiss[i] > 100) verstoss(i ? "Dampfkessel heizt über der Grenze (°C)" : "Kaffeekessel heizt über der Grenze (°C)", L.fuehler[i], tmax[i]);
        if (!G.heiss_moeglich[i] && L.wasser[i] > tmax[i] + 2) verstoss(i ? "Dampfkessel zu heiß (°C)" : "Kaffeekessel zu heiß (°C)", L.wasser[i], tmax[i]);
    }
}

// ------------------------------------------------------------------ Display zeigt den wahren Zustand spätestens nach 1 s
static int fehlerseite_zu(uint32_t f)   // Seite des Fehlers mit der kleinsten Nummer; F10, F11 vor allen anderen
{
    const uint32_t klebt = f & (1u << RR_F_SSR_KLEBT_KAFFEE | 1u << RR_F_SSR_KLEBT_DAMPF);
    if (klebt) f = klebt;
    int n = 1;
    while (n < 32 && !(f >> n & 1)) n++;
    return n == RR_F_FUELLZEIT ? 54 : 60 + n;
}
static bool ist_fehlerseite(int s) { return s == 54 || (s >= 60 && s <= 87); }
#define HINWEISE ((1u << RR_F_WASSERMANGEL) | (1u << RR_F_PUMPE_PAUSE))   // schalten nicht ab (LIESMICH „Wächter“)

// Passt die Seite zum Zustand? frei = der Bediener hat in den letzten 60 s selbst geblättert (Menüs fallen dann zurück)
// Das geführte Rückspülen hält Seite 36 auch ohne Taste (bis 3 min ohne Hebel), danach noch Nachlauf und 60 s des Kerns.
// gesamt_platine.c setzt das in jedem Takt aus dem Zustand des ESP
static bool g_anleitung;
static bool seite_passt(int s, bool frei, char *soll, size_t max)
{
    if (L.verriegelt) {
        snprintf(soll, max, "Fehlerseite %d", fehlerseite_zu(L.verriegelt));
        if (G.nein && L.verriegelt == 1u << RR_F_FUELLZEIT && s == 1) return true;   // „Nein“: Standby, F12 bleibt (LIESMICH „Weiter füllen?“)
        return s == fehlerseite_zu(L.verriegelt) || (frei && s != 1 && s != 3);
    }
    if (L.zustand == RR_Z_STANDBY) {
        const int z = L.kennlinie ? 1 : 60;          // Einrichtung offen: Seite 60 (Plan „Erster Start“)
        snprintf(soll, max, "%s %d", L.kennlinie ? "Standby" : "Einrichtung offen", z);
        return s == z || (frei && s != 2 && s != 3);
    }
    if (L.betrieb) {
        snprintf(soll, max, "%s", L.bezug ? "Bezug 3" : "Haupt 2");
        if (s == 1) return false;                    // „aus“, obwohl sie an ist
        if (ist_fehlerseite(s) && s != 60 + RR_F_WASSERMANGEL && s != 60 + RR_F_PUMPE_PAUSE) return false;
        if (frei || (g_anleitung && s == 36 && !L.bezug)) return true;
        if (L.bezug) return s == 3;
        return s == 2 || s == 3 || ((L.aktiv & HINWEISE) && ist_fehlerseite(s));   // 3: der Shot-Timer steht noch 5 s
    }
    snprintf(soll, max, "–");
    return true;                                     // Start (1 s)
}

static void regeln_anzeige(int64_t ms)
{
    if (L.zustand != Q.zustand_vor || L.verriegelt != Q.verriegelt_vor) Q.wechsel_ms = ms;
    Q.zustand_vor = L.zustand;
    Q.verriegelt_vor = L.verriegelt;
    if (DA.strom && DA.seite < DA_SEITEN) Q.seiten[DA.seite] = true;
    if (DA.e && DA.e->z.tabelle_voll) verstoss("Nachgebautes Display: Speicher voll, Werte gehen verloren", DA.e->z.tabelle_voll, ne_belegt(DA.e));
    if (DA.falsch) {
        verstoss(DA.falsch_text, (double)DA.falsch, 0);
        DA.falsch = 0;
    }
    // Erst wenn Display und Leitung 1,5 s in Ordnung sind: so lange darf der Kern brauchen, bis er ein neues Display findet
    // (Versuch alle 0,5 s) und es ganz beschrieben hat
    if (G.anz_heil_ms < 0 || ms - G.anz_heil_ms < 1500 || !L.start_fertig) {
        Q.schein = 0;
        memset(Q.wert, 0, sizeof Q.wert);
        return;
    }
    char soll[40];
    // Fällt der ESP weg, während eine seiner Seiten steht, kommt der Hinweis 39 und bleibt 60 s wie ein Menü (or_anzeige.c sekunde)
    Q.hinweis_ms = DA.seite != 39 ? 0 : Q.hinweis_ms ? Q.hinweis_ms : ms;
    const bool frei = ms - G.taste_ms < 61500 || (!L.verriegelt && Q.hinweis_ms && ms - Q.hinweis_ms < 61500);
    // Nach NEUSTART oder BOOTLOADER bleibt die Seite stehen, bis der Neustart da ist (or_anzeige.c zustand_folgen), und der
    // kommt nach spätestens 4 s (or_kern.c ENDE_MAX)
    Q.ende = L.ende ? Q.ende + 1 : 0;
    if (Q.ende == 500) verstoss("Neustart seit 5 s verlangt und nicht ausgeführt", Q.ende, 0);
    Q.schein = L.ende || seite_passt(DA.seite, frei, soll, sizeof soll) ? 0 : Q.schein + 1;
    Q.seiten_geprueft++;
    if (Q.schein > 100) {
        char t[120];
        snprintf(t, sizeof t, "Display zeigt seit 1 s Seite %d statt %s (Zustand, Fehler)", DA.seite, soll);
        verstoss(t, L.zustand, L.verriegelt);
        Q.schein = -100000;
    }
    if (ms % 100) return;                            // Zahlen: alle 100 ms, mehr als 1 s daneben ist falsch
    const bool f = da_vp(0x1010) != 0;
    for (int i = 0; i < 2; i++) {
        const int z = da_vp((uint16_t)(0x1011 + i));
        const double t = L.t[i] / 100.0;
        // Im Anstieg hinkt die Anzeige nach: richtig ist, was zu einem Wert der letzten Sekunde passt
        double von = t, bis = t;
        for (int k = 0; k < 10 && k < Q.t_n; k++) {
            if (Q.t_alt[i][k] < von) von = Q.t_alt[i][k];
            if (Q.t_alt[i][k] > bis) bis = Q.t_alt[i][k];
        }
        Q.t_alt[i][Q.t_n % 10] = t;
        const bool ok = !L.t_ok[i] ? z == 999
                                   : f ? z >= von * 1.8 + 32 - 3.0 && z <= bis * 1.8 + 32 + 3.0 : z - 1000 >= von - 1.0 && z - 1000 <= bis + 1.0;
        Q.wert[i] = ok ? 0 : Q.wert[i] + 1;
        if (Q.wert[i] == 11) verstoss(i ? "Display zeigt falsche Dampftemperatur (VP, °C)" : "Display zeigt falsche Kaffeetemperatur (VP, °C)", z, L.t_ok[i] ? t : -1);
        if (i) Q.t_n++;
        const int s = da_vp((uint16_t)(0x1103 + i));
        // Auf das Grad genau (°F gerundet wie in der App, ab Hauptplatine 1.12, or_anzeige.c grad). Dampfkessel aus: genau 0, ab 1.7
        const int g = i && !L.dampf_an ? 0 : f ? (L.soll[i] / 10 * 9 + 25) / 50 + 32 : (L.soll[i] + 50) / 100;
        Q.wert[2 + i] = s == g ? 0 : Q.wert[2 + i] + 1;
        if (Q.wert[2 + i] == 11) verstoss(i ? "Display zeigt falschen Dampf-Soll (VP, richtig)" : "Display zeigt falschen Kaffee-Soll (VP, richtig)", s, g);
    }
    Q.wert[4] = (da_vp(0x1101) != 0) == L.eco && (da_vp(0x1105) != 0) == L.dampf_an ? 0 : Q.wert[4] + 1;
    if (Q.wert[4] == 11) verstoss("Display zeigt Eco oder Dampfkessel falsch (VP 1101, 1105)", da_vp(0x1101), da_vp(0x1105));
    // „heizt“ darf nur leuchten, wenn die Maschine in Betrieb ist
    Q.wert[5] = da_vp(0x1016) && !L.betrieb ? Q.wert[5] + 1 : 0;
    if (Q.wert[5] == 11) verstoss("Display zeigt „heizt“ ohne Betrieb", da_vp(0x1016), L.zustand);
    Q.werte_geprueft++;
}

static void regeln_takt(int64_t ms)
{
    Q.t++;
    regeln_ausgaenge();
    regeln_zeiten();
    regeln_temperatur();
    regeln_anzeige(ms);
    // Abdeckung
    Q.takte_betrieb += L.betrieb;
    Q.takte_zustand[L.zustand & 15]++;
    for (int i = 0; i < 2; i++) Q.takte_heizen[i] += (L.aus & (i ? A_SSR_D : A_SSR_K)) != 0;
    Q.takte_pumpe += (L.aus & A_PUMPE) != 0;
    Q.takte_fuellen += (L.aus & A_EV_C) != 0;
    Q.bezuege += L.bezug && !Q.bezug_vor;
    Q.bezug_vor = L.bezug;
    Q.fuellungen += (L.aus & A_EV_C) && !Q.fuell_vor;
    Q.fuell_vor = L.aus & A_EV_C;
    static uint32_t alt;
    for (int i = 1; i < RR_F_ANZAHL; i++) Q.fehler[i] += (((L.verriegelt | L.aktiv) & ~alt) >> i) & 1;
    alt = L.verriegelt | L.aktiv;
}
