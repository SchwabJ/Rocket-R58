// Regelkern: Zustände, Füllen, Bezug, Pumpenkonto, Ausgangsstufe. Vorbild: firmware/regel/kern/rk_kern.c.
#include "or_intern.h"

// Grenzen (Fundstellen: rk_kern.c, sofern nicht anders genannt)
#define HEBEL_TAKTE 3             // 30 ms (firmware/regel/hal/hal_messen.c HEBEL_ENTPRELLEN_TAKTE)
#define SONDE_GLEICH 3            // 3 gleiche Ergebnisse im 100-ms-Takt (§6.3)
#define SONDE_ALTER_DS 20         // 2 s ohne bestätigtes Ergebnis = unbekannt (SONDE_ALTER_MS)
#define NASS_SICHER_DS 10         // 1 s ununterbrochen nass: Kessel gilt als voll (wie der Werkswert fuell_nachlauf_ms)
#define BEREIT_BAND 150           // 1,5 K (BEREIT_BAND)
#define DAMPF_BEREIT 300          // Dampf bereit ab Soll - 3 K (ablaeufe())
#define AUFHEIZEN_ZURUECK 500     // 5 K (AUFHEIZEN_ZURUECK)
#define DAMPF_ZURUECK 1000        // 10 K: 20 s Dampf kosten gemessen 3 K
#define VERBINDUNG_DS 10          // RR_VERBINDUNG_WEG_MS
#define STANDBY_OHNE_DS 9000      // RR_STANDBY_OHNE_S3_MS = 15 min
#define START_DS 10                // 1 s: bis dahin haben sich Fühler (0,5 s) und Sonden (0,3 s) gemeldet
#define PUMPE_ZURUECK_S 30        // Freigabe 30 s unter der Grenze (pumpe_konto())
#define EIMER 13                  // Pumpenkonto: 12 Teile des Fensters und der angefangene, deckt also immer das ganze Fenster
// Nachfüllen dauert normal 2 bis 5 s.
#define NACHFUELL_MAX_DS 100      // 10 s je Füllung = doppelte längste normale Nachfüllung
// Füllkonto: bei 15 s ist Schluss. Es beginnt so, dass 10 s bleiben, nach einem Neustart ohne Aufheizen dazwischen 5 s, beim
// dritten Mal nichts. Über beliebig viele Neustarts kommen so höchstens 15 s zusammen.
#define KONTO_MAX_DS 150
// Große Entnahme erst wieder, wenn die Sonde seit dem letzten Füllen 60 s am Stück nass war. Eine flatternde Sonde ist nur Sekunden nass und
// bekäme sonst mit jedem „nass“ neu die ganze Füllzeit. 60 s sind länger als die Werkseinstellung (30 s) und stören zwischen zwei Entnahmen nicht
#define LANGE_NASS_DS 600
#define KONTO_START_DS 50
#define KONTO_OFFEN_DS 100
#define KONTO_ABBAU_DS 40         // sinkt um 0,1 s je 4 s bis zum Startwert, nur über T_FUELL_SICHER
#define STUNDE_MAX_DS 600         // N1: höchstens 60 s Nachfüllen in jeder Stunde, normal sind 2 bis 5 s je Füllung (abgeleitet)
#define STUNDE_TEIL_S 300         // gleitendes Fenster: 12 Teile zu 5 min und der angefangene, wie beim Pumpenkonto
#define T_JA_LANG 9500            // 95 °C: darunter kocht nichts, der Fehlerbereich 100–105 °C ist noch nicht erreicht
#define T_FUELL_SICHER 10700      // 107 °C: über dem Fehlerbereich 100–105 °C. Bei Soll unter 110 °C zählt Soll − 3 K (dampf_heiss())

or_eingang_t or_ein;
or_hal_daten_t or_hd;             // füllt die HAL schon vor or_init(), das sie deshalb stehen lässt
uint8_t or_rahmen_esp, or_rahmen_anz;
OR_NULL uint8_t or_zustand;
uint8_t or_aus, or_aus_n;
uint32_t or_aktiv;
OR_NULL uint32_t or_verriegelt;
static uint32_t verriegelt_n;                     // Kehrwert: Ein gekipptes Bit darf keinen Fehler löschen
uint8_t or_sonde[2];
uint8_t or_hebel;
OR_NULL uint8_t or_bezug;
uint8_t or_bezug_gesperrt, or_haengt;
uint16_t or_bezug_ds, or_shot_ds;
uint8_t or_vorbr_pause;
uint8_t or_fuell_offen;
OR_NULL uint8_t or_fuellt;
OR_NULL uint8_t or_weiter;
uint8_t or_pumpe_pause;
uint8_t or_verbunden;
uint8_t or_start_fertig;
uint8_t or_neustart;
OR_NULL uint8_t or_ende;

static uint16_t t100;                             // letzter 100-ms-Lauf
static uint8_t takte_seit_100;
static uint8_t zehntel;                           // 0..9
static uint8_t start_ds;
static uint8_t reset_ursache;
static uint8_t hebel_letzt, hebel_gleich, hebel_alt;
static uint8_t zustand_vor;                       // Zustand vor dem Bezug
static uint8_t sonde_letzt[2], sonde_gleich[2], sonde_alter[2];
static uint8_t trocken_ds, nass_ds;
static uint8_t marke_gezaehlt;                    // Füllmarke dieses Laufs ist geschrieben
static uint8_t erst;                              // 1 Erstfüllung, 2 große Entnahme im Betrieb: Es gilt fuellzeit_max_s, sonst höchstens 10 s
static uint16_t fuell_ds;                         // offen seit der letzten Bestätigung „nass“
static uint16_t fuell_dauer_ds;                   // dieser Füllvorgang, für das Ereignis
static uint8_t konto_ds;
static uint16_t stunde_ds, stunde_s;              // Nachfüllen im Fenster, Sekunden im angefangenen Teil
static uint16_t stunde_teil[EIMER];               // Nachfüllen je Teil, stunde_ds ist die Summe
static uint8_t stunde_pos;
static uint16_t lange_nass_ds;                    // am Stück nass, ohne zu füllen; bei LANGE_NASS_DS bleibt es bis zum nächsten Füllen stehen
static uint8_t konto_teiler;
static uint8_t gestoppt;                          // Bezug per BEZUG_STOP beendet, der Hebel ist noch oben
static uint8_t gehoert;                           // seit dem Start hat sich der ESP oder das Display gemeldet
static uint16_t verb_ds, anz_ds;                  // Zehntel seit dem letzten Lebenszeichen von ESP und Display
static uint16_t ruhe_s;                           // seit der letzten Bedienung
static uint16_t ohne_bezug_s;                     // seit dem letzten Bezug oder dem Einschalten
static uint8_t eco_schlaf;                        // 1 = von ECO in Standby geschickt, der Hebel weckt; 2 = er war dafür schon oben
static uint16_t ende_takte;
static uint8_t eimer[EIMER], eimer_pos, eimer_s, pumpe_ds;
uint8_t or_beide;
#define BEIDE_MAX_S 120
static uint8_t beide_s, beide_lief, beide_pause;
static OR_NULL uint8_t ablauf;                    // Programmablaufkontrolle
static uint8_t ablauf_ok, ablauf100_ok;

