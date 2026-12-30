// Anzeige am Mainboard: spricht mit dem Displaysatz rocket/B_T5 über das Protokoll, das auf der Displayleitung zu hören ist
//. Der Kern ist der Master: Er schreibt Werte (0x82, Antwort „OK“) und fragt Taste und Seite ab (0x83 VP 1000 ×3), jeder Rahmen mit CRC-16/Modbus.
// Er wartet nie: Je Takt geht höchstens ein Rahmen hinaus, und erst, wenn die Antwort auf den vorigen da oder überfällig ist.
// Für den ESP reicht er durch: dessen Werte (nur in der freien Zeit zwischen zwei Abfragen), dessen Tasten und Seiten. Das Display
// bleibt dabei Sache des Kerns: Fehler, Bezug, Standby und die eigenen Einstellseiten gehen immer vor.
// Im Roh-Modus (RR_ANZ_ROH) gehört die Leitung dem ESP: Er bespielt das Display neu, der Kern schweigt und reicht nur Bytes durch.
#define RR_ANZ_REGELN             // rr_anz_vp_erlaubt() und Verwandte: nur in diesem Modul, SDCC legte sie sonst in jedes
#include "or_intern.h"

// Seiten des Satzes
#define S_STANDBY 1
#define S_HAUPT 2
#define S_BEZUG 3
#define S_MENUE 4
#define S_KAFFEE 5
#define S_OHNE_DAMPF 6
#define S_DAMPF 7
#define S_SPRACHE 11
#define S_DATUM 12
#define S_WASSER 13
#define S_FUELLZEIT 54
#define S_FEHLER 60               // 60 + Fehlernummer; 60 selbst = Einrichtung offen (kennlinie_belegt = 0)

// Was noch hinaus muss, wichtigstes zuerst. Ein verlorener Rahmen setzt sein Bit wieder.
#define A_LISTE 0x01u             // VP 1100 ×7: Sprache und alles aus A_EINST. Nach dem Start und nach einer Auswahl
#define A_TASTE 0x02u             // VP 1000 = 0: Taste erledigt
#define A_SEITE 0x04u             // VP 1000 ×3 = 0, Seite, 0: Taste erledigt und neue Seite
#define A_WECHSEL 0x08u           // VP 0084: Seite umschalten
#define A_HELL 0x10u              // VP 0082: Helligkeit
#define A_EINST 0x20u             // VP 1101 ×6: ECO, Kalender, Sollwerte, Dampfkessel, Wassereinlauf
#define A_DATUM 0x40u             // VP 1200 ×5
#define A_WERTE 0x80u             // VP 1010 ×15
#define A_ABFRAGE 0u              // VP lese_vp ×3 lesen
#define A_ESP 0xFFu               // Stück aus RR_ANZ_SCHREIBEN. Kein Bit in „offen“: immer das Letzte
#define A_START (A_LISTE | A_EINST | A_SEITE | A_WECHSEL | A_HELL | A_WERTE)

#define ESP_STUECK 16             // Worte je Rahmen, füllt TX_MAX
#define ESP_VERSUCHE 3            // danach verworfen: Das Display ist weg oder kommt neu, und der ESP schreibt ohnehin alles neu
#define ABFRAGE_TAKTE 10          // alle 100 ms nach Tasten fragen, alle 200 ms Werte (Rocket: 5 Zyklen/s)
#define ANTWORT_TAKTE 10          // 100 ms ohne Antwort: Rahmen verloren
#define SUCH_TAKTE 50             // ohne Display alle 500 ms ein Versuch
#define VERLOREN_MAX 8            // so viele Rahmen in Folge ohne Antwort: Display weg
#define RUHE_S 60                 // Menüs fallen nach 60 s ohne Taste zurück
#define NACH_BEZUG_S 5            // Shot-Timer bleibt nach dem Bezug stehen (Marke 15:52)
#define VP_TASTE 0x1000
#define VP_SPRACHE 0x1100         // Auswahl auf Seite 11 und 13: schreibt das Display selbst
#define VP_WASSER 0x1106          // 0 = Behälter, 1 = Wassernetz: umgekehrt wie die Einstellung
#define SOLL_MIN 40               // °C, beide Kessel, wie im Displaysatz. Heißes Wasser für Tee
#define KAFFEE_MAX 100
#define DAMPF_MAX 126             // wie OR_SOLL_DAMPF_MAX: mehr nimmt der Kern nicht an
#define HINWEISE (OR_BIT32(RR_F_WASSERMANGEL) | OR_BIT32(RR_F_PUMPE_PAUSE))   // melden sich, ohne abzuschalten
#define KLEBT (OR_BIT32(RR_F_SSR_KLEBT_KAFFEE) | OR_BIT32(RR_F_SSR_KLEBT_DAMPF))
#define ZEIT_AB 1767225600L       // 01.01.2026: alles davor ist keine Uhrzeit

#define RX_MAX 16                 // längste erwartete Antwort: 15 Byte
#define TX_MAX (3 + 1 + 2 + 2 * ESP_STUECK + 2)   // längster Rahmen
#define TX_PUFFER 255             // im Roh-Modus: Mehr als zwei volle RR_ANZ_ROH kommen in einem Takt nicht an

OR_NULL uint8_t or_anzeige_lebt;
uint16_t or_anzeige_weg;
uint8_t or_uhr_ok;
uint8_t or_meld_seite;
uint16_t or_meld_taste;
uint8_t or_anzeige_einst;

