#include "sim.h"
#define OR_NTC_NUR_WERTE
#include "or_ntc_tabelle.h"

sim_t S;
uint32_t or_test_aus;
uint32_t or_test_aus2;
uint8_t or_test_einlass, or_test_sprung;
uint8_t or_test_beide;
void (*sim_anzeige)(void);
void (*sim_kessel)(uint8_t a, double dt);
double sim_leistung = 1;

uint8_t or_eeprom_lesen(uint8_t adr) { return S.ee[adr]; }
void or_mini_senden(uint8_t b) { S.mini = b, S.mini_n++; }

void sim_neu(double tk, double td, double pegel)
{
    memset(&S, 0, sizeof(S));
    modell_init(&S.m, 20);
    for (int i = 0; i < 2; i++) S.m.rate100[i] *= sim_leistung;
    S.m.tw[0] = S.m.ts[0] = S.m.tmax[0] = tk;
    S.m.tw[1] = S.m.ts[1] = S.m.tmax[1] = td;
    S.m.pegel = pegel;
    S.m.hr_zu = true;
    S.m.frei_mv = 5000;
    S.jetzt = 1000;
    S.s3 = true;
    S.sonde_zwang = -1;
    S.tank = RR_S_NASS;
    S.adc_zwang[0] = S.adc_zwang[1] = -1;
    S.ee_strom_weg = -1;
    memset(S.ee, 0xFF, sizeof(S.ee));
    rr_empfang_init(&S.rx);
}

// Der Fühler hinter 12 Bit ohne Überabtastung: gröbste Auflösung, die der Kern sehen kann
static uint16_t adc_aus_r(float r)
{
    double x = r < 0 ? 0 : (r >= 1e8f ? 1 : r / ((double)r + 3300.0));
    return (uint16_t)((uint16_t)(x * 4095.0 + 0.5) * 16u);
}

// Das Modell rechnet beide Fühler mit einer Kurve. Hier bekommt jeder die, die der Kern in seiner Tabelle hat
static float eigener_fuehler(int i, float r)
{
    static const double r25[2] = {OR_NTC_R25_KAFFEE, OR_NTC_R25_DAMPF}, b[2] = {OR_NTC_B_KAFFEE, OR_NTC_B_DAMPF};
    if (r <= 0 || r >= 1e8f) return r;                    // kurz oder offen
    return (float)(r25[i] * pow(r / S.m.r25, b[i] / S.m.b));   // ln(R/R25)/B ist bei gleicher Temperatur gleich
}

static void eingaenge(void)
{
    rk_eingang_t e;
    double ts[2] = {S.m.ts[0], S.m.ts[1]};
    for (int i = 0; i < 2 && S.nah_g > 0; i++) S.m.ts[i] = S.nah_spur[i][S.nah_i];      // der Wert von vor 8 s
    modell_eingang(&S.m, &e, S.jetzt);
    for (int i = 0; i < 2; i++) S.m.ts[i] = ts[i];
    or_ein.jetzt_ms = S.jetzt;
    for (int i = 0; i < 2; i++) or_ein.adc[i] = S.adc_zwang[i] >= 0 ? (uint16_t)S.adc_zwang[i] : adc_aus_r(eigener_fuehler(i, e.r_ntc[S.tausch ? !i : i]));
    uint8_t s = e.sonde_hub[0] == RR_U16_UNGUELTIG ? RR_S_UNBEKANNT : (e.sonde_hub[0] < 5000 ? RR_S_NASS : RR_S_TROCKEN);
    if (S.flatter_s > 0 && fmod(S.jetzt / 1000.0, S.flatter_s) >= 2.5) s = RR_S_TROCKEN;
    if (S.sonde_zwang >= 0) s = (uint8_t)S.sonde_zwang;
    or_ein.sonde[0] = s;
    or_ein.sonde[1] = (uint8_t)S.tank;
    or_ein.sonde_roh[0] = e.sonde_hub[0];
    or_ein.sonde_roh[1] = RR_U16_UNGUELTIG;
    or_ein.hebel = S.m.hebel;
}