// ------------------------------------------------------------------ Programmablaufkontrolle
// Jeder Abschnitt schiebt eine eigene Zahl in die Kennung. Nur die vollständige Folge in der richtigen Reihenfolge ergibt
// den Sollwert, und nur dann gibt or_wdog_frei() den Watchdog einmal frei.
#define SCHIEBE(a, n) ((uint8_t)((uint8_t)(((a) << 1) | ((a) >> 7)) ^ (n)))
#define ABLAUF_START 0x5Au
#define ABLAUF_SOLL SCHIEBE(SCHIEBE(SCHIEBE(SCHIEBE(ABLAUF_START, 0x11u), 0x23u), 0x35u), 0x47u)
#define PUNKT(n) ablauf = SCHIEBE(ablauf, n)

uint8_t or_wdog_frei(void)
{
    uint8_t ok = ablauf_ok && ablauf100_ok && (takte_seit_100 <= 30 || !OR_WACHT(OR_P_ZEIT));
    ablauf_ok = 0;
    return ok;
}

#define ECO_BEDIENT_S 60          // so lange nach einer Taste oder einem EIN schickt ECO die Maschine nicht weg
#define ENDE_MIN 5                // Takte: Der Lauf mit der Antwort ist sicher vorbei
#define ENDE_MAX 400
uint8_t or_neustart_noetig(void) { return or_neustart; }

// ------------------------------------------------------------------ Kleine Hilfen
uint8_t or_betrieb(void)
{
    return or_zustand == RR_Z_FUELLEN || or_zustand == RR_Z_AUFHEIZEN || or_zustand == RR_Z_BEREIT ||
           or_zustand == RR_Z_BEZUG || or_zustand == RR_Z_ECO;
}

uint8_t or_dampf_soll_an(void) { return OR_W(DAMPF_AN) && or_zustand != RR_Z_ECO; }

int16_t or_soll_kaffee(void)
{
    return or_zustand == RR_Z_ECO ? (int16_t)(OR_W(SOLL_KAFFEE) - OR_W(ECO_ABSENKUNG)) : OR_W(SOLL_KAFFEE);
}

void or_zustand_setzen(uint8_t z)
{
    if (z == or_zustand) return;
    or_ereignis(RR_EV_ZUSTAND, z, or_zustand, 0);
    or_zustand = z;
}

// Jede Änderung an or_verriegelt: Kehrwert nachführen und den schwersten Fehler fürs EEPROM merken (der letzte in or_merk_nr)
static void verriegelt_neu(uint32_t v)
{
    uint8_t i;
    or_verriegelt = v;
    verriegelt_n = ~v;
    or_merk_soll = 0;
    for (i = 1; i < sizeof(or_merk_nr); i++)
        if ((or_verriegelt & OR_BIT32(or_merk_nr[i])) && OR_WACHT(OR_P_MERKEN)) or_merk_soll = i;
}

static void ereignis(uint8_t art, int32_t a) { or_ereignis(art, a, 0, 0); }   // spart Flash

void or_fehler(uint8_t nr, int32_t wert)
{
    uint32_t b = OR_BIT32(nr);
    if (or_verriegelt & b) return;
    verriegelt_neu(or_verriegelt | b);
    or_aktiv |= b;                                // bis der nächste Wächterlauf die Ursache neu beurteilt: kein sofortiges Quittieren
    or_ereignis(RR_EV_FEHLER, nr, 1, wert);
    or_zustand_setzen(RR_Z_FEHLER);               // sofort: Ein Quittieren darf nie in den laufenden Betrieb zurückführen
}

void or_rahmen_gesehen(void)
{
    or_rahmen_esp++;
    if (!or_verbunden) or_anzeige_esp_neu();
    verb_ds = 0;
    gehoert = 1;
    or_verbunden = 1;
}

uint16_t or_pumpe_s(void)
{
    uint8_t i;
    uint16_t s = 0;
    for (i = 0; i < EIMER; i++) s += eimer[i];
    return s;
}

uint8_t or_kessel_kalt(void)
{
    if (!OR_WACHT(OR_P_KALT) && or_t[DAMPF] == RR_T_UNGUELTIG) return 1;
    return (uint16_t)or_t[DAMPF] < OR_T_KALT;     // ohne Vorzeichen ist der ungültige Fühler (0x8000) heiß
}

uint8_t or_tank_leer(void) { return OR_W(WASSERQUELLE) && or_sonde[1] != RR_S_NASS && OR_WACHT(RR_F_WASSERMANGEL); }

