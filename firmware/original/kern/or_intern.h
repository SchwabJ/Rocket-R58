// Interne Größen des Regelkerns (nicht für die HAL). Ein globaler Zustand statt Zeiger: Der S08 greift auf feste Adressen
// viel billiger zu. or_init() setzt jede Variable, der Startcode muss den RAM nicht löschen.
#pragma once
#include "or_kern.h"

// 16-Bit-int auf dem S08: Fehlernummern reichen bis 25, deshalb überall 32 Bit
#define OR_BIT32(n) (1UL << (n))

// SDCC legt Zwischenwerte langer Rechnungen fest in die Zero Page, und die ist beim S08 nur 192 Byte groß (0x40..0xFF). Läuft
// sie über, meldet der Linker nichts und die Befehle treffen Register. Rechenfunktionen legen sie darum auf den Stapel.
#ifdef __SDCC
#define OR_STAPEL __reentrant
#define OR_NULL __data            // in die Zero Page: Jeder Zugriff spart ein Byte Flash. Nur für die meistbenutzten, Platz siehe make groesse
#else
#define OR_STAPEL
#define OR_NULL
#endif

#define KAFFEE 0
#define DAMPF 1
#define OR_T_KALT 6000            // 0,01 °C: „kalter Kessel“ < 60 °C (Entwurf 2026-12-16 §Update, dort für dieselbe Unterscheidung)
#define OR_TMAX_KAFFEE 10500      // 0,01 °C, fest. 5 K über dem höchsten Soll, nach einem Bezug steigt er 2,4 K darüber (gemessen). Niedriger als
                                  // RK_TMAX_KAFFEE_C, weil die Fühlerkurve an Rockets Anzeige hängt und nicht an einem Thermometer
#define OR_SOLL_KAFFEE_MAX 10000  // 0,01 °C, wie rr_einst.h und Display
#define OR_TMAX_DAMPF 13200       // 0,01 °C, fest (RK_TMAX_DAMPF_C)
#define OR_SOLL_DAMPF_MAX 12600   // 0,01 °C, wie am Display. Darüber öffnet das Sicherheitsventil (1,8 bar, rund 131 °C) vor F05

// ------------------------------------------------------------------ Einstellungen (or_einst.c)
// Schlüssel aus rr_einst.h, die dieser Kern kennt. W: passt in 16 Bit, L: 32 Bit.
#define OR_W_LISTE(X)                                                                                               \
    X(SOLL_KAFFEE) X(SOLL_DAMPF) X(DAMPF_AN) X(ECO_AN) X(ECO_NACH_MIN) X(ECO_ABSENKUNG) X(AUTO_STANDBY_MIN)         \
    X(OFFSET_KAFFEE) X(OFFSET_DAMPF) X(WASSERQUELLE) X(FUELLZEIT_MAX_S) X(FUELL_NACHLAUF_MS) X(FUELL_VERZ_MS)       \
    X(BEZUG_MAX_S) X(PUMPE_MAX_LAUF_S) X(PUMPE_FENSTER_S) X(VORSTEUER_PROZENT) X(KENNLINIE_BELEGT) X(TMAX_KAFFEE)   \
    X(TMAX_DAMPF) X(RATE_K) X(RATE_D) X(TAKT_KORREKTUR) X(SPRACHE) X(HEIZ_SUMME)