// Angepasst an die Aufzeichnungen. Kaffeekessel: Kaltstart mit Soll 96 °C, der Kessel wärmt die Brühgruppe durch.
// Dampfkessel: Hahn über 60 s ganz offen (dampf_gs 0,75), der Fühler folgt der Heizung nach 4 bis 6 s
void sim_gemessen(void)
{
    sim_nah(.362);
    S.nah_tau = 31.3;
    S.m.t_umg = S.gruppe_t = 22;
    S.m.rate100[0] = .688;
    S.m.rate100[1] = .309;
    S.m.verlust[0] = 2.85e-4;
    S.m.verlust[1] = 1.32e-4;
    S.m.tau_heiz = 2.07;
    S.m.tau_fuehler = 12.4;
    S.kopplung = 2.67e-4;
    S.gruppe_g = 3.59e-3;
    S.gruppe_r = .421;
    S.gruppe_v = 6.2e-5;
}
void sim_nah(double g)
{
    S.nah_g = g;
    S.nah_tau = 25;
    S.m.tau_heiz = 1;
    S.m.tau_fuehler = 1;
    for (int i = 0; i < 2; i++)
        for (int n = 0; n < 800; n++) S.nah_spur[i][n] = (float)S.m.ts[i];
}

void sim_start(uint8_t ursache)
{
    S.aus = 0;
    S.ee_warte = 0;
    S.roh_n = 0;
    S.st_zeit = S.jetzt;
    rr_empfang_init(&S.rx);
    eingaenge();
    or_init(ursache);
}

static void verletzt(const char *t)
{
    if (!S.inv++) S.inv_text = t;
}

static void invarianten(uint8_t a)
{
    if (a & 0x80) verletzt("Ausgang, den es nicht gibt");
    a &= OR_A_LASTEN;                            // die Status-LED ist keine Last: Sie darf immer leuchten
    if ((a & OR_A_PUMPE) && !(a & (OR_A_EV_R | OR_A_EV_TAN))) verletzt("Pumpe ohne offenen Einlass");
    if ((a & OR_A_EV_C) && !(a & OR_A_PUMPE)) verletzt("Füllventil ohne Pumpe");
    if ((a & (OR_A_EV_R | OR_A_EV_TAN)) == (OR_A_EV_R | OR_A_EV_TAN)) verletzt("beide Einlassventile");
    // Beide Heizungen zugleich nur mit eingestellter Summe über 100 %, in Bezug und Bereit, höchstens 120 s am Stück und danach 60 s nicht
    const int16_t summe = or_einst.w[OR_W_HEIZ_SUMME];
    const bool erlaubt = summe > 100 && !or_verriegelt && (or_zustand == RR_Z_BEZUG || or_zustand == RR_Z_BEREIT);
    if ((a & OR_A_SSR_KAFFEE) && (a & OR_A_SSR_DAMPF)) {
        if (!erlaubt) verletzt("beide Heizungen ohne Freigabe");
        if (!S.beide_n++ || S.jetzt - S.beide_zu > 1500) {
            if (S.beide_n > 1 && S.beide_zu - S.beide_ab > 119000 && S.jetzt - S.beide_zu < 60000) verletzt("beide Heizungen, Pause zu kurz");
            S.beide_ab = S.jetzt;
        }
        S.beide_zu = S.jetzt;
        if (S.jetzt - S.beide_ab > 121000) verletzt("beide Heizungen länger als 120 s");
    }
    if (or_stell[0] + or_stell[1] > (erlaubt ? summe : 200)) verletzt("Stellgrößen über der Summe");
    // Ein SSR sperrt erst im nächsten Nulldurchgang (bis 10 ms): zwischen beiden müssen zwei Schritte frei sein
    uint8_t h = a & (OR_A_SSR_KAFFEE | OR_A_SSR_DAMPF);
    if (h && S.heiz_vor && h != S.heiz_vor && S.heiz_pause < 2 && !erlaubt) verletzt("Heizungen ohne Pause gewechselt");
    if (h) S.heiz_vor = h, S.heiz_pause = 0;
    else S.heiz_pause++;
    if ((a & OR_A_SSR_DAMPF) && or_sonde[0] != RR_S_NASS) verletzt("Dampfheizung ohne nasse Sonde");
    if (OR_ROH_AN && a) verletzt("Last im Roh-Modus");
    if (or_verriegelt && a) verletzt("Last trotz verriegeltem Fehler");
    if (or_zustand == RR_Z_SERVICE && !(or_test_aus & (1u << OR_P_SERVICE))) {
        if (h && ((a & 0x0F) || !or_t_ok[0] || !or_t_ok[1] || or_sonde[0] != RR_S_NASS)) verletzt("Heizung im Service ohne Bedingung");
        if (a && !or_verbunden) verletzt("Last im Service ohne Verbindung");
        if ((h || (a & OR_A_EV_C)) && or_hebel) verletzt("Heizen oder Füllen im Service mit Hebel oben");
    }
    if ((or_zustand == RR_Z_STANDBY || or_zustand == RR_Z_START || or_zustand == RR_Z_FEHLER) && a) verletzt("Last ohne Betrieb");
    if ((a & (OR_A_SSR_KAFFEE | OR_A_SSR_DAMPF)) && or_einst.w[OR_W_KENNLINIE_BELEGT] != 1 &&
        or_zustand != RR_Z_SERVICE)
        verletzt("Heizung ohne Kennlinie");
    if ((a & OR_A_EV_C) && S.m.hebel && or_bezug) verletzt("Füllen im Bezug");
}