// Dampfkessel jetzt über dem Bereich, in dem das Original überfüllt. Kein Merker: Nach Eco, Standby oder „Dampf aus“ heizt er
// neu auf und kommt wieder durch diesen Bereich. Bei tieferem Soll kommt er nie so weit, dann reicht „auf Temperatur“: Sonst erholten
// sich Füllkonto und Marke nie, und F12 käme beim vierten Nachfüllen. Wird das Soll später erhöht, gilt sofort wieder die feste Grenze
static uint8_t dampf_heiss(void) OR_STAPEL
{
    int16_t g = OR_W(SOLL_DAMPF) - DAMPF_BEREIT;
    if (g > T_FUELL_SICHER) g = T_FUELL_SICHER;
    return OR_W(DAMPF_AN) && or_t[DAMPF] != RR_T_UNGUELTIG && or_t[DAMPF] >= g;
}

static uint8_t konto_nach_marke(void)
{
    if (!OR_WACHT(OR_P_MARKE)) return KONTO_START_DS;
    if (or_marke_soll == OR_M_OFFEN2) return KONTO_MAX_DS;
    return or_marke_soll == OR_M_OFFEN1 ? KONTO_OFFEN_DS : KONTO_START_DS;
}

static void stunde_leeren(void)
{
    uint8_t i;
    for (i = 0; i < EIMER; i++) stunde_teil[i] = 0;
    stunde_ds = stunde_s = 0;
    stunde_pos = 0;
}

// ------------------------------------------------------------------ Start
void or_init(uint8_t ursache)
{
    uint8_t i;
    or_zustand = RR_Z_START;
    or_aus = 0;
    or_aus_n = 0xFF;
    or_aktiv = or_verriegelt = 0;
    verriegelt_n = 0xFFFFFFFFUL;
    or_sonde[0] = RR_S_UNBEKANNT;
    or_sonde[1] = RR_S_AUS;
    or_hebel = hebel_letzt = hebel_alt = 1;       // gilt als oben: Ein Bezug braucht erst „unten“, dann „oben“
    hebel_gleich = 0;
    or_bezug = or_bezug_gesperrt = or_haengt = or_vorbr_pause = 0;
    or_bezug_ds = or_shot_ds = 0;
    or_fuellt = or_fuell_offen = or_pumpe_pause = or_weiter = 0;
    or_verbunden = or_start_fertig = or_neustart = or_ende = 0;
    ende_takte = 0;
    eco_schlaf = 0;
    or_rahmen_esp = or_rahmen_anz = 0;
    t100 = 0;
    takte_seit_100 = 0;
    zehntel = start_ds = 0;
    or_beide = beide_s = beide_lief = beide_pause = 0;
    reset_ursache = ursache;
    zustand_vor = RR_Z_AUFHEIZEN;
    for (i = 0; i < 2; i++) sonde_letzt[i] = sonde_gleich[i] = 0, sonde_alter[i] = 255;
    trocken_ds = nass_ds = marke_gezaehlt = erst = 0;
    fuell_ds = fuell_dauer_ds = 0;
    konto_ds = konto_teiler = 0;
    lange_nass_ds = 0;
    stunde_leeren();
    gestoppt = 0;
    verb_ds = anz_ds = 0;
    gehoert = 0;
    ruhe_s = ohne_bezug_s = 0;
    for (i = 0; i < EIMER; i++) eimer[i] = 0;
    eimer_pos = eimer_s = pumpe_ds = 0;
    ablauf = ablauf_ok = 0;
    ablauf100_ok = 1;                             // bis zum ersten 100-ms-Lauf; bleibt er aus, sperrt takte_seit_100
    or_protokoll_init(ursache);
    or_regler_init();
    or_waechter_init();
    or_service_init(ursache);
    or_einst_init();                              // kann F22 melden, braucht das Ereignisprotokoll
    konto_ds = konto_nach_marke();
    if (or_merk_soll) {                           // stand vor dem Aus an und ist nicht quittiert
        i = or_merk_nr[or_merk_soll];
        // Klebendes SSR: quittierbar nur nach Netz-Aus/Ein, nicht nach einem anderen Neustart
        if (i >= RR_F_SSR_KLEBT_KAFFEE && ursache != 1 && OR_WACHT(OR_P_NETZAUS)) or_klebt[i - RR_F_SSR_KLEBT_KAFFEE] = 1;
        or_fehler(i, 0);
    }
    // F12 vor dem Aus nicht beantwortet, oder ein „Ja“ mitten im Füllen unterbrochen: Die Frage kommt wieder, auch bei nasser Sonde
    if (or_marke_soll == OR_M_OFFEN2 && OR_W(DAMPF_AN) && OR_WACHT(OR_P_MARKE)) or_fehler(RR_F_FUELLZEIT, 0);
    if ((ursache == 3 || ursache == 5) && OR_WACHT(RR_F_NEUSTART)) or_fehler(RR_F_NEUSTART, ursache);
    or_anzeige_init();                            // zuletzt: zeigt den Zustand nach dem Start
}

static void betrieb_starten(void)
{
    ruhe_s = ohne_bezug_s = 0;
    or_probe = or_t[KAFFEE] < OR_T_PROBE && OR_WACHT(OR_P_TAUSCH);
    or_zustand_setzen(OR_W(DAMPF_AN) && or_sonde[0] != RR_S_NASS ? RR_Z_FUELLEN : RR_Z_AUFHEIZEN);
}

// ------------------------------------------------------------------ Eingänge
static void hebel_10ms(void)
{
    uint8_t h = or_ein.hebel ? 1 : 0;
    if (h != hebel_letzt) {
        hebel_letzt = h;
        hebel_gleich = 0;
    }
    if (hebel_gleich < HEBEL_TAKTE) hebel_gleich++;
    if (hebel_gleich >= HEBEL_TAKTE) or_hebel = h;
}