OR_NULL uint8_t or_anz_rx_n;
uint8_t or_anz_rx[256], or_anz_rx_l;   // im Roh-Modus ein Ring (Index 8 Bit), or_protokoll.c holt hier ab
#define rx or_anz_rx
#define rx_n or_anz_rx_n
#define rx_l or_anz_rx_l
static OR_NULL uint8_t tx_n;
static uint8_t tx[TX_PUFFER], tx_l;
static OR_NULL uint8_t offen;             // A_*
static uint8_t laeuft;            // Auftrag, dessen Antwort aussteht
static uint8_t wartet;            // Takte seit dem Senden + 1, 0 = nichts unterwegs
static uint8_t antwort;           // 1 = die passende Antwort ist da
static uint8_t verloren;
static uint8_t abfrage;           // Takte bis zur nächsten Abfrage
static uint8_t werte_dran;
static uint16_t gelesen_taste;
static uint8_t gelesen_seite;
static uint16_t lese_vp;          // VP_TASTE, oder die Auswahl der eben verlassenen Seite
static OR_NULL uint8_t seite;             // laut Display bzw. zuletzt befohlen
static OR_NULL uint8_t soll_alt;          // Seite, die zum Zustand gehört
static uint8_t herkunft;          // wohin „Zurück“ von den Sollwerten führt
static uint8_t ziel;              // zuletzt gewählter Sollwert, S_KAFFEE oder S_DAMPF: dorthin geht es, sobald der Dampfkessel an ist
static uint16_t ruhe;             // Sekunden ohne Taste
static uint16_t schoner_s;        // so lange, dann dunkelt die Hauptseite ab (RR_B_ANZEIGE_SCHONER)
static uint8_t schoner_stufe, dunkel;   // Ziel, Stufe jetzt. 0 = hell
static uint8_t tipp, tipp_n;      // letzte Taste + oder − am Sollwert und wie oft sie in Folge kam
static uint8_t nach_bezug;        // Sekunden, die der Shot-Timer noch steht
static uint32_t gesehen;          // ausgeblendete Hinweise
static uint8_t fahrenheit;
static uint8_t heizt;
static uint8_t hell_betrieb, hell_standby;   // Helligkeit 1 bis 63
uint8_t or_led;
static int16_t anzeige_t[2];      // gezeigte Temperatur in ganzen °C, RR_T_UNGUELTIG = keine
static uint8_t wasser_alt;        // zuletzt gesendete Wasserquelle, 0xFF = nicht angekommen
static uint16_t t_sek;
// Uhr: Tag, Monat, Jahr (ohne 2000), Stunde, Minute. Dieselbe Reihenfolge wie VP 1200 ff.
uint8_t or_uhr[6];                // Tag, Monat, Jahr, Stunde, Minute, Sekunde
static uint8_t stell[5];          // Bearbeitung auf den Seiten 12 bis 17
static const uint8_t stell_min[5] = {1, 1, 0, 0, 0};
const uint8_t or_uhr_max[6] = {31, 12, 99, 23, 59, 59};

// Durchreichen
static uint16_t esp_vp;
static uint8_t esp_w[2 * RR_ANZ_WORTE];   // Worte in der Bytefolge des Displays
static uint8_t esp_n, esp_pos;    // Worte im Puffer (0 = frei), davon schon geschrieben
static uint8_t esp_versuch;
static uint16_t esp_taste;        // wartet auf RR_ANZEIGE, 0 = keine
static uint8_t esp_taste_seite;
static uint8_t esp_seite_frei;    // seit dem letzten RR_B_ANZEIGE_SEITE wurde das Display wieder gefragt
static uint8_t gemeldet_da, gemeldet_seite;
static uint8_t kalender;          // Schalter im Menü, kommt vom ESP

// ------------------------------------------------------------------ Rahmen
static uint16_t tx_crc;
static void crc_modbus(uint8_t b)
{
    uint8_t i;
    tx_crc ^= b;
    for (i = 8; i; i--) {
        if (tx_crc & 1u) tx_crc = (uint16_t)((tx_crc >> 1) ^ 0xA001u);
        else tx_crc >>= 1;
    }
}
static void a8(uint8_t b)
{
    tx[tx_n++] = b;
    crc_modbus(b);
}
static void a16(uint16_t w)
{
    a8((uint8_t)(w >> 8));
    a8((uint8_t)w);
}
static void rahmen(uint8_t befehl, uint16_t vp)
{
    tx[0] = 0x5A;
    tx[1] = 0xA5;
    tx_n = 3;
    tx_l = 0;
    tx_crc = 0xFFFF;
    a8(befehl);
    a16(vp);
}
// Fast alles ist Schreiben: eigene Funktion statt des Befehls an jeder Stelle (dwin_pruef.py liest die Aufrufe „rahmen(0x82, …“)
static void rahmen_0x82(uint16_t vp) { rahmen(0x82, vp); }
static void rahmen_0x83(uint16_t vp) { rahmen(0x83, vp); }
#define rahmen(befehl, vp) rahmen_##befehl(vp)
static void abschicken(void)
{
    uint16_t c = tx_crc;
    tx[tx_n++] = (uint8_t)c;
    tx[tx_n++] = (uint8_t)(c >> 8);
    tx[2] = (uint8_t)(tx_n - 3);
}

int16_t or_anz_senden(void) { return tx_l < tx_n ? tx[tx_l++] : -1; }

static void empfangen(void)       // vollständiger Rahmen in rx
{
    uint8_t i, n = (uint8_t)(rx[2] + 1);          // Index der CRC
    if (!wartet) return;                          // verspätet: der Auftrag ist schon neu gestellt
    tx_crc = 0xFFFF;                              // frei, solange eine Antwort aussteht
    for (i = 3; i < n; i++) crc_modbus(rx[i]);
    if (rx[n] != (uint8_t)tx_crc || rx[n + 1] != (uint8_t)(tx_crc >> 8)) {
        or_zaehlen(&or_hd.fehler_anzeige);
        return;
    }
    or_rahmen_anz++;
    if (laeuft != A_ABFRAGE) {
        antwort = rx[3] == 0x82 && rx[4] == 0x4F && rx[5] == 0x4B;
        return;
    }
    if (rx[3] != 0x83 || rx[4] != (uint8_t)(lese_vp >> 8) || rx[5] != (uint8_t)lese_vp || rx[6] != 3 || rx[2] != 12) return;
    gelesen_taste = (uint16_t)(((uint16_t)rx[7] << 8) | rx[8]);
    gelesen_seite = rx[9] ? 0xFF : rx[10];
    antwort = 1;
}