// ------------------------------------------------------------------ ESP-Seite
static void rahmen_da(void)
{
    const rr_empfang_t *e = &S.rx;
    uint8_t aus[RR_LEITUNG_MAX], nutz[RR_NUTZ_MAX];
    size_t n = 0;
    bool ok = true;
    // Byteweise gegen die Vorlage: erst entpacken, dann mit rr_pack_*() und rr_rahmen_bauen() neu bauen
    switch (e->typ) {
    case RR_STATUS:
        ok = rr_unpack_status(e->nutz, e->nutz_n, &S.st);
        n = rr_pack_status(&S.st, nutz);
        if (S.jetzt - S.st_zeit > S.st_luecke) S.st_luecke = S.jetzt - S.st_zeit;
        S.st_zeit = S.jetzt;
        S.st_n++;
        break;
    case RR_HALLO_ANTWORT:
        ok = rr_unpack_hallo_antwort(e->nutz, e->nutz_n, &S.ha);
        n = rr_pack_hallo_antwort(&S.ha, nutz);
        S.ha_laenge = e->nutz_n;
        S.ha_n++;
        break;
    case RR_EREIGNIS: {
        rr_ereignis_t ev;
        ok = rr_unpack_ereignis(e->nutz, e->nutz_n, &ev);
        n = rr_pack_ereignis(&ev, nutz);
        if (S.ev_n < EV_MAX_SIM) S.ev[S.ev_n++] = ev;
        break;
    }
    case RR_ANTWORT:
        ok = rr_unpack_antwort(e->nutz, e->nutz_n, &S.ant);
        n = rr_pack_antwort(&S.ant, nutz);
        S.ant_n++;
        break;
    case RR_EINST:
        ok = rr_unpack_einst_wert(e->nutz, e->nutz_n, &S.ew);
        n = rr_pack_einst_wert(&S.ew, nutz);
        S.ew_n++;
        break;
    case RR_ROH:
        ok = rr_unpack_roh(e->nutz, e->nutz_n, &S.r);
        n = rr_pack_roh(&S.r, nutz);
        S.r_n++;
        break;
    case RR_ANZEIGE: {
        rr_anzeige_t a;
        ok = rr_unpack_anzeige(e->nutz, e->nutz_n, &a);
        n = rr_pack_anzeige(&a, nutz);
        if (S.anz_n < EV_MAX_SIM) S.anz[S.anz_n++] = a;
        break;
    }
    case RR_DIAG:
        ok = rr_unpack_diag(e->nutz, e->nutz_n, &S.diag);
        n = rr_pack_diag(&S.diag, nutz);
        S.diag_n++;
        break;
    case RR_ANZ_ROH_ANTWORT:
        n = e->nutz_n;
        memcpy(nutz, e->nutz, n);
        ok = n > 0 && S.zurueck_n + n <= sizeof(S.zurueck);
        if (ok) memcpy(S.zurueck + S.zurueck_n, nutz, n), S.zurueck_n += n;
        break;
    default: ok = false;
    }
    size_t l = rr_rahmen_bauen(e->typ, e->folge, nutz, n, aus);
    if (!ok || l != S.roh_n || memcmp(aus, S.roh, l) != 0) S.rahmen_falsch++;
}

static void empfangen(void)
{
    int16_t b;
    for (int i = 0; i < 115 && (b = or_senden()) >= 0; i++) {   // 115200 Baud: 115 Byte je 10 ms
        S.bytes++;
        if (S.roh_n < sizeof(S.roh)) S.roh[S.roh_n++] = (uint8_t)b;
        uint32_t schlecht = S.rx.crc_fehler + S.rx.laengen_fehler + S.rx.versions_fehler;
        if (rr_empfang_byte(&S.rx, (uint8_t)b)) rahmen_da();
        if (S.rx.crc_fehler + S.rx.laengen_fehler + S.rx.versions_fehler != schlecht) S.rahmen_falsch++;
        if (b == 0) S.roh_n = 0;
    }
}

void s3_senden(uint8_t typ, const uint8_t *nutz, size_t n)
{
    uint8_t aus[RR_LEITUNG_MAX];
    size_t l = rr_rahmen_bauen(typ, ++S.folge, nutz, n, aus);
    for (size_t i = 0; i < l; i++) or_empfang(aus[i]);
}