#define OR_V_LISTE(X) X(VORBRUEHEN_AN) X(VORBRUEHEN_MS) X(VORBRUEHEN_PAUSE)   // ab 1.11, im Abbild hinter der CRC
#define OR_B_LISTE(X) X(LECK_AN)   // ab 1.21, dahinter
#define OR_L_LISTE(X) X(K_KP) X(K_KI) X(K_KD) X(D_KP) X(D_KI) X(D_KD)
enum {
#define OR_X(k) OR_W_##k,
    OR_W_LISTE(OR_X)
    OR_W_CRC,                     // kein Wert: Auf diesem Platz liegt die CRC
    OR_V_LISTE(OR_X)
    OR_W_V_PRUEF,                 // ebenso v_pruef
    OR_B_LISTE(OR_X)
#undef OR_X
    OR_W_ANZAHL
};
enum {
#define OR_X(k) OR_L_##k,
    OR_L_LISTE(OR_X)
#undef OR_X
    OR_L_ANZAHL
};
typedef struct {                  // zugleich das Abbild im EEPROM (92 Byte, Bytefolge des Prozessors). Die ersten 80 sind wie bis 1.10, die ersten 88 wie bis 1.19: Ältere Fassungen lesen sie weiter
    uint8_t magie, layout;
    uint16_t folge;               // die jüngere der beiden Kopien gilt
    int32_t l[OR_L_ANZAHL];       // vor w: so liegt jedes Feld auch auf einem 32-Bit-Rechner ohne Lücke
    union {
        int16_t w[OR_W_ANZAHL];   // HEIZ_SUMME war bis 1.10 frei und immer 0
        struct {
            int16_t vor_crc[OR_W_CRC];
            uint16_t crc;         // CRC-16 über alles davor, im RAM immer aktuell
            int16_t v[OR_W_V_PRUEF - OR_W_CRC - 1];
            uint16_t v_pruef;     // Summe der Werte hinter der CRC, invertiert
        };
    };
    uint16_t b_pruef;             // crc plus die Werte dahinter: Speichert eine ältere Fassung, ändert sich crc (folge), und die Summe passt nicht mehr. 1.20
                                  // (Zweig bruehgruppe) rechnet anders und legt an dieselbe Stelle die Brühgruppe: So liest keine den Wert der anderen
} or_einst_t;
#define OR_EINST_BYTES 92
#define OR_CRC_BYTES 78           // so viele deckt die CRC
static_assert(sizeof(or_einst_t) == OR_EINST_BYTES, "Abbild im EEPROM hat Lücken");
#define OR_EINST_LAYOUT 3
extern or_einst_t or_einst;
#define OR_W(k) (or_einst.w[OR_W_##k])
#define OR_L(k) (or_einst.l[OR_L_##k])

void or_einst_init(void);
uint8_t or_einst_schreiben(uint16_t schluessel, int32_t wert);
void or_einst_werk(void) OR_STAPEL;
void or_einst_info(uint16_t schluessel);   // füllt or_info_*
extern int32_t or_info_wert, or_info_min, or_info_max;
extern uint8_t or_info_ok, or_info_sicher;
uint8_t or_einst_crc_ok(void);

// Füllmarke im EEPROM: überlebt Stromausfall und Neustart
enum { OR_M_LEER = 0, OR_M_OFFEN1 = 1, OR_M_OFFEN2 = 2, OR_M_VOLL = 3 };
extern OR_NULL uint8_t or_marke_soll;
extern OR_NULL uint8_t or_marke_ist;
// Im selben Ring steht der schwerste der Fehler F04, F05, F08 bis F11: Er bleibt nach Netz-Aus stehen, bis ihn jemand quittiert
extern const uint8_t or_merk_nr[8];
extern uint8_t or_merk_soll, or_merk_ist;   // Platz in or_merk_nr, 0 = keiner
uint8_t or_ring_offen(void);      // 1 = Füllmarke oder Fehler stehen noch nicht im EEPROM
extern uint8_t or_ee_fehler;      // Schreiben fehlgeschlagen oder HAL antwortet nicht
extern uint8_t or_ee_stand;       // für RR_DIAG: Bit 0 Kopie A ungültig, 1 Kopie B ungültig, 2 Schreibfehler seit dem Start
void or_ee_100ms(void);