static void sonden_100ms(void)
{
    uint8_t s, r;
    for (s = 0; s < 2; s++) {
        r = or_ein.sonde[s];
        if (r != RR_S_NASS && r != RR_S_TROCKEN) r = RR_S_UNBEKANNT;
        if (r != sonde_letzt[s]) {
            sonde_letzt[s] = r;
            sonde_gleich[s] = 0;
        }
        if (sonde_gleich[s] < SONDE_GLEICH) sonde_gleich[s]++;
        if (sonde_alter[s] < 255) sonde_alter[s]++;
        if (sonde_gleich[s] >= SONDE_GLEICH && r != RR_S_UNBEKANNT) {
            or_sonde[s] = r;
            sonde_alter[s] = 0;
        }
        if (sonde_alter[s] > SONDE_ALTER_DS) or_sonde[s] = RR_S_UNBEKANNT;
        if (s && OR_W(WASSERQUELLE) == 0) or_sonde[1] = RR_S_AUS;   // trotzdem mitgelesen: Beim Umstellen steht der Stand sofort fest
    }
    if (or_sonde[0] == RR_S_NASS) {
        trocken_ds = 0;
        if (nass_ds < 255) nass_ds++;
    } else if (or_sonde[0] == RR_S_TROCKEN) {
        nass_ds = 0;
        if (trocken_ds < 255) trocken_ds++;
    } else trocken_ds = nass_ds = 0;
}

// ------------------------------------------------------------------ Bezug
static void bezug_beenden(void)
{
    or_bezug = or_vorbr_pause = 0;
    ohne_bezug_s = 0;
    ereignis(RR_EV_BEZUG_ENDE, or_shot_ds);
    if (or_zustand == RR_Z_BEZUG) or_zustand_setzen(zustand_vor);
}

static void bezug_10ms(void)
{
    if (or_hebel && !hebel_alt && or_betrieb()) {
        or_bezug = 1;
        or_bezug_gesperrt = 0;
        or_bezug_ds = or_shot_ds = 0;
        ruhe_s = 0;
        ereignis(RR_EV_BEZUG_START, 0);
        zustand_vor = or_zustand == RR_Z_ECO ? RR_Z_AUFHEIZEN : or_zustand;
        or_zustand_setzen(RR_Z_BEZUG);
    }
    // Nach ECO weckt der Hebel, hoch und wieder herunter, wie in der Betriebsanleitung (2020 v7, S. 29). Kaffee gibt es dabei nicht
    if (or_zustand != RR_Z_STANDBY || or_ende) eco_schlaf = 0;
    else if (eco_schlaf) {
        if (or_hebel && !hebel_alt) eco_schlaf = 2;
        else if (!or_hebel && eco_schlaf == 2) (void)or_befehl(RR_B_EIN, 0);
    }
    if (!or_hebel) {
        if (or_bezug) bezug_beenden();
        or_bezug_gesperrt = gestoppt = 0;
    } else if (or_bezug && !or_betrieb()) {       // Standby oder Fehler im Bezug
        bezug_beenden();
        or_bezug_gesperrt = 1;
    }
    hebel_alt = or_hebel;
    // Hebel oben ohne laufenden Bezug, obwohl die Maschine an ist: war schon beim Start oben oder Höchstdauer erreicht. Nach
    // BEZUG_STOP ist das gewollt und erst ein Hinweis, wenn er so lange oben bleibt, wie ein Bezug höchstens dauert.
    or_haengt = or_hebel && !or_bezug && or_betrieb() && (!gestoppt || ruhe_s >= (uint16_t)OR_W(BEZUG_MAX_S));
}

static void bezug_100ms(void)
{
    uint16_t t;
    if (!or_bezug) return;
    ruhe_s = 0;
    if (or_bezug_gesperrt) return;                // nur im Prüfstand mit abgeschaltetem OR_P_STOP
    or_vorbr_pause = 0;
    or_shot_ds++;
    if (OR_W(VORBRUEHEN_AN) && or_bezug_ds < 200) {   // höchstens 8 s Pumpe und 10 s Pause
        t = or_bezug_ds * 100 - (uint16_t)OR_W(VORBRUEHEN_MS);
        or_vorbr_pause = t < (uint16_t)OR_W(VORBRUEHEN_PAUSE);   // davor läuft t über und ist groß
        if (or_vorbr_pause || (int16_t)t < 0) or_shot_ds = 0;    // der Shot beginnt mit der Pumpe nach der Pause
    }
    or_bezug_ds++;
    if (or_bezug_ds > (uint16_t)(OR_W(BEZUG_MAX_S) * 10) && OR_WACHT(OR_P_HEBEL)) {
        bezug_beenden();                          // Pumpe aus, bis der Hebel unten war; sonst hielte der Zustand BEZUG
        or_bezug_gesperrt = 1;                    // Auto-Standby und die 15-Minuten-Regel für immer auf
    }
}

// ------------------------------------------------------------------ Pumpenkonto (Schonung)
static void pumpe_100ms(void)
{
    if (!(or_aus & OR_A_PUMPE)) return;
    if (++pumpe_ds >= 10) {
        pumpe_ds = 0;
        eimer[eimer_pos]++;
    }
}

static void pumpe_1s(void)
{
    uint16_t s, g;
    if (++eimer_s >= (uint8_t)(OR_W(PUMPE_FENSTER_S) / (EIMER - 1))) {
        eimer_s = 0;
        if (++eimer_pos >= EIMER) eimer_pos = 0;
        eimer[eimer_pos] = 0;
    }
    s = or_pumpe_s();
    // Höchstens zwei Drittel des Fensters wie ab Werk: Sonst ließe sich die Schonung mit einem langen Höchstlauf abschalten
    g = (uint16_t)OR_W(PUMPE_FENSTER_S) / 3 * 2;
    if (g > (uint16_t)OR_W(PUMPE_MAX_LAUF_S)) g = (uint16_t)OR_W(PUMPE_MAX_LAUF_S);
    if (s >= g) or_pumpe_pause = OR_WACHT(RR_F_PUMPE_PAUSE);
    else if (s + PUMPE_ZURUECK_S < g) or_pumpe_pause = 0;
}

// ------------------------------------------------------------------ Kesselfüllung
static void fuellen_beenden(void)
{
    if (or_fuellt) ereignis(RR_EV_FUELLEN, (int32_t)fuell_dauer_ds * 100);
    or_fuellt = 0;
    or_fuell_offen = 0;
}

static void fuellzeit_fehler(int32_t ms)
{
    or_marke_soll = OR_M_OFFEN2;                  // auch nach Aus und Ein keine neue Füllzeit
    or_fehler(RR_F_FUELLZEIT, ms);
    fuellen_beenden();
}

