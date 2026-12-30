// Siehe gesamt_regler.h. sim.c wird dafür mit -Dor_senden=regler_senden übersetzt: Es liest die Bytes des Kerns weiter selbst mit
// (prüft jeden Rahmen), und N bekommt dieselben Bytes.
#include "gesamt_regler.h"
#include "sim.h"

static uint8_t g_aus[256];
static size_t g_n;

int16_t regler_senden(void);
int16_t regler_senden(void)
{
    const int16_t b = or_senden();
    if (b >= 0 && g_n < sizeof g_aus) g_aus[g_n++] = (uint8_t)b;
    return b;
}

void regler_neu(double t_kaffee, double t_dampf)
{
    regler_vertauscht(false, false);
    regler_ventil_haengt(0);
    sim_neu(t_kaffee, t_dampf, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    S.s3 = false;   // HERZ kommt von N
    regler_neustart();
}

void regler_neu_frisch(double t_kaffee, double t_dampf)
{
    sim_neu(t_kaffee, t_dampf, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 0);
    S.s3 = false;
    regler_neustart();
}
void regler_fuehler_tausch(bool getauscht) { S.tausch = getauscht; }
void regler_heizung_defekt(int kessel, bool defekt) { S.m.heizung_defekt[kessel] = defekt; }
uint8_t regler_ausgaenge(void) { return S.aus; }
void regler_durchfluss(double ml_s) { S.m.bezug_ml_s = ml_s; }
void regler_kessel(int i, double tempo, double verzug, double halten)
{
    S.m.rate100[i] = tempo;
    S.m.t_umg = 22;
    S.m.verlust[i] = halten / 100 * tempo / ((i ? 123 : 96) - S.m.t_umg);
    S.m.tau_heiz = verzug / 2;         // beide Kessel teilen sich die Zeiten im Modell: der letzte Aufruf gilt
    S.m.tau_fuehler = verzug / 2;
}
void regler_kalt(int kessel, double t) { S.m.q[kessel] = 0; S.m.tw[kessel] = S.m.ts[kessel] = t; }

void regler_neustart(void)
{
    g_n = 0;
    sim_start(1);
}

void regler_rein(const uint8_t *d, size_t n)
{
    for (size_t i = 0; i < n; i++) or_empfang(d[i]);
}

size_t regler_takt(uint8_t *aus, size_t max)
{
    g_n = 0;
    sim_schritt();
    const size_t n = g_n < max ? g_n : max;
    memcpy(aus, g_aus, n);
    return n;
}

double regler_ist(int kessel) { return or_t[kessel] / 100.0; }
double regler_soll(int kessel) { return (kessel ? OR_W(SOLL_DAMPF) : OR_W(SOLL_KAFFEE)) / 100.0; }
bool regler_standby(void) { return or_zustand == RR_Z_STANDBY; }
bool regler_bereit(void) { return or_zustand == RR_Z_BEREIT; }
bool regler_eco(void) { return OR_W(ECO_AN) != 0; }
bool regler_last(void) { return (S.aus & OR_A_LASTEN) != 0; }
void regler_hebel(bool oben) { S.m.hebel = oben; }
int regler_einst(uint16_t schluessel, int32_t wert) { return or_einst_schreiben(schluessel, wert); }
int32_t regler_einst_lesen(uint16_t schluessel)
{
    or_einst_info(schluessel);
    return or_info_wert;
}
int regler_befehl(uint8_t b, int32_t arg) { return or_befehl(b, arg); }
bool regler_dampf_an(void) { return OR_W(DAMPF_AN) != 0; }
void regler_fuehler_ab(bool ab) { S.m.ntc_offen[0] = ab; }
bool regler_stoerung(void) { return or_verriegelt != 0; }

const char *regler_sauber(void)
{
    if (S.inv) return S.inv_text;
    if (S.rahmen_falsch) return "Rahmen des Reglers falsch";
    if (S.wd_fehlt) return "Watchdog nicht frei";
    return or_verriegelt ? "Fehler verriegelt" : NULL;
}

// ------------------------------------------------------------------ Stecker vertauscht: zwischen Modell und Kern
// sim.c ruft diese beiden statt modell_*(), umbenannt beim Übersetzen (pruefen.sh, gesamttest.sh)
static bool g_ssr_tausch;
static double g_ventil_ml_s, g_ventil_rest;
void regler_modell_eingang(modell_t *m, rk_eingang_t *e, uint32_t jetzt);
void regler_modell_schritt(modell_t *m, const rk_ausgang_t *a, double dt);

// Vertauschte Fühler kennt der Prüfstand selbst (S.tausch, je Eingang mit dessen Kurve): regler_vertauscht(), regler_fuehler_tausch()
void regler_modell_eingang(modell_t *m, rk_eingang_t *e, uint32_t jetzt) { modell_eingang(m, e, jetzt); }
void regler_modell_schritt(modell_t *m, const rk_ausgang_t *a, double dt)
{
    rk_ausgang_t b = *a;
    if (g_ssr_tausch) {
        const uint8_t h = b.bits & (OR_A_SSR_KAFFEE | OR_A_SSR_DAMPF);
        if (h == OR_A_SSR_KAFFEE || h == OR_A_SSR_DAMPF) b.bits ^= OR_A_SSR_KAFFEE | OR_A_SSR_DAMPF;
    }
    // Das Modell füllt immer mit 25 ml/s: Für weniger ist das hängende Ventil nur in jedem so vielten Takt offen
    if (g_ventil_ml_s > 0 && (b.bits & 1u << RR_A_PUMPE) && (g_ventil_rest += g_ventil_ml_s / 25) >= 1) {
        g_ventil_rest -= 1;
        b.bits |= 1u << RR_A_FUELLVENTIL;
    }
    modell_schritt(m, &b, dt);
}
void regler_vertauscht(bool fuehler, bool ssr) { S.tausch = fuehler; g_ssr_tausch = ssr; }

// ------------------------------------------------------------------ Display an CN5, ESP an CN4
void regler_lage(gr_lage_t *l)
{
    memset(l, 0, sizeof *l);
    l->ms = S.jetzt;
    l->aus = S.aus;
    l->hebel = S.m.hebel;
    l->sonde = or_ein.sonde[0];
    for (int i = 0; i < 2; i++) {
        l->wasser[i] = S.m.tw[i];
        l->fuehler[i] = S.m.ts[i];
        l->t[i] = or_t[i];
        l->t_ok[i] = or_t_ok[i];
    }
    l->pegel = S.m.pegel;
    l->pegel_voll = S.m.pegel_voll;
    l->zustand = or_zustand;
    l->verriegelt = or_verriegelt;
    l->aktiv = or_aktiv;
    l->betrieb = or_betrieb();
    l->bezug = or_bezug;
    l->start_fertig = or_start_fertig;
    l->bezug_ds = or_bezug_ds;
    l->soll[0] = OR_W(SOLL_KAFFEE);
    l->soll[1] = OR_W(SOLL_DAMPF);
    l->bezug_max_s = OR_W(BEZUG_MAX_S);
    l->pumpe_max_s = OR_W(PUMPE_MAX_LAUF_S);
    l->pumpe_fenster_s = OR_W(PUMPE_FENSTER_S);
    l->fuellzeit_max_s = OR_W(FUELLZEIT_MAX_S);
    l->eco = OR_W(ECO_AN) != 0;
    l->dampf_an = OR_W(DAMPF_AN) != 0;
    l->kennlinie = OR_W(KENNLINIE_BELEGT) == 1;
    l->tank = OR_W(WASSERQUELLE) != 0;
    l->anzeige_lebt = or_anzeige_lebt;
    l->ee_schreib = S.ee_schreib;
    l->neustart = or_neustart_noetig();
    l->ende = or_ende != 0;
    l->wd_fehlt = S.wd_fehlt;
    l->inv = S.inv ? S.inv_text : NULL;
    l->rahmen_falsch = S.rahmen_falsch;
}

void regler_haken(void (*takt)(void)) { sim_anzeige = takt; }
int regler_anz_holen(void) { return or_anz_senden(); }
void regler_anz_geben(uint8_t b) { or_anz_empfang(b); }

void regler_stromlos(void)
{
    S.aus = 0;
    if (S.ee_warte > 0) S.ee[or_ee_adr] = or_ee_daten[0], S.ee[or_ee_adr + 1] = 0xFF;   // mitten im Schreiben: halbes Wort
    S.ee_warte = 0;
    spur_modell(0);
}

void regler_starten(uint8_t ursache)
{
    g_n = 0;
    S.jetzt = 0;
    S.heiz_vor = 0;
    sim_start(ursache);
}

int regler_ursache_arten(int fehler)
{
    switch (fehler) {
    case RR_F_NTC_KAFFEE: case RR_F_NTC_DAMPF: return 2;        // offen, kurz
    case RR_F_NEUSTART: return 2;                               // Watchdog, Unterspannung
    case RR_F_EINSTELLUNGEN: return 3;                          // EEPROM schreibt nicht, RAM verfälscht, beide Kopien ungültig
    case RR_F_PUMPE_PAUSE: return 1;                            // Hebel hängt
    case RR_F_UEBERTEMP_KAFFEE: case RR_F_UEBERTEMP_DAMPF: case RR_F_KEIN_ANSTIEG_KAFFEE: case RR_F_KEIN_ANSTIEG_DAMPF:
    case RR_F_TROCKEN_KAFFEE: case RR_F_TROCKEN_DAMPF: case RR_F_SSR_KLEBT_KAFFEE: case RR_F_SSR_KLEBT_DAMPF:
    case RR_F_FUELLZEIT: case RR_F_SONDE: case RR_F_WASSERMANGEL: case RR_F_KEINE_KENNLINIE: return 1;
    case RR_F_LECK: return 1;                                   // Tanksonde als Lecksensor, nur mit leck_an
    default: return 0;                                          // kein Messwert auf der Originalplatine
    }
}

bool regler_ursache(int fehler, int art, bool an)
{
    if (art < 0 || art >= regler_ursache_arten(fehler)) return false;
    const int d = fehler == RR_F_NTC_DAMPF || fehler == RR_F_UEBERTEMP_DAMPF || fehler == RR_F_KEIN_ANSTIEG_DAMPF ||
                  fehler == RR_F_TROCKEN_DAMPF || fehler == RR_F_SSR_KLEBT_DAMPF;
    static const double rate[2] = {0.36, 0.17};                 // modell_init()
    switch (fehler) {
    case RR_F_NTC_KAFFEE: case RR_F_NTC_DAMPF: (art ? S.m.ntc_kurz : S.m.ntc_offen)[d] = an; break;
    case RR_F_UEBERTEMP_KAFFEE: case RR_F_UEBERTEMP_DAMPF:      // Wasser zu heiß; beseitigt = abgekühlt
        S.m.q[d] = 0;
        S.m.tw[d] = S.m.ts[d] = an ? (d ? 134 : 107) : (d ? 120 : 92);
        break;
    case RR_F_KEIN_ANSTIEG_KAFFEE: case RR_F_KEIN_ANSTIEG_DAMPF: S.m.heizung_defekt[d] = an; break;
    case RR_F_TROCKEN_KAFFEE: case RR_F_TROCKEN_DAMPF: S.m.rate100[d] = rate[d] * (an ? 9 : 1); break;   // leerer Kessel: 6 × so schnell, an der Maschine mit 1,5-facher Leistung
    case RR_F_SSR_KLEBT_KAFFEE: case RR_F_SSR_KLEBT_DAMPF: S.m.ssr_klebt[d] = an; break;
    case RR_F_FUELLZEIT: S.sonde_zwang = an ? RR_S_TROCKEN : -1; break;   // die Sonde meldet nie nass
    case RR_F_SONDE: S.m.sonde_tot = an; break;
    case RR_F_WASSERMANGEL: S.tank = an ? RR_S_TROCKEN : RR_S_NASS; break;
    case RR_F_LECK: S.tank = an ? RR_S_NASS : RR_S_TROCKEN; break;
    case RR_F_KEINE_KENNLINIE: return or_einst_schreiben(RR_E_KENNLINIE_BELEGT, !an) == RR_OK;
    case RR_F_EINSTELLUNGEN:
        if (art == 0) S.ee_defekt = an;
        else if (art == 1 && an) or_einst.crc ^= 1;
        else if (art == 2 && an) S.ee[10] ^= 1, S.ee[106] ^= 1; // wirkt beim nächsten Start
        break;
    case RR_F_PUMPE_PAUSE: S.m.hebel = an; break;
    default: break;                                             // F20: der Start selbst ist die Ursache
    }
    return true;
}

void regler_dampfhahn(bool offen) { S.m.hahn_offen = offen; }
void regler_pegel(double liter) { S.m.pegel = liter; }
void regler_dampf(double g_s) { S.dampf_gs = g_s; }
void regler_ventil_haengt(double ml_s) { g_ventil_ml_s = ml_s; }
void regler_sonde_nass(bool an) { S.sonde_zwang = an ? RR_S_NASS : -1; }
void regler_wasser(double t_kaffee, double t_dampf, double pegel)
{
    S.m.tw[0] = S.m.ts[0] = t_kaffee;
    S.m.tw[1] = S.m.ts[1] = t_dampf;
    S.m.q[0] = S.m.q[1] = 0;
    S.m.pegel = pegel;
}
void regler_werkszustand(void) { memset(S.ee, 0xFF, sizeof S.ee); }
void regler_ee_muell(void (*zufall)(uint8_t *p, int n)) { zufall(S.ee, sizeof S.ee); }
void regler_waechter_aus(uint32_t maske) { or_test_aus = maske; or_test_aus2 = 0; }
void regler_waechter_aus2(uint32_t maske) { or_test_aus2 = maske; }   // Schalter ab 32
void regler_einlass_aus(bool an) { or_test_einlass = an; }

void regler_programm(uint16_t version, uint32_t crc)   // was die HAL aus dem Kopf im Flash liest
{
    or_hd.lader = 1;                 // im Chip liegt ein Lader: nur dann nimmt der Kern BOOTLOADER an
    or_hd.prog_version = version;    // 0 = Stand ab Werk des Prüfstands
    or_hd.prog_crc = crc;
}