void or_anz_empfang(uint8_t b)
{
    if (OR_ROH_AN) {                              // läuft er über, fehlt dem ESP das Ende seiner Antwort
        rx[rx_n] = b;
        if (++rx_n == rx_l) rx_n--;
        return;
    }
    if (rx_n < 2 && b != (rx_n ? 0xA5 : 0x5A)) {
        rx_n = b == 0x5A;
        return;
    }
    if (rx_n == 2 && (b < 5 || b > RX_MAX - 3)) {
        rx_n = 0;
        return;
    }
    rx[rx_n++] = b;
    if (rx_n > 2 && rx_n >= (uint8_t)(rx[2] + 3)) {
        rx_n = 0;
        empfangen();
    }
}

// ------------------------------------------------------------------ Uhr
static uint8_t monatstage(uint8_t m, uint8_t j)
{
    if (m == 2) return (j & 3) ? 28 : 29;         // 2000 bis 2099: jedes vierte Jahr
    return ((uint8_t)(m + (m >> 3)) & 1) ? 31 : 30;        // m ist immer 1 bis 12: bis Juli die ungeraden, ab August die geraden Monate
}

static void uhr_sekunde(void) OR_STAPEL
{
    if (!or_uhr_ok || ++or_uhr[5] < 60) return;
    or_uhr[5] = 0;
    if (++or_uhr[4] < 60) return;
    or_uhr[4] = 0;
    if (++or_uhr[3] < 24) return;
    or_uhr[3] = 0;
    if (++or_uhr[0] <= monatstage(or_uhr[1], or_uhr[2])) return;
    or_uhr[0] = 1;
    if (++or_uhr[1] <= 12) return;
    or_uhr[1] = 1;
    if (++or_uhr[2] > 99) or_uhr[2] = 0;
}

static void uhr_gestellt(void)
{
    or_uhr_ok = 1;
    t_sek = (uint16_t)or_ein.jetzt_ms;
    or_uhr_stellen();
}

uint8_t or_anzeige_zeit(int32_t ortszeit) OR_STAPEL
{
    uint32_t s;
    uint16_t tage, n;
    if (ortszeit < ZEIT_AB) return RR_ABGELEHNT;
    s = (uint32_t)(ortszeit - ZEIT_AB);
    tage = (uint16_t)(s / 86400UL);
    s -= tage * 86400UL;
    n = (uint16_t)(s >> 2);                       // Viertelminuten statt 32 Bit: 86399 / 4 passt in 16 Bit
    or_uhr[3] = (uint8_t)(n / 900u);
    n -= or_uhr[3] * 900u;
    or_uhr[4] = (uint8_t)(n / 15u);
    or_uhr[5] = (uint8_t)((uint8_t)(n % 15u) * 4u + ((uint8_t)s & 3u));
    or_uhr[2] = 26;
    while (tage >= (n = (or_uhr[2] & 3) ? 365 : 366)) {
        tage -= n;
        or_uhr[2]++;
    }
    or_uhr[1] = 1;
    while (tage >= (n = monatstage(or_uhr[1], or_uhr[2]))) {
        tage -= n;
        or_uhr[1]++;
    }
    or_uhr[0] = (uint8_t)(tage + 1);
    uhr_gestellt();
    return RR_OK;
}

// ------------------------------------------------------------------ Seiten
static uint8_t fehlerseite(uint32_t f)            // Seite des Fehlers mit der kleinsten Nummer, f != 0
{
    uint8_t n = 0;
    while (n < 31 && !(f & 1u)) {
        f >>= 1;
        n++;
    }
    return n == RR_F_FUELLZEIT ? S_FUELLZEIT : (uint8_t)(S_FEHLER + n);
}

static uint8_t fehler_nummer(void)                // der gezeigten Seite, 0 = keine Fehlerseite
{
    if (seite == S_FUELLZEIT) return RR_F_FUELLZEIT;
    return seite > S_FEHLER && seite < S_FEHLER + RR_F_ANZAHL ? (uint8_t)(seite - S_FEHLER) : 0;
}

static uint8_t seite_zum_zustand(void) OR_STAPEL
{
    if (or_verriegelt & KLEBT) return fehlerseite(or_verriegelt & KLEBT);   // zuerst: Nur Netzstecker ziehen hilft
    if (or_verriegelt) return fehlerseite(or_verriegelt);
    if (or_zustand == RR_Z_STANDBY) return OR_W(KENNLINIE_BELEGT) == 1 ? S_STANDBY : S_FEHLER;
    if (!or_betrieb()) return soll_alt;           // Start, oder quittiert und noch nicht in Standby
    if (or_bezug || nach_bezug) return S_BEZUG;
    if (or_aktiv & HINWEISE & ~gesehen) return fehlerseite(or_aktiv & HINWEISE & ~gesehen);
    return S_HAUPT;
}

static void hell(void)
{
    if (dunkel) offen |= A_HELL;
    dunkel = 0;
}

static void bedient(void)
{
    ruhe = 0;
    hell();
}