// ------------------------------------------------------------------ EEPROM
static void eeprom(void)
{
    if (S.ee_warte > 0) {
        if (--S.ee_warte == 0) {
            if (S.ee_strom_weg >= 0 && S.ee_schreib >= S.ee_strom_weg) {   // Strom weg: nichts mehr, höchstens halb
                if (S.ee_halb && S.ee_schreib == S.ee_strom_weg) S.ee[or_ee_adr] = or_ee_daten[0], S.ee[or_ee_adr + 1] = 0xFF;
                S.ee_schreib++;
                S.ee_warte = -1;
                return;
            }
            S.ee_schreib++;
            bool ok = !S.ee_defekt && !(S.ee_zelle && S.ee_zelle == or_ee_adr);
            if (ok) {
                S.ee[or_ee_adr] = or_ee_daten[0];
                S.ee[or_ee_adr + 1] = or_ee_daten[1];
            }
            or_eeprom_fertig(ok);
        }
        return;
    }
    if (S.ee_warte < 0 || S.ee_stumm) return;
    if (or_eeprom_auftrag()) {
        if ((or_ee_adr & 1) || (S.aus & OR_A_LASTEN)) verletzt("EEPROM: Adresse ungerade oder Last an");
        S.ee_warte = 3;   // etwa 30 ms je Wort (Löschen und Programmieren)
    }
}

void ee_einst(uint16_t s, int32_t wert)
{
    or_ende = 0;                   // Rest des vorigen Laufs: or_init() kommt erst noch
    or_verriegelt = 0;             // ebenso: Mit F22 schriebe der Kern nicht
    // Einstellung über den Kern selbst ändern und das Abbild ablegen, ohne Betrieb
    bool alt = S.s3;
    uint8_t ring[64];
    memcpy(ring, S.ee + 192, 64);
    S.s3 = false;
    or_einst_init();
    or_zustand = RR_Z_STANDBY;
    or_aus = 0;
    if (or_einst_schreiben(s, wert) != RR_OK) verletzt("ee_einst: Wert abgelehnt");
    for (int i = 0; i < 700; i++) {
        or_ee_100ms();
        while (or_eeprom_auftrag()) {
            S.ee[or_ee_adr] = or_ee_daten[0];
            S.ee[or_ee_adr + 1] = or_ee_daten[1];
            or_eeprom_fertig(1);
        }
    }
    memcpy(S.ee + 192, ring, 64);
    S.s3 = alt;
}

// ------------------------------------------------------------------ Schritt
static void maschine(uint8_t a)
{
    rk_ausgang_t ra;
    memset(&ra, 0, sizeof(ra));
    ra.bits = a & OR_A_LASTEN;
    ra.hauptrelais = ra.lebenszeichen = true;    // die Originalplatine hat keines: Lasten immer am Netz
    const double dt = OR_TAKT_MS / 1000.0;
    double ts[2] = {S.m.ts[0], S.m.ts[1]};
    const double vorher = S.m.pegel;
    modell_schritt(&S.m, &ra, dt);
    if (S.fuell_ml_s > 0 && S.m.pegel > vorher) {
        const double mehr = (S.fuell_ml_s - 25) * dt / 1000;
        S.m.tw[1] = (S.m.tw[1] * S.m.pegel + S.m.t_zulauf * mehr) / (S.m.pegel + mehr);
        S.m.pegel += mehr;
    }
    if (S.zapf_ml_s > 0) S.m.pegel = fmax(.05, S.m.pegel - S.zapf_ml_s * dt / 1000);
    // Dampf strömt gedrosselt ab: Menge nach absolutem Druck (Magnus), unter dem kritischen Verhältnis weniger, am Siedepunkt nichts
    double t = S.m.tw[1], p = 6.112 * exp(17.62 * t / (243.12 + t)) / 966, g = 0;
    if (S.dampf_gs > 0 && p > 1) g = S.dampf_gs * p / 2.19 * (p > 1.89 ? 1 : sqrt((p - 1) / 0.89));
    if (S.ventil_auf > 0 && t > S.ventil_auf) {
        g += (t - S.ventil_auf) * S.m.pegel * 4186 / 2260 / dt;
    }
    if (g > 0 && S.m.pegel > 0.05) {
        S.m.tw[1] -= g * dt * 2260 / (S.m.pegel * 4186);
        S.m.pegel -= g * dt / 1000;
    }
    S.m.tw[0] += S.kopplung * (S.m.tw[1] - S.m.tw[0]) * dt;
    if (S.gruppe_g > 0) {
        const double w = S.gruppe_g * (S.m.tw[0] - S.gruppe_t) * dt;
        S.m.tw[0] -= w;
        S.gruppe_t += w * S.gruppe_r - S.gruppe_v * (S.gruppe_t - S.m.t_umg) * dt;
    }
    for (int i = 0; i < 2; i++)
        if (S.lose_tau[i] > 0) S.m.ts[i] = ts[i] + (S.lose_t[i] - ts[i]) * dt / S.lose_tau[i];
    if (sim_kessel) sim_kessel(a, dt);
    if (S.nah_g > 0) {
        for (int i = 0; i < 2; i++) {
            S.nah[i] += ((a & (i ? OR_A_SSR_DAMPF : OR_A_SSR_KAFFEE) ? S.nah_g : 0) - S.nah[i] / S.nah_tau) * dt;
            S.nah_spur[i][S.nah_i] = (float)(S.m.ts[i] + S.nah[i]);
        }
        S.nah_i = (uint16_t)((S.nah_i + 1) % 800);
    }
    if (a & OR_A_PUMPE) S.pumpe_ms += OR_TAKT_MS;
    if (a & OR_A_EV_C) S.evc_ms += OR_TAKT_MS;
    if (!S.zeit_steht) S.jetzt += OR_TAKT_MS;
}
void eingaenge_fuer_spur(void) { eingaenge(); }
void spur_modell(uint8_t a) { maschine(a); }