// ------------------------------------------------------------------ Zustand (or_kern.c)
extern OR_NULL uint8_t or_zustand;        // rr_zustand_t
extern uint8_t or_aus, or_aus_n;  // Lasten und ihr Komplement
extern uint32_t or_aktiv;
extern OR_NULL uint32_t or_verriegelt;
extern uint8_t or_sonde[2];       // entprellt, rr_sonde_t
extern uint8_t or_hebel;          // entprellt
extern OR_NULL uint8_t or_bezug;          // Bezug läuft
extern uint8_t or_bezug_gesperrt; // Pumpe aus, bis der Hebel unten war
extern uint8_t or_vorbr_pause;    // Pause nach dem Vorbrühen: Der Bezug läuft, die Pumpe steht
extern uint8_t or_haengt;         // Hebel oben, ohne dass ein Bezug erlaubt ist
extern uint16_t or_bezug_ds;      // ab Hebel oben, danach gehen Höchstdauer und Wächter
extern uint16_t or_shot_ds;       // nur Anzeige und STATUS: ab dem Ende des Vorbrühens, ohne Vorbrühen gleich or_bezug_ds
extern OR_NULL uint8_t or_fuellt; // Füllvorgang läuft
extern uint8_t or_fuell_offen;    // EV.C soll offen sein
extern OR_NULL uint8_t or_weiter; // F12 am kalten, trockenen Kessel quittiert: einmal eine ganze Füllzeit. Nur im RAM, Netz-Aus löscht es
extern uint8_t or_pumpe_pause;
extern uint8_t or_verbunden;
extern uint8_t or_start_fertig;
extern uint8_t or_neustart;
extern OR_NULL uint8_t or_ende;           // 1 Neustart, 2 Lader ist verlangt: Einstellungen speichern, Display und ESP noch bedienen, dann or_neustart
                                  // darüber: Roh-Modus am Display, noch so viele Sekunden + 2. Sperrt wie ein verlangter Neustart jede Bedienung
#define OR_ROH_AN (or_ende > 2)
uint8_t or_betrieb(void);
uint8_t or_dampf_soll_an(void);
int16_t or_soll_kaffee(void);
void or_zustand_setzen(uint8_t z);
void or_fehler(uint8_t nr, int32_t wert);
uint8_t or_kessel_kalt(void);     // 1 = Dampfkessel sicher unter OR_T_KALT. Ohne gültigen Fühler gilt er als heiß.
uint8_t or_tank_leer(void);       // Tankbetrieb und Sonde nicht sicher nass
uint8_t or_befehl(uint8_t befehl, int32_t arg);
uint8_t or_update_frei(void);     // RR_OK, wenn Lader oder Roh-Modus das Display übernehmen dürfen
void or_rahmen_gesehen(void);
uint16_t or_pumpe_s(void);

// ------------------------------------------------------------------ Fühler und Regler (or_regler.c)
extern int16_t or_t[2];           // 0,01 °C, RR_T_UNGUELTIG solange noch kein Wert
extern uint8_t or_t_ok[2];        // letztes 100-ms-Fenster gültig
extern uint8_t or_t_schlecht[2];  // ungültige 100-ms-Fenster in Folge
extern uint8_t or_stell[2];       // 0..100 %
extern uint8_t or_gebremst;       // Dampf bekommt weniger, als er braucht
extern uint8_t or_geteilt;        // beide Kessel weit unter Soll: jeder bekommt höchstens 50 %, im Wechsel je 3 s
extern uint8_t or_ausgesetzt[2];  // Heizung ausgesetzt, weil Heizen nicht wirkt: Sekunden + 1, 0 = nein (or_waechter.c, K3)
#define OR_T_PROBE 8000              // 80 °C, K4: Darüber schaltet bei vertauschten Fühlern F04 ab, bevor der andere Kessel zu heiß wird (abgeleitet)
extern OR_NULL uint8_t or_probe;  // Start mit kaltem Kaffeekessel: nur er heizt, bis sein Fühler steigt (or_waechter.c, K4)
extern uint8_t or_puls;        // > 0: Kontrollpuls, so viele Sekunden heizt der Kessel nicht (or_waechter.c)
typedef struct {
    int32_t p, i, d;              // p, d in 1e-5 %, i in 1e-6 %
} or_pid_t;
extern or_pid_t or_pid[2];
extern uint8_t or_pid_vor;
extern uint16_t or_adc_f[2];      // gefilterter ADC-Wert
uint32_t or_ohm(uint16_t adc) OR_STAPEL;
extern int32_t or_x;              // Rechenwert der beiden folgenden
void or_laden(const int32_t *p);
void or_klemmen(int32_t g);       // auf ±g
void or_regler_init(void);
void or_fuehler_10ms(void);
void or_fuehler_100ms(void) OR_STAPEL;
void or_regler_100ms(void);
uint8_t or_fenster_10ms(void);    // Bits OR_A_SSR_*