static void fuellen_100ms(void)
{
    uint16_t max;
    or_fuell_offen = 0;
    if (lange_nass_ds < LANGE_NASS_DS) {
        if (or_sonde[0] == RR_S_NASS && !or_fuellt) lange_nass_ds++;
        else lange_nass_ds = 0;
    }
    // Kessel sicher voll: Füllzeit zurück. Die Marke erst, wenn der Kessel auch auf Temperatur und das Konto abgebaut ist, denn
    // der Fehler tritt beim Aufheizen auf. „Leer“ endet mit dem ersten „nass“.
    if (nass_ds >= NASS_SICHER_DS && !or_fuellt) {
        fuell_ds = 0;
        if (erst || or_weiter) {
            erst = or_weiter = 0;
            or_marke_soll = OR_M_OFFEN1;          // nach einem „Ja“ stand sie auf OFFEN2
        }
        if (or_marke_soll == OR_M_LEER || (dampf_heiss() && konto_ds <= KONTO_START_DS)) {
            marke_gezaehlt = 0;
            or_marke_soll = OR_M_VOLL;
        }
    }
    if (konto_ds > KONTO_START_DS && dampf_heiss() && ++konto_teiler >= KONTO_ABBAU_DS) {
        konto_teiler = 0;
        konto_ds--;
    }
    if (!OR_W(DAMPF_AN) || !(or_betrieb() || (or_service_soll() & OR_A_EV_C)) || or_verriegelt) {
        if (erst == 2) erst = 0;                  // Pause mitten in der Entnahme: Er heizt neu auf
        fuellen_beenden();
        return;
    }
    if (!or_fuellt) {
        if (or_sonde[0] != RR_S_TROCKEN || (uint16_t)trocken_ds * 100u < (uint16_t)OR_W(FUELL_VERZ_MS)) return;
        if (!marke_gezaehlt) {
            // Zweimal begonnen, ohne dass die Sonde je nass meldete (Aus/Ein mitten im Füllen): nicht noch einmal
            if (or_marke_soll == OR_M_OFFEN2 && !or_weiter && OR_WACHT(OR_P_MARKE)) {
                fuellzeit_fehler(0);
                return;
            }
            // Ja am Display: unter 95 °C die ganze Füllzeit. Darüber kann die Sonde lügen, da sind es je Ja 10 s. Das Füllen kühlt den Kessel: Nach
            // dem ersten Ja ist er oft unter 95 °C, dann gibt jedes weitere Ja die ganze Füllzeit. Jedes Ja drückt ein Mensch, der davorsteht
            erst = or_weiter ? (uint16_t)or_t[DAMPF] < T_JA_LANG : or_marke_soll == OR_M_LEER && or_kessel_kalt();
            // Er war voll und ist heiß: eine große Entnahme (Servicehahn, Heißwasser). Beim Aufheizen bleiben es 10 s, ebenso bei Dampf-Soll
            // unter 110 °C: Dort steht er dauernd nahe an 100 bis 105 °C, wo die Sonde lügen kann
            if (or_marke_soll == OR_M_VOLL && lange_nass_ds >= LANGE_NASS_DS && or_t[DAMPF] >= T_FUELL_SICHER && OR_W(SOLL_DAMPF) >= 11000) erst = 2;
            if (!OR_WACHT(OR_P_KURZ)) erst = 1;
            or_marke_soll = or_weiter || or_marke_soll == OR_M_OFFEN1 ? OR_M_OFFEN2 : OR_M_OFFEN1;
            or_weiter = 0;
            marke_gezaehlt = 1;
        }
        or_fuellt = 1;
        fuell_dauer_ds = 0;
        lange_nass_ds = 0;
    }
    if (or_sonde[0] == RR_S_NASS && (uint16_t)nass_ds * 100u >= (uint16_t)OR_W(FUELL_NACHLAUF_MS)) {
        fuellen_beenden();
        return;
    }
    // Ventil nur mit gültiger Sonde, nie im Bezug, nie ohne Wasser und erst, wenn die Marke im EEPROM steht
    if (or_sonde[0] == RR_S_UNBEKANNT || or_bezug || or_pumpe_pause || or_tank_leer() ||
        or_marke_ist != or_marke_soll)
        return;
    or_fuell_offen = 1;
    fuell_ds++;
    fuell_dauer_ds++;
    max = (uint16_t)(OR_W(FUELLZEIT_MAX_S) * 10);
    if (erst != 1) {
        stunde_ds++;
        stunde_teil[stunde_pos]++;
    }
    if (!erst) {
        if (max > NACHFUELL_MAX_DS) max = NACHFUELL_MAX_DS;
        konto_ds++;
    }
    if (fuell_ds > max && OR_WACHT(RR_F_FUELLZEIT)) fuellzeit_fehler((int32_t)fuell_ds * 100);
    else if (stunde_ds > STUNDE_MAX_DS && OR_WACHT(OR_P_STUNDE)) fuellzeit_fehler((int32_t)STUNDE_MAX_DS * 100);
    else if (konto_ds > KONTO_MAX_DS) {
        konto_ds = KONTO_MAX_DS;
        if (OR_WACHT(OR_P_KONTO) && OR_WACHT(RR_F_FUELLZEIT)) fuellzeit_fehler((int32_t)KONTO_MAX_DS * 100);
    }
}