static void gehe(uint8_t s)
{
    if ((s == S_STANDBY) != (seite == S_STANDBY)) offen |= A_HELL;
    if (seite == S_SPRACHE) lese_vp = VP_SPRACHE;
    if (seite == S_WASSER) lese_vp = VP_WASSER;
    seite = s;
    bedient();
    offen |= A_SEITE | A_WECHSEL;
}

static void zurueck(void) { gehe(or_betrieb() ? S_MENUE : soll_alt); }   // vor der Einrichtung gibt es kein Menü, nur Seite 60

static void zeige_fehler(void)
{
    if (or_verriegelt) gehe(seite_zum_zustand());   // 0 = eben quittiert, der Zustand wechselt mit dem nächsten 100-ms-Lauf
}

static void einschalten(void)
{
    uint8_t e = or_befehl(RR_B_EIN, 0);           // weckt auch aus ECO und hält die Ruhezeiten auf
    if (e == RR_KEINE_KENNLINIE) gehe(S_FEHLER);
    else if (e == RR_FEHLER_AKTIV) zeige_fehler();
}

// ------------------------------------------------------------------ Tasten
// 3 und 4 = Kaffee + und −, 5 und 6 = Dampf. Ab dem sechsten schnellen Tipp derselben Taste in Schritten von 5 °C
static void soll_aendern(uint8_t t) OR_STAPEL
{
    uint8_t max = t < 5 ? KAFFEE_MAX : DAMPF_MAX, g = (uint8_t)(((t < 5 ? OR_W(SOLL_KAFFEE) : OR_W(SOLL_DAMPF)) + 50) / 100);
    if (t != tipp) tipp_n = 0;
    tipp = t;
    tipp_n++;
    do {
        if (t & 1) g++;
        else g--;
    } while (tipp_n > 5 && g % 5);
    if (g < SOLL_MIN) g = SOLL_MIN;
    if (g > max) g = max;
    (void)or_einst_schreiben(t < 5 ? RR_E_SOLL_KAFFEE : RR_E_SOLL_DAMPF, g * 100);
}

static void taste(uint8_t t) OR_STAPEL
{
    uint8_t i, n, grenze;
    if (t >= 14 && t <= 23) {                     // Datum / Uhrzeit: je Feld ein Paar + und −, mit Überlauf
        i = (uint8_t)((t - 14) >> 1);
        // Grenze zuerst in eine Variable: Mit „?:“ über zwei Tabellen liest SDCC neben die Tabelle (test/s08_h_register.py)
        n = stell[i];
        if (t & 1) {
            grenze = stell_min[i];
            if (n > grenze) n--;
            else n = or_uhr_max[i];
        } else {
            grenze = or_uhr_max[i];
            if (n < grenze) n++;
            else n = stell_min[i];
        }
        stell[i] = n;
        offen |= A_DATUM;
        return;
    }
    switch (t) {
    case 8:
        (void)or_einst_schreiben(RR_E_DAMPF_AN, !OR_W(DAMPF_AN));
        goto soll;
    case 1:                                       // Kaffee-Soll
    case 2:                                       // Dampf-Soll. Ist der Dampfkessel aus, sitzt sein Schalter auf Seite 6
        ziel = t == 1 ? S_KAFFEE : S_DAMPF;
        if (seite < S_KAFFEE || seite > S_DAMPF) herkunft = seite == S_HAUPT ? S_HAUPT : S_MENUE;
    soll:
        gehe(OR_W(DAMPF_AN) ? ziel : S_OHNE_DAMPF);
        break;
    case 3:
    case 4:
    case 5:
    case 6: soll_aendern(t); break;
    case RR_TASTE_EINHEIT:                        // sofort hier, und der ESP führt die Wahl weiter
        fahrenheit = !fahrenheit;
        esp_taste = RR_TASTE_EINHEIT;
        esp_taste_seite = seite;
        offen |= A_EINST | A_WERTE;
        break;
    case 9: (void)or_einst_schreiben(RR_E_ECO_AN, !OR_W(ECO_AN)); break;
    case 12: gehe(S_MENUE); break;                // Sprache, Wassereinlauf: Pfeil zurück übernimmt (gehe)
    case 13:                                      // Datum / Uhrzeit
        for (i = 0; i < 5; i++) stell[i] = or_uhr[i];
        offen |= A_DATUM;
        gehe(S_DATUM);
        break;
    case 25:                                      // Pfeil zurück übernimmt
        if (seite < S_DATUM || seite > 17) break;
        for (i = 0; i < 5; i++) or_uhr[i] = stell[i];
        i = monatstage(or_uhr[1], or_uhr[2]);
        if (or_uhr[0] > i) or_uhr[0] = i;
        or_uhr[5] = 0;
        uhr_gestellt();
        gehe(S_MENUE);
        break;
    case 47: gehe(herkunft); break;
    default: break;
    }
}

// Seiten des ESP gibt es im Betrieb, solange nichts Wichtigeres ansteht, und vor der Einrichtung (dort führt Seite 60 ins WLAN).
// Gefragt wird, was der Zustand verlangt, nicht, was gerade steht: Ein weggeblätterter Fehler sperrt weiter.
static uint8_t esp_darf(void) OR_STAPEL
{
    if (or_betrieb()) return seite_zum_zustand() == S_HAUPT;
    return or_zustand == RR_Z_STANDBY && soll_alt == S_FEHLER && !or_verriegelt;
}

// Taste des ESP. Ohne ESP führt sie auf die Hinweisseite, seine drei Zurück-Tasten zurück, damit niemand dort festsitzt.
// Im Bezug gelten nur seine Tasten ab 216 (Bezugsseite), und nur mit ESP
static void taste_esp(uint16_t t) OR_STAPEL
{
    if (or_betrieb()) (void)or_befehl(RR_B_EIN, 0);
    if (esp_darf() || (or_zustand == RR_Z_BEZUG && or_verbunden && t >= 216)) {
        if (!or_verbunden) {
            if (t == 27 || t == 43 || t == 102) zurueck();
            else gehe(RR_SEITE_OHNE_ESP);
        } else if (esp_taste) return;             // die vorige ist noch nicht gemeldet: bleibt im Display stehen bis zur nächsten Abfrage
        else {
            esp_taste = t;
            esp_taste_seite = seite;
        }
    }
    offen |= A_TASTE;
}