void sim_schritt(void)
{
    if (S.s3 && S.jetzt % RR_HERZ_MS == 0) s3_senden(RR_HERZ, NULL, 0);
    eingaenge();
    uint8_t a = or_takt();
    S.aus = a;
    invarianten(a);
    if (!or_wdog_frei()) S.wd_fehlt++;
    empfangen();
    if (sim_anzeige) sim_anzeige();
    else
        while (or_anz_senden() >= 0) {}
    eeprom();
    maschine(a);
}

void sim(double s)
{
    long n = lround(s * 1000 / OR_TAKT_MS);
    while (n-- > 0) sim_schritt();
}

int befehl(uint8_t b, int32_t arg)
{
    uint8_t nutz[8];
    int n = S.ant_n;
    s3_senden(RR_BEFEHL, nutz, rr_pack_befehl(b, arg, nutz));
    S.befehl_folge = S.folge;   // HERZ zählt die Folge danach weiter
    for (int i = 0; i < 5 && S.ant_n == n; i++) sim_schritt();   // bei voller Leitung kommt die Antwort einen Takt später
    return S.ant_n == n + 1 && S.ant.auf_typ == RR_BEFEHL && S.ant.auf_folge == S.befehl_folge ? S.ant.ergebnis : -1;
}

int anz_schreiben(uint16_t v, const uint16_t *wort, uint8_t k)
{
    uint8_t nutz[RR_NUTZ_MAX];
    int n = S.ant_n;
    s3_senden(RR_ANZ_SCHREIBEN, nutz, rr_pack_anz_schreiben(v, wort, k, nutz));
    uint8_t f = S.folge;
    for (int i = 0; i < 5 && S.ant_n == n; i++) sim_schritt();
    return S.ant_n == n + 1 && S.ant.auf_typ == RR_ANZ_SCHREIBEN && S.ant.auf_folge == f ? S.ant.ergebnis : -1;
}

int einst(uint16_t s, int32_t wert)
{
    uint8_t nutz[8];
    int n = S.ew_n;
    s3_senden(RR_EINST_SCHREIBEN, nutz, rr_pack_einst_schreiben(s, wert, nutz));
    for (int i = 0; i < 5 && S.ew_n == n; i++) sim_schritt();
    return S.ew_n == n + 1 && S.ew.schluessel == s ? S.ew.ergebnis : -1;
}

bool einst_lesen(uint16_t s)
{
    uint8_t nutz[8];
    int n = S.ew_n;
    s3_senden(RR_EINST_LESEN, nutz, rr_pack_einst_lesen(s, nutz));
    for (int i = 0; i < 5 && S.ew_n == n; i++) sim_schritt();
    return S.ew_n == n + 1 && S.ew.schluessel == s;
}

bool verriegelt(int nr) { return (or_verriegelt >> nr) & 1u; }

int ereignisse(uint8_t art)
{
    int n = 0;
    for (int i = 0; i < S.ev_n; i++) n += S.ev[i].art == art;
    return n;
}
const rr_ereignis_t *letztes(uint8_t art)
{
    for (int i = S.ev_n - 1; i >= 0; i--)
        if (S.ev[i].art == art) return &S.ev[i];
    return NULL;
}