// ------------------------------------------------------------------ Zustände (alle 100 ms)
static void ablaeufe_100ms(void)
{
    uint16_t sb;
    if (verb_ds < 0xFFFF) verb_ds++;
    if (verb_ds > VERBINDUNG_DS) or_verbunden = 0;
    if (anz_ds < 0xFFFF) anz_ds++;
    if (or_anzeige_lebt) {
        anz_ds = 0;
        gehoert = 1;
    }
    if (start_ds < START_DS && ++start_ds >= START_DS) or_start_fertig = 1;
    if (or_verriegelt) return;                    // Zustand FEHLER, alles aus (or_fehler())
    // Bedienbar ist die Maschine über ESP oder Display. Wer nie zu hören war, ist nicht ausgefallen
    if (or_betrieb() && or_zustand != RR_Z_BEZUG && gehoert && verb_ds >= STANDBY_OHNE_DS && anz_ds >= STANDBY_OHNE_DS) {
        or_zustand_setzen(RR_Z_STANDBY);
        return;
    }
    switch (or_zustand) {
    case RR_Z_START:
        if (!or_start_fertig) break;
        // Nur nach Netz-Ein startet die Maschine von selbst (Verhalten wie der Schalter am Original)
        if (reset_ursache == 1 && OR_W(KENNLINIE_BELEGT) == 1) betrieb_starten();
        else or_zustand_setzen(RR_Z_STANDBY);
        break;
    case RR_Z_FUELLEN:
        if ((or_sonde[0] == RR_S_NASS && !or_fuellt) || !OR_W(DAMPF_AN)) or_zustand_setzen(RR_Z_AUFHEIZEN);
        break;
    case RR_Z_AUFHEIZEN:
    case RR_Z_BEREIT:
        if (or_t[KAFFEE] != RR_T_UNGUELTIG) {
            int16_t d = (int16_t)(or_t[KAFFEE] - OR_W(SOLL_KAFFEE));
            int16_t kalt = !OR_W(DAMPF_AN) ? 0 : or_t[DAMPF] == RR_T_UNGUELTIG ? DAMPF_ZURUECK : OR_W(SOLL_DAMPF) - or_t[DAMPF];
            if (d < 0) d = (int16_t)-d;
            if (d > AUFHEIZEN_ZURUECK || kalt > DAMPF_ZURUECK) d = RR_Z_AUFHEIZEN;   // auch zu heiß, wenn das Soll sank, und Dampfkessel eben erst eingeschaltet
            else if (d <= BEREIT_BAND && kalt <= DAMPF_BEREIT) d = RR_Z_BEREIT;
            else break;
            if (or_zustand != (uint8_t)d) or_zustand_setzen((uint8_t)d);
        }
        break;
    case RR_Z_FEHLER:
        or_zustand_setzen(RR_Z_STANDBY);          // alles quittiert; die Maschine geht nie von selbst wieder an
        break;
    default:
        break;
    }
    // ECO wie in der Betriebsanleitung (2020 v7, S. 27): so lange nach dem letzten Bezug in Standby. Nie, während jemand bedient
    if (OR_W(ECO_AN) && ohne_bezug_s >= (uint16_t)(OR_W(ECO_NACH_MIN) * 60) && ruhe_s >= ECO_BEDIENT_S && or_betrieb() &&
        or_zustand != RR_Z_BEZUG) {
        or_zustand_setzen(RR_Z_STANDBY);
        eco_schlaf = 1;
        return;
    }
    sb = (uint16_t)OR_W(AUTO_STANDBY_MIN) * 60u;
    if (sb && ruhe_s >= sb && or_betrieb() && or_zustand != RR_Z_BEZUG)   // auch FUELLEN: bei leerem Tank endet es nie
        or_zustand_setzen(RR_Z_STANDBY);
}

static void lauf_100ms(void)
{
    uint8_t a = ABLAUF_START;
    or_fuehler_100ms();
    sonden_100ms();
    a = SCHIEBE(a, 0x11u);
    if (++zehntel >= 10) {
        zehntel = 0;
        if (ruhe_s < 0xFFFF) ruhe_s++;
        if (ohne_bezug_s < 0xFFFF) ohne_bezug_s++;
        if (++stunde_s >= STUNDE_TEIL_S) {
            stunde_s = 0;
            if (++stunde_pos >= EIMER) stunde_pos = 0;
            stunde_ds -= stunde_teil[stunde_pos];
            stunde_teil[stunde_pos] = 0;
        }
        pumpe_1s();
        or_waechter_1s(KAFFEE);
        // Zeitgrenze für beide Heizungen zugleich, gezählt am Ausgang: 120 s, dann 60 s Pause. Kurze Lücken setzen sie nicht zurück
        if (beide_lief) {
            if (++beide_s >= BEIDE_MAX_S) beide_pause = 1;
        } else if (beide_s > 1) beide_s -= 2;
        else beide_s = beide_pause = 0;
        beide_lief = 0;
    }
    if (zehntel == 3) or_waechter_1s(DAMPF);
    if (zehntel == 6) or_waechter_crc();
    pumpe_100ms();
    or_waechter_100ms();
    a = SCHIEBE(a, 0x23u);
    ablaeufe_100ms();
    or_service_100ms();
    bezug_100ms();
    fuellen_100ms();
    a = SCHIEBE(a, 0x35u);
    or_regler_100ms();
    or_ee_100ms();
    a = SCHIEBE(a, 0x47u);
    ablauf100_ok = a == ABLAUF_SOLL;
}