static void taste_erledigen(uint16_t t16) OR_STAPEL
{
    uint8_t n, t = (uint8_t)t16;
    bedient();
    if (or_ende || or_zustand == RR_Z_SERVICE) {     // Neustart läuft: keine Tasten mehr. Service: jede Taste beendet ihn
        (void)or_befehl(RR_B_STANDBY, 0);
        offen |= A_TASTE;
        return;
    }
    if (seite == RR_SEITE_OHNE_ESP && t16 != 10) {   // „nur mit WLAN-Modul“: jede Taste führt zurück, nur Aus bleibt Aus
        zurueck();
        return;
    }
    // „Ein/Aus“ in der Mitte liegt halb auf der Fläche von „Start“ (242). Ohne ESP gibt es kein „Start“, sie schaltet dort genauso aus
    if (t16 == 242 && !or_verbunden) t16 = t = 10;
    if (rr_anz_taste_esp(t16)) {
        taste_esp(t16);
        return;
    }
    offen |= A_TASTE;
    if (t == 11) {
        if (seite == S_STANDBY) einschalten();
        return;
    }
    if (t == 10) {
        if (or_befehl(RR_B_STANDBY, 0) == RR_FEHLER_AKTIV) zeige_fehler();
        return;
    }
    if (t == 49) {                                // „Nein“ auf „Weiter füllen?“: F12 bleibt verriegelt, beim Einschalten kommt die Frage wieder
        if (seite == S_FUELLZEIT) gehe(S_STANDBY);
        return;
    }
    if (t == 48) {
        n = fehler_nummer();
        if (seite == S_FEHLER) gehe(or_betrieb() ? S_HAUPT : S_STANDBY);
        else if (or_verriegelt) {
            if (n == RR_F_FUELLZEIT) or_weiter = 1;   // steht vor der Maschine: gilt auch am heißen Kessel
            (void)or_befehl(RR_B_QUITTIEREN, n && (or_verriegelt & OR_BIT32(n)) ? n : 0);
            if (n == RR_F_FUELLZEIT && or_weiter) {   // „Ja“ auf „Weiter füllen?“
                einschalten();
                if (!or_betrieb()) or_weiter = 0;     // ein zweiter Fehler steht an: Das Ja gilt nicht für später
            }
        }
        else if (n) {
            gesehen |= OR_BIT32(n);               // Hinweis: weg, bis er neu auftritt
            if (or_betrieb()) gehe(S_HAUPT);
        }
        return;
    }
    if (or_betrieb()) (void)or_befehl(RR_B_EIN, 0);
    taste(t);
}

// ------------------------------------------------------------------ Werte
static uint16_t grad(int16_t c100) OR_STAPEL                // Sollwert in der gewählten Einheit, °F gerundet wie in der App
{
    return fahrenheit ? (uint16_t)((c100 / 10 * 9 + 25) / 50 + 32) : (uint16_t)((c100 + 50) / 100);
}

// Ganze Grad mit Nachlauf: Die Anzeige springt nicht zwischen zwei Zahlen hin und her
static void temperatur(uint8_t i) OR_STAPEL
{
    int16_t t = or_t_ok[i] ? or_t[i] : RR_T_UNGUELTIG, d, a = anzeige_t[i];
    if (t == RR_T_UNGUELTIG) a = t;
    else {
        if (t < 0) t = 0;
        d = a == RR_T_UNGUELTIG ? 1000 : (int16_t)(t - a * 100);
        if (d > 70 || d < -70) a = (t + 50) / 100;
    }
    anzeige_t[i] = a;
    if (a == RR_T_UNGUELTIG) a16(999);            // Strich
    else a16(fahrenheit ? grad((int16_t)(a * 100)) : (uint16_t)(1000 + a));
}

static void einst_worte(void)
{
    a16((uint16_t)OR_W(ECO_AN));
    a16(kalender);
    a16(grad(OR_W(SOLL_KAFFEE)));
    a16(OR_W(DAMPF_AN) ? grad(OR_W(SOLL_DAMPF)) : 0);   // aus: kein Soll, das nicht gilt. Der Satz zeigt „Aus“ (VP 1105)
    a16((uint16_t)OR_W(DAMPF_AN));
    // Eine offene Auswahl bleibt stehen. Mit A_LISTE geht der Wert immer mit, sonst gälte nach einem Neustart des Displays dessen Anfangswert
    if (laeuft != A_EINST || seite != S_WASSER || (uint8_t)OR_W(WASSERQUELLE) != wasser_alt) a16(!OR_W(WASSERQUELLE));
}