// ------------------------------------------------------------------ Wächter (or_waechter.c)
void or_waechter_init(void) OR_STAPEL;
extern uint8_t or_klebt[2];             // F10/F11 seit dem letzten Netz-Ein erkannt: bis dahin nicht quittierbar
int16_t or_tmax(uint8_t i) OR_STAPEL;       // Abschaltgrenze in der Skala von or_t
uint32_t or_ursachen(void) OR_STAPEL;   // Fehler, deren Ursache in diesem Augenblick besteht
void or_waechter_100ms(void) OR_STAPEL;     // bildet or_aktiv, verriegelt
void or_waechter_1s(uint8_t i) OR_STAPEL;
void or_waechter_crc(void) OR_STAPEL;

// ------------------------------------------------------------------ Protokoll (or_protokoll.c)
void or_protokoll_init(uint8_t reset_ursache);
void or_protokoll_takt(void);
uint8_t or_protokoll_leer(void);      // 1 = alles an die HAL übergeben
uint8_t or_protokoll_sendet(void);    // 1 = in diesem Takt baut or_protokoll_takt() einen STATUS oder ROH
void or_ereignis(uint8_t art, int32_t a, uint8_t b, int32_t c);   // b passt immer in 8 Bit, das spart Flash
uint16_t or_crc16(uint16_t crc, uint8_t b);
void or_zaehlen(uint16_t *z);         // eins weiter, bleibt bei 65535 stehen

// ------------------------------------------------------------------ Anzeige am Mainboard (or_anzeige.c)
void or_anzeige_init(void) OR_STAPEL;
void or_anzeige_takt(void);       // alle 10 ms, nie im Takt des 100-ms-Laufs und nie im Takt eines STATUS oder ROH
uint8_t or_anzeige_zeit(int32_t ortszeit) OR_STAPEL;   // RR_B_ORTSZEIT, liefert rr_ergebnis_t
extern OR_NULL uint8_t or_anzeige_lebt;   // 1 = das Display antwortet (weg nach 1 s Stille)
extern uint16_t or_anzeige_weg;   // so oft ist es verstummt
extern uint8_t or_uhr_ok;         // die Uhr am Display ist gestellt
// Durchreichen für den ESP (or_protokoll.c ruft, liefert rr_ergebnis_t)
uint8_t or_anzeige_schreiben(const uint8_t *nutz, uint8_t n) OR_STAPEL;   // RR_ANZ_SCHREIBEN
uint8_t or_anzeige_roh(const uint8_t *nutz, uint8_t n) OR_STAPEL;         // RR_ANZ_ROH
extern OR_NULL uint8_t or_anz_rx_n;
extern uint8_t or_anz_rx[256], or_anz_rx_l;                  // im Roh-Modus: Ring für RR_ANZ_ROH_ANTWORT (schreiben, lesen)
uint8_t or_anzeige_seite(int32_t s) OR_STAPEL;                            // RR_B_ANZEIGE_SEITE
uint8_t or_anzeige_kalender(int32_t an);                                  // RR_B_ANZEIGE_KALENDER
uint8_t or_anzeige_licht(int32_t arg) OR_STAPEL;                          // RR_B_ANZEIGE_LICHT
uint8_t or_anzeige_schoner(int32_t arg) OR_STAPEL;                        // RR_B_ANZEIGE_SCHONER
extern uint8_t or_led;                                                    // Status-LED, RR_LED_*
extern uint8_t or_anzeige_einst; // 1 = eine Einstellung hat sich geändert (or_einst.c), das Display bekommt sie im nächsten Takt
void or_anzeige_esp_neu(void);    // ESP neu gestartet oder wieder da: alles neu melden
uint8_t or_anzeige_meldung(void); // rr_anz_art_t, 0 = nichts zu melden; dazu or_meld_seite und or_meld_taste
void or_anzeige_gemeldet(uint8_t art);
extern uint8_t or_meld_seite;
extern uint16_t or_meld_taste;
uint8_t or_anzeige_fertig(void);  // 1 = Seitenwechsel ist beim Display angekommen, oder es gibt keins
void or_anzeige_update(void);     // Seite „Software wird aktualisiert“
uint8_t or_einst_fertig(void);    // speichert sofort, 1 = alles steht im EEPROM