// ------------------------------------------------------------------ Ausgangsstufe
// Letzte Instanz vor den Pins, unabhängig vom Ablauf darüber.
static uint8_t ausgang_10ms(void)
{
    uint8_t a;
    // Beide Heizungen zugleich nur mit eingestellter Summe über 100 %, in Bezug und Bereit, ohne Fehler, ohne Kontrollpause oder Kontrollpuls und innerhalb der Zeitgrenze.
    // Hier entschieden und unten durchgesetzt, gleich was der Regler verlangt
    or_beide = (or_zustand == RR_Z_BEZUG || or_zustand == RR_Z_BEREIT) && !beide_pause && !or_aktiv &&
               !or_ausgesetzt[0] && !or_ausgesetzt[1] && !or_puls && OR_W(HEIZ_SUMME) > 100;
    a = or_fenster_10ms();
#ifdef OR_PRUEFSTAND
    if (or_test_beide) a |= OR_A_SSR_KAFFEE | OR_A_SSR_DAMPF;   // Prüfstand: falscher Regler
#endif
    uint8_t einlass = OR_W(WASSERQUELLE) ? OR_A_EV_TAN : OR_A_EV_R;
    uint8_t dienst = or_service_soll();
    if ((or_bezug && !or_bezug_gesperrt && !or_vorbr_pause) || (dienst & (OR_A_PUMPE | OR_A_EV_C)) == OR_A_PUMPE) a |= (uint8_t)(OR_A_PUMPE | einlass);
    else if (or_fuell_offen) a |= (uint8_t)(OR_A_PUMPE | OR_A_EV_C | einlass);
    if (or_pumpe_pause || or_tank_leer()) a &= OR_A_SSR_KAFFEE | OR_A_SSR_DAMPF;
#ifdef OR_PRUEFSTAND
    if (or_test_einlass) a &= (uint8_t)~einlass;          // Prüfstand: Einlass geht verloren
#endif
    // Pumpe nur mit offenem Einlass, Füllventil nur mit Pumpe
    if (OR_WACHT(OR_P_EINLASS) && !(a & (OR_A_EV_R | OR_A_EV_TAN))) a &= (uint8_t)~OR_A_PUMPE;
    if (!(a & OR_A_PUMPE)) a &= (uint8_t)~(OR_A_EV_C | OR_A_EV_R | OR_A_EV_TAN);
    if (or_sonde[0] != RR_S_NASS) a &= (uint8_t)~OR_A_SSR_DAMPF;
    if ((a & OR_A_SSR_KAFFEE) && !or_beide) a &= (uint8_t)~OR_A_SSR_DAMPF;        // nie beide Heizungen ohne Freigabe
    if (or_ring_offen() && !or_bezug) a &= (uint8_t)~(OR_A_SSR_KAFFEE | OR_A_SSR_DAMPF);   // Ruhe für das EEPROM
    if (or_zustand == RR_Z_SERVICE) a &= dienst;                         // nur, was der Service gerade erlaubt
    else if (OR_W(KENNLINIE_BELEGT) != 1 && OR_WACHT(OR_P_EINRICHT)) a = 0;   // Einrichtung offen: weder heizen noch füllen
    // Alles aus: verriegelter Fehler, kein Betrieb, stehende Zeit (100-ms-Lauf bleibt aus), verfälschter Ausgang im RAM, Roh-Modus am Display
    if (or_verriegelt || !(or_betrieb() || or_zustand == RR_Z_SERVICE) || (takte_seit_100 > 30 && OR_WACHT(OR_P_ZEIT)) || (uint8_t)~or_aus_n != or_aus ||
        (OR_ROH_AN && OR_WACHT(OR_P_ROH))) a = 0;
    if ((a & OR_A_SSR_KAFFEE) && (a & OR_A_SSR_DAMPF)) beide_lief = 1;
    // Erst jetzt die Status-LED, sie ist keine Last. Muster: rr_protokoll.h › RR_LED_*
    if (or_led && !((uint8_t)((uint16_t)or_ein.jetzt_ms >> 8) & (uint8_t)(or_led - 1))) a |= OR_A_LAMPE;
    return a;
}

// NEUSTART und BOOTLOADER: erst speichern, die Seite ans Display und die Antwort zum ESP bringen, spätestens nach 4 s geht es los
static void ende_10ms(void)
{
    if (!or_ende || OR_ROH_AN || or_neustart) return;
    if (++ende_takte < ENDE_MIN) return;
    if ((or_einst_fertig() && or_anzeige_fertig() && or_protokoll_leer()) || ende_takte >= ENDE_MAX) or_neustart = or_ende;
}

uint8_t or_takt(void)
{
    uint16_t jetzt = (uint16_t)or_ein.jetzt_ms;
    uint8_t heil = ((uint8_t)~or_aus_n == or_aus || !OR_WACHT(OR_P_AUSGANG)) && (or_verriegelt == ~verriegelt_n || !OR_WACHT(OR_P_KIPP));
    ablauf = ABLAUF_START;
    hebel_10ms();
    or_fuehler_10ms();
    PUNKT(0x11u);
    if (or_zustand == RR_Z_START && start_ds == 0 && takte_seit_100 == 0) t100 = (uint16_t)(jetzt - 50);   // versetzt zu STATUS
    if ((uint16_t)(jetzt - t100) > 1000) t100 = (uint16_t)(jetzt - 100);   // langer Stillstand: nicht nachholen
    if (takte_seit_100 < 255) takte_seit_100++;
    if ((uint16_t)(jetzt - t100) >= 100) {
        t100 += 100;
        takte_seit_100 = 0;
        lauf_100ms();
    }
    // Vor der Ausgangsstufe, damit eine Taste (Standby) noch in diesem Takt abschaltet
    if (takte_seit_100 && !or_protokoll_sendet()) or_anzeige_takt();
#ifdef OR_PRUEFSTAND
    if (!or_test_sprung)                          // Prüfstand: Programmablauf überspringt diesen Abschnitt
#endif
    {
        bezug_10ms();
        or_service_10ms();
        PUNKT(0x23u);
    }
    or_aus = ausgang_10ms();
    or_aus_n = (uint8_t)~or_aus;
    PUNKT(0x35u);
    if (takte_seit_100) or_protokoll_takt();      // nie im Takt des 100-ms-Laufs: hält den längsten Takt kurz
    ende_10ms();
    PUNKT(0x47u);
    ablauf_ok = heil && (ablauf == ABLAUF_SOLL || !OR_WACHT(OR_P_ABLAUF));
    return or_aus;
}