static void bauen(uint8_t a) OR_STAPEL
{
    static uint8_t i;
    if (a == A_ABFRAGE) {
        rahmen(0x83, lese_vp);
        a8(3);
    } else if (a == A_LISTE) {
        rahmen(0x82, VP_SPRACHE);
        a16((uint16_t)OR_W(SPRACHE));
        einst_worte();
    } else if (a == A_TASTE) {
        rahmen(0x82, 0x1000);
        a16(0);
    } else if (a == A_SEITE) {
        rahmen(0x82, 0x1000);
        a16(0);
        a16(seite);
        a16(0);
    } else if (a == A_WECHSEL) {
        rahmen(0x82, 0x0084);
        a16(0x5A01);
        a16(seite);
    } else if (a == A_HELL) {
        rahmen(0x82, 0x0082);
        a8(seite == S_STANDBY ? hell_standby : dunkel ? dunkel : hell_betrieb);
        a8(0);
        a16(0);
    } else if (a == A_EINST) {
        rahmen(0x82, 0x1101);
        einst_worte();
        wasser_alt = (uint8_t)OR_W(WASSERQUELLE);
    } else if (a == A_ESP) {
        rahmen(0x82, esp_vp + esp_pos);
        for (i = (uint8_t)(esp_pos << 1); i < (uint8_t)(esp_n << 1) && tx_n < TX_MAX - 2; i++) a8(esp_w[i]);
    } else if (a == A_DATUM) {
        rahmen(0x82, 0x1200);
        for (i = 0; i < 5; i++) a16(i == 2 ? stell[2] : (uint16_t)(100 + stell[i]));
    } else {
        rahmen(0x82, 0x1010);
        a16(fahrenheit);
        temperatur(KAFFEE);
        temperatur(DAMPF);
        a16(0);
        a16(0);
        a16(fehler_nummer());
        i = (uint8_t)(or_stell[KAFFEE] + or_stell[DAMPF]);
        heizt = or_betrieb() && i >= (heizt ? 10 : 25);
        a16(heizt);
        a16(1);
        a16(0);                                   // Wochentag: der Satz zeigt ihn nicht
        a16(or_uhr_ok ? (uint16_t)(100 + or_uhr[4]) : 99);
        a16(or_uhr_ok ? (uint16_t)(100 + or_uhr[3]) : 99);
        a16((uint16_t)(100 + or_uhr[0]));
        a16((uint16_t)(100 + or_uhr[1]));
        a16(or_uhr[2]);
        a16((uint16_t)(1000 + or_shot_ds / 10));
    }
    abschicken();
}

// ------------------------------------------------------------------ Durchreichen für den ESP
// Eigene Funktion, weil SDCC eine Inline-Funktion nicht in eine mit OR_STAPEL einsetzen kann
static uint8_t esp_vp_falsch(uint16_t v, uint8_t n) { return !rr_anz_vp_erlaubt(v, n); }