// ------------------------------------------------------------------ Service (or_service.c)
void or_service_init(uint8_t ursache);
void or_service_10ms(void);
void or_service_100ms(void);
uint8_t or_service_befehl(int32_t arg);
uint8_t or_service_ausgang(int32_t arg) OR_STAPEL;
uint8_t or_service_soll(void);    // OR_A_*, 0 außerhalb des Service

// ------------------------------------------------------------------ Uhrenbaustein M41T56 (or_uhr.c)
extern uint8_t or_uhr[6];         // Tag, Monat, Jahr (ohne 2000), Stunde, Minute, Sekunde
extern const uint8_t or_uhr_max[6];
void or_uhr_init(void);
void or_uhr_sekunde(void);
void or_uhr_stellen(void);

// ------------------------------------------------------------------ Prüfstand: Wächter einzeln abschalten (nur Host-Test)
#ifdef OR_PRUEFSTAND
extern uint32_t or_test_aus, or_test_aus2;   // Schalter 0 bis 31 und ab 32
extern uint8_t or_test_einlass;    // 1 = Einlassventil fällt vor der Verriegelung aus
extern uint8_t or_test_beide;     // Regler verlangt immer beide Heizungen
extern uint8_t or_test_sprung;     // 1 = ein Abschnitt des Takts wird übersprungen
#define OR_WACHT(n) (!((n) < 32 ? or_test_aus >> ((n) & 31) & 1 : or_test_aus2 >> ((n) & 31) & 1))
#else
#define OR_WACHT(n) 1
#endif
// Nummern der Schalter, die keine Fehlernummer haben
// Nummern unter 26 sind Fehler, die dieser Kern nicht kennt
enum {
    OR_P_SERVICE = 0,    // alle Sperren und Fristen im Service
    OR_P_LIVE = 3,       // Quittieren prüft die Ursache im selben Augenblick
    OR_P_DOPPEL = 15,    // Wiederholung nur bei gleichem Befehl, Argument und im Zeitfenster
    OR_P_ZEIT = 16,      // stehende Zeit
    OR_P_AUSGANG = 17,   // verfälschter Ausgang im RAM
    OR_P_KALT = 18,      // ungültiger Fühler gilt als heiß
    OR_P_EINRICHT = 24,  // Einrichtung offen: keine Last
    OR_P_FREMD = 23,     // fremder EEPROM-Inhalt: Ring der Füllmarke neu, nie „nie gefüllt“
    OR_P_KONTO = 26,
    OR_P_MARKE = 27,
    OR_P_EINLASS = 28,
    OR_P_ABLAUF = 29,
    OR_P_HEBEL = 30,
    OR_P_KURZ = 31,
    OR_P_LOSE_K = 32,    // Fühler vom Kaffeekessel gelöst (F06 vor Ablauf der 120 s)
    OR_P_LOSE_D = 33,    // Fühler vom Dampfkessel gelöst (Heizung aussetzen, dann F07)
    OR_P_AUSGESETZT = 34,   // Dampfentnahme setzt nur aus, statt F07 zu melden
    OR_P_HAELT = 35,     // F11: Heizung aus, und der Dampfkessel kühlt nicht ab
    OR_P_MERKEN = 36,    // verriegelte Fehler überstehen Netz-Aus
    OR_P_NETZAUS = 37,   // F10/F11 erst nach Netz-Aus/Ein quittierbar
    OR_P_TAUSCH = 38,    // vertauschte Fühler beim Aufheizen
    OR_P_OFFSET = 39,    // feste Grenze gilt ohne negativen Offset
    OR_P_LADER = 40,     // kein Lader bei F04, F05, F10, F11
    OR_P_KIPP = 41,      // or_verriegelt im RAM verfälscht
    OR_P_STUNDE = 42,    // Füllzeit je Stunde
    OR_P_STEHT = 43,     // Fühlerwert steht knapp unter dem Soll
    OR_P_ROH = 44,       // Roh-Modus am Display: keine Bedienung, keine Last
    OR_P_PULS = 45,      // Kontrollpuls vor der Pause
    OR_P_STOP = 46       // BEZUG_STOP beendet den Zustand BEZUG
};