// ------------------------------------------------------------------ Befehle
// nr = 0: alle, deren Ursache weg ist. Ein Bit wandert mit, statt je Fehler 32 Bit zu schieben (spart 200 Byte)
static uint8_t quittieren(int32_t nr) OR_STAPEL
{
    uint32_t b = 1, ursache = or_aktiv;
    uint8_t i, e = RR_OK;
    if (OR_WACHT(OR_P_LIVE)) ursache |= or_ursachen();
    if ((uint32_t)nr >= RR_F_ANZAHL) return RR_OK;
    for (i = 1; i < RR_F_ANZAHL; i++) {
        b <<= 1;
        if (((uint8_t)nr && (uint8_t)nr != i) || !(or_verriegelt & b)) continue;
        if ((ursache & b) && !(or_weiter && i == RR_F_FUELLZEIT)) {   // or_weiter: Ja am Display, gilt auch heiß
            e = RR_URSACHE_BESTEHT;
            continue;
        }
        ereignis(RR_EV_FEHLER, i);
        verriegelt_neu(or_verriegelt & ~b);
        if (i != RR_F_FUELLZEIT) continue;
        fuell_ds = 0;
        marke_gezaehlt = 0;
        // Nass quittiert: 5 s bis zum Aufheizen. Kalt und trocken: Der Bediener bestätigt einen leeren Kessel, die lange
        // Erstfüllung ist einmal erlaubt. Die Marke bleibt auf „gesperrt“, damit nach Netz-Aus niemand ungefragt weiterfüllt.
        // Sonst (Dampfkessel aus, Sonde ohne Messung) bleibt die Füllsperre stehen.
        or_weiter = 0;
        if (OR_W(DAMPF_AN)) {
            if (or_sonde[0] == RR_S_NASS) or_marke_soll = OR_M_OFFEN1;
            if (or_sonde[0] == RR_S_TROCKEN) or_weiter = 1;   // heiß kommt nur das Ja am Display bis hierher
        }
        konto_ds = or_weiter ? KONTO_START_DS : konto_nach_marke();
        stunde_leeren();
    }
    return e;
}

#define HEIZT_WEITER (OR_BIT32(RR_F_UEBERTEMP_KAFFEE) | OR_BIT32(RR_F_UEBERTEMP_DAMPF) | OR_BIT32(RR_F_SSR_KLEBT_KAFFEE) | OR_BIT32(RR_F_SSR_KLEBT_DAMPF))
// Ein Update hat keine Wächter oder keine Anzeige, und seine Seite überdeckt „Netzstecker ziehen“ (H6)
uint8_t or_update_frei(void)
{
    if (or_zustand != RR_Z_STANDBY && or_zustand != RR_Z_FEHLER) return RR_FALSCHER_ZUSTAND;
    return (or_verriegelt & HEIZT_WEITER) && OR_WACHT(OR_P_LADER) ? RR_FEHLER_AKTIV : RR_OK;
}

uint8_t or_befehl(uint8_t befehl, int32_t arg)
{
    uint8_t z = or_zustand;
    if (or_ende && befehl != RR_B_NEUSTART && befehl != RR_B_BOOTLOADER) return RR_FALSCHER_ZUSTAND;
    if (z == RR_Z_START && befehl != RR_B_ZEIT && befehl != RR_B_STANDBY) return RR_FALSCHER_ZUSTAND;
    switch (befehl) {
    case RR_B_EIN:
        if (or_betrieb()) {
            if (z == RR_Z_ECO) or_zustand_setzen(RR_Z_AUFHEIZEN);
            ruhe_s = 0;
            return RR_OK;
        }
        if (or_verriegelt) return RR_FEHLER_AKTIV;
        if (z == RR_Z_SERVICE) return RR_FALSCHER_ZUSTAND;
        if (OR_W(KENNLINIE_BELEGT) != 1) return RR_KEINE_KENNLINIE;
        betrieb_starten();
        return RR_OK;
    case RR_B_STANDBY:
        if (z == RR_Z_FEHLER) return RR_FEHLER_AKTIV;
        eco_schlaf = 0;                           // von Hand gewählt: jetzt weckt der Hebel nicht mehr
        or_zustand_setzen(RR_Z_STANDBY);
        return RR_OK;
    case RR_B_ECO:
        if (arg) {
            if (z != RR_Z_AUFHEIZEN && z != RR_Z_BEREIT) return RR_FALSCHER_ZUSTAND;
            or_zustand_setzen(RR_Z_ECO);
            return RR_OK;
        }
        if (z != RR_Z_ECO) return RR_FALSCHER_ZUSTAND;
        return or_befehl(RR_B_EIN, 0);            // weckt
    case RR_B_QUITTIEREN: return quittieren(arg);
    case RR_B_ABBRUCH: return RR_OK;              // kein Ablauf, der abzubrechen wäre
    case RR_B_NEUSTART:
        if (or_betrieb() || z == RR_Z_SERVICE) return RR_FALSCHER_ZUSTAND;
        if (or_ende != 2) or_ende = 1;
        return RR_OK;
    case RR_B_BOOTLOADER:
        if (arg != (int32_t)RR_BOOTLOADER_MAGIE || !or_hd.lader) return RR_ABGELEHNT;   // ohne Lader im Chip gäbe es kein Zurück
        z = or_update_frei();
        if (z) return z;
        if (or_ende != 2) or_anzeige_update();
        or_ende = 2;
        return RR_OK;
    case RR_B_SERVICE: return or_service_befehl(arg);
    case RR_B_AUSGANG: return or_service_ausgang(arg);
    case RR_B_WERKSEINSTELLUNG:
        if (arg != (int32_t)RR_WERK_MAGIE) return RR_ABGELEHNT;
        if (or_betrieb() || z == RR_Z_SERVICE) return RR_FALSCHER_ZUSTAND;
        or_einst_werk();
        return RR_OK;
    case RR_B_BEZUG_STOP:
        if (!or_bezug) return RR_FALSCHER_ZUSTAND;
        if (OR_WACHT(OR_P_STOP)) bezug_beenden();   // wie bei der Höchstdauer: Ruhezeit und Standby-Regeln zählen ab jetzt
        or_bezug_gesperrt = gestoppt = 1;         // Pumpe aus, bis der Hebel unten war
        return RR_OK;
    case RR_B_ZEIT: return RR_OK;                 // wie rk_kern.c: angenommen, der Kern braucht die Uhrzeit nicht
    case RR_B_ORTSZEIT: return or_anzeige_zeit(arg);
    case RR_B_ANZEIGE_SEITE: return or_anzeige_seite(arg);
    case RR_B_ANZEIGE_KALENDER: return or_anzeige_kalender(arg);
    case RR_B_ANZEIGE_LICHT: return or_anzeige_licht(arg);
    default: return RR_UNBEKANNT;                 // Spülen, Entkalken, Einrichtung, Waage, Abstimmen
    }
}