uint8_t or_anzeige_schreiben(const uint8_t *p, uint8_t n) OR_STAPEL
{
    uint8_t i;
    uint16_t v = (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
    n -= 2;                                       // zu kurz wird 254 oder 255: abgelehnt
    if ((n & 1) || n > 2 * RR_ANZ_WORTE || esp_vp_falsch(v, n >> 1)) return RR_ABGELEHNT;
    if (!or_anzeige_lebt || esp_n) return RR_FALSCHER_ZUSTAND;   // kein Display oder der vorige Auftrag läuft noch: später wiederholen
    for (i = 0; i < n; i += 2) {
        esp_w[i] = p[(uint8_t)(i + 3)];
        esp_w[(uint8_t)(i + 1)] = p[(uint8_t)(i + 2)];
    }
    esp_vp = v;
    esp_pos = esp_versuch = 0;
    esp_n = n >> 1;
    return RR_OK;
}

uint8_t or_anzeige_seite(int32_t arg) OR_STAPEL
{
    uint8_t s = (uint8_t)arg;
    if (arg != s || !rr_anz_seite_esp(s)) return RR_ABGELEHNT;
    // Von den eigenen Einstellseiten holt der ESP niemanden weg, und zwischen zwei Wechseln kommt immer erst eine Abfrage
    if (!or_anzeige_lebt || !esp_darf() || !esp_seite_frei || (offen & (A_SEITE | A_WECHSEL)) ||
        (seite != soll_alt && seite != RR_SEITE_OHNE_ESP && !rr_anz_seite_esp(seite)))
        return RR_FALSCHER_ZUSTAND;
    bedient();
    if (s != seite) {
        if (s == S_MENUE) zurueck();
        else gehe(s);
        esp_seite_frei = 0;
    }
    return RR_OK;
}

uint8_t or_anzeige_kalender(int32_t an)
{
    if (an != 0 && an != 1) return RR_GRENZE;
    if (kalender != (uint8_t)an) offen |= A_EINST;
    kalender = (uint8_t)an;
    return RR_OK;
}

// Nur im RAM: Der ESP schickt die Werte nach jedem Verbinden neu. 0 lehnt der Kern ab, ein dunkles Display sähe kaputt aus
uint8_t or_anzeige_licht(int32_t arg) OR_STAPEL
{
    uint8_t an = (uint8_t)arg, aus = (uint8_t)((uint16_t)arg >> 8), einheit = (uint8_t)(arg >> 24);
    if ((uint8_t)(an - 1) >= RR_LICHT_VOLL || (uint8_t)(aus - 1) >= RR_LICHT_VOLL || einheit > RR_EINHEIT_F) return RR_GRENZE;
    if (einheit) {
        fahrenheit = einheit - RR_EINHEIT_C;
        offen |= A_EINST | A_WERTE;
    }
    hell_betrieb = an;
    hell_standby = aus;
    if (dunkel >= an) dunkel = 0;                 // nachts: schon so dunkel, also nichts zu wecken
    or_led = (uint8_t)(arg >> 16);
    offen |= A_HELL;
    return RR_OK;
}

// Ebenso im RAM. Ohne ESP bleibt es beim Letzten. Bedient hat damit niemand: Die Frist läuft weiter, auch die für die Fehlerseite (sekunde())
uint8_t or_anzeige_schoner(int32_t arg) OR_STAPEL
{
    uint16_t s = (uint16_t)arg, stufe = (uint16_t)(arg >> 16);
    if ((uint16_t)(stufe - 1) >= RR_LICHT_VOLL || s < RR_SCHONER_MIN || s > RR_SCHONER_MAX) return RR_GRENZE;
    schoner_s = s;
    if (schoner_stufe != (uint8_t)stufe) hell();
    schoner_stufe = (uint8_t)stufe;
    return RR_OK;
}

void or_anzeige_esp_neu(void)
{
    gemeldet_da = gemeldet_seite = 0;
    esp_taste = 0;
}

uint8_t or_anzeige_meldung(void)
{
    or_meld_seite = seite;
    or_meld_taste = 0;
    if (!or_verbunden) return 0;
    if (or_anzeige_lebt != gemeldet_da) return or_anzeige_lebt ? RR_ANZ_DA : RR_ANZ_WEG;
    if (!or_anzeige_lebt) return 0;
    if (esp_taste) {
        or_meld_seite = esp_taste_seite;
        or_meld_taste = esp_taste;
        return RR_ANZ_TASTE;
    }
    // Erst wenn der Wechsel wirklich hinaus ist
    return seite != gemeldet_seite && !(offen & (A_SEITE | A_WECHSEL)) && !(wartet && laeuft == A_WECHSEL) ? RR_ANZ_SEITE : 0;
}

void or_anzeige_gemeldet(uint8_t art)
{
    if (art == RR_ANZ_TASTE) esp_taste = 0;
    else if (art == RR_ANZ_SEITE) gemeldet_seite = or_meld_seite;
    else gemeldet_da = art == RR_ANZ_DA;
}

// Alles von vorn: Das Display hat alles vergessen, auch der ESP muss seine Werte neu schreiben (RR_ANZ_DA)
static void neu_beginnen(void)
{
    offen = A_START;
    esp_n = 0;
    or_anzeige_esp_neu();
}

// RR_ANZ_ROH. Jede Nachricht stellt den Kern neu auf „kein Display“: So sind Werte und Seiten des ESP gesperrt, nichts gilt als verstummt,
// und am Ende des Modus beginnt er von selbst von vorn
uint8_t or_anzeige_roh(const uint8_t *p, uint8_t n) OR_STAPEL
{
    uint8_t e = or_ende == 1 || or_ende == 2 ? RR_FALSCHER_ZUSTAND : or_update_frei();
    if (e || !n) {
        if (OR_ROH_AN) or_ende = rx_n = 0;
        return e;
    }
    if (!OR_ROH_AN) rx_l = rx_n;
    or_ende = 2 + RR_ANZ_ROH_S;
    neu_beginnen();
    or_anzeige_lebt = wartet = abfrage = 0;
    lese_vp = VP_TASTE;
    if (tx_l == tx_n) tx_l = tx_n = 0;            // alles draußen: wieder von vorn, sonst hinten anhängen
    if (n > (uint8_t)(TX_PUFFER - tx_n)) return RR_GRENZE;
    do tx[tx_n++] = *p++;
    while (--n);
    return RR_OK;
}

uint8_t or_anzeige_fertig(void) { return !or_anzeige_lebt || (!wartet && !(offen & (A_SEITE | A_WECHSEL | A_HELL))); }
void or_anzeige_update(void) { gehe(RR_SEITE_UPDATE); }

// ------------------------------------------------------------------ Ablauf
void or_anzeige_init(void) OR_STAPEL
{
    uint8_t i;
    or_anzeige_lebt = 0;
    or_anzeige_weg = 0;
    or_anzeige_esp_neu();
    or_meld_seite = 0;
    or_meld_taste = 0;
    esp_vp = 0;
    esp_n = esp_pos = esp_versuch = esp_taste_seite = esp_seite_frei = kalender = or_led = 0;
    rx_n = tx_n = tx_l = 0;
    hell_betrieb = schoner_stufe = RR_LICHT_VOLL;    // nichts ist heller: nie dunkler, bis der ESP es will
    hell_standby = 10;                               // so hell war das Display ab Werk
    offen = A_START;
    laeuft = A_ABFRAGE;
    wartet = antwort = verloren = 0;
    abfrage = werte_dran = 0;
    gelesen_taste = gelesen_seite = 0;
    lese_vp = VP_TASTE;
    seite = soll_alt = S_STANDBY;
    herkunft = S_HAUPT;
    ziel = S_KAFFEE;
    ruhe = schoner_s = 0;
    nach_bezug = tipp = dunkel = 0;
    gesehen = 0;
    fahrenheit = heizt = 0;
    for (i = 0; i < 2; i++) anzeige_t[i] = RR_T_UNGUELTIG;
    or_anzeige_einst = wasser_alt = 0;               // A_START bringt schon alles
    for (i = 0; i < 5; i++) or_uhr[i] = stell[i] = stell_min[i];
    or_uhr[2] = 26;                                  // nicht gestellt: die Einstellseite beginnt bei 01.01.26 00:00
    or_uhr[5] = or_uhr_ok = 0;
    t_sek = 0;
    or_uhr_init();
}

static void sekunde(void)
{
    static uint8_t h;
    if (OR_ROH_AN && --or_ende == 2) or_ende = rx_n = 0;     // der ESP schweigt
    uhr_sekunde();
    or_uhr_sekunde();
    if (nach_bezug) nach_bezug--;
    if (ruhe < RR_SCHONER_MAX) ruhe++;
    if (ruhe > 1) tipp = 0;                           // 1 bis 2 s Pause: wieder einzelne Grad
    // Zurück zur Seite des Zustands: Menüs nach 60 s, ein verlassener Fehler meldet sich wieder
    if (ruhe >= RUHE_S && seite != soll_alt && !or_ende && !(seite == S_STANDBY && soll_alt == S_FUELLZEIT)) {   // nach „Nein“ bleibt Standby
        gehe(soll_alt);
        ruhe = RUHE_S;                                // bedient hat niemand
    }
    // Abdunkeln nur auf der Hauptseite, solange sie zum Zustand gehört: nie im Bezug, im Standby, auf Seiten des ESP oder bei einem Fehler
    if (ruhe >= schoner_s && seite == S_HAUPT && soll_alt == S_HAUPT && !or_aktiv) {
        h = dunkel ? dunkel : hell_betrieb;
        if (h > schoner_stufe) {
            dunkel = h - 1;
            offen |= A_HELL;
        }
    } else hell();
}

static void zustand_folgen(void)
{
    uint8_t s;
    if (or_bezug) nach_bezug = NACH_BEZUG_S + 1;
    gesehen &= or_aktiv;
    if (!or_verbunden) {
        or_anzeige_esp_neu();                     // was er noch nicht weiß, erfährt er beim nächsten Mal von vorn
        if (seite != S_MENUE && rr_anz_seite_esp(seite) && !or_ende) gehe(RR_SEITE_OHNE_ESP);
    }
    s = seite_zum_zustand();
    if (s == soll_alt || or_ende) return;
    // Nach dem Bezug nur von der Bezugsseite zurück: Wer schon weitergeblättert hat, bleibt dort
    if (!(soll_alt == S_BEZUG && s == S_HAUPT && seite != S_BEZUG)) gehe(s);
    soll_alt = s;
}

static void abfrage_auswerten(void)
{
    if (lese_vp != VP_TASTE) {                    // Wort 0 = gewählte Zeile. Was nicht geht, lehnt or_einst_schreiben ab
        if (lese_vp == VP_SPRACHE) (void)or_einst_schreiben(RR_E_SPRACHE, gelesen_taste);
        else (void)or_einst_schreiben(RR_E_WASSERQUELLE, 1 - (int32_t)gelesen_taste);
        lese_vp = VP_TASTE;
        offen |= A_LISTE;                         // das Display zeigt wieder, was gilt
        return;
    }
    if (gelesen_seite == 0) {                     // Display neu gestartet: Es hat alles vergessen
        neu_beginnen();
        return;
    }
    esp_seite_frei = 1;
    if (offen & (A_SEITE | A_WECHSEL)) return;    // der Kern schaltet gerade selbst um, die Taste kommt mit der nächsten Abfrage
    if (dunkel == schoner_stufe && (gelesen_taste || gelesen_seite != seite)) {   // ganz dunkel: Die erste Berührung weckt nur
        gehe(seite);
        return;
    }
    if (gelesen_seite != seite && gelesen_seite != 0xFF) {   // vom Display selbst gewechselt
        if ((gelesen_seite == S_STANDBY) != (seite == S_STANDBY)) offen |= A_HELL;
        seite = gelesen_seite;
        bedient();
        if (or_zustand == RR_Z_ECO) (void)or_befehl(RR_B_EIN, 0);
    }
    if (gelesen_taste) taste_erledigen(gelesen_taste);
}

void or_anzeige_takt(void)
{
    static uint8_t a;
    if (!or_start_fertig) {
        t_sek = (uint16_t)or_ein.jetzt_ms;
        return;
    }
    if ((uint16_t)((uint16_t)or_ein.jetzt_ms - t_sek) >= 1000) {
        t_sek += 1000;
        sekunde();
    }
    if (OR_ROH_AN) {
        if (or_update_frei() != RR_FEHLER_AKTIV) return;
        or_ende = rx_n = 0;                       // „Netzstecker ziehen“ wartet nicht auf den ESP
    }
    zustand_folgen();
    if (abfrage) abfrage--;
    if (wartet) {
        if (antwort) {
            wartet = verloren = 0;
            or_anzeige_lebt = 1;
            if (laeuft == A_ESP) {
                esp_versuch = 0;
                esp_pos += ESP_STUECK;
                if (esp_pos >= esp_n) esp_n = 0;
            }
            if (laeuft == A_ABFRAGE) {
                abfrage_auswerten();
                return;                           // gesendet wird im nächsten Takt: hält den längsten Takt kurz
            }
        } else {
            if (++wartet <= ANTWORT_TAKTE) return;
            wartet = 0;
            if (lese_vp != VP_TASTE) {            // Startet das Display gerade neu, stünden dort seine Anfangswerte: nicht übernehmen
                lese_vp = VP_TASTE;
                offen |= A_LISTE;
            }
            if (laeuft == A_EINST) wasser_alt = 0xFF; // die Wiederholung bringt auch die Wasserquelle
            if (laeuft != A_ESP) offen |= laeuft;
            else if (++esp_versuch >= ESP_VERSUCHE) esp_n = 0;
            if (verloren < VERLOREN_MAX) verloren++;
            else {
                if (or_anzeige_lebt) or_zaehlen(&or_anzeige_weg);
                or_anzeige_lebt = 0;
                esp_n = 0;
                offen = A_START;
                abfrage = SUCH_TAKTE;
            }
        }
    }
    if (!or_anzeige_lebt && abfrage) return;      // kein Display: nur ab und zu versuchen
    if (or_anzeige_einst) offen |= A_EINST;       // vom ESP oder am Display geändert
    or_anzeige_einst = 0;
    if (!abfrage && !(offen & (uint8_t)~A_WERTE)) {
        abfrage = ABFRAGE_TAKTE;
        werte_dran = !werte_dran;
        if (werte_dran) offen |= A_WERTE;
        a = A_ABFRAGE;
    } else {
        a = (uint8_t)(offen & (uint8_t)(0u - offen));   // niedrigstes Bit
        offen &= (uint8_t)~a;
        if (!a) {
            if (!esp_n) return;
            a = A_ESP;
        }
    }
    laeuft = a;
    antwort = 0;
    rx_n = 0;
    bauen(a);
    wartet = 1;
}
